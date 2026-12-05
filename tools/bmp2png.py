import sys,zlib,struct
def conv(src,dst,scale=1):
    d=open(src,'rb').read(); w=struct.unpack_from('<i',d,18)[0]; h=abs(struct.unpack_from('<i',d,22)[0]); o=struct.unpack_from('<I',d,10)[0]
    rows=[]
    for y in range(h):
        r=d[o+y*w*3:o+(y+1)*w*3]; rgb=bytearray(len(r)); rgb[0::3]=r[2::3]; rgb[1::3]=r[1::3]; rgb[2::3]=r[0::3]
        rows.append(b'\0'+bytes(rgb))
    def ch(t,b): return struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
    open(dst,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(b''.join(rows)))+ch(b'IEND',b''))
for s in sys.argv[1:]: conv(s,s[:-4]+'.png')
