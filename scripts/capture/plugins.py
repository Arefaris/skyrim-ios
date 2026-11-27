import struct,sys
b=open(sys.argv[1],'rb').read()
o=13
hdrsize,ver,savenum=struct.unpack_from('<III',b,o); o+=12
def w(o):
    n=struct.unpack_from('<H',b,o)[0]; return b[o+2:o+2+n].decode('cp1252','replace'),o+2+n
name,o=w(o); lvl=struct.unpack_from('<I',b,o)[0]; o+=4
loc,o=w(o); play,o=w(o); race,o=w(o)
sex=struct.unpack_from('<H',b,o)[0]; o+=2
o+=4+4            # curExp, levelUpExp
o+=8              # filetime
sw,sh=struct.unpack_from('<II',b,o); o+=8
print(f"ver={ver} save#{savenum} lvl={lvl} {play} loc={loc} race={race} shot={sw}x{sh}")
o += sw*sh*(4 if ver>=12 else 3)
formver=b[o]; o+=1
psize=struct.unpack_from('<I',b,o)[0]; o+=4
cnt=b[o]; o+=1
print("formVersion=%d  плагинов: %d"%(formver,cnt))
for i in range(cnt):
    n,o=w(o); print("   ",n)
