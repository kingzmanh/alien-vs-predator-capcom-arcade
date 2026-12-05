/* 68000 state and memory access shared by the recompiled game code and the runtime. */
#ifndef M68K_H
#define M68K_H
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;

typedef struct {
    u32 d[8], a[8];
    u32 pc, usp;
    u32 n, z, v, c, x;      /* condition codes, each 0 or 1 */
    u32 s, im;              /* supervisor bit, interrupt mask */
    s32 cyc;                /* cycles left in the current time slice */
    u32 irq;                /* pending interrupt level (0 = none) */
    u32 stopped;
} M68K;
extern M68K m;

typedef void (*m68k_block)(void);
extern const m68k_block m68k_blocktab[];
extern const u32 m68k_blocktab_size;

extern u8 *m68k_mem;        /* 16 MB, big-endian, as the 68000 sees it */
extern u8 *m68k_code;       /* program as fetched for execution (decrypted view) */
extern u8 m68k_pg[256];     /* per 64K page: 0 = RAM, 1 = ROM, 2 = hardware */

u32 io_r8(u32 a); u32 io_r16(u32 a);
void io_w8(u32 a, u32 v); void io_w16(u32 a, u32 v);
void m68k_exception(int vec, u32 retpc);
void m68k_miss(u32 pc);
void m68k_set_sr(u32 v);
void m68k_reset(void);
void m68k_run(s32 cycles);

#define BS16(x) __builtin_bswap16(x)
#define BS32(x) __builtin_bswap32(x)

static inline u32 r8(u32 a) { a &= 0xffffff; if (m68k_pg[a >> 16] < 2) return m68k_mem[a]; return io_r8(a); }
static inline u32 r16(u32 a) { a &= 0xffffff; if (m68k_pg[a >> 16] < 2) return BS16(*(u16 *)(m68k_mem + a)); return io_r16(a); }
static inline u32 r32(u32 a) { a &= 0xffffff; if (m68k_pg[a >> 16] < 2) return BS32(*(u32 *)(m68k_mem + a)); return (io_r16(a) << 16) | io_r16(a + 2); }
static inline void w8(u32 a, u32 v) { a &= 0xffffff; u8 t = m68k_pg[a >> 16]; if (!t) m68k_mem[a] = (u8)v; else if (t == 2) io_w8(a, v & 0xff); }
static inline void w16(u32 a, u32 v) { a &= 0xffffff; u8 t = m68k_pg[a >> 16]; if (!t) *(u16 *)(m68k_mem + a) = BS16((u16)v); else if (t == 2) io_w16(a, v & 0xffff); }
static inline void w32(u32 a, u32 v) { a &= 0xffffff; u8 t = m68k_pg[a >> 16]; if (!t) *(u32 *)(m68k_mem + a) = BS32(v); else if (t == 2) { io_w16(a, v >> 16); io_w16(a + 2, v & 0xffff); } }
/* PC-relative data comes from the same view of the ROM as the instructions */
static inline u32 rc8(u32 a) { return m68k_code[a & 0x3fffff]; }
static inline u32 rc16(u32 a) { return BS16(*(u16 *)(m68k_code + (a & 0x3fffff))); }
static inline u32 rc32(u32 a) { return BS32(*(u32 *)(m68k_code + (a & 0x3fffff))); }

static inline u32 m68k_get_sr(void) { return (m.s << 13) | (m.im << 8) | (m.x << 4) | (m.n << 3) | (m.z << 2) | (m.v << 1) | m.c; }
static inline void m68k_set_ccr(u32 v) { m.x = (v >> 4) & 1; m.n = (v >> 3) & 1; m.z = (v >> 2) & 1; m.v = (v >> 1) & 1; m.c = v & 1; }

/* ---- shifts and rotates: v is already masked to 'bits', n is 0..63 ---- */
#define MSK(b) ((b) == 32 ? 0xffffffffu : ((1u << (b)) - 1))
static inline u32 op_lsl(u32 v, u32 n, u32 b) {
    u32 r = v;
    if (n) { m.c = m.x = n <= b ? (v >> (b - n)) & 1 : 0; r = n < b ? (v << n) & MSK(b) : 0; } else m.c = 0;
    m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_lsr(u32 v, u32 n, u32 b) {
    u32 r = v;
    if (n) { m.c = m.x = n <= b ? (v >> (n - 1)) & 1 : 0; r = n < b ? v >> n : 0; } else m.c = 0;
    m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_asl(u32 v, u32 n, u32 b) {
    u32 r = v; m.v = 0;
    if (n) {
        m.c = m.x = n <= b ? (v >> (b - n)) & 1 : 0; r = n < b ? (v << n) & MSK(b) : 0;
        if (n >= b) m.v = v != 0;
        else { u32 top = v >> (b - 1 - n); u32 all = (1u << (n + 1)) - 1; m.v = !(top == 0 || top == all); }
    } else m.c = 0;
    m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_asr(u32 v, u32 n, u32 b) {
    u32 r = v, sign = v >> (b - 1);
    if (n) {
        if (n >= b) { r = sign ? MSK(b) : 0; m.c = m.x = sign; }
        else { m.c = m.x = (v >> (n - 1)) & 1; r = v >> n; if (sign) r |= MSK(b) & ~(MSK(b) >> n); }
    } else m.c = 0;
    m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_rol(u32 v, u32 n, u32 b) {
    u32 r = v;
    if (n) { u32 k = n % b; if (k) r = ((v << k) | (v >> (b - k))) & MSK(b); m.c = r & 1; } else m.c = 0;
    m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_ror(u32 v, u32 n, u32 b) {
    u32 r = v;
    if (n) { u32 k = n % b; if (k) r = ((v >> k) | (v << (b - k))) & MSK(b); m.c = r >> (b - 1); } else m.c = 0;
    m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_roxl(u32 v, u32 n, u32 b) {
    u32 r = v, x = m.x; n %= b + 1;
    while (n--) { u32 o = r >> (b - 1); r = ((r << 1) | x) & MSK(b); x = o; }
    m.x = m.c = x; m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
static inline u32 op_roxr(u32 v, u32 n, u32 b) {
    u32 r = v, x = m.x; n %= b + 1;
    while (n--) { u32 o = r & 1; r = (r >> 1) | (x << (b - 1)); x = o; }
    m.x = m.c = x; m.v = 0; m.n = r >> (b - 1); m.z = !r; return r;
}
/* ---- decimal arithmetic ---- */
static inline u32 op_abcd(u32 d, u32 s) {
    u32 r = (s & 15) + (d & 15) + m.x;
    if (r > 9) r += 6;
    r += (s & 0xf0) + (d & 0xf0);
    m.c = m.x = r > 0x99; if (m.c) r -= 0xa0;
    r &= 0xff; m.n = r >> 7; if (r) m.z = 0; return r;
}
static inline u32 op_sbcd(u32 d, u32 s) {
    u32 r = (d & 15) - (s & 15) - m.x;
    if (r > 9) r -= 6;
    r += (d & 0xf0) - (s & 0xf0);
    m.c = m.x = r > 0x99; if (m.c) r += 0xa0;
    r &= 0xff; m.n = r >> 7; if (r) m.z = 0; return r;
}
/* ---- division: divisor is known to be non-zero ---- */
static inline u32 op_divu(u32 d, u32 s) {
    u32 q = d / (s & 0xffff), r = d % (s & 0xffff);
    m.c = 0;
    if (q > 0xffff) { m.v = 1; m.n = 1; return d; }
    m.v = 0; m.n = (q >> 15) & 1; m.z = !q; return (r << 16) | q;
}
static inline u32 op_divs(u32 d, u32 s) {
    s32 dv = (s16)s; m.c = 0;
    if (d == 0x80000000u && dv == -1) { m.z = 1; m.n = 0; m.v = 0; return 0; }
    s32 q = (s32)d / dv, r = (s32)d % dv;
    if (q != (s16)q) { m.v = 1; m.n = 1; return d; }
    m.v = 0; m.n = (q >> 15) & 1; m.z = !(q & 0xffff); return ((u32)(r & 0xffff) << 16) | (q & 0xffff);
}
#endif
