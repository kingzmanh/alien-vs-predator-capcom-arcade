/* Z80 state and helpers shared by the recompiled sound program and the runtime. */
#ifndef Z80_H
#define Z80_H
#include "m68k.h"

typedef union { u16 w; struct { u8 l, h; } b; } zpair;
typedef struct {
    zpair af, bc, de, hl, ix, iy, af2, bc2, de2, hl2;
    u16 sp, pc;
    u8 i, r, iff1, iff2, im, halted, irq, eidelay;
    s32 cyc;
} Z80;
extern Z80 z;
typedef void (*z80_block)(void);
extern const z80_block z80_blocktab[];

extern u8 *z80_rom;         /* whole sound ROM */
extern u8 *z80_bank;        /* 16K window at 0x8000 */
extern u8 z80_ram2[0x1000];
extern u8 cps2_qram[0x1000];
void z80_io_w(u16 a, u8 v);
u8 z80_io_r(u16 a);
void z80_run(s32 cycles);
void z80_reset(void);

static inline u8 zr(u16 a)
{
    if (a < 0x8000) return z80_rom[a];
    if (a < 0xc000) return z80_bank[a - 0x8000];
    if (a < 0xd000) return cps2_qram[a - 0xc000];
    if (a >= 0xf000) return z80_ram2[a - 0xf000];
    return z80_io_r(a);
}
static inline void zw(u16 a, u8 v)
{
    if (a >= 0xf000) z80_ram2[a - 0xf000] = v;
    else if (a >= 0xd000) z80_io_w(a, v);
    else if (a >= 0xc000) cps2_qram[a - 0xc000] = v;
}

#define ZF z.af.b.l
#define ZA z.af.b.h
extern u8 z_szp[256];
static inline u8 z_add(u8 a, u8 b, u8 c) { u32 r = a + b + c; ZF = (r & 0x80) | (!(r & 0xff) << 6) | ((a ^ b ^ r) & 0x10) | (((a ^ r) & (b ^ r) & 0x80) >> 5) | ((r >> 8) & 1); return r; }
static inline u8 z_sub(u8 a, u8 b, u8 c) { u32 r = a - b - c; ZF = (r & 0x80) | (!(r & 0xff) << 6) | ((a ^ b ^ r) & 0x10) | (((a ^ b) & (a ^ r) & 0x80) >> 5) | 2 | ((r >> 8) & 1); return r; }
static inline u8 z_and(u8 a, u8 b) { u8 r = a & b; ZF = z_szp[r] | 0x10; return r; }
static inline u8 z_or(u8 a, u8 b) { u8 r = a | b; ZF = z_szp[r]; return r; }
static inline u8 z_xor(u8 a, u8 b) { u8 r = a ^ b; ZF = z_szp[r]; return r; }
static inline u8 z_inc(u8 v) { u8 r = v + 1; ZF = (ZF & 1) | (r & 0x80) | (!r << 6) | ((r & 15) ? 0 : 0x10) | (r == 0x80 ? 4 : 0); return r; }
static inline u8 z_dec(u8 v) { u8 r = v - 1; ZF = (ZF & 1) | 2 | (r & 0x80) | (!r << 6) | ((r & 15) == 15 ? 0x10 : 0) | (r == 0x7f ? 4 : 0); return r; }
static inline u16 z_add16(u16 a, u16 b) { u32 r = a + b; ZF = (ZF & 0xc4) | (((a ^ b ^ r) >> 8) & 0x10) | ((r >> 16) & 1); return r; }
static inline u16 z_adc16(u16 a, u16 b) { u32 r = a + b + (ZF & 1); ZF = ((r >> 8) & 0x80) | (!(r & 0xffff) << 6) | (((a ^ b ^ r) >> 8) & 0x10) | (((a ^ r) & (b ^ r) & 0x8000) >> 13) | ((r >> 16) & 1); return r; }
static inline u16 z_sbc16(u16 a, u16 b) { u32 r = a - b - (ZF & 1); ZF = 2 | ((r >> 8) & 0x80) | (!(r & 0xffff) << 6) | (((a ^ b ^ r) >> 8) & 0x10) | (((a ^ b) & (a ^ r) & 0x8000) >> 13) | ((r >> 16) & 1); return r; }
static inline void z_rlca(void) { u8 c = ZA >> 7; ZA = (ZA << 1) | c; ZF = (ZF & 0xc4) | c; }
static inline void z_rrca(void) { u8 c = ZA & 1; ZA = (ZA >> 1) | (c << 7); ZF = (ZF & 0xc4) | c; }
static inline void z_rla(void) { u8 c = ZA >> 7; ZA = (ZA << 1) | (ZF & 1); ZF = (ZF & 0xc4) | c; }
static inline void z_rra(void) { u8 c = ZA & 1; ZA = (ZA >> 1) | ((ZF & 1) << 7); ZF = (ZF & 0xc4) | c; }
static inline void z_ccf(void) { ZF = (ZF & 0xc4) | ((ZF & 1) ? 0x10 : 0) | ((ZF & 1) ^ 1); }
static inline void z_daa(void)
{
    u8 a = ZA, adj = 0, c = ZF & 1;
    if ((ZF & 0x10) || (a & 15) > 9) adj |= 6;
    if (c || a > 0x99) { adj |= 0x60; c = 1; }
    u8 r = (ZF & 2) ? a - adj : a + adj;
    ZF = (ZF & 2) | z_szp[r] | c | ((a ^ r) & 0x10);
    ZA = r;
}
static inline u8 z_rlc(u8 v) { u8 c = v >> 7; u8 r = (v << 1) | c; ZF = z_szp[r] | c; return r; }
static inline u8 z_rrc(u8 v) { u8 c = v & 1; u8 r = (v >> 1) | (c << 7); ZF = z_szp[r] | c; return r; }
static inline u8 z_rl(u8 v) { u8 c = v >> 7; u8 r = (v << 1) | (ZF & 1); ZF = z_szp[r] | c; return r; }
static inline u8 z_rr(u8 v) { u8 c = v & 1; u8 r = (v >> 1) | ((ZF & 1) << 7); ZF = z_szp[r] | c; return r; }
static inline u8 z_sla(u8 v) { u8 c = v >> 7; u8 r = v << 1; ZF = z_szp[r] | c; return r; }
static inline u8 z_sra(u8 v) { u8 c = v & 1; u8 r = (v >> 1) | (v & 0x80); ZF = z_szp[r] | c; return r; }
static inline u8 z_sll(u8 v) { u8 c = v >> 7; u8 r = (v << 1) | 1; ZF = z_szp[r] | c; return r; }
static inline u8 z_srl(u8 v) { u8 c = v & 1; u8 r = v >> 1; ZF = z_szp[r] | c; return r; }
static inline void z_bit(int n, u8 v) { ZF = (ZF & 1) | 0x10 | ((v & (1 << n)) ? 0 : 0x44) | ((n == 7 && (v & 0x80)) ? 0x80 : 0); }
static inline void z_ldair(void) { ZF = (ZF & 1) | (ZA & 0x80) | (!ZA << 6) | (z.iff2 ? 4 : 0); }
static inline void z_rrd(void) { u8 v = zr(z.hl.w); zw(z.hl.w, (ZA << 4) | (v >> 4)); ZA = (ZA & 0xf0) | (v & 15); ZF = (ZF & 1) | z_szp[ZA]; }
static inline void z_rld(void) { u8 v = zr(z.hl.w); zw(z.hl.w, (v << 4) | (ZA & 15)); ZA = (ZA & 0xf0) | (v >> 4); ZF = (ZF & 1) | z_szp[ZA]; }
/* block instructions: what = 0 LD, 1 CP, 2 IN, 3 OUT; mode = 4 inc, 5 dec, 6 inc+repeat, 7 dec+repeat */
static inline void z_blk(int what, int mode)
{
    int step = (mode & 1) ? -1 : 1, rep = mode >= 6;
    for (;;) {
        if (what == 0) {
            zw(z.de.w, zr(z.hl.w)); z.hl.w += step; z.de.w += step; z.bc.w--;
            ZF = (ZF & 0xc1) | (z.bc.w ? 4 : 0);
            if (!rep || !z.bc.w) break;
        } else if (what == 1) {
            u8 v = zr(z.hl.w), r = ZA - v; z.hl.w += step; z.bc.w--;
            ZF = (ZF & 1) | 2 | (r & 0x80) | (!r << 6) | ((ZA ^ v ^ r) & 0x10) | (z.bc.w ? 4 : 0);
            if (!rep || !z.bc.w || !r) break;
        } else {
            if (what == 2) zw(z.hl.w, 0xff);
            z.hl.w += step; z.bc.b.h--;
            ZF = (ZF & 1) | 2 | (z.bc.b.h ? 0 : 0x40);
            if (!rep || !z.bc.b.h) break;
        }
        z.cyc -= 21;
    }
}
#endif
