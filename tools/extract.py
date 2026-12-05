#!/usr/bin/env python3
"""Turns the arcade ROM zips into the data files the port loads.
usage: extract.py avsp.zip qsound_hle.zip outdir [set]"""
import sys,os,zipfile,struct,array
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import cps2tables as T
BIT=lambda v,n:(v>>n)&1
def opt(box):
    tab,inp,outp=box
    il=[sum(BIT(i,inp[k])<<k for k in range(6) if inp[k]>=0) for i in range(256)]
    o=[((1<<outp[0]) if t&1 else 0)|((1<<outp[1]) if t&2 else 0) for t in tab]
    return il,o
def fn(x,boxes,key):
    r=0
    for k,(il,o) in enumerate(boxes): r|=o[il[x]^((key>>(6*k))&0x3f)]
    return r
def feistel(val,A,B,b1,b2,b3,b4,k1,k2,k3,k4):
    l=sum(BIT(val,B[i])<<i for i in range(8)); r=sum(BIT(val,A[i])<<i for i in range(8))
    l^=fn(r,b1,k1); r^=fn(l,b2,k2); l^=fn(r,b3,k3); r^=fn(l,b4,k4)
    return sum(BIT(l,i)<<A[i] for i in range(8))|sum(BIT(r,i)<<B[i] for i in range(8))
def expand(bits,src):
    d=[0,0,0,0]
    for i,b in enumerate(bits): d[i//24]|=BIT(src[b//32],b%32)<<(i%24)
    return d
def decrypt(rom,key,lower,upper):
    s1=[[opt(b) for b in g] for g in (T.fn1_r1,T.fn1_r2,T.fn1_r3,T.fn1_r4)]
    s2=[[opt(b) for b in g] for g in (T.fn2_r1,T.fn2_r2,T.fn2_r3,T.fn2_r4)]
    k1=expand(T.expand_1st_key_bits,key)
    k1[0]^=BIT(k1[0],1)<<4; k1[0]^=BIT(k1[0],2)<<5; k1[0]^=BIT(k1[0],8)<<11
    k1[1]^=BIT(k1[1],0)<<5; k1[1]^=BIT(k1[1],8)<<11; k1[2]^=BIT(k1[2],1)<<5; k1[2]^=BIT(k1[2],8)<<11
    dec=array.array('H',rom); n=len(rom)
    for i in range(0x10000):
        if i>upper: break
        seed=feistel(i,T.fn1_groupA,T.fn1_groupB,*s1,*k1)
        sk=[0,0]
        for j,b in enumerate(T.expand_subkey_bits): sk[j//32]|=BIT(seed,b)<<(j%32)
        sk[0]^=key[0]; sk[1]^=key[1]
        k2=expand(T.expand_2nd_key_bits,sk)
        k2[0]^=BIT(k2[0],0)<<5; k2[0]^=BIT(k2[0],6)<<11; k2[1]^=BIT(k2[1],0)<<5; k2[1]^=BIT(k2[1],1)<<4
        k2[2]^=BIT(k2[2],2)<<5; k2[2]^=BIT(k2[2],3)<<4; k2[2]^=BIT(k2[2],7)<<11; k2[3]^=BIT(k2[3],1)<<5
        # the per-address cipher only depends on the 8+8 bit halves: build it once as two tables
        for a in range(i,n,0x10000):
            if lower<=a<=upper: dec[a]=feistel(rom[a],T.fn2_groupA,T.fn2_groupB,*s2,*k2)
    return dec
def unshuffle(buf,start,ln):   # buf: list of 8-byte chunks
    if ln==2: return
    ln//=2
    unshuffle(buf,start,ln); unshuffle(buf,start+ln,ln)
    h=ln//2
    for i in range(h):
        a=start+h+i; b=start+ln+i; buf[a],buf[b]=buf[b],buf[a]
SETS={'avsp':dict(prog=['avpe.03d','avpe.04d','avp.05d','avp.06'],key='avsp.key')}
def main():
    zp,qz,out=sys.argv[1:4]; name=sys.argv[4] if len(sys.argv)>4 else 'avsp'
    S=SETS[name]; z=zipfile.ZipFile(zp); os.makedirs(out,exist_ok=True)
    # 68000 program: files hold byte-swapped words -> big-endian image
    raw=b''.join(z.read(f) for f in S['prog'])
    w=array.array('H',raw)            # LE read of swapped file = the 68000's big-endian word value
    kb=z.read(S['key']); d=[0]*10
    for b in range(160):
        bit=(317-b)%160
        if (kb[bit//8]>>((bit^7)%8))&1: d[b//16]|=0x8000>>(b%16)
    key=[(d[0]<<16)|d[1],(d[2]<<16)|d[3]]
    upper=(((~d[9]&0x3ff)<<14)|0x3fff)+1
    print('key %08x %08x encrypted range 0..%x'%(key[0],key[1],upper))
    dec=decrypt(w,key,0,upper//2)
    be=lambda a:bytes(x for v in a for x in (v>>8,v&255))
    open(out+'/prog_data.bin','wb').write(be(w)); open(out+'/prog_code.bin','wb').write(be(dec))
    # graphics: four ROMs give 2 bytes each of every 8-byte row
    g=bytearray(0xC00000)
    for base,sz,fs in ((0,0x200000,['avp.13m','avp.15m','avp.17m','avp.19m']),(0x800000,0x100000,['avp.14m','avp.16m','avp.18m','avp.20m'])):
        for k,f in enumerate(fs):
            dta=z.read(f); assert len(dta)==sz
            g[base+2*k:base+sz*4:8]=dta[0::2]; g[base+2*k+1:base+sz*4:8]=dta[1::2]
    for i in range(0,len(g),0x200000):
        ch=[bytes(g[i+j:i+j+8]) for j in range(0,0x200000,8)]
        unshuffle(ch,0,len(ch)); g[i:i+0x200000]=b''.join(ch)
    open(out+'/gfx.bin','wb').write(g)
    open(out+'/z80.bin','wb').write(z.read('avp.01'))
    # sample ROMs sit on a 16-bit bus with the bytes of each word in the other order
    q=bytearray(z.read('avp.11m')+z.read('avp.12m')); q[0::2],q[1::2]=q[1::2],q[0::2]
    open(out+'/qsound.bin','wb').write(q)
    open(out+'/dl-1425.bin','wb').write(zipfile.ZipFile(qz).read('dl-1425.bin'))
    print('wrote',os.listdir(out))
if __name__=='__main__': main()
