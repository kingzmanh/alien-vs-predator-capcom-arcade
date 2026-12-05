# writes a long play script (sorted by frame): players keep attacking, mostly walking right, and always continue
import sys,random
seed,frames,players,out=int(sys.argv[1]),int(sys.argv[2]),int(sys.argv[3]),sys.argv[4]; R=random.Random(seed)
ev=[]
def press(f,port,mask,hold=8): ev.append((f,port,mask,hold))
pp=[(0,0),(0,8),(1,0)]
for f in range(900,frames,240):
    for i in range(players):
        press(f+i*7,2,0x1000<<i,6)              # keep credits coming
        press(f+60+i*7,2,0x100<<i,6)            # start / continue
f=1100
while f<frames:
    for i in range(players):
        port,sh=pp[i]
        d=R.choice([1,1,1,1,5,9,2,4,8,0]); b=R.choice([0x10,0x10,0x10,0x20,0x40,0x30,0x50,0x60])
        if d: press(f,port,d<<sh,R.randint(10,40))
        press(f+R.randint(0,10),port,b<<sh,R.randint(3,10))
        if R.random()<0.3: press(f+12,port,0x10<<sh,4)
    f+=R.randint(12,30)
ev.sort()
open(out,'w').write(''.join('%d:%d:%x:%d\n'%e for e in ev))
print(len(ev),'events')
