import sys, struct
BASE=0x0123b000
SP=sys.argv[1]
def L(n,t): return open(f"{SP}/cap_{n}/mem_{t}.bin","rb").read()
MENU=[L("menu",1),L("menu",2),L("journal",1),L("journal",2)]
PLAY=[L("play",1),L("play",2),L("play2",1),L("play2",2),L("tween",1),L("tween",2)]
N=len(MENU[0])
def u32(b,o): return struct.unpack_from('<I',b,o)[0]

def xorb(a,b):
    return (int.from_bytes(a,'little')^int.from_bytes(b,'little')).to_bytes(len(a),'little')
# any byte that moves inside the menu group or inside the play group is out
bad=int.from_bytes(bytes(N),'little')
for g in (MENU,PLAY):
    for k in range(1,len(g)):
        bad |= int.from_bytes(xorb(g[0],g[k]),'little')
bad=bad.to_bytes(N,'little')
diff=xorb(MENU[0],PLAY[0])
cand=[]
step=1<<16
for off in range(0,N,step):
    cb,cd=bad[off:off+step],diff[off:off+step]
    if cd.count(0)==len(cd): continue
    for i,(b,d) in enumerate(zip(cb,cd)):
        if d and not b: cand.append(off+i)
dw=sorted({c&~3 for c in cand})
print("candidate bytes:",len(cand)," dword slots:",len(dw))
rows=[]
for o in dw:
    vm,vp=u32(MENU[0],o),u32(PLAY[0],o)
    if any(u32(x,o)!=vm for x in MENU) or any(u32(x,o)!=vp for x in PLAY): continue
    rows.append((o,vm,vp))
print("survived all 10 snapshots:",len(rows))
small=[r for r in rows if r[1]<64 and r[2]<64]
print("\n=== boolean-looking (%d) ==="%len(small))
for o,vm,vp in small:
    print("  %#010x   menu=%-4d gameplay=%-4d"%(BASE+o,vm,vp))
print("\n=== the rest, first 40 ===")
for o,vm,vp in [r for r in rows if r not in small][:40]:
    print("  %#010x   menu=%#-12x gameplay=%#x"%(BASE+o,vm,vp))
