#!/usr/bin/env python3
"""Static recompiler: Z80 machine code -> C (the arcade board's sound program).

Blocks are found by following the code from the reset and interrupt entries.
Every other address of the fixed ROM also gets a one-instruction block, so a
computed jump can never land on untranslated code.

usage: recompz80.py z80.bin outfile.c [--fixed 0x8000]
"""
import sys, argparse

A = 'z.af.b.h'; F = 'z.af.b.l'
R8N = ['z.bc.b.h', 'z.bc.b.l', 'z.de.b.h', 'z.de.b.l', None, None, None, A]
CC = ['!(%s&0x40)' % F, '(%s&0x40)' % F, '!(%s&1)' % F, '(%s&1)' % F,
      '!(%s&4)' % F, '(%s&4)' % F, '!(%s&0x80)' % F, '(%s&0x80)' % F]
ALU = ['%s=z_add(%s,%%s,0);', '%s=z_add(%s,%%s,%s&1);', '%s=z_sub(%s,%%s,0);', '%s=z_sub(%s,%%s,%s&1);',
       '%s=z_and(%s,%%s);', '%s=z_xor(%s,%%s);', '%s=z_or(%s,%%s);', 'z_sub(%s,%%s,0);']
ALU = [ALU[0] % (A, A), ALU[1] % (A, A, F), ALU[2] % (A, A), ALU[3] % (A, A, F),
       ALU[4] % (A, A), ALU[5] % (A, A), ALU[6] % (A, A), ALU[7] % A]
ROT = ['z_rlc', 'z_rrc', 'z_rl', 'z_rr', 'z_sla', 'z_sra', 'z_sll', 'z_srl']


class Ins:
    __slots__ = ('pc', 'len', 'c', 'flow', 'target', 'cyc')


class ZDec:
    def __init__(self, rom, fixed):
        self.rom = rom; self.fixed = fixed

    def b(self, a):
        return self.rom[a] if a < len(self.rom) else 0xff

    def decode(self, pc):
        I = Ins(); I.pc = pc; I.flow = 'next'; I.target = None
        p = pc
        hl = 'z.hl'; idx = None
        op = self.b(p); p += 1
        while op in (0xdd, 0xfd):
            idx = 'z.ix' if op == 0xdd else 'z.iy'; hl = idx
            op = self.b(p); p += 1
        HL = hl + '.w'; H = hl + '.b.h'; L = hl + '.b.l'
        rH = 'z.hl.b.h'; rL = 'z.hl.b.l'
        st = {'p': p}

        def imm8():
            v = self.b(st['p']); st['p'] += 1; return v

        def imm16():
            v = self.b(st['p']) | (self.b(st['p'] + 1) << 8); st['p'] += 2; return v

        def disp():
            v = imm8(); return v - 256 if v & 0x80 else v
        memaddr = [None]

        def mem():
            """address expression of the (HL) / (IX+d) operand"""
            if memaddr[0] is None:
                memaddr[0] = '(u16)(%s+(%d))' % (HL, disp()) if idx else 'z.hl.w'
            return memaddr[0]

        def reg(i, uses_mem=False):
            # with an index prefix H/L mean IXH/IXL unless the instruction has a memory operand
            if i == 4: return rH if uses_mem or not idx else H
            if i == 5: return rL if uses_mem or not idx else L
            return R8N[i]
        RP = ['z.bc.w', 'z.de.w', HL, 'z.sp']
        RP2 = ['z.bc.w', 'z.de.w', HL, 'z.af.w']
        x = op >> 6; y = (op >> 3) & 7; zz = op & 7; pp = y >> 1; q = y & 1
        c = None; cyc = 4
        npc = lambda: st['p'] & 0xffff

        def push(v):
            return 'z.sp-=2;zw(z.sp,(%s)&0xff);zw(z.sp+1,(%s)>>8);' % (v, v)
        pop = lambda dst: '%s=zr(z.sp)|(zr(z.sp+1)<<8);z.sp+=2;' % dst

        if op == 0xcb:
            if idx:
                m = mem(); o2 = imm8()
            else:
                o2 = imm8(); m = None
            x2 = o2 >> 6; y2 = (o2 >> 3) & 7; z2 = o2 & 7
            if idx or z2 == 6:
                a = m or 'z.hl.w'
                if x2 == 0: c = '{u16 a=%s;u8 v=%s(zr(a));zw(a,v);%s}' % (a, ROT[y2], ('%s=v;' % R8N[z2]) if idx and z2 != 6 else '')
                elif x2 == 1: c = 'z_bit(%d,zr(%s));' % (y2, a)
                elif x2 == 2: c = '{u16 a=%s;zw(a,zr(a)&~%d);}' % (a, 1 << y2)
                else: c = '{u16 a=%s;zw(a,zr(a)|%d);}' % (a, 1 << y2)
                cyc = 15 if not idx else 23
            else:
                r = [R8N[0], R8N[1], R8N[2], R8N[3], rH, rL, None, A][z2]
                if x2 == 0: c = '%s=%s(%s);' % (r, ROT[y2], r)
                elif x2 == 1: c = 'z_bit(%d,%s);' % (y2, r)
                elif x2 == 2: c = '%s&=~%d;' % (r, 1 << y2)
                else: c = '%s|=%d;' % (r, 1 << y2)
                cyc = 8
        elif op == 0xed:
            o2 = imm8(); x2 = o2 >> 6; y2 = (o2 >> 3) & 7; z2 = o2 & 7; p2 = y2 >> 1; q2 = y2 & 1
            RPe = ['z.bc.w', 'z.de.w', 'z.hl.w', 'z.sp']
            cyc = 8; c = ''
            if x2 == 1:
                if z2 == 0: c = ('%s=0xff;' % R8N[y2]) if y2 != 6 and R8N[y2] else (('z.hl.b.h=0xff;' if y2 == 4 else 'z.hl.b.l=0xff;') if y2 in (4, 5) else '')
                elif z2 == 1: c = ''
                elif z2 == 2: c = 'z.hl.w=%s(z.hl.w,%s);' % ('z_adc16' if q2 else 'z_sbc16', RPe[p2]); cyc = 15
                elif z2 == 3:
                    n = imm16(); cyc = 20
                    if q2: c = '%s=zr(0x%x)|(zr(0x%x)<<8);' % (RPe[p2], n, (n + 1) & 0xffff)
                    else: c = 'zw(0x%x,%s&0xff);zw(0x%x,%s>>8);' % (n, RPe[p2], (n + 1) & 0xffff, RPe[p2])
                elif z2 == 4: c = '%s=z_sub(0,%s,0);' % (A, A)
                elif z2 == 5:
                    c = pop('z.pc') + 'z.iff1=z.iff2;'; I.flow = 'ret'; cyc = 14
                elif z2 == 6: c = 'z.im=%d;' % [0, 0, 1, 2, 0, 0, 1, 2][y2]
                else:
                    c = ['z.i=%s;' % A, 'z.r=%s;' % A, '%s=z.i;z_ldair();' % A, '%s=z.r;z_ldair();' % A, 'z_rrd();', 'z_rld();', '', ''][y2]
                    cyc = 9 if y2 < 4 else 18
            elif x2 == 2 and z2 <= 3 and y2 >= 4:
                c = 'z_blk(%d,%d);' % (z2, y2); cyc = 16
            else:
                c = ''
        elif x == 0:
            if zz == 0:
                if y == 0: c = ''
                elif y == 1: c = '{u16 t=z.af.w;z.af.w=z.af2.w;z.af2.w=t;}'
                else:
                    d = disp(); tgt = (st['p'] + d) & 0xffff
                    if y == 2: c = 'if(--z.bc.b.h){@EXIT@}'; I.flow = 'bcc'; I.target = tgt; cyc = 13
                    elif y == 3: c = 'z.pc=0x%x;' % tgt; I.flow = 'jmp'; I.target = tgt; cyc = 12
                    else: c = 'if(%s){@EXIT@}' % CC[y - 4]; I.flow = 'bcc'; I.target = tgt; cyc = 12
            elif zz == 1:
                if q == 0: c = '%s=0x%x;' % (RP[pp], imm16()); cyc = 10
                else: c = '%s=z_add16(%s,%s);' % (HL, HL, RP[pp]); cyc = 11
            elif zz == 2:
                cyc = 7
                if q == 0:
                    if pp == 0: c = 'zw(z.bc.w,%s);' % A
                    elif pp == 1: c = 'zw(z.de.w,%s);' % A
                    elif pp == 2: n = imm16(); c = 'zw(0x%x,%s);zw(0x%x,%s);' % (n, L, (n + 1) & 0xffff, H); cyc = 16
                    else: c = 'zw(0x%x,%s);' % (imm16(), A); cyc = 13
                else:
                    if pp == 0: c = '%s=zr(z.bc.w);' % A
                    elif pp == 1: c = '%s=zr(z.de.w);' % A
                    elif pp == 2: n = imm16(); c = '%s=zr(0x%x);%s=zr(0x%x);' % (L, n, H, (n + 1) & 0xffff); cyc = 16
                    else: c = '%s=zr(0x%x);' % (A, imm16()); cyc = 13
            elif zz == 3:
                c = '%s%s;' % (RP[pp], '++' if q == 0 else '--'); cyc = 6
            elif zz in (4, 5):
                fn = 'z_inc' if zz == 4 else 'z_dec'
                if y == 6: c = '{u16 a=%s;zw(a,%s(zr(a)));}' % (mem(), fn); cyc = 11
                else: r = reg(y); c = '%s=%s(%s);' % (r, fn, r)
            elif zz == 6:
                if y == 6:
                    m = mem(); c = 'zw(%s,0x%x);' % (m, imm8()); cyc = 10
                else: c = '%s=0x%x;' % (reg(y), imm8()); cyc = 7
            else:
                c = ['z_rlca();', 'z_rrca();', 'z_rla();', 'z_rra();', 'z_daa();', '%s=~%s;%s|=0x12;' % (A, A, F),
                     '%s=(%s&0xc4)|1;' % (F, F), 'z_ccf();'][y]
        elif x == 1:
            if op == 0x76: c = 'z.halted=1;'; I.flow = 'halt'
            elif zz == 6: c = '%s=zr(%s);' % (reg(y, True), mem()); cyc = 7
            elif y == 6: c = 'zw(%s,%s);' % (mem(), reg(zz, True)); cyc = 7
            else: c = '%s=%s;' % (reg(y), reg(zz))
        elif x == 2:
            if zz == 6: c = ALU[y] % ('zr(%s)' % mem()); cyc = 7
            else: c = ALU[y] % reg(zz)
        else:
            if zz == 0:
                c = 'if(%s){%s@RET@}' % (CC[y], pop('z.pc')); I.flow = 'cret'; cyc = 11
            elif zz == 1:
                if q == 0: c = pop(RP2[pp]); cyc = 10
                elif pp == 0: c = pop('z.pc'); I.flow = 'ret'; cyc = 10
                elif pp == 1: c = '{u16 t;t=z.bc.w;z.bc.w=z.bc2.w;z.bc2.w=t;t=z.de.w;z.de.w=z.de2.w;z.de2.w=t;t=z.hl.w;z.hl.w=z.hl2.w;z.hl2.w=t;}'
                elif pp == 2: c = 'z.pc=%s;' % HL; I.flow = 'dyn'
                else: c = 'z.sp=%s;' % HL; cyc = 6
            elif zz == 2:
                tgt = imm16(); c = 'if(%s){@EXIT@}' % CC[y]; I.flow = 'bcc'; I.target = tgt; cyc = 10
            elif zz == 3:
                if y == 0: tgt = imm16(); c = 'z.pc=0x%x;' % tgt; I.flow = 'jmp'; I.target = tgt; cyc = 10
                elif y == 2: imm8(); c = ''; cyc = 11
                elif y == 3: imm8(); c = '%s=0xff;' % A; cyc = 11
                elif y == 4: c = '{u16 t=zr(z.sp)|(zr(z.sp+1)<<8);zw(z.sp,%s);zw(z.sp+1,%s);%s=t;}' % (L, H, HL); cyc = 19
                elif y == 5: c = '{u16 t=z.de.w;z.de.w=z.hl.w;z.hl.w=t;}'
                elif y == 6: c = 'z.iff1=z.iff2=0;'
                else: c = 'z.iff1=z.iff2=1;'; I.flow = 'ei'
            elif zz == 4:
                tgt = imm16(); c = 'if(%s){%sz.pc=0x%x;@RET@}' % (CC[y], push('0x%x' % npc()), tgt); I.flow = 'ccall'; I.target = tgt; cyc = 17
            elif zz == 5:
                if q == 0: c = push(RP2[pp]); cyc = 11
                else:
                    tgt = imm16(); c = push('0x%x' % npc()) + 'z.pc=0x%x;' % tgt; I.flow = 'call'; I.target = tgt; cyc = 17
            elif zz == 6:
                c = ALU[y] % ('0x%x' % imm8()); cyc = 7
            else:
                c = push('0x%x' % npc()) + 'z.pc=0x%x;' % (y * 8); I.flow = 'call'; I.target = y * 8; cyc = 11
        if idx: cyc += 4
        I.len = st['p'] - pc; I.c = c; I.cyc = cyc
        return I


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rom'); ap.add_argument('out'); ap.add_argument('--fixed', default='0x8000')
    a = ap.parse_args()
    rom = open(a.rom, 'rb').read(); fixed = int(a.fixed, 0)
    d = ZDec(rom[:fixed], fixed)
    ins = {}
    leaders = set([0x0000, 0x0038, 0x0066])
    work = list(leaders); done = set()
    while work:
        pc = work.pop()
        while pc < fixed and pc not in done:
            done.add(pc)
            i = ins[pc] = d.decode(pc)
            nxt = (pc + i.len) & 0xffff
            if i.target is not None and i.target < fixed:
                leaders.add(i.target); work.append(i.target)
            if i.flow in ('call', 'ccall', 'cret', 'ei'): leaders.add(nxt)
            if i.flow in ('jmp', 'ret', 'dyn', 'halt'):
                break
            pc = nxt
    out = ['#include "z80.h"']
    nblk = 0

    def block(pc, single):
        lst = []; a = pc; cyc = 0
        o = ['static void zb_%04x(void){' % pc]
        while True:
            i = ins.get(a) or d.decode(a)
            cyc += i.cyc
            c = i.c
            if '@EXIT@' in c: c = c.replace('@EXIT@', 'z.pc=0x%x;z.cyc-=%d;return;' % (i.target, cyc))
            if '@RET@' in c: c = c.replace('@RET@', 'z.cyc-=%d;return;' % cyc)
            o.append(' /*%04x*/ %s' % (a, c))
            a = (a + i.len) & 0xffff
            if i.flow in ('jmp', 'ret', 'dyn', 'call'):
                o.append(' z.cyc-=%d;}' % cyc); break
            if single or i.flow in ('halt', 'ei') or a in leaders or a >= fixed or len(o) > 40:
                o.append(' z.pc=0x%x;z.cyc-=%d;}' % (a, cyc)); break
        return '\n'.join(o)
    for pc in range(fixed):
        out.append(block(pc, pc not in leaders)); nblk += 1
    out.append('const z80_block z80_blocktab[0x%x]={' % fixed)
    out.append(','.join('zb_%04x' % pc for pc in range(fixed)))
    out.append('};')
    open(a.out, 'w').write('\n'.join(out) + '\n')
    print('z80: %d discovered instructions, %d leaders, %d blocks' % (len(ins), len(leaders), nblk))


if __name__ == '__main__':
    main()
