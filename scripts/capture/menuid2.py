import sys,struct
BASE=0x0123b000
RDATA=(0x0106b000,0x0123a6ee)
D=sys.argv[1]+"/states"
M=[open(f"{D}/mem_{i}.bin","rb").read() for i in range(1,7)]
N=len(M[0])
PLAY=[M[0],M[2],M[5]]   # 1, 3 and 6 are gameplay
J,T=M[3],M[4]
def xb(a,b): return (int.from_bytes(a,'little')^int.from_bytes(b,'little')).to_bytes(len(a),'little')
def u32(b,o): return struct.unpack_from('<I',b,o)[0]
d=xb(J,T)
cand=[]
step=1<<16
for off in range(0,N,step):
    c=d[off:off+step]
    if c.count(0)==len(c): continue
    for i,x in enumerate(c):
        if x: cand.append(off+i)
dw=sorted({h&~3 for h in cand})
# gameplay must read the same in all three snapshots, or the value is simply jittering
rows=[]
for o in dw:
    p=u32(PLAY[0],o)
    if any(u32(x,o)!=p for x in PLAY[1:]): continue
    rows.append((o,u32(J,o),u32(T,o),p))
print("stable in gameplay and tell journal from tween: %d"%len(rows))
small=[r for r in rows if max(r[1],r[2],r[3])<256]
print("\n=== small numbers (%d) ==="%len(small))
for o,j,t,p in small:
    print("  %#010x  journal=%-5d tween=%-5d game=%d"%(BASE+o,j,t,p))
rd=[r for r in rows if RDATA[0]<=r[1]<=RDATA[1] or RDATA[0]<=r[2]<=RDATA[1]]
print("\n=== point into .rdata, so probably vtables (%d) ==="%len(rd))
for o,j,t,p in rd[:30]:
    print("  %#010x  journal=%#-11x tween=%#-11x game=%#x"%(BASE+o,j,t,p))
