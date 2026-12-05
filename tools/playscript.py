# prints --press arguments for a pseudo-random play session:  playscript.py seed frames players [charmoves]
import sys,random
seed,frames,players=int(sys.argv[1]),int(sys.argv[2]),int(sys.argv[3]); R=random.Random(seed)
out=[]
def press(f,port,mask,hold=8): out.append('--press %d:%d:%x:%d'%(f,port,mask,hold))
pp=[(0,0),(0,8),(1,0)]      # port, shift per player
for i in range(players):
    press(900+i*20,2,0x1000<<i); press(940+i*20,2,0x1000<<i)
    press(1000+i*10,2,0x100<<i)
    port,sh=pp[i]
    for k in range(R.randint(0,3)): press(1060+k*20,port,(1<<sh),6)      # move the character cursor
    press(1160,port,0x10<<sh)
f=1300
while f<frames and len(out)<1000:
    for i in range(players):
        port,sh=pp[i]
        d=R.choice([1,2,4,8,5,9,6,10,0]); b=R.choice([0x10,0x10,0x20,0x40,0x30,0x50])
        if d: press(f,port,d<<sh,R.randint(10,50))
        press(f+R.randint(0,20),port,b<<sh,R.randint(3,12))
    f+=R.randint(15,45)
    if R.random()<0.02:
        i=R.randrange(players); press(f,2,0x1000<<i); press(f+30,2,0x100<<i)   # continue
print(' '.join(out))
