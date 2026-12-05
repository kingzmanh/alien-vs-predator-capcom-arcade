/* Sound output.  The sound chip makes 24038.46 samples a second; they are
   converted to 48000 Hz with a windowed-sinc filter (flat to about 11 kHz, no
   added images), kept in a ring buffer and handed to Windows in 20 ms pieces
   with about 100 ms queued ahead.  To follow the sound card's clock the rate is
   trimmed by at most 0.05 % (far below what the ear can hear), smoothed over
   several seconds. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <windows.h>
#include "audio.h"

#define IN_RATE   24038.4615
#define OUT_RATE  48000
#define BUF_FRAMES 960
#define NBUF 8
#define RING 65536                      /* output frames, power of two */
#define TARGET 4800                     /* frames we try to keep queued (100 ms) */
#define TAPS 32                         /* filter length in input samples */
#define PHASES 512
#define HIST 64                         /* input history, power of two, >= TAPS */

static HWAVEOUT wout; static WAVEHDR hdr[NBUF]; static s16 bufs[NBUF][BUF_FRAMES * 2];
static s16 ring[RING * 2]; static u32 rd, wr;
static float kern[PHASES + 1][TAPS];
static float hist[2][HIST]; static u32 hpos;       /* last input samples */
static double frac;                                 /* position between hist[hpos-TAPS/2] and the next */
static double trim = 1.0, lat_avg = TARGET;
static int playing, volume = 100;
static FILE *cap;
static struct { int written, errors, underruns, overflows, peak, lat_min, lat_max; unsigned open_rc; } st = { .lat_min = 1 << 30 };

void audio_set_volume(int v) { volume = v < 0 ? 0 : v > 100 ? 100 : v; }
void audio_capture(FILE *f) { cap = f; }

static void make_kernel(void)
{
    const double cut = 11000.0 / IN_RATE;           /* cycles per input sample */
    for (int p = 0; p <= PHASES; p++) {
        double f = (double)p / PHASES, sum = 0;
        for (int k = 0; k < TAPS; k++) {
            double x = k - (TAPS / 2 - 1) - f;      /* distance from the output point, in input samples */
            double s = x == 0 ? 2 * cut : sin(2 * M_PI * cut * x) / (M_PI * x);
            double wn = (x + TAPS / 2.0) / TAPS;     /* Blackman window over the filter span */
            double w = wn <= 0 || wn >= 1 ? 0 : 0.42 - 0.5 * cos(2 * M_PI * wn) + 0.08 * cos(4 * M_PI * wn);
            kern[p][k] = (float)(s * w); sum += s * w;
        }
        for (int k = 0; k < TAPS; k++) kern[p][k] /= (float)sum;
    }
}

void audio_open_test(void) { make_kernel(); }

int audio_open(void)
{
    make_kernel();
    WAVEFORMATEX wf = { WAVE_FORMAT_PCM, 2, OUT_RATE, OUT_RATE * 4, 4, 16, 0 };
    st.open_rc = waveOutOpen(&wout, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL);
    if (st.open_rc != MMSYSERR_NOERROR) { wout = NULL; return -1; }
    for (int i = 0; i < NBUF; i++) hdr[i].dwFlags = WHDR_DONE;
    return 0;
}

static int queued(void) { int q = 0; for (int i = 0; i < NBUF; i++) if (!(hdr[i].dwFlags & WHDR_DONE)) q++; return q; }

static void feed(void)
{
    if (!wout) { rd = wr; return; }
    int q = queued();
    u32 fill = wr - rd;
    if (playing && q == 0 && fill < BUF_FRAMES) { playing = 0; st.underruns++; }    /* ran dry: build the queue up again */
    if (!playing) { if (fill < 4 * BUF_FRAMES) return; playing = 1; }
    for (int i = 0; i < NBUF; i++) {
        WAVEHDR *h = &hdr[i];
        if (!(h->dwFlags & WHDR_DONE)) continue;
        if (wr - rd < BUF_FRAMES) break;
        if (h->dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(wout, h, sizeof *h);
        for (int k = 0; k < BUF_FRAMES; k++, rd++) {
            const s16 *sm = ring + (rd & (RING - 1)) * 2;
            for (int c = 0; c < 2; c++) {
                int v = sm[c], a = v < 0 ? -v : v;
                if (a > st.peak) st.peak = a;
                bufs[i][k * 2 + c] = (s16)(v * volume / 100);
            }
        }
        memset(h, 0, sizeof *h); h->lpData = (LPSTR)bufs[i]; h->dwBufferLength = BUF_FRAMES * 4;
        if (waveOutPrepareHeader(wout, h, sizeof *h) || waveOutWrite(wout, h, sizeof *h)) st.errors++;
        st.written++;
    }
    if (playing) {
        int lat = (int)(wr - rd) + queued() * BUF_FRAMES;
        if (lat < st.lat_min) st.lat_min = lat;
        if (lat > st.lat_max) st.lat_max = lat;
    }
}

static inline s16 clip16(float v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (s16)lrintf(v); }

void audio_push(const s16 *in, int n)
{
    /* clock trim: the queue length, averaged over a few seconds, nudges the rate by at most 0.05 % */
    if (wout && playing) {
        int lat = (int)(wr - rd) + queued() * BUF_FRAMES;
        lat_avg += (lat - lat_avg) * 0.01;
        double want = 1.0 + (lat_avg - TARGET) / TARGET * 0.002;
        if (want > 1.0005) want = 1.0005;
        if (want < 0.9995) want = 0.9995;
        trim += (want - trim) * 0.01;
    }
    double step = IN_RATE / OUT_RATE * trim;        /* input samples per output sample */
    for (int i = 0; i < n; i++) {
        hpos = (hpos + 1) & (HIST - 1);
        hist[0][hpos] = in[i * 2]; hist[1][hpos] = in[i * 2 + 1];
        /* produce every output sample that falls before the newest usable input point */
        while (frac < 1.0) {
            if (wr - rd >= RING - 16) { rd += BUF_FRAMES; st.overflows++; }
            double fp = frac * PHASES; int p = (int)fp; float t = (float)(fp - p);
            float l = 0, r = 0;
            u32 base = (hpos - (TAPS - 1)) & (HIST - 1);
            for (int k = 0; k < TAPS; k++) {
                float kk = kern[p][k] + (kern[p + 1][k] - kern[p][k]) * t;
                u32 j = (base + k) & (HIST - 1);
                l += hist[0][j] * kk; r += hist[1][j] * kk;
            }
            s16 *o = ring + (wr & (RING - 1)) * 2;
            o[0] = clip16(l); o[1] = clip16(r);
            if (cap) fwrite(o, 4, 1, cap);
            wr++; frac += step;
        }
        frac -= 1.0;
    }
    feed();
}

void audio_log(FILE *f)
{
    fprintf(f, "audio: open result %u, %u devices, 48000 Hz, volume %d\n", st.open_rc, waveOutGetNumDevs(), volume);
    fprintf(f, "audio: %d buffers sent, %d errors, %d underruns, %d overflows, peak level %d, queue %d..%d ms, clock trim %+.3f %%\n",
            st.written, st.errors, st.underruns, st.overflows, st.peak, st.lat_min * 1000 / OUT_RATE, st.lat_max * 1000 / OUT_RATE, (trim - 1) * 100);
}
