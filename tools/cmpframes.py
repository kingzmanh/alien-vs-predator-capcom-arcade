# For each frame of the port, find the closest MAME frame and report how many pixels differ.
import sys,glob,os,numpy as np
from PIL import Image
mine=sorted(glob.glob(sys.argv[1]+'/f*.bmp')); ref=sorted(glob.glob(sys.argv[2]+'/m*.png'))
R=[(int(os.path.basename(p)[1:6]),np.asarray(Image.open(p).convert('RGB')).astype(np.int16)) for p in ref]
tot=0
for p in mine:
    a=np.asarray(Image.open(p).convert('RGB')).astype(np.int16); f=int(os.path.basename(p)[1:6])
    best=min(((int((np.abs(a-b).sum(axis=2)>0).sum()),n) for n,b in R if abs(n-f)<400), default=(-1,-1))
    tot+=best[0]
    print('port %5d  ~ mame %5d  diff px %6d %s'%(f,best[1],best[0],'' if best[0]<50 else '<<<' if best[0]>2000 else '<'))
print('total',tot)
