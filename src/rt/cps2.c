/* Capcom CPS2 board: memory map, timing, interrupts, save chip. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cps2.h"
#include "video.h"
#include "sound.h"

u16 cps2_in[3] = { 0xffff, 0xffff, 0xffff };
u32 cps2_frame_no;
u8 cps2_qram[0x1000];
u8 cps2_z80_reset = 1;

u16 cps2_output[6];
u16 cps2_objram[2][0x1000];
u32 cps2_objbank;
u16 cps_a[0x20], cps_b[0x20];
static u32 raster_counter[3], raster_reload[3] = { 0x1ff, 0x1ff, 0 };
static u32 irq_lines;
static int cur_line;
static char nvpath[512];

/* ---- 93C46 serial EEPROM, 64 x 16 bit ---- */
static struct { u16 data[64]; int cs, clk, di, dout; int state, bits, wen; u32 sh; int addr, op; } ee;
static void ee_clock(void)
{
    switch (ee.state) {
    case 0: if (ee.di) { ee.state = 1; ee.bits = 0; ee.sh = 0; } break;         /* start bit */
    case 1:                                                                     /* opcode + address */
        ee.sh = (ee.sh << 1) | ee.di;
        if (++ee.bits == 8) {
            ee.op = ee.sh >> 6; ee.addr = ee.sh & 63; ee.bits = 0; ee.sh = 0;
            if (ee.op == 2) { ee.state = 2; ee.sh = ee.data[ee.addr]; ee.dout = 0; }
            else if (ee.op == 1) ee.state = 3;
            else if (ee.op == 3) { if (ee.wen) ee.data[ee.addr] = 0xffff; ee.state = 5; }
            else {
                int sub = ee.addr >> 4;
                if (sub == 3) ee.wen = 1; else if (sub == 0) ee.wen = 0;
                else if (sub == 2) { if (ee.wen) memset(ee.data, 0xff, sizeof ee.data); }
                else { ee.state = 4; break; }
                ee.state = 5;
            }
        }
        break;
    case 2:                                                                     /* read out */
        ee.dout = (ee.sh >> 15) & 1; ee.sh <<= 1;
        if (++ee.bits == 16) { ee.bits = 0; ee.addr = (ee.addr + 1) & 63; ee.sh = ee.data[ee.addr]; }
        break;
    case 3: case 4:                                                             /* write / write all */
        ee.sh = (ee.sh << 1) | ee.di;
        if (++ee.bits == 16) {
            if (ee.wen) { if (ee.state == 3) ee.data[ee.addr] = ee.sh; else for (int i = 0; i < 64; i++) ee.data[i] = ee.sh; }
            ee.state = 5;
        }
        break;
    }
}
static void ee_write(u32 v)
{
    int di = (v >> 12) & 1, clk = (v >> 13) & 1, cs = (v >> 14) & 1;
    if (!cs) { ee.state = 0; ee.dout = 1; }
    ee.di = di;
    if (cs && clk && !ee.clk) ee_clock();
    if (cs && ee.state == 5) ee.dout = 1;
    ee.clk = clk; ee.cs = cs;
}
void cps2_nvram_get(u8 out[128]) { memcpy(out, ee.data, 128); }
void cps2_nvram_set(const u8 in[128]) { memcpy(ee.data, in, 128); }
void cps2_nvram_save(void)
{
    FILE *f = fopen(nvpath, "wb");
    if (f) { fwrite(ee.data, 1, sizeof ee.data, f); fclose(f); }
}

/* ---- hardware registers ---- */
static u32 cps_b_r(u32 off)
{
    if (off == 0x32 / 2) return 0xffff;
    if (off == 0x04 / 2) return (cps_b[0] * cps_b[1]) & 0xffff;
    if (off == 0x06 / 2) return (u32)(cps_b[0] * cps_b[1]) >> 16;
    if (off == 0x0e / 2) return ((raster_counter[2] << 1) & 0x1fe) | (cps_b[7] & 1);
    if (off == 0x10 / 2 || off == 0x12 / 2) return raster_counter[off & 1] & 0x1ff;
    return 0xffff;
}

u32 io_r16(u32 a)
{
    a &= 0xfffffe;
    if (a >= 0x618000 && a < 0x61a000) return cps2_qram[(a - 0x618000) >> 1] | 0xff00;
    if (a >= 0x700000 && a < 0x702000) return cps2_objram[cps2_objbank][(a & 0x1fff) >> 1];
    if (a >= 0x708000 && a < 0x710000) return cps2_objram[cps2_objbank ^ 1][(a & 0x1fff) >> 1];
    if (a >= 0x400000 && a < 0x40000c) return cps2_output[(a & 15) >> 1];
    if ((a & 0xffbfc0) == 0x800140) return cps_b_r((a & 0x3f) >> 1);
    switch (a) {
    case 0x804000: return cps2_in[0];
    case 0x804010: return cps2_in[1];
    case 0x804020: return (cps2_in[2] & 0xfffe) | (ee.dout & 1);
    case 0x804030: return 0xe021;       /* volume at maximum, no extra memory board */
    }
    return 0xffff;
}
u32 io_r8(u32 a) { u32 w = io_r16(a); return (a & 1) ? (w & 0xff) : (w >> 8); }

static void io_w(u32 a, u32 data, u32 mask)
{
#define COMBINE(x) ((x) = ((x) & ~mask) | (data & mask))
    if (a >= 0x618000 && a < 0x61a000) { if (mask & 0xff) cps2_qram[(a - 0x618000) >> 1] = data; return; }
    if (a >= 0x700000 && a < 0x702000) { COMBINE(cps2_objram[cps2_objbank][(a & 0x1fff) >> 1]); return; }
    if (a >= 0x708000 && a < 0x710000) { COMBINE(cps2_objram[cps2_objbank ^ 1][(a & 0x1fff) >> 1]); return; }
    if (a >= 0x400000 && a < 0x40000c) { COMBINE(cps2_output[(a & 15) >> 1]); return; }
    if ((a & 0xffbfc0) == 0x800100) {
        u32 off = (a & 0x3f) >> 1;
        COMBINE(cps_a[off]);
        if (off == 0x0a / 2) video_build_palette();
        return;
    }
    if ((a & 0xffbfc0) == 0x800140) {
        u32 off = (a & 0x3f) >> 1;
        COMBINE(cps_b[off]); data = cps_b[off];
        if (off == 0x0e / 2) raster_reload[2] = (data >> 1) & 0xff;
        else if (off == 0x10 / 2 || off == 0x12 / 2) {
            raster_reload[off & 1] = data & 0x1ff;
            if (data & 0x8000) raster_counter[off & 1] = raster_reload[off & 1];
        }
        return;
    }
    if (a == 0x804040) {
        if (mask & 0xff00) ee_write(data);
        if (mask & 0x00ff) cps2_z80_reset = !(data & 8);
        return;
    }
    if (a == 0x8040e0) { if (mask & 0xff) cps2_objbank = data & 1; return; }
#undef COMBINE
}
void io_w16(u32 a, u32 v) { io_w(a & 0xfffffe, v, 0xffff); }
void io_w8(u32 a, u32 v) { if (a & 1) io_w(a & 0xfffffe, v, 0x00ff); else io_w(a, v << 8, 0xff00); }

void cps2_irq_ack(void) { irq_lines = 0; m.irq = 0; }

/* ---- one video frame: 262 lines of 1024 CPU cycles ---- */
void cps2_frame(void)
{
    for (cur_line = 0; cur_line < 262; cur_line++) {
        int pending = 0;
        for (int i = 0; i < 2; i++) {
            if (cur_line == 0) raster_counter[i] = raster_reload[i];
            else raster_counter[i] = (raster_counter[i] - 1) & 0x1ff;
            if (raster_counter[i] == 0) pending = 1;
        }
        raster_counter[2] = raster_reload[2];
        if (cur_line == 240) {
            video_vblank();                         /* latch sprites, draw what is left of the frame */
            irq_lines |= 2; m.irq = irq_lines;
        }
        if (pending) {
            s32 pre = raster_counter[2] * 4;        /* the interrupt is delayed by a number of pixels */
            if (pre > 1000) pre = 1000;
            m68k_run(pre);
            irq_lines |= 4; m.irq = irq_lines;
            video_partial(cur_line);
            m68k_run(1024 - pre);
        } else
            m68k_run(1024);
        sound_line();
    }
    cps2_frame_no++;
}

static int load(const char *dir, const char *name, u8 *dst, size_t max)
{
    char p[600]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (!f) { fprintf(stderr, "missing %s\n", p); return -1; }
    int n = (int)fread(dst, 1, max, f); fclose(f);
    return n;
}

int cps2_init(const char *romdir)
{
    m68k_mem = malloc(0x1000000 + 64); m68k_code = malloc(0x400000 + 64);
    memset(m68k_mem, 0xff, 0x1000000 + 64); memset(m68k_code, 0xff, 0x400000 + 64);
    if (load(romdir, "prog_data.bin", m68k_mem, 0x400000) < 0) return -1;
    if (load(romdir, "prog_code.bin", m68k_code, 0x400000) < 0) return -1;
    memset(m68k_pg, 2, 256);
    for (int i = 0; i < 0x40; i++) m68k_pg[i] = 1;
    m68k_pg[0x66] = 0; m68k_pg[0x90] = m68k_pg[0x91] = m68k_pg[0x92] = 0; m68k_pg[0xff] = 0;
    memset(m68k_mem + 0x660000, 0, 0x10000); memset(m68k_mem + 0x900000, 0, 0x30000); memset(m68k_mem + 0xff0000, 0, 0x10000);
    if (video_init(romdir) < 0) return -1;
    if (sound_init(romdir) < 0) return -1;
    /* first run: the game's own factory settings */
    static const u8 factory[128] = {1,0,0,0,2,1,195,1,2,0,0,0,0,0,0,0,1,3,0,4,0,0,0,0,0,0,0,0,0,0,0,0,5,148,8,32,16,146,255,6,114,80,100,101,116,97,114,111,1,0,0,0,2,1,195,1,2,0,0,0,0,0,0,0,1,3,0,4,0,0,0,0,0,0,0,0,0,0,0,0,5,148,8,32,16,146,255,6,114,80,100,101,116,97,114,111,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    memcpy(ee.data, factory, sizeof ee.data); ee.dout = 1;
    snprintf(nvpath, sizeof nvpath, "%s/../avsp.nv", romdir);
    FILE *f = fopen(nvpath, "rb");
    if (f) { fread(ee.data, 1, sizeof ee.data, f); fclose(f); }
    cps_a[0] = 0x9200; cps_a[1] = 0x9000; cps_a[2] = 0x9040; cps_a[3] = 0x9080; cps_a[4] = 0x9100;
    m68k_reset();
    return 0;
}
