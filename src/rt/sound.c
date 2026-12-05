/* Sound board: Z80 dispatcher + the QSound sample mixer (16 PCM voices,
   3 ADPCM voices, echo, stereo panning and filters), written for the PC.
   Register layout and mixing follow the DSP program's behaviour. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "z80.h"
#include "cps2.h"
#include "sound.h"

Z80 z;
u8 *z80_rom, *z80_bank;
u8 z80_ram2[0x1000];
u8 z_szp[256];
static u8 *samples;             /* 4 MB of 8-bit samples */
static u16 dsp_rom[0x1000];     /* pan / filter / ADPCM tables */
static u32 irq_acc;
static int was_reset = 1;
FILE *qs_log;

/* ---------------- QSound ---------------- */
enum { PAN_TAB = 0x110, ADPCM_TAB = 0x9dc, FILTER_TAB = 0xd53,
       ST_INIT1 = 0x288, ST_INIT2 = 0x61a, ST_REFRESH1 = 0x039, ST_REFRESH2 = 0x04f, ST_NORMAL1 = 0x314, ST_NORMAL2 = 0x6b2 };
typedef struct { u16 bank; s16 addr; u16 phase, rate; s16 loop_len, end_addr, volume, echo; } Voice;
typedef struct { u16 start_addr, end_addr, bank; s16 volume; u16 flag; s16 cur_vol, step_size; u16 cur_addr; } Adpcm;
typedef struct { int tap_count, delay_pos; u16 table_pos; s16 taps[95], delay_line[95]; } Fir;
typedef struct { s16 delay, volume, write_pos, read_pos, delay_line[51]; } Delay;
typedef struct { u16 end_pos; s16 feedback, length, last_sample, delay_line[1024], delay_pos; } Echo;
static struct {
    u16 latch; s16 out[2];
    Voice voice[16]; Adpcm adpcm[3]; u16 pan[19]; s16 vout[19];
    Echo echo; Fir filter[2], alt[2]; Delay wet[2], dry[2];
    u16 state, next_state, delay_update; int counter, ready;
    u16 *map[256];
} q;
#define DSP(a) dsp_rom[(a) & 0xfff]
static inline s32 clampi(s32 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline s16 rd_sample(u16 bank, u16 addr) { return (s16)(samples[(((u32)(bank & 0x7fff) << 16) | addr) & 0x3fffff] << 8); }

static void q_map(void)
{
    memset(q.map, 0, sizeof q.map);
    for (int i = 0; i < 16; i++) {
        q.map[(i << 3) + 0] = &q.voice[(i + 1) % 16].bank;      /* bank applies to the next channel */
        q.map[(i << 3) + 1] = (u16 *)&q.voice[i].addr;
        q.map[(i << 3) + 2] = &q.voice[i].rate;
        q.map[(i << 3) + 3] = &q.voice[i].phase;
        q.map[(i << 3) + 4] = (u16 *)&q.voice[i].loop_len;
        q.map[(i << 3) + 5] = (u16 *)&q.voice[i].end_addr;
        q.map[(i << 3) + 6] = (u16 *)&q.voice[i].volume;
        q.map[i + 0x80] = &q.pan[i];
        q.map[i + 0xba] = (u16 *)&q.voice[i].echo;
    }
    for (int i = 0; i < 3; i++) {
        q.map[(i << 2) + 0xca] = &q.adpcm[i].start_addr;
        q.map[(i << 2) + 0xcb] = &q.adpcm[i].end_addr;
        q.map[(i << 2) + 0xcc] = &q.adpcm[i].bank;
        q.map[(i << 2) + 0xcd] = (u16 *)&q.adpcm[i].volume;
        q.map[i + 0xd6] = &q.adpcm[i].flag;
        q.map[i + 0x90] = &q.pan[16 + i];
    }
    q.map[0x93] = (u16 *)&q.echo.feedback;
    q.map[0xd9] = &q.echo.end_pos;
    q.map[0xe2] = &q.delay_update;
    q.map[0xe3] = &q.next_state;
    for (int i = 0; i < 2; i++) {
        q.map[(i << 1) + 0xda] = &q.filter[i].table_pos;
        q.map[(i << 1) + 0xde] = (u16 *)&q.wet[i].delay;
        q.map[(i << 1) + 0xe4] = (u16 *)&q.wet[i].volume;
        q.map[(i << 1) + 0xdb] = &q.alt[i].table_pos;
        q.map[(i << 1) + 0xdf] = (u16 *)&q.dry[i].delay;
        q.map[(i << 1) + 0xe5] = (u16 *)&q.dry[i].volume;
    }
}

static void q_init(void)
{
    int mode = q.state == ST_INIT2;
    if (q.counter >= 2) { q.counter = 0; q.state = q.next_state; return; }
    if (q.counter == 1) { q.counter++; return; }
    memset(q.voice, 0, sizeof q.voice); memset(q.adpcm, 0, sizeof q.adpcm);
    memset(q.filter, 0, sizeof q.filter); memset(q.alt, 0, sizeof q.alt);
    memset(q.wet, 0, sizeof q.wet); memset(q.dry, 0, sizeof q.dry); memset(&q.echo, 0, sizeof q.echo);
    for (int i = 0; i < 19; i++) { q.pan[i] = PAN_TAB + 0x10; q.vout[i] = 0; }
    for (int i = 0; i < 16; i++) q.voice[i].bank = 0x8000;
    for (int i = 0; i < 3; i++) q.adpcm[i].bank = 0x8000;
    if (!mode) {
        q.wet[0].delay = 0; q.dry[0].delay = 46; q.wet[1].delay = 0; q.dry[1].delay = 48;
        q.filter[0].table_pos = FILTER_TAB + 95; q.filter[1].table_pos = FILTER_TAB + 95 * 2;
        q.echo.end_pos = 0x554 + 6; q.next_state = ST_REFRESH1;
    } else {
        q.wet[0].delay = 1; q.dry[0].delay = 0; q.wet[1].delay = 0; q.dry[1].delay = 0;
        q.filter[0].table_pos = 0xf73; q.filter[1].table_pos = 0xfa4;
        q.alt[0].table_pos = 0xf73; q.alt[1].table_pos = 0xfa4;
        q.echo.end_pos = 0x53c + 6; q.next_state = ST_REFRESH2;
    }
    q.wet[0].volume = q.dry[0].volume = q.wet[1].volume = q.dry[1].volume = 0x3fff;
    q.delay_update = 1; q.ready = 0; q.counter = 1;
}

static s32 fir_apply(Fir *f, s16 in)
{
    s32 out = 0; int tap = 0;
    for (; tap < f->tap_count - 1; tap++) {
        out -= (f->taps[tap] * f->delay_line[f->delay_pos++]) << 2;
        if (f->delay_pos >= f->tap_count - 1) f->delay_pos = 0;
    }
    out -= (f->taps[tap] * in) << 2;
    f->delay_line[f->delay_pos++] = in;
    if (f->delay_pos >= f->tap_count - 1) f->delay_pos = 0;
    return out;
}
static s32 delay_apply(Delay *d, s32 in)
{
    d->delay_line[d->write_pos++] = in >> 16;
    if (d->write_pos >= 51) d->write_pos = 0;
    s32 out = d->delay_line[d->read_pos++] * d->volume;
    if (d->read_pos >= 51) d->read_pos = 0;
    return out;
}
static void delay_update(Delay *d)
{
    s16 p = (d->write_pos - d->delay) % 51;
    d->read_pos = p < 0 ? p + 51 : p;
}

static void q_normal(void)
{
    q.ready = 0x80;
    q.echo.length = clampi((s16)(q.echo.end_pos - (q.state == ST_NORMAL2 ? 0x53c : 0x554)), 0, 1024);
    s32 echo_in = 0;
    for (int i = 0; i < 16; i++) {
        Voice *v = &q.voice[i];
        s16 o = (v->volume * rd_sample(v->bank, v->addr)) >> 14;
        echo_in += (o * v->echo) << 2;
        s32 ph = v->rate + (((s32)v->addr << 12) | (v->phase >> 4));
        if ((ph >> 12) >= v->end_addr) ph -= (s32)v->loop_len << 12;
        ph = clampi(ph, -0x8000000, 0x7ffffff);
        v->addr = ph >> 12; v->phase = (ph << 4) & 0xffff;
        q.vout[i] = o;
    }
    {
        int n = q.counter % 3, nibble = q.counter / 3;
        Adpcm *a = &q.adpcm[n]; s16 cur = q.vout[16 + n]; s8 step;
        if (!nibble) {
            if (a->cur_addr == a->end_addr) a->cur_vol = 0;
            if (a->flag) { cur = 0; a->flag = 0; a->step_size = 10; a->cur_vol = a->volume; a->cur_addr = a->start_addr; }
            step = rd_sample(a->bank, a->cur_addr) >> 8;
        } else
            step = rd_sample(a->bank, a->cur_addr++) >> 4;
        step >>= 4;
        s32 delta = ((1 + abs(step << 1)) * a->step_size) >> 1;
        if (step <= 0) delta = -delta;
        delta = clampi(delta + cur, -32768, 32767);
        a->step_size = clampi((s16)((DSP(ADPCM_TAB + 8 + step) * a->step_size) >> 6), 1, 2000);
        q.vout[16 + n] = (delta * a->cur_vol) >> 16;
    }
    s16 echo_out;
    {
        Echo *e = &q.echo;
        s32 old = e->delay_line[e->delay_pos], last = e->last_sample;
        e->last_sample = old; old = (old + last) >> 1;
        s32 nw = echo_in + ((old * e->feedback) << 2);
        e->delay_line[e->delay_pos++] = nw >> 16;
        if (e->delay_pos >= e->length) e->delay_pos = 0;
        echo_out = old;
    }
    for (int ch = 0; ch < 2; ch++) {
        s32 wet = ch == 1 ? echo_out << 14 : 0, dry = ch == 0 ? echo_out << 14 : 0;
        for (int i = 0; i < 19; i++) {
            u16 pi = q.pan[i] + ch * 196;
            dry -= q.vout[i] * (s16)DSP(pi);
            wet -= q.vout[i] * (s16)DSP(pi + 98);
        }
        dry = clampi(dry, -0x1fffffff, 0x1fffffff) << 2;
        wet = clampi(wet, -0x1fffffff, 0x1fffffff) << 2;
        wet = fir_apply(&q.filter[ch], wet >> 16);
        if (q.state == ST_NORMAL2) dry = fir_apply(&q.alt[ch], dry >> 16);
        s32 out = delay_apply(&q.wet[ch], wet) + delay_apply(&q.dry[ch], dry);
        out = (out + 0x2000) & ~0x3fff;
        q.out[ch] = clampi(out >> 14, -0x7fff, 0x7fff);
        if (q.delay_update) { delay_update(&q.wet[ch]); delay_update(&q.dry[ch]); }
    }
    q.delay_update = 0;
    if (++q.counter > 5) { q.counter = 0; q.state = q.next_state; }
}

static void q_sample(void)
{
    switch (q.state) {
    case ST_REFRESH1:
        for (int ch = 0; ch < 2; ch++) {
            q.filter[ch].delay_pos = 0; q.filter[ch].tap_count = 95;
            for (int i = 0; i < 95; i++) q.filter[ch].taps[i] = DSP(q.filter[ch].table_pos + i);
        }
        q.state = q.next_state = ST_NORMAL1; break;
    case ST_REFRESH2:
        for (int ch = 0; ch < 2; ch++) {
            q.filter[ch].delay_pos = 0; q.filter[ch].tap_count = 45;
            for (int i = 0; i < 45; i++) q.filter[ch].taps[i] = DSP(q.filter[ch].table_pos + i);
            q.alt[ch].delay_pos = 0; q.alt[ch].tap_count = 44;
            for (int i = 0; i < 44; i++) q.alt[ch].taps[i] = DSP(q.alt[ch].table_pos + i);
        }
        q.state = q.next_state = ST_NORMAL2; break;
    case ST_NORMAL1: case ST_NORMAL2: q_normal(); break;
    default: q_init(); break;
    }
}

/* the chip makes 24038 samples a second; called once per scanline */
static s16 *sink; static int sink_n, sink_max;
static double sample_acc; static u64 q_samples;
void sound_set_sink(s16 *buf, int max) { sink = buf; sink_n = 0; sink_max = max; }
int sound_sink_count(void) { return sink_n; }
static void q_advance(double n)
{
    sample_acc += n;
    while (sample_acc >= 1.0) {
        sample_acc -= 1.0;
        q_sample(); q_samples++;
        if (sink && sink_n < sink_max) { sink[sink_n * 2] = q.out[0]; sink[sink_n * 2 + 1] = q.out[1]; sink_n++; }
    }
}

/* ---------------- Z80 ---------------- */
u8 z80_io_r(u16 a) { return a == 0xd007 ? q.ready : 0xff; }
void z80_io_w(u16 a, u8 v)
{
    switch (a) {
    case 0xd000: q.latch = (q.latch & 0x00ff) | (v << 8); break;
    case 0xd001: q.latch = (q.latch & 0xff00) | v; break;
    case 0xd002: if (qs_log) fprintf(qs_log, "%.9f %02x %04x\n", (q_samples + sample_acc) / 24038.4615, v, q.latch); if (q.map[v]) *q.map[v] = q.latch; q.ready = 0; break;
    case 0xd003: z80_bank = z80_rom + 0x8000 + (v & 15) * 0x4000; break;
    }
}
void z80_reset(void)
{
    memset(&z, 0, sizeof z);
    z.af.w = z.sp = 0xffff;
    z80_bank = z80_rom + 0x8000;
    q.ready = 0; q.out[0] = q.out[1] = 0; q.state = 0; q.counter = 0;
}
void z80_run(s32 cycles)
{
    z.cyc += cycles;
    while (z.cyc > 0) {
        if (z.irq && z.iff1 && !z.eidelay) {
            z.irq = 0; z.halted = 0; z.iff1 = z.iff2 = 0;
            z.sp -= 2; zw(z.sp, z.pc & 0xff); zw(z.sp + 1, z.pc >> 8);
            z.pc = z.im == 2 ? (zr((z.i << 8) | 0xff) | (zr(((z.i << 8) | 0xff) + 1) << 8)) : 0x38;
            z.cyc -= 13;
        }
        z.eidelay = 0;
        if (z.halted) { z.cyc = 0; break; }
        if (z.pc >= 0x8000) { fprintf(stderr, "sound program left its ROM: pc=%04x\n", z.pc); z.halted = 1; break; }
        z80_blocktab[z.pc]();
    }
}

/* one scanline of the sound board: 512 Z80 cycles, interrupt 250 times a second */
void sound_line(void)
{
    if (cps2_z80_reset) { was_reset = 1; }
    else {
        if (was_reset) { z80_reset(); was_reset = 0; irq_acc = 0; }
        irq_acc += 512;
        if (irq_acc >= 32000) { irq_acc -= 32000; z.irq = 1; }
        z80_run(512);
    }
    q_advance(24038.4615 / 59.637 / 262.0);
}

/* test: play a logged list of chip register writes ("seconds reg value") through the mixer alone */
int sound_replay(const char *logpath, const char *wavpath, double seconds)
{
    FILE *in = fopen(logpath, "r"), *out = fopen(wavpath, "wb");
    if (!in || !out) return -1;
    u8 hd[44] = { 0 }; fwrite(hd, 1, 44, out);
    double t; unsigned reg, val; int have = fscanf(in, "%lf %x %x", &t, &reg, &val) == 3;
    u32 n = 0, total = (u32)(seconds * 24038.4615);
    for (; n < total; n++) {
        double now = n / 24038.4615;
        while (have && t <= now) { if (q.map[reg & 255]) *q.map[reg & 255] = val; have = fscanf(in, "%lf %x %x", &t, &reg, &val) == 3; }
        q_sample();
        fwrite(q.out, 2, 2, out);
    }
    u32 h[11] = { 0x46464952, 36 + n * 4, 0x45564157, 0x20746d66, 16, 0x00020001, 24038, 24038 * 4, 0x00100004, 0x61746164, n * 4 };
    fseek(out, 0, SEEK_SET); fwrite(h, 4, 11, out); fclose(out); fclose(in);
    return 0;
}

int sound_init(const char *romdir)
{
    char p[600]; FILE *f;
    z80_rom = calloc(1, 0x50000); samples = calloc(1, 0x400000);
    snprintf(p, sizeof p, "%s/z80.bin", romdir);
    if (!(f = fopen(p, "rb"))) return -1;
    fread(z80_rom, 1, 0x20000, f); fclose(f);
    snprintf(p, sizeof p, "%s/qsound.bin", romdir);
    if (!(f = fopen(p, "rb"))) return -1;
    fread(samples, 1, 0x400000, f); fclose(f);
    snprintf(p, sizeof p, "%s/dl-1425.bin", romdir);
    if (!(f = fopen(p, "rb"))) return -1;
    fread(dsp_rom, 2, 0x1000, f); fclose(f);
    for (int i = 0; i < 256; i++) {
        int par = 0; for (int b = 0; b < 8; b++) par ^= (i >> b) & 1;
        z_szp[i] = (i & 0x80) | (i ? 0 : 0x40) | (par ? 0 : 4);
    }
    q_map();
    z80_reset();
    return 0;
}
