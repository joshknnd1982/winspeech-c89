import sys
d=open('/home/claude/orig/WSPLIB20.DL_','rb').read()
def rd(va,n):
    r=va-0x10000000
    for sva,soff,ssz in [(0x1000,0x400,0xdc00),(0xf000,0xe000,0x400),(0x10000,0xe400,0x1800),(0x40000,0x10600,0x49c00)]:
        if sva<=r<sva+ssz: return d[r-sva+soff:r-sva+soff+n]
    return bytes(n)
va=int(sys.argv[1],16); n=int(sys.argv[2],16)
b=rd(va,n)
for i in range(0,n,16):
    c=b[i:i+16]
    print(f'{va+i:08x}  '+' '.join(f'{x:02x}' for x in c).ljust(48)+'  '+''.join(chr(x) if 32<=x<127 else '.' for x in c))
