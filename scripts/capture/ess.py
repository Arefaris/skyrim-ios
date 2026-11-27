import struct, sys, os, glob
def wstr(b,o):
    n=struct.unpack_from('<H',b,o)[0]
    return b[o+2:o+2+n].decode('cp1252','replace'), o+2+n
for p in sorted(glob.glob(sys.argv[1]+'/*.ess')):
    b=open(p,'rb').read(512)
    assert b[:13]==b'TESV_SAVEGAME', b[:13]
    o=13
    hdrsize,ver,savenum = struct.unpack_from('<III',b,o); o+=12
    name,o = wstr(b,o)
    lvl = struct.unpack_from('<I',b,o)[0]; o+=4
    loc,o = wstr(b,o)
    play,o = wstr(b,o)
    race,o = wstr(b,o)
    print(f"{os.path.basename(p):45s} #{savenum:3d} lvl{lvl:3d}  {play:12s} {loc}")
