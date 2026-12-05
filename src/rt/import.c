/* Builds the 'roms' folder from the arcade ROM zips (same output as tools/extract.py):
   decrypts the CPS2 program, lays out the graphics, puts the sample bytes in the
   right order.  Lets players install with nothing but their own zips. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <zlib.h>
#include "m68k.h"
#include "cps2key_tables.h"
#include "import.h"

/* ---------------- zip reading ---------------- */
typedef struct { u8 *data; size_t size; } Buf;
static Buf zread(const char *zip, const char *name, char *err, int errn)
{
    Buf r = { 0 };
    FILE *f = fopen(zip, "rb");
    if (!f) { snprintf(err, errn, "Cannot open %s", zip); return r; }
    fseek(f, 0, SEEK_END); long len = ftell(f);
    u8 *z = malloc(len); fseek(f, 0, SEEK_SET); fread(z, 1, len, f); fclose(f);
    long e = len - 22;
    while (e >= 0 && !(z[e] == 'P' && z[e + 1] == 'K' && z[e + 2] == 5 && z[e + 3] == 6)) e--;
    if (e < 0) { snprintf(err, errn, "%s is not a zip file", zip); free(z); return r; }
    u32 n = *(u16 *)(z + e + 10), cd = *(u32 *)(z + e + 16);
    for (u32 i = 0, p = cd; i < n; i++) {
        u16 nl = *(u16 *)(z + p + 28), xl = *(u16 *)(z + p + 30), cl = *(u16 *)(z + p + 32);
        u16 method = *(u16 *)(z + p + 10); u32 csize = *(u32 *)(z + p + 20), usize = *(u32 *)(z + p + 24), lho = *(u32 *)(z + p + 42);
        if (nl == strlen(name) && !_strnicmp((char *)z + p + 46, name, nl)) {
            u8 *src = z + lho + 30 + *(u16 *)(z + lho + 26) + *(u16 *)(z + lho + 28);
            r.data = malloc(usize ? usize : 1); r.size = usize;
            if (method == 0) memcpy(r.data, src, usize);
            else if (method == 8) {
                z_stream s = { 0 }; s.next_in = src; s.avail_in = csize; s.next_out = r.data; s.avail_out = usize;
                if (inflateInit2(&s, -15) != Z_OK || inflate(&s, Z_FINISH) != Z_STREAM_END) { snprintf(err, errn, "%s: %s is damaged", zip, name); free(r.data); r.data = NULL; }
                inflateEnd(&s);
            } else { snprintf(err, errn, "%s: %s uses an unsupported packing", zip, name); free(r.data); r.data = NULL; }
            free(z); return r;
        }
        p += 46 + nl + xl + cl;
    }
    snprintf(err, errn, "%s does not contain %s.\nIt must be the Alien vs. Predator (avsp) set.", zip, name);
    free(z); return r;
}

/* ---------------- CPS2 decryption ---------------- */
typedef struct { u8 input_lookup[256]; u8 output[64]; } osbox;
#define BIT(v, n) (((v) >> (n)) & 1)
static void optimise(osbox *o, const sbox *in)
{
    for (int i = 0; i < 256; i++) { int r = 0; for (int k = 0; k < 6; k++) if (in->inputs[k] >= 0) r |= BIT(i, in->inputs[k]) << k; o->input_lookup[i] = r; }
    for (int i = 0; i < 64; i++) { int t = in->table[i]; o->output[i] = ((t & 1) ? 1 << in->outputs[0] : 0) | ((t & 2) ? 1 << in->outputs[1] : 0); }
}
static u8 fn(u8 in, const osbox *b, u32 key) { return b[0].output[b[0].input_lookup[in] ^ (key & 63)] | b[1].output[b[1].input_lookup[in] ^ ((key >> 6) & 63)] | b[2].output[b[2].input_lookup[in] ^ ((key >> 12) & 63)] | b[3].output[b[3].input_lookup[in] ^ ((key >> 18) & 63)]; }
static u16 feistel(u16 val, const int *A, const int *B, const osbox *b1, const osbox *b2, const osbox *b3, const osbox *b4, u32 k1, u32 k2, u32 k3, u32 k4)
{
    u8 l = 0, r = 0;
    for (int i = 0; i < 8; i++) { l |= BIT(val, B[i]) << i; r |= BIT(val, A[i]) << i; }
    l ^= fn(r, b1, k1); r ^= fn(l, b2, k2); l ^= fn(r, b3, k3); r ^= fn(l, b4, k4);
    u16 o = 0;
    for (int i = 0; i < 8; i++) o |= (BIT(l, i) << A[i]) | (BIT(r, i) << B[i]);
    return o;
}
static void expand(u32 *dst, const int *bits, const u32 *src) { dst[0] = dst[1] = dst[2] = dst[3] = 0; for (int i = 0; i < 96; i++) dst[i / 24] |= BIT(src[bits[i] / 32], bits[i] % 32) << (i % 24); }

static void decrypt(const u16 *rom, u16 *dec, int words, const u32 key[2], u32 upper)
{
    osbox s1[16], s2[16];
    const sbox *g1[4] = { fn1_r1, fn1_r2, fn1_r3, fn1_r4 }, *g2[4] = { fn2_r1, fn2_r2, fn2_r3, fn2_r4 };
    for (int r = 0; r < 4; r++) for (int b = 0; b < 4; b++) { optimise(&s1[r * 4 + b], &g1[r][b]); optimise(&s2[r * 4 + b], &g2[r][b]); }
    u32 k1[4]; expand(k1, expand_1st_key_bits, key);
    k1[0] ^= BIT(k1[0], 1) << 4; k1[0] ^= BIT(k1[0], 2) << 5; k1[0] ^= BIT(k1[0], 8) << 11;
    k1[1] ^= BIT(k1[1], 0) << 5; k1[1] ^= BIT(k1[1], 8) << 11; k1[2] ^= BIT(k1[2], 1) << 5; k1[2] ^= BIT(k1[2], 8) << 11;
    memcpy(dec, rom, words * 2);
    for (u32 i = 0; i < 0x10000; i++) {
        if (i > upper) break;
        u16 seed = feistel(i, fn1_groupA, fn1_groupB, s1, s1 + 4, s1 + 8, s1 + 12, k1[0], k1[1], k1[2], k1[3]);
        u32 sk[2] = { 0, 0 };
        for (int j = 0; j < 64; j++) sk[j / 32] |= BIT(seed, expand_subkey_bits[j]) << (j % 32);
        sk[0] ^= key[0]; sk[1] ^= key[1];
        u32 k2[4]; expand(k2, expand_2nd_key_bits, sk);
        k2[0] ^= BIT(k2[0], 0) << 5; k2[0] ^= BIT(k2[0], 6) << 11; k2[1] ^= BIT(k2[1], 0) << 5; k2[1] ^= BIT(k2[1], 1) << 4;
        k2[2] ^= BIT(k2[2], 2) << 5; k2[2] ^= BIT(k2[2], 3) << 4; k2[2] ^= BIT(k2[2], 7) << 11; k2[3] ^= BIT(k2[3], 1) << 5;
        for (u32 a = i; a < (u32)words; a += 0x10000)
            if (a <= upper) dec[a] = feistel(rom[a], fn2_groupA, fn2_groupB, s2, s2 + 4, s2 + 8, s2 + 12, k2[0], k2[1], k2[2], k2[3]);
    }
}

static void unshuffle(u64 *buf, int len)
{
    if (len == 2) return;
    len /= 2;
    unshuffle(buf, len); unshuffle(buf + len, len);
    for (int i = 0; i < len / 2; i++) { u64 t = buf[len / 2 + i]; buf[len / 2 + i] = buf[len + i]; buf[len + i] = t; }
}

static int wfile(const char *dir, const char *name, const void *d, size_t n)
{
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb"); if (!f) return -1;
    int ok = fwrite(d, 1, n, f) == n; fclose(f); return ok ? 0 : -1;
}

int rom_import(const char *avsp_zip, const char *qs_zip, const char *outdir, char *err, int errn)
{
    static const char *prog[] = { "avpe.03d", "avpe.04d", "avp.05d", "avp.06" };
    static const char *g1[] = { "avp.13m", "avp.15m", "avp.17m", "avp.19m" }, *g2[] = { "avp.14m", "avp.16m", "avp.18m", "avp.20m" };
    Buf b; int rc = -1;
    CreateDirectory(outdir, NULL);
    /* program: the files hold byte-swapped words; as little-endian u16 they are the 68000's words */
    u16 *w = malloc(0x200000), *dec = malloc(0x200000);
    for (int i = 0; i < 4; i++) {
        b = zread(avsp_zip, prog[i], err, errn); if (!b.data) goto out;
        if (b.size != 0x80000) { snprintf(err, errn, "%s has the wrong size", prog[i]); free(b.data); goto out; }
        memcpy((u8 *)w + i * 0x80000, b.data, 0x80000); free(b.data);
    }
    b = zread(avsp_zip, "avsp.key", err, errn); if (!b.data) goto out;
    u16 d[10] = { 0 };
    for (int k = 0; k < 160; k++) { int bit = (317 - k) % 160; if ((b.data[bit / 8] >> ((bit ^ 7) % 8)) & 1) d[k / 16] |= 0x8000 >> (k % 16); }
    free(b.data);
    u32 key[2] = { ((u32)d[0] << 16) | d[1], ((u32)d[2] << 16) | d[3] };
    u32 upper = ((((~d[9]) & 0x3ff) << 14) | 0x3fff) + 1;
    decrypt(w, dec, 0x100000, key, upper / 2);
    for (int i = 0; i < 0x100000; i++) { w[i] = BS16(w[i]); dec[i] = BS16(dec[i]); }        /* stored big-endian */
    if (wfile(outdir, "prog_data.bin", w, 0x200000) || wfile(outdir, "prog_code.bin", dec, 0x200000)) { snprintf(err, errn, "Cannot write to %s", outdir); goto out; }
    /* graphics: each ROM gives 2 bytes of every 8-byte row */
    u8 *g = calloc(1, 0xc00000);
    for (int set = 0; set < 2; set++)
        for (int k = 0; k < 4; k++) {
            b = zread(avsp_zip, set ? g2[k] : g1[k], err, errn); if (!b.data) { free(g); goto out; }
            u32 base = set ? 0x800000 : 0, sz = set ? 0x100000 : 0x200000;
            if (b.size != sz) { snprintf(err, errn, "%s has the wrong size", set ? g2[k] : g1[k]); free(b.data); free(g); goto out; }
            for (u32 j = 0; j < sz / 2; j++) { g[base + j * 8 + 2 * k] = b.data[j * 2]; g[base + j * 8 + 2 * k + 1] = b.data[j * 2 + 1]; }
            free(b.data);
        }
    for (u32 i = 0; i < 0xc00000; i += 0x200000) unshuffle((u64 *)(g + i), 0x200000 / 8);
    rc = wfile(outdir, "gfx.bin", g, 0xc00000); free(g);
    if (rc) { snprintf(err, errn, "Cannot write to %s", outdir); goto out; }
    rc = -1;
    b = zread(avsp_zip, "avp.01", err, errn); if (!b.data) goto out;
    wfile(outdir, "z80.bin", b.data, b.size); free(b.data);
    u8 *q = malloc(0x400000);
    for (int k = 0; k < 2; k++) {
        b = zread(avsp_zip, k ? "avp.12m" : "avp.11m", err, errn); if (!b.data) { free(q); goto out; }
        for (u32 j = 0; j + 1 < b.size && j < 0x200000; j += 2) { q[k * 0x200000 + j] = b.data[j + 1]; q[k * 0x200000 + j + 1] = b.data[j]; }   /* 16-bit bus, bytes swapped */
        free(b.data);
    }
    wfile(outdir, "qsound.bin", q, 0x400000); free(q);
    b = zread(qs_zip, "dl-1425.bin", err, errn); if (!b.data) goto out;
    wfile(outdir, "dl-1425.bin", b.data, b.size); free(b.data);
    rc = 0;
out:
    free(w); free(dec);
    return rc;
}
