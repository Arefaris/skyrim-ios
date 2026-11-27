import sys, struct
BASE = 0x0123b000
SP = sys.argv[1]
def L(n,t): return open(f"{SP}/cap_{n}/mem_{t}.bin","rb").read()
m1,m2 = L("menu",1), L("menu",2)
p1,p2 = L("play",1), L("play",2)
j1,j2 = L("journal",1), L("journal",2)
N=len(p1)
print("size", N, "identical pairs: menu",m1==m2,"play",p1==p2,"journal",j1==j2)

def xorb(a,b):
    x = int.from_bytes(a,'little') ^ int.from_bytes(b,'little')
    return x.to_bytes(len(a),'little')
dm, dp, dj = xorb(m1,m2), xorb(p1,p2), xorb(j1,j2)
dpj = xorb(p1,j1)
print("unstable bytes: menu %d  play %d  journal %d | play^journal %d" %
      (len(dm)-dm.count(0), len(dp)-dp.count(0), len(dj)-dj.count(0), len(dpj)-dpj.count(0)))

cand=[]
step=1<<16
for off in range(0,N,step):
    cp,cj,cx = dp[off:off+step], dj[off:off+step], dpj[off:off+step]
    if cx.count(0)==len(cx): continue
    for i,(a,b,c) in enumerate(zip(cp,cj,cx)):
        if c and not a and not b: cand.append(off+i)
print("stable-but-differs bytes:", len(cand))

# group into dwords
dw = sorted({c & ~3 for c in cand})
print("dword slots:", len(dw))

def u32(buf,o): return struct.unpack_from('<I',buf,o)[0]
rows=[]
for o in dw:
    vm,vp,vj = u32(m1,o), u32(p1,o), u32(j1,o)
    if u32(m2,o)!=vm: continue          # must be stable in the main menu too
    rows.append((o,vm,vp,vj))
print("stable in all three:", len(rows))

# the flag we want: equal in main menu and journal, different in gameplay
best=[r for r in rows if r[1]==r[3] and r[2]!=r[3]]
print("\n=== menu==journal != play  (%d) ===" % len(best))
for o,vm,vp,vj in best[:60]:
    print("  %#010x  menu=%-12d play=%-12d journal=%-12d   (%#x/%#x)" % (BASE+o,vm,vp,vj,vp,vj))
small=[r for r in best if r[1]<16 and r[2]<16]
print("\n=== of those, boolean-looking (%d) ===" % len(small))
for o,vm,vp,vj in small:
    print("  %#010x  menu=%d play=%d journal=%d" % (BASE+o,vm,vp,vj))
