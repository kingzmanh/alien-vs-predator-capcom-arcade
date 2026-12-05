#!/usr/bin/env python3
"""Static recompiler: Motorola 68000 machine code -> C.

Every reachable instruction is translated once, ahead of time.  Code is cut
into blocks (one C function per block); the runtime looks a block up by its
68000 address and calls it, so computed jumps and returns need no assumptions
about how the game uses its stack.

usage: recomp68k.py code.bin data.bin outdir [--seeds file] [--end 0x100000]
"""
import sys, os, struct, argparse

X, N, Z, V, C = 16, 8, 4, 2, 1
ALL = 31
NZVC = 15


class Invalid(Exception):
    pass


BITS = {1: 8, 2: 16, 4: 32}
MASK = {1: '0xff', 2: '0xffff', 4: '0xffffffff'}
STY = {1: 's8', 2: 's16', 4: 's32'}
UTY = {1: 'u8', 2: 'u16', 4: 'u32'}
RD = {1: 'r8', 2: 'r16', 4: 'r32'}
WR = {1: 'w8', 2: 'w16', 4: 'w32'}

COND_USES = [0, 0, C | Z, C | Z, C, C, Z, Z, V, V, N, N, N | V, N | V, N | V | Z, N | V | Z]
COND_EXPR = ['1', '0', '(!m.c&&!m.z)', '(m.c||m.z)', '(!m.c)', '(m.c)', '(!m.z)', '(m.z)',
             '(!m.v)', '(m.v)', '(!m.n)', '(m.n)', '(m.n==m.v)', '(m.n!=m.v)',
             '(!m.z&&m.n==m.v)', '(m.z||m.n!=m.v)']


class Ins:
    __slots__ = ('pc', 'len', 'gen', 'uses', 'sets', 'flow', 'target', 'cyc', 'ends')

    def __init__(self, pc):
        self.pc = pc
        self.uses = 0
        self.sets = 0
        self.flow = 'next'   # next | jmp | jsr | bcc | dyn | ret
        self.target = None
        self.cyc = 4
        self.ends = False     # block must end after this instruction (state the dispatcher must see)


class Dec:
    def __init__(self, code, limit):
        self.code = code
        self.limit = limit
        self.cands = set()

    def w(self, a):
        if a + 2 > len(self.code) or a < 0:
            raise Invalid()
        return (self.code[a] << 8) | self.code[a + 1]

    def l(self, a):
        return (self.w(a) << 16) | self.w(a + 2)

    # ---- effective addresses -------------------------------------------------
    def ea(self, st, mode, reg, size):
        """Parses an EA at st['p'] (extension words).  Returns a dict."""
        e = dict(mode=mode, reg=reg, size=size)
        p = st['p']
        if mode == 0:
            e['k'] = 'd'
        elif mode == 1:
            e['k'] = 'a'
        elif mode == 2:
            e['k'] = 'm'; e['addr'] = 'm.a[%d]' % reg
        elif mode == 3:
            e['k'] = 'm'; e['addr'] = 'm.a[%d]' % reg
            inc = 2 if (reg == 7 and size == 1) else size
            e['post'] = 'm.a[%d]+=%d;' % (reg, inc)
        elif mode == 4:
            inc = 2 if (reg == 7 and size == 1) else size
            e['k'] = 'm'; e['pre'] = 'm.a[%d]-=%d;' % (reg, inc); e['addr'] = 'm.a[%d]' % reg
        elif mode == 5:
            d = self.w(p); st['p'] += 2
            if d & 0x8000: d -= 0x10000
            e['k'] = 'm'; e['addr'] = '(m.a[%d]+(%d))' % (reg, d)
        elif mode == 6:
            x = self.w(p); st['p'] += 2
            e['k'] = 'm'; e['addr'] = '(m.a[%d]+%s)' % (reg, self.index(x))
        elif mode == 7 and reg == 0:
            d = self.w(p); st['p'] += 2
            if d & 0x8000: d |= 0xffff0000
            e['k'] = 'm'; e['addr'] = '0x%xu' % d; e['abs'] = d & 0xffffff
        elif mode == 7 and reg == 1:
            d = self.l(p); st['p'] += 4
            e['k'] = 'm'; e['addr'] = '0x%xu' % d; e['abs'] = d & 0xffffff
        elif mode == 7 and reg == 2:
            d = self.w(p); st['p'] += 2
            if d & 0x8000: d -= 0x10000
            e['k'] = 'm'; e['pcrel'] = True; e['abs'] = (p + d) & 0xffffffff
            e['addr'] = '0x%xu' % e['abs']
        elif mode == 7 and reg == 3:
            x = self.w(p); st['p'] += 2
            e['k'] = 'm'; e['pcrel'] = True
            e['addr'] = '(0x%xu+%s)' % (p, self.index(x))
        elif mode == 7 and reg == 4:
            if size == 4:
                v = self.l(p); st['p'] += 4
            else:
                v = self.w(p); st['p'] += 2
                if size == 1: v &= 0xff
            e['k'] = 'i'; e['val'] = v
        else:
            raise Invalid()
        e['ext'] = (st['p'] - p) // 2
        return e

    def index(self, x):
        if x & 0x0700:
            raise Invalid()          # 68020 full extension word
        r = ('m.a[%d]' if x & 0x8000 else 'm.d[%d]') % ((x >> 12) & 7)
        d = x & 0xff
        if d & 0x80: d -= 0x100
        if not (x & 0x0800):
            r = '(s32)(s16)' + r
        return '(%s+(%d))' % (r, d)

    def rd_const(self, e):
        """PC-relative data with a fixed address is a constant of the program."""
        a = e['abs']; s = e['size']
        if a + s > len(self.code): raise Invalid()
        return int.from_bytes(self.code[a:a + s], 'big')

    # value of an EA as C; 'pre' statements are appended to out
    def load(self, e, out, tmp='ea'):
        s = e['size']; k = e['k']
        if k == 'd': return '(%s)m.d[%d]' % (UTY[s], e['reg'])
        if k == 'a':
            if s == 1: raise Invalid()
            return '(%s)m.a[%d]' % (UTY[s], e['reg'])
        if k == 'i': return '0x%xu' % e['val']
        if e.get('pcrel'):
            if 'abs' in e: return '0x%xu' % self.rd_const(e)
            return 'rc%d(%s)' % (BITS[s], e['addr'])
        if 'pre' in e: out.append(e['pre'])
        if 'post' in e:
            out.append('u32 %s=%s;' % (tmp, e['addr'])); out.append(e['post'])
            return '%s(%s)' % (RD[s], tmp)
        return '%s(%s)' % (RD[s], e['addr'])

    # address of a memory EA held in a temp (for read-modify-write)
    def addr(self, e, out, tmp='ea'):
        if e['k'] != 'm' or e.get('pcrel'): raise Invalid()
        if 'pre' in e: out.append(e['pre'])
        out.append('u32 %s=%s;' % (tmp, e['addr']))
        if 'post' in e: out.append(e['post'])
        return tmp

    def store_reg(self, reg, size, val):
        if size == 4: return 'm.d[%d]=%s;' % (reg, val)
        if size == 2: return 'm.d[%d]=(m.d[%d]&0xffff0000)|((%s)&0xffff);' % (reg, reg, val)
        return 'm.d[%d]=(m.d[%d]&0xffffff00)|((%s)&0xff);' % (reg, reg, val)

    def store(self, e, out, val, tmp='ea'):
        s = e['size']; k = e['k']
        if k == 'd':
            out.append(self.store_reg(e['reg'], s, val))
        elif k == 'm' and not e.get('pcrel'):
            if 'pre' in e: out.append(e['pre'])
            if 'post' in e:
                out.append('u32 %s=%s;' % (tmp, e['addr'])); out.append(e['post'])
                out.append('%s(%s,%s);' % (WR[s], tmp, val))
            else:
                out.append('%s(%s,%s);' % (WR[s], e['addr'], val))
        else:
            raise Invalid()

    def memcyc(self, e):
        if e['k'] in 'da': return 0
        if e['k'] == 'i': return 4 * e['ext']
        return 4 * e['ext'] + (8 if e['size'] == 4 else 4) + (2 if e['mode'] in (4, 6) or (e['mode'] == 7 and e['reg'] == 3) else 0)

    # ---- flag helpers ----------------------------------------------------------
    @staticmethod
    def nz(need, r, s):
        o = ''
        if need & N: o += 'm.n=(%s>>%d)&1;' % (r, BITS[s] - 1)
        if need & Z: o += 'm.z=!(%s);' % r
        return o

    @staticmethod
    def logic_flags(need, r, s):
        o = Dec.nz(need, r, s)
        if need & V: o += 'm.v=0;'
        if need & C: o += 'm.c=0;'
        return o

    @staticmethod
    def add_flags(need, s, withx=True):
        b = BITS[s]; o = ''
        if need & (C | X):
            o += 'u32 cy=(u32)(t>>%d)&1;' % b
            if need & C: o += 'm.c=cy;'
            if need & X and withx: o += 'm.x=cy;'
        if need & V: o += 'm.v=((s^r)&(d^r))>>%d&1;' % (b - 1)
        return o + Dec.nz(need, 'r', s)

    @staticmethod
    def sub_flags(need, s, withx=True):
        b = BITS[s]; o = ''
        if need & (C | X):
            o += 'u32 cy=s>d;'
            if need & C: o += 'm.c=cy;'
            if need & X and withx: o += 'm.x=cy;'
        if need & V: o += 'm.v=((s^d)&(r^d))>>%d&1;' % (b - 1)
        return o + Dec.nz(need, 'r', s)

    # ---- the decoder -----------------------------------------------------------
    def decode(self, pc):
        if pc & 1 or pc >= self.limit: raise Invalid()
        op = self.w(pc)
        st = dict(p=pc + 2)
        I = Ins(pc)
        top = op >> 12
        mode = (op >> 3) & 7; reg = op & 7; r9 = (op >> 9) & 7
        szb = (op >> 6) & 3
        size = (1, 2, 4, 0)[szb]
        D = self
        npc = lambda: st['p']

        def fin(gen, uses=0, sets=0, cyc=4, flow='next', target=None, ends=False):
            I.len = st['p'] - pc; I.gen = gen; I.uses = uses; I.sets = sets
            I.cyc = cyc + 4 * (I.len // 2 - 1) if cyc < 1000 else cyc - 1000
            I.flow = flow; I.target = target; I.ends = ends
            return I

        def alterable_mem(e):
            if e['k'] != 'm' or e.get('pcrel'): raise Invalid()

        def data_alterable(e):
            if e['k'] == 'd': return
            alterable_mem(e)

        # ----- generic "op #imm/Dn/ea , ea" arithmetic -----
        def arith(kind, s, src_c, dst, to_reg_long=False):
            """kind in or/and/eor/add/sub/cmp; src_c: (expr, prelude list); dst: ea dict."""
            b = BITS[s]

            def gen(need):
                o = []
                o.extend(src_c[1])
                o.append('u32 s=%s;' % src_c[0])
                if dst['k'] == 'd':
                    o.append('u32 d=(%s)m.d[%d];' % (UTY[s], dst['reg']))
                else:
                    a = D.addr(dst, o)
                    o.append('u32 d=%s(%s);' % (RD[s], a))
                if kind in ('or', 'and', 'eor'):
                    o.append('u32 r=d%ss;' % {'or': '|', 'and': '&', 'eor': '^'}[kind])
                    o.append(D.logic_flags(need, 'r', s))
                elif kind == 'add':
                    if s == 4: o.append('u64 t=(u64)d+s;u32 r=(u32)t;')
                    else: o.append('u32 t=d+s;u32 r=t&%s;' % MASK[s])
                    o.append(D.add_flags(need, s))
                else:
                    o.append('u32 r=(d-s)&%s;' % MASK[s])
                    o.append(D.sub_flags(need, s, withx=(kind == 'sub')))
                if kind != 'cmp':
                    if dst['k'] == 'd': o.append(D.store_reg(dst['reg'], s, 'r'))
                    else: o.append('%s(ea,r);' % WR[s])
                return o
            sets = NZVC if kind in ('or', 'and', 'eor', 'cmp') else ALL
            return gen, sets

        def src_of(e):
            pre = []
            x = D.load(e, pre, 'sa')
            return (x, pre)

        # ======================= group 0 =======================
        if top == 0:
            if op & 0x0100:
                if mode == 1:           # MOVEP
                    d = self.w(st['p']); st['p'] += 2
                    if d & 0x8000: d -= 0x10000
                    opm = (op >> 6) & 3
                    a = '(m.a[%d]+(%d))' % (reg, d)

                    def gen(need):
                        if opm == 0: return [D.store_reg(r9, 2, '(r8(%s)<<8)|r8(%s+2)' % (a, a))]
                        if opm == 1: return ['m.d[%d]=(r8(%s)<<24)|(r8(%s+2)<<16)|(r8(%s+4)<<8)|r8(%s+6);' % (r9, a, a, a, a)]
                        if opm == 2: return ['u32 v=m.d[%d];w8(%s,v>>8);w8(%s+2,v);' % (r9, a, a)]
                        return ['u32 v=m.d[%d];w8(%s,v>>24);w8(%s+2,v>>16);w8(%s+4,v>>8);w8(%s+6,v);' % (r9, a, a, a, a)]
                    return fin(gen, cyc=16)
                return self.bitop(I, st, fin, (op >> 6) & 3, mode, reg, 'm.d[%d]' % r9)
            sub = r9
            if sub == 4:
                bn = self.w(st['p']); st['p'] += 2
                return self.bitop(I, st, fin, (op >> 6) & 3, mode, reg, '%du' % (bn & 0xff))
            if sub == 7 or size == 0: raise Invalid()
            if size == 4:
                imm = self.l(st['p']); st['p'] += 4
            else:
                imm = self.w(st['p']); st['p'] += 2
                if size == 1: imm &= 0xff
            kind = ['or', 'and', 'sub', 'add', None, 'eor', 'cmp'][sub]
            if mode == 7 and reg == 4:
                if kind not in ('or', 'and', 'eor') or size == 4: raise Invalid()
                cop = {'or': '|', 'and': '&', 'eor': '^'}[kind]
                if size == 1:
                    return fin(lambda need: ['m68k_set_ccr((m68k_get_sr()%s0x%x)&0xff);' % (cop, imm)], uses=ALL, sets=ALL, cyc=20)
                return fin(lambda need: ['m68k_set_sr(m68k_get_sr()%s0x%x);' % (cop, imm)], uses=ALL, sets=ALL, cyc=20, ends=True)
            e = self.ea(st, mode, reg, size)
            if kind == 'cmp':
                if e['k'] not in 'dm': raise Invalid()
                if e.get('pcrel'): raise Invalid()
            else:
                data_alterable(e)
            gen, sets = arith(kind, size, ('0x%xu' % imm, []), e)
            return fin(gen, sets=sets, cyc=(8 if size < 4 else 16) + D.memcyc(e) - (4 * e['ext']))

        # ======================= MOVE =======================
        if top in (1, 2, 3):
            s = {1: 1, 3: 2, 2: 4}[top]
            dm = (op >> 6) & 7
            se = self.ea(st, mode, reg, s)
            if se['k'] == 'a' and s == 1: raise Invalid()
            if se['k'] == 'i' and s == 4: self.cands.add(se['val'])
            if dm == 1:
                if s == 1: raise Invalid()

                def gen(need):
                    o = []
                    v = D.load(se, o, 'sa')
                    if s == 2: v = '(s32)(s16)(%s)' % v
                    o.append('m.a[%d]=%s;' % (r9, v))
                    return o
                return fin(gen, cyc=4 + D.memcyc(se) - 4 * se['ext'])
            de = self.ea(st, dm, r9, s)
            data_alterable(de)

            def gen(need):
                o = []
                o.append('u32 r=%s;' % D.load(se, o, 'sa'))
                D.store(de, o, 'r', 'da')
                o.append(D.logic_flags(need, 'r', s))
                return o
            return fin(gen, sets=NZVC, cyc=4 + D.memcyc(se) + D.memcyc(de) - 4 * (se['ext'] + de['ext']))

        # ======================= group 4 =======================
        if top == 4:
            if op == 0x4afc: raise Invalid()
            if (op & 0xf1c0) == 0x41c0:      # LEA
                e = self.ea(st, mode, reg, 4)
                if e['k'] != 'm' or 'pre' in e or 'post' in e: raise Invalid()
                if 'abs' in e: self.cands.add(e['abs'])
                return fin(lambda need: ['m.a[%d]=%s;' % (r9, e['addr'])], cyc=4)
            if (op & 0xf1c0) == 0x4180:      # CHK
                e = self.ea(st, mode, reg, 2)
                if e['k'] == 'a': raise Invalid()

                def gen(need):
                    o = []
                    o.append('s32 b=(s16)(%s);s32 v=(s16)m.d[%d];' % (D.load(e, o), r9))
                    o.append('if(v<0){m.n=1;m68k_exception(6,0x%x);return;}if(v>b){m.n=0;m68k_exception(6,0x%x);return;}' % (npc(), npc()))
                    return o
                return fin(gen, uses=ALL, sets=0, cyc=10)
            hi = op & 0xff00
            if hi in (0x4000, 0x4200, 0x4400, 0x4600):
                if size == 0:
                    if hi == 0x4000:         # MOVE SR,ea
                        e = self.ea(st, mode, reg, 2); data_alterable(e)

                        def gen(need):
                            o = []; D.store(e, o, 'm68k_get_sr()'); return o
                        return fin(gen, uses=ALL, cyc=8)
                    if hi == 0x4200: raise Invalid()
                    e = self.ea(st, mode, reg, 2)
                    if e['k'] == 'a': raise Invalid()
                    if hi == 0x4400:

                        def gen(need):
                            o = []; o.append('m68k_set_ccr(%s);' % D.load(e, o)); return o
                        return fin(gen, sets=ALL, cyc=12)

                    def gen(need):
                        o = []; o.append('m68k_set_sr(%s);' % D.load(e, o)); return o
                    return fin(gen, sets=ALL, cyc=12, ends=True)
                e = self.ea(st, mode, reg, size); data_alterable(e)
                s = size; b = BITS[s]

                def gen(need, hi=hi):
                    o = []
                    if hi == 0x4200:        # CLR
                        D.store(e, o, '0')
                        if need & N: o.append('m.n=0;')
                        if need & Z: o.append('m.z=1;')
                        if need & V: o.append('m.v=0;')
                        if need & C: o.append('m.c=0;')
                        return o
                    if e['k'] == 'd': o.append('u32 d=(%s)m.d[%d];' % (UTY[s], e['reg']))
                    else:
                        D.addr(e, o); o.append('u32 d=%s(ea);' % RD[s])
                    if hi == 0x4600:
                        o.append('u32 r=(~d)&%s;' % MASK[s]); o.append(D.logic_flags(need, 'r', s))
                    elif hi == 0x4400:
                        o.append('u32 r=(0-d)&%s;' % MASK[s])
                        if need & (C | X):
                            o.append('u32 cy=r!=0;')
                            if need & C: o.append('m.c=cy;')
                            if need & X: o.append('m.x=cy;')
                        if need & V: o.append('m.v=(d&r)>>%d&1;' % (b - 1))
                        o.append(D.nz(need, 'r', s))
                    else:                   # NEGX
                        o.append('u32 r=(0-d-m.x)&%s;' % MASK[s])
                        o.append('m.c=m.x=((d|r)>>%d)&1;m.v=(d&r)>>%d&1;m.n=r>>%d&1;if(r)m.z=0;' % (b - 1, b - 1, b - 1))
                    if e['k'] == 'd': o.append(D.store_reg(e['reg'], s, 'r'))
                    else: o.append('%s(ea,r);' % WR[s])
                    return o
                if hi == 0x4000: return fin(gen, uses=X | Z, sets=X | N | V | C, cyc=4 + D.memcyc(e))
                if hi == 0x4400: return fin(gen, sets=ALL, cyc=4 + D.memcyc(e))
                return fin(gen, sets=NZVC, cyc=4 + D.memcyc(e))
            if hi == 0x4800:
                if szb == 0:                 # NBCD
                    e = self.ea(st, mode, reg, 1); data_alterable(e)

                    def gen(need):
                        o = []
                        if e['k'] == 'd': o.append(D.store_reg(e['reg'], 1, 'op_sbcd(0,m.d[%d]&0xff)' % e['reg']))
                        else:
                            D.addr(e, o); o.append('w8(ea,op_sbcd(0,r8(ea)));')
                        return o
                    return fin(gen, uses=X | Z, sets=X | C | N, cyc=6)
                if szb == 1:
                    if mode == 0:            # SWAP
                        def gen(need):
                            return ['u32 r=(m.d[%d]>>16)|(m.d[%d]<<16);m.d[%d]=r;' % (reg, reg, reg) + D.logic_flags(need, 'r', 4)]
                        return fin(gen, sets=NZVC)
                    e = self.ea(st, mode, reg, 4)   # PEA
                    if e['k'] != 'm' or 'pre' in e or 'post' in e: raise Invalid()
                    if 'abs' in e: self.cands.add(e['abs'])
                    return fin(lambda need: ['u32 t=%s;m.a[7]-=4;w32(m.a[7],t);' % e['addr']], cyc=12)
                if mode == 0:                # EXT
                    if szb == 2:
                        return fin(lambda need: ['u32 r=(u16)(s16)(s8)m.d[%d];' % reg + D.store_reg(reg, 2, 'r') + D.logic_flags(need, 'r', 2)], sets=NZVC)
                    return fin(lambda need: ['u32 r=(u32)(s32)(s16)m.d[%d];m.d[%d]=r;' % (reg, reg) + D.logic_flags(need, 'r', 4)], sets=NZVC)
                return self.movem(I, st, fin, mode, reg, 2 if szb == 2 else 4, to_mem=True)
            if hi == 0x4a00:
                if size == 0:                # TAS
                    e = self.ea(st, mode, reg, 1); data_alterable(e)

                    def gen(need):
                        o = []
                        if e['k'] == 'd':
                            o.append('u32 r=m.d[%d]&0xff;m.d[%d]|=0x80;' % (e['reg'], e['reg']))
                        else:
                            D.addr(e, o); o.append('u32 r=r8(ea);w8(ea,r|0x80);')
                        o.append(D.logic_flags(need, 'r', 1))
                        return o
                    return fin(gen, sets=NZVC, cyc=10)
                e = self.ea(st, mode, reg, size)
                if e['k'] == 'i' or (e['k'] == 'a' and size == 1) or e.get('pcrel'): raise Invalid()

                def gen(need):
                    o = []
                    o.append('u32 r=%s;' % D.load(e, o))
                    o.append(D.logic_flags(need, 'r', size))
                    return o
                return fin(gen, sets=NZVC, cyc=4 + D.memcyc(e) - 4 * e['ext'])
            if (op & 0xff80) == 0x4c80:
                return self.movem(I, st, fin, mode, reg, 2 if szb == 2 else 4, to_mem=False)
            if hi == 0x4e00:
                if (op & 0xfff0) == 0x4e40:
                    return fin(lambda need: ['m68k_exception(%d,0x%x);' % (32 + (op & 15), npc())], uses=ALL, cyc=1034, flow='dyn')
                if (op & 0xfff8) == 0x4e50:
                    d = self.w(st['p']); st['p'] += 2
                    if d & 0x8000: d -= 0x10000
                    return fin(lambda need: ['m.a[7]-=4;w32(m.a[7],m.a[%d]);m.a[%d]=m.a[7];m.a[7]+=%d;' % (reg, reg, d)], cyc=12)
                if (op & 0xfff8) == 0x4e58:
                    return fin(lambda need: ['m.a[7]=m.a[%d];m.a[%d]=r32(m.a[7]);m.a[7]+=4;' % (reg, reg)], cyc=12)
                if (op & 0xfff8) == 0x4e60:
                    return fin(lambda need: ['m.usp=m.a[%d];' % reg])
                if (op & 0xfff8) == 0x4e68:
                    return fin(lambda need: ['m.a[%d]=m.usp;' % reg])
                if op == 0x4e70: return fin(lambda need: [], cyc=132)
                if op == 0x4e71: return fin(lambda need: [])
                if op == 0x4e72:
                    v = self.w(st['p']); st['p'] += 2
                    return fin(lambda need: ['m68k_set_sr(0x%x);m.stopped=1;' % v], sets=ALL, ends=True)
                if op == 0x4e73:
                    return fin(lambda need: ['u32 sr=r16(m.a[7]);m.pc=r32(m.a[7]+2);m.a[7]+=6;m68k_set_sr(sr);'], cyc=1020, flow='ret')
                if op == 0x4e75:
                    return fin(lambda need: ['m.pc=r32(m.a[7]);m.a[7]+=4;'], cyc=1016, flow='ret')
                if op == 0x4e76:
                    return fin(lambda need: ['if(m.v){m68k_exception(7,0x%x);return;}' % npc()], uses=ALL)
                if op == 0x4e77:
                    return fin(lambda need: ['m68k_set_ccr(r16(m.a[7]));m.pc=r32(m.a[7]+2);m.a[7]+=6;'], cyc=1020, flow='ret')
                if (op & 0xff80) == 0x4e80:
                    e = self.ea(st, mode, reg, 4)
                    if e['k'] != 'm' or 'pre' in e or 'post' in e: raise Invalid()
                    isjsr = not (op & 0x40)
                    tgt = e.get('abs')
                    if tgt is not None and (tgt & 1 or tgt >= self.limit): raise Invalid()

                    def gen(need):
                        if isjsr:
                            return ['u32 t=%s;m.a[7]-=4;w32(m.a[7],0x%x);m.pc=t;' % (e['addr'], npc())]
                        return ['m.pc=%s;' % e['addr']]
                    if tgt is not None:
                        return fin(gen, cyc=1000 + (18 if isjsr else 10), flow='jsr' if isjsr else 'jmp', target=tgt)
                    I.target = ('idx', pc) if e.get('pcrel') else None
                    r = fin(gen, cyc=1000 + (20 if isjsr else 12), flow='dynjsr' if isjsr else 'dyn')
                    r.target = ('pcidx', e['addr']) if e.get('pcrel') else None
                    return r
            raise Invalid()

        # ======================= ADDQ/SUBQ/Scc/DBcc =======================
        if top == 5:
            cc = (op >> 8) & 15
            if size == 0:
                if mode == 1:                # DBcc
                    d = self.w(st['p'])
                    if d & 0x8000: d -= 0x10000
                    tgt = st['p'] + d; st['p'] += 2
                    if tgt & 1 or tgt < 0 or tgt >= self.limit: raise Invalid()

                    def gen(need):
                        body = 'u32 c=(m.d[%d]-1)&0xffff;m.d[%d]=(m.d[%d]&0xffff0000)|c;if(c!=0xffff){@EXIT@}' % (reg, reg, reg)
                        if cc == 0: return []
                        if cc == 1: return ['{' + body + '}']
                        return ['if(!%s){%s}' % (COND_EXPR[cc], body)]
                    return fin(gen, uses=COND_USES[cc], cyc=10, flow='bcc', target=tgt)
                e = self.ea(st, mode, reg, 1); data_alterable(e)

                def gen(need):
                    o = []; D.store(e, o, '(%s?0xff:0)' % COND_EXPR[cc]); return o
                return fin(gen, uses=COND_USES[cc], cyc=4 + D.memcyc(e))
            q = r9 or 8
            sub = bool(op & 0x100)
            if mode == 1:
                if size == 1: raise Invalid()
                return fin(lambda need: ['m.a[%d]%s=%d;' % (reg, '-' if sub else '+', q)], cyc=8)
            e = self.ea(st, mode, reg, size); data_alterable(e)
            gen, sets = arith('sub' if sub else 'add', size, ('%du' % q, []), e)
            return fin(gen, sets=sets, cyc=4 + D.memcyc(e) + (4 if size == 4 else 0))

        # ======================= Bcc =======================
        if top == 6:
            cc = (op >> 8) & 15
            d = op & 0xff
            if d == 0:
                d = self.w(st['p'])
                if d & 0x8000: d -= 0x10000
                tgt = pc + 2 + d; st['p'] += 2
            elif d == 0xff:
                raise Invalid()
            else:
                if d & 0x80: d -= 0x100
                tgt = pc + 2 + d
            if tgt & 1 or tgt < 0 or tgt >= self.limit: raise Invalid()
            if cc == 0:
                return fin(lambda need: ['m.pc=0x%x;' % tgt], cyc=1010, flow='jmp', target=tgt)
            if cc == 1:
                return fin(lambda need: ['m.a[7]-=4;w32(m.a[7],0x%x);m.pc=0x%x;' % (npc(), tgt)], cyc=1018, flow='jsr', target=tgt)
            return fin(lambda need: ['if(%s){@EXIT@}' % COND_EXPR[cc]], uses=COND_USES[cc], cyc=1010, flow='bcc', target=tgt)

        if top == 7:
            if op & 0x100: raise Invalid()
            v = op & 0xff
            if v & 0x80: v |= 0xffffff00

            def gen(need):
                o = 'm.d[%d]=0x%xu;' % (r9, v)
                if need & N: o += 'm.n=%d;' % (v >> 31)
                if need & Z: o += 'm.z=%d;' % (v == 0)
                if need & V: o += 'm.v=0;'
                if need & C: o += 'm.c=0;'
                return [o]
            return fin(gen, sets=NZVC)

        opm = (op >> 6) & 7
        # ======================= OR/DIV/SBCD, AND/MUL/ABCD/EXG =======================
        if top in (8, 12):
            if (op & 0x1f0) == 0x100:        # SBCD / ABCD
                fn = 'op_sbcd' if top == 8 else 'op_abcd'
                if mode == 0:
                    g = lambda need: [D.store_reg(r9, 1, '%s(m.d[%d]&0xff,m.d[%d]&0xff)' % (fn, r9, reg))]
                else:
                    ia = 2 if reg == 7 else 1; ib = 2 if r9 == 7 else 1
                    g = lambda need: ['m.a[%d]-=%d;u32 s=r8(m.a[%d]);m.a[%d]-=%d;w8(m.a[%d],%s(r8(m.a[%d]),s));' % (reg, ia, reg, r9, ib, r9, fn, r9)]
                return fin(g, uses=X | Z, sets=X | C | N, cyc=6 if mode == 0 else 18)
            if opm in (3, 7):
                e = self.ea(st, mode, reg, 2)
                if e['k'] == 'a': raise Invalid()
                if top == 8:
                    def gen(need):
                        o = []
                        o.append('u32 s=%s;if(!s){m68k_exception(5,0x%x);return;}' % (D.load(e, o), npc()))
                        o.append('m.d[%d]=%s(m.d[%d],s);' % (r9, 'op_divs' if opm == 7 else 'op_divu', r9))
                        return o
                    return fin(gen, uses=ALL, sets=0, cyc=140 if opm == 3 else 158)

                def gen(need):
                    o = []
                    if opm == 7: o.append('u32 r=(u32)((s32)(s16)(%s)*(s32)(s16)m.d[%d]);' % (D.load(e, o), r9))
                    else: o.append('u32 r=(u32)(u16)(%s)*(u32)(u16)m.d[%d];' % (D.load(e, o), r9))
                    o.append('m.d[%d]=r;' % r9); o.append(D.logic_flags(need, 'r', 4))
                    return o
                return fin(gen, sets=NZVC, cyc=54)
            if top == 12 and (op & 0x1f8) in (0x140, 0x148, 0x188):
                k = op & 0x1f8
                a = ('m.d[%d]' if k != 0x148 else 'm.a[%d]') % r9
                b = ('m.d[%d]' if k == 0x140 else 'm.a[%d]') % reg
                return fin(lambda need: ['u32 t=%s;%s=%s;%s=t;' % (a, a, b, b)], cyc=6)
            kind = 'or' if top == 8 else 'and'
            if opm < 3:
                s = (1, 2, 4)[opm]
                e = self.ea(st, mode, reg, s)
                if e['k'] == 'a': raise Invalid()
                gen, sets = arith(kind, s, src_of(e), dict(k='d', reg=r9, size=s))
                return fin(gen, sets=sets, cyc=4 + D.memcyc(e) - 4 * e['ext'])
            s = (1, 2, 4)[opm - 4]
            e = self.ea(st, mode, reg, s); alterable_mem(e)
            gen, sets = arith(kind, s, ('(%s)m.d[%d]' % (UTY[s], r9), []), e)
            return fin(gen, sets=sets, cyc=4 + D.memcyc(e) - 4 * e['ext'] + 4)

        # ======================= SUB / ADD =======================
        if top in (9, 13):
            kind = 'sub' if top == 9 else 'add'
            if opm in (3, 7):
                s = 2 if opm == 3 else 4
                e = self.ea(st, mode, reg, s)

                def gen(need):
                    o = []
                    v = D.load(e, o)
                    if s == 2: v = '(s32)(s16)(%s)' % v
                    o.append('m.a[%d]%s=%s;' % (r9, '-' if kind == 'sub' else '+', v))
                    return o
                return fin(gen, cyc=8 + D.memcyc(e) - 4 * e['ext'])
            if opm >= 4 and mode in (0, 1):  # ADDX / SUBX
                s = (1, 2, 4)[opm - 4]; b = BITS[s]

                def gen(need):
                    o = []
                    if mode == 0:
                        o.append('u32 s=(%s)m.d[%d],d=(%s)m.d[%d];' % (UTY[s], reg, UTY[s], r9))
                    else:
                        ia = 2 if (reg == 7 and s == 1) else s; ib = 2 if (r9 == 7 and s == 1) else s
                        o.append('m.a[%d]-=%d;u32 s=%s(m.a[%d]);m.a[%d]-=%d;u32 ea=m.a[%d];u32 d=%s(ea);' % (reg, ia, RD[s], reg, r9, ib, r9, RD[s]))
                    if kind == 'add':
                        o.append('u32 r=(d+s+m.x)&%s;m.c=m.x=(((s&d)|(~r&(s|d)))>>%d)&1;m.v=((s^r)&(d^r))>>%d&1;' % (MASK[s], b - 1, b - 1))
                    else:
                        o.append('u32 r=(d-s-m.x)&%s;m.c=m.x=(((s&~d)|(r&~d)|(s&r))>>%d)&1;m.v=((s^d)&(r^d))>>%d&1;' % (MASK[s], b - 1, b - 1))
                    o.append('m.n=r>>%d&1;if(r)m.z=0;' % (b - 1))
                    o.append(D.store_reg(r9, s, 'r') if mode == 0 else '%s(ea,r);' % WR[s])
                    return o
                return fin(gen, uses=X | Z, sets=X | N | V | C, cyc=4 if mode == 0 else 18)
            if opm < 3:
                s = (1, 2, 4)[opm]
                e = self.ea(st, mode, reg, s)
                if e['k'] == 'a' and s == 1: raise Invalid()
                gen, sets = arith(kind, s, src_of(e), dict(k='d', reg=r9, size=s))
                return fin(gen, sets=sets, cyc=4 + D.memcyc(e) - 4 * e['ext'] + (2 if s == 4 else 0))
            s = (1, 2, 4)[opm - 4]
            e = self.ea(st, mode, reg, s); alterable_mem(e)
            gen, sets = arith(kind, s, ('(%s)m.d[%d]' % (UTY[s], r9), []), e)
            return fin(gen, sets=sets, cyc=8 + D.memcyc(e) - 4 * e['ext'])

        # ======================= CMP / EOR =======================
        if top == 11:
            if opm in (3, 7):
                s = 2 if opm == 3 else 4
                e = self.ea(st, mode, reg, s)

                def gen(need):
                    o = []
                    v = D.load(e, o)
                    if s == 2: v = '(u32)(s32)(s16)(%s)' % v
                    o.append('u32 s=%s,d=m.a[%d];u32 r=d-s;' % (v, r9))
                    o.append(D.sub_flags(need, 4, withx=False))
                    return o
                return fin(gen, sets=NZVC, cyc=6 + D.memcyc(e) - 4 * e['ext'])
            if opm < 3:
                s = (1, 2, 4)[opm]
                e = self.ea(st, mode, reg, s)
                if e['k'] == 'a' and s == 1: raise Invalid()
                gen, sets = arith('cmp', s, src_of(e), dict(k='d', reg=r9, size=s))
                return fin(gen, sets=sets, cyc=4 + D.memcyc(e) - 4 * e['ext'])
            s = (1, 2, 4)[opm - 4]
            if mode == 1:                    # CMPM
                ia = 2 if (reg == 7 and s == 1) else s; ib = 2 if (r9 == 7 and s == 1) else s

                def gen(need):
                    o = ['u32 s=%s(m.a[%d]);m.a[%d]+=%d;u32 d=%s(m.a[%d]);m.a[%d]+=%d;u32 r=(d-s)&%s;' % (RD[s], reg, reg, ia, RD[s], r9, r9, ib, MASK[s])]
                    o.append(D.sub_flags(need, s, withx=False))
                    return o
                return fin(gen, sets=NZVC, cyc=12)
            e = self.ea(st, mode, reg, s); data_alterable(e)
            gen, sets = arith('eor', s, ('(%s)m.d[%d]' % (UTY[s], r9), []), e)
            return fin(gen, sets=sets, cyc=4 + D.memcyc(e) - 4 * e['ext'] + (4 if e['k'] == 'm' else 0))

        # ======================= shifts =======================
        if top == 14:
            names = ['as', 'ls', 'rox', 'ro']
            left = bool(op & 0x100)
            if szb == 3:
                if op & 0x0800: raise Invalid()
                t = (op >> 9) & 3
                e = self.ea(st, mode, reg, 2); alterable_mem(e)
                fn = 'op_%s%s' % (names[t], 'l' if left else 'r')

                def gen(need):
                    o = []; D.addr(e, o); o.append('w16(ea,%s(r16(ea),1,16));' % fn); return o
                return fin(gen, uses=X if t == 2 else 0, sets=(ALL if t != 3 else NZVC), cyc=4 + D.memcyc(e))
            s = size; t = (op >> 3) & 3
            fn = 'op_%s%s' % (names[t], 'l' if left else 'r')
            if op & 0x20:
                cnt = '(m.d[%d]&63)' % r9; sets = (NZVC if t == 3 else NZVC)   # X only changes when count != 0
                uses = X
            else:
                cnt = str(r9 or 8); sets = NZVC if t == 3 else ALL
                uses = X if t == 2 else 0

            def gen(need):
                return [D.store_reg(reg, s, '%s((%s)m.d[%d],%s,%d)' % (fn, UTY[s], reg, cnt, BITS[s]))]
            return fin(gen, uses=uses, sets=sets, cyc=8 if s < 4 else 10)

        raise Invalid()

    def bitop(self, I, st, fin, typ, mode, reg, bit):
        D = self
        if mode == 1: raise Invalid()
        e = self.ea(st, mode, reg, 4 if mode == 0 else 1)
        if e['k'] == 'i' and typ != 0: raise Invalid()
        if typ != 0 and e.get('pcrel'): raise Invalid()

        def gen(need):
            o = []
            if e['k'] == 'd':
                o.append('u32 b=1u<<((%s)&31);' % bit)
                if need & Z: o.append('m.z=!(m.d[%d]&b);' % e['reg'])
                if typ: o.append('m.d[%d]%s;' % (e['reg'], [None, '^=b', '&=~b', '|=b'][typ]))
            elif typ == 0:
                o.append('u32 d=%s;' % D.load(e, o))
                if need & Z: o.append('m.z=!(d&(1u<<((%s)&7)));' % bit)
            else:
                D.addr(e, o)
                o.append('u32 b=1u<<((%s)&7);u32 d=r8(ea);' % bit)
                if need & Z: o.append('m.z=!(d&b);')
                o.append('w8(ea,d%s);' % [None, '^b', '&~b', '|b'][typ])
            return o
        return fin(gen, sets=Z, cyc=4 + D.memcyc(e) + (4 if typ else 0))

    def movem(self, I, st, fin, mode, reg, s, to_mem):
        mask = self.w(st['p']); st['p'] += 2
        e = self.ea(st, mode, reg, s)
        if e['k'] != 'm': raise Invalid()
        rn = lambda i: ('m.d[%d]' % i) if i < 8 else ('m.a[%d]' % (i - 8))
        n = bin(mask).count('1')
        if to_mem:
            if e.get('pcrel') or 'post' in e: raise Invalid()
            if mode == 4:
                def gen(need):
                    o = ['u32 ea=m.a[%d];' % reg]
                    for i in range(16):
                        if mask & (1 << i):
                            o.append('ea-=%d;%s(ea,%s);' % (s, WR[s], rn(15 - i)))
                    o.append('m.a[%d]=ea;' % reg)
                    return o
            else:
                def gen(need):
                    o = ['u32 ea=%s;' % e['addr']]
                    for i in range(16):
                        if mask & (1 << i):
                            o.append('%s(ea,%s);ea+=%d;' % (WR[s], rn(i), s))
                    return o
            return fin(gen, cyc=8 + n * (4 if s == 2 else 8))
        if 'pre' in e: raise Invalid()
        rdf = (('rc%d' % BITS[s]) if e.get('pcrel') else RD[s])

        def gen(need):
            o = ['u32 ea=%s;' % e['addr']]
            for i in range(16):
                if mask & (1 << i):
                    v = '%s(ea)' % rdf
                    if s == 2: v = '(s32)(s16)' + v
                    o.append('%s=%s;ea+=%d;' % (rn(i), v, s))
            if mode == 3: o.append('m.a[%d]=ea;' % reg)
            return o
        return fin(gen, cyc=12 + n * (4 if s == 2 else 8))


# =============================================================================
class Recomp:
    def __init__(self, code, data, limit):
        self.code = code; self.data = data; self.limit = limit
        self.dec = Dec(code, limit)
        self.ins = {}          # pc -> Ins or None (invalid)
        self.leaders = set()

    def get(self, pc):
        if pc not in self.ins:
            try:
                i = self.dec.decode(pc)
                i.gen(ALL)
                self.ins[pc] = i
            except Invalid:
                self.ins[pc] = None
        return self.ins[pc]

    def trial(self, pc, maxn=400):
        """A plausible routine: straight-line decode reaches an unconditional end
        without an invalid opcode, and is not trivially short garbage."""
        n = 0
        seen = set()
        while n < maxn:
            if pc in seen: return n >= 2
            seen.add(pc)
            i = self.get(pc)
            if i is None: return False
            n += 1
            if i.flow in ('ret',): return True
            if i.flow == 'jmp':
                return True
            if i.flow in ('dyn',): return True
            pc += i.len
        return False

    def explore(self, seeds):
        work = list(seeds)
        self.leaders.update(seeds)
        while work:
            pc = work.pop()
            while True:
                if pc in self.done: break
                i = self.get(pc)
                self.done.add(pc)
                if i is None: break
                nxt = pc + i.len
                if i.flow == 'bcc':
                    self.leaders.add(i.target); work.append(i.target)
                elif i.flow == 'jmp':
                    self.leaders.add(i.target); work.append(i.target); break
                elif i.flow == 'jsr':
                    self.leaders.add(i.target); work.append(i.target); self.leaders.add(nxt)
                elif i.flow == 'dynjsr':
                    self.leaders.add(nxt)
                    self.table(i, work)
                elif i.flow == 'dyn':
                    self.table(i, work)
                    if i.gen(0) and 'm68k_exception' in i.gen(0)[0]:
                        self.leaders.add(nxt)      # TRAP returns here
                    else:
                        break
                elif i.flow == 'ret':
                    break
                if i.ends:
                    self.leaders.add(nxt)
                pc = nxt

    def table(self, i, work):
        """jmp/jsr d8(pc,Xn): the usual compiler/assembler idioms keep a table of
        word offsets (or of branches) at the base address."""
        t = i.target
        if not t or t[0] != 'pcidx': return
        import re
        mm = re.match(r'\(0x([0-9a-f]+)u\+\((?:\(s32\)\(s16\))?m\.[da]\[\d\]\+\((-?\d+)\)\)\)', t[1])
        if not mm: return
        base = int(mm.group(1), 16) + int(mm.group(2))
        # (a) table of branch instructions starting at base
        a = base; cnt = 0
        while cnt < 256:
            j = self.get(a)
            if j is None or j.flow != 'jmp' or j.len != 4: break
            self.leaders.add(a); work.append(a); a += 4; cnt += 1
        if cnt: return
        # (b) table of word offsets relative to base
        lo = None; a = base; cnt = 0
        while cnt < 512 and a + 2 <= len(self.code):
            if lo is not None and a >= lo: break
            off = (self.code[a] << 8) | self.code[a + 1]
            if off & 0x8000: off -= 0x10000
            tg = base + off
            a += 2; cnt += 1
            if tg & 1 or tg < 0x400 or tg >= self.limit or not self.trial(tg):
                # unused slots are common; give up only if nothing valid turns up early
                if lo is None and cnt > 4: break
                continue
            if tg >= a and (lo is None or tg < lo): lo = tg
            self.leaders.add(tg); work.append(tg)

    def run(self, seeds, heur=True):
        self.done = set()
        self.sweep_end = min(self.limit, getattr(self, 'sweep_end', self.limit))
        self.explore(seeds)
        if heur:
            # absolute code pointers stored in data tables (either view of the ROM)
            cand = set()
            for img in (self.data, self.code):
                for a in range(0, min(len(img), 0x400000) - 3, 2):
                    if img[a] == 0 and img[a + 1] < 0x40:
                        v = (img[a + 1] << 16) | (img[a + 2] << 8) | img[a + 3]
                        if 0x400 <= v < self.limit and not v & 1: cand.add(v)
            good = [v for v in sorted(cand) if v not in self.done and self.trial(v)]
            print('pointer-table candidates: %d, accepted %d' % (len(cand), len(good)))
            self.explore(good)
        tried = set()
        while True:
            new = [v for v in sorted(self.dec.cands - tried) if 0x400 <= v < self.limit and not v & 1]
            tried |= self.dec.cands
            new = [v for v in new if v not in self.leaders and self.trial(v)]
            if not new: break
            self.explore(new)
        if heur: self.gap_sweep(self.sweep_end)

    def gap_sweep(self, end):
        """Code nothing points at statically (reached only through tables built at
        run time).  A gap start is taken as code when it decodes cleanly to a
        return/jump and its branches land on instruction boundaries."""
        added = 0
        while True:
            cov = bytearray(end)
            for pc in self.done:
                i = self.ins.get(pc)
                if i:
                    for k in range(i.len):
                        if pc + k < end: cov[pc + k] = 1
            new = []
            a = 0x400
            while a < end:
                if cov[a]: a += 2; continue
                p = a; n = 0; ok = False
                while p < end and not cov[p] and n < 400:
                    i = self.get(p)
                    if i is None: break
                    if i.target is not None and isinstance(i.target, int):
                        t = i.target
                        if not (t < end and (not cov[t] or self.ins.get(t) is not None)): break
                    n += 1; p += i.len
                    if i.flow in ('ret', 'jmp'): ok = n >= 3; break
                    if i.flow in ('dyn', 'dynjsr'): break
                if p < end and cov[p] and n >= 3 and self.ins.get(p) is not None: ok = True   # runs into known code
                if ok:
                    new.append(a); a = p
                else:
                    a += 2
            new = [v for v in new if v not in self.leaders]
            if not new: break
            added += len(new)
            self.explore(new)
        print('gap sweep: %d extra entry points' % added)

    # ---- output ---------------------------------------------------------------
    def blocks(self, maxlen=48):
        """Yields (leader, [Ins...], fallthrough_pc or None)."""
        out = []
        todo = sorted(self.leaders)
        seen = set()
        while todo:
            pc = todo.pop()
            if pc in seen: continue
            seen.add(pc)
            lst = []
            a = pc; ft = None
            while True:
                i = self.ins.get(a)
                if i is None:
                    ft = ('miss', a); break
                lst.append(i)
                a += i.len
                if i.flow in ('jmp', 'jsr', 'dyn', 'dynjsr', 'ret'):
                    break
                if i.ends or a in self.leaders or len(lst) >= maxlen:
                    ft = ('go', a)
                    if a not in self.leaders:
                        self.leaders.add(a); todo.append(a)
                    break
            out.append((pc, lst, ft))
        out.sort()
        return out

    def emit(self, outdir, chunk=0x2000):
        os.makedirs(outdir, exist_ok=True)
        blks = self.blocks()
        files = {}
        ninst = 0
        for pc, lst, ft in blks:
            # flag liveness, backwards
            need = ALL
            needs = [0] * len(lst)
            for k in range(len(lst) - 1, -1, -1):
                i = lst[k]
                needs[k] = need & i.sets if i.sets else 0
                if i.flow == 'bcc' or 'exception' in ''.join(i.gen(0)):
                    need = ALL
                else:
                    need = (need & ~i.sets) | i.uses
            o = ['void b_%06x(void){' % pc]
            cyc = 0
            for k, i in enumerate(lst):
                cyc += i.cyc
                body = ''.join(i.gen(needs[k] if i.sets else 0))
                raw = ' '.join('%04x' % ((self.code[a] << 8) | self.code[a + 1]) for a in range(i.pc, i.pc + i.len, 2))
                if '@EXIT@' in body:
                    body = body.replace('@EXIT@', 'm.pc=0x%x;m.cyc-=%d;return;' % (i.target, cyc))
                if i.flow in ('jmp', 'jsr', 'dyn', 'dynjsr', 'ret') or 'm68k_exception' in body:
                    body = body.replace('return;', 'm.cyc-=%d;return;' % cyc)
                o.append(' /*%06x %s*/ {%s}' % (i.pc, raw, body))
                ninst += 1
            if ft is None:
                o.append(' m.cyc-=%d;}' % cyc)
            elif ft[0] == 'go':
                o.append(' m.pc=0x%x;m.cyc-=%d;}' % (ft[1], cyc))
            else:
                o.append(' m.pc=0x%x;m.cyc-=%d;m68k_miss(0x%x);}' % (ft[1], cyc, ft[1]))
            files.setdefault(pc // chunk, []).append('\n'.join(o))
        for f in os.listdir(outdir):
            if f.startswith('g_') and f.endswith('.c'):
                k = int(f[2:-2], 16)
                if k not in files: os.remove(os.path.join(outdir, f))
        for k, parts in files.items():
            txt = '#include "m68k.h"\n' + '\n'.join(parts) + '\n'
            fn = os.path.join(outdir, 'g_%04x.c' % k)
            if not os.path.exists(fn) or open(fn).read() != txt:
                open(fn, 'w').write(txt)
        top = max(pc for pc, _, _ in blks) + 2
        t = ['#include "m68k.h"']
        for pc, _, _ in blks: t.append('void b_%06x(void);' % pc)
        t.append('const u32 m68k_blocktab_size=0x%x;' % (top >> 1))
        t.append('const m68k_block m68k_blocktab[0x%x]={' % (top >> 1))
        for pc, _, _ in blks: t.append('[0x%x]=b_%06x,' % (pc >> 1, pc))
        t.append('};')
        open(os.path.join(outdir, 'blocktab.c'), 'w').write('\n'.join(t) + '\n')
        print('%d blocks, %d instructions, %d files' % (len(blks), ninst, len(files)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('code'); ap.add_argument('data'); ap.add_argument('out')
    ap.add_argument('--seeds'); ap.add_argument('--end', default='0x200000')
    ap.add_argument('--noheur', action='store_true')
    ap.add_argument('--sweep', default='0x100000', help='end of the area searched for unreferenced code')
    a = ap.parse_args()
    code = open(a.code, 'rb').read(); data = open(a.data, 'rb').read()
    limit = int(a.end, 0)
    r = Recomp(code, data, limit)
    r.sweep_end = int(a.sweep, 0)
    seeds = {int.from_bytes(code[4:8], 'big')}
    for v in range(2, 64):
        t = int.from_bytes(data[v * 4:v * 4 + 4], 'big')
        if 0x100 <= t < limit and not t & 1: seeds.add(t)
    if a.seeds and os.path.exists(a.seeds):
        for ln in open(a.seeds):
            ln = ln.split('#')[0].strip()
            if ln: seeds.add(int(ln, 16))
    r.run(sorted(seeds), heur=not a.noheur)
    r.emit(a.out)


if __name__ == '__main__':
    main()
