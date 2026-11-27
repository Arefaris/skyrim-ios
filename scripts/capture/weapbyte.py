import sys
BASE=0x0123b000
D=sys.argv[1]+"/weap2"
M=[open(f"{D}/mem_{i}.bin","rb").read() for i in range(1,9)]
N=len(M[0])
A=[M[0],M[1],M[4],M[5]]
B=[M[2],M[3],M[6],M[7]]
def xb(a,b): return (int.from_bytes(a,'little')^int.from_bytes(b,'little')).to_bytes(len(a),'little')
bad=0
for g in (A,B):
    for k in range(1,len(g)): bad |= int.from_bytes(xb(g[0],g[k]),'little')
bad=bad.to_bytes(N,'little')
diff=xb(A[0],B[0])
rows=[]
step=1<<16
for off in range(0,N,step):
    cb,cd=bad[off:off+step],diff[off:off+step]
    if cd.count(0)==len(cd): continue
    for i,(b,d) in enumerate(zip(cb,cd)):
        if d and not b:
            o=off+i
            rows.append((o,A[0][o],B[0][o]))
print("байтов, стабильных в каждом состоянии и различных между ними: %d"%len(rows))
small=[r for r in rows if r[1]<8 and r[2]<8]
print("\n=== похожи на флаг (%d) ==="%len(small))
for o,a,b in small:
    print("  %#010x   достано=%d убрано=%d"%(BASE+o,a,b))
