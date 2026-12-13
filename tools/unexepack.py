import struct,sys
def unpack(path):
    d=open(path,'rb').read()
    h=struct.unpack('<14H',d[:28]); hdr=h[4]*16
    img=bytearray(d[hdr:(h[2]-1)*512+(h[1] or 512)])
    cs,ip=h[11],h[10]; base=cs*16
    if img[base+14:base+16]==b'RB':
        rip,rcs,_,epsize,rsp,rss,dlen=struct.unpack('<7H',img[base:base+14]); skip=1
    else:
        rip,rcs,_,epsize,rsp,rss,dlen,skip=struct.unpack('<8H',img[base:base+16])
    out=bytearray(dlen*16)
    src=bytearray(img[:base]); 
    # strip trailing 0xFF padding
    i=len(src)-1
    while src[i]==0xFF: i-=1
    s=i; dpos=len(src)-(skip-1)*16
    out[:len(src)]=src
    dpos=len(src)-(skip-1)*16; dst=dlen*16-(skip-1)*16
    out=bytearray(max(dlen*16,len(src)));out[:len(src)]=src
    while True:
        cmd=src[s]; ln=src[s-2]|(src[s-1]<<8); s-=3
        if cmd&0xFE==0xB0:
            b=src[s]; s-=1
            for _ in range(ln): dst-=1; out[dst]=b
        elif cmd&0xFE==0xB2:
            for _ in range(ln): dst-=1; out[dst]=src[s]; s-=1
        else: raise Exception('bad cmd %x'%cmd)
        if cmd&1: break
    # relocations: after stub code, find 'Packed file is corrupt' message end
    m=img.find(b'Packed file is corrupt',base)+len(b'Packed file is corrupt')
    rel=[]; p=m
    for seg in range(16):
        n=struct.unpack('<H',img[p:p+2])[0]; p+=2
        for _ in range(n): rel.append((seg*0x1000, struct.unpack('<H',img[p:p+2])[0])); p+=2
    return bytes(out[:dlen*16]),rel,(rcs,rip,rss,rsp)
if __name__=='__main__':
    o,r,e=unpack(sys.argv[1]); open(sys.argv[2],'wb').write(o)
    print(len(o),'bytes',len(r),'relocs','entry %04X:%04X ss:sp %04X:%04X'%e)
