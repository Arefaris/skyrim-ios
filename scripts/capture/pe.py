import struct,sys
b=open(sys.argv[1],'rb').read(0x1000)
pe=struct.unpack_from('<I',b,0x3c)[0]
nsec=struct.unpack_from('<H',b,pe+6)[0]
optsz=struct.unpack_from('<H',b,pe+20)[0]
base=struct.unpack_from('<I',b,pe+24+28)[0]
print("image_base=%#x sections=%d"%(base,nsec))
s=pe+24+optsz
for i in range(nsec):
    name=b[s:s+8].rstrip(b'\0').decode()
    vsz,rva=struct.unpack_from('<II',b,s+8)
    print("  %-10s rva=%#010x vsz=%#x  va=%#010x..%#010x"%(name,rva,vsz,base+rva,base+rva+vsz))
    s+=40
