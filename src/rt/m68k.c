/* 68000 runtime: block dispatcher, exceptions, interrupts. */
#include <stdio.h>
#include <stdlib.h>
#include "m68k.h"
#include "cps2.h"

M68K m;
u8 *m68k_mem, *m68k_code;
u8 m68k_pg[256];

void m68k_set_sr(u32 v)
{
    u32 s = (v >> 13) & 1;
    if (s != m.s) { u32 t = m.a[7]; m.a[7] = m.usp; m.usp = t; m.s = s; }
    m.im = (v >> 8) & 7;
    m68k_set_ccr(v);
}

void m68k_exception(int vec, u32 retpc)
{
    u32 sr = m68k_get_sr();
    if (!m.s) { u32 t = m.a[7]; m.a[7] = m.usp; m.usp = t; m.s = 1; }
    m.a[7] -= 4; w32(m.a[7], retpc);
    m.a[7] -= 2; w16(m.a[7], sr);
    m.pc = r32(vec * 4);
}

void m68k_reset(void)
{
    m.s = 1; m.im = 7; m.irq = 0; m.stopped = 0; m.cyc = 0;
    m.a[7] = rc32(0); m.pc = rc32(4);
}

void m68k_miss(u32 pc)
{
    FILE *f = fopen("misses.txt", "a");
    if (f) { fprintf(f, "%06x\n", pc); fclose(f); }
    fprintf(stderr, "MISS: no recompiled code at %06x (sp=%06x ret=%06x)\n", pc, m.a[7], r32(m.a[7]));
    for (int i = 0; i < 8; i++) fprintf(stderr, " d%d=%08x a%d=%08x\n", i, m.d[i], i, m.a[i]);
    cps2_fatal();
    exit(3);
}

u32 m68k_irq_count[8];
u32 m68k_trace_on; u32 m68k_trace_ring[64]; u32 m68k_trace_pos;

void m68k_run(s32 cycles)
{
    m.cyc += cycles;
    while (m.cyc > 0) {
        if (m.irq > m.im) {
            u32 lv = m.irq;
            m.stopped = 0;
            cps2_irq_ack();
            m68k_exception(24 + lv, m.pc);
            m68k_irq_count[lv & 7]++;
            m.im = lv;
            m.cyc -= 44;
        }
        if (m.stopped) { m.cyc = 0; break; }
        u32 pc = m.pc;
        m68k_trace_ring[m68k_trace_pos++ & 63] = pc;
        if ((pc & 1) || (pc >> 1) >= m68k_blocktab_size || !m68k_blocktab[pc >> 1]) m68k_miss(pc);
        m68k_blocktab[pc >> 1]();
    }
}
