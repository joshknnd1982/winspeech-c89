# usage: fn.py START [END]  -> annotated asm for function with labels, jump tables resolved
import re,sys,struct
IMG='/home/claude/orig/WSPLIB20.DL_'
d=open(IMG,'rb').read()
def rd(va,n):
    # sections: .text va 1000 off 400; .rdata f000 off e000; .data 10000 off e400 size 1800
    r=va-0x10000000
    for sva,soff,ssz in [(0x1000,0x400,0xdc00),(0xf000,0xe000,0x400),(0x10000,0xe400,0x1800),(0x40000,0x10600,0x49c00)]:
        if sva<=r<sva+ssz: return d[r-sva+soff:r-sva+soff+n]
    return None
lines=open('/home/claude/work/lib.asm').read().split('\n')
start=int(sys.argv[1],16); end=int(sys.argv[2],16) if len(sys.argv)>2 else None
ins=[]
for l in lines:
    m=re.match(r'^([0-9a-f]{8}):\s+((?:[0-9a-f]{2} )+)\s*\t(.*)',l)
    if not m: continue
    a=int(m.group(1),16)
    if a<start: continue
    if end and a>=end: break
    ins.append((a,m.group(3).strip()))
targets=set(); tables={}
for a,t in ins:
    m=re.match(r'j\w+\s+0x([0-9a-f]+)',t)
    if m: targets.add(int(m.group(1),16))
    m=re.search(r'jmp\s+DWORD PTR \[(\w+)\*4\+0x([0-9a-f]+)\]',t)
    if m:
        tb=int(m.group(2),16); ents=[]
        k=0
        while True:
            v=struct.unpack('<I',rd(tb+4*k,4))[0]
            if not (start<=v<(end or start+0x10000)) or (k>0 and tb+4*k in targets): break
            ents.append(v); targets.add(v); k+=1
            if k>300: break
        tables[a]=(tb,ents)
for a,t in ins:
    if a in targets: print(f'L{a:x}:')
    t=re.sub(r'0x([0-9a-f]{8})', lambda m: ('L'+m.group(1)) if int(m.group(1),16) in targets else '0x'+m.group(1), t)
    print(f'  {a:x}  {t}')
    if a in tables:
        tb,e=tables[a]; print('      ; table',hex(tb),' '.join(f'L{x:x}' for x in e))
