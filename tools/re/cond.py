# condense MSVC inline strcat/strcpy/strlen idioms in fn.py output (stdin)
import sys,re
sys.path.insert(0,'/home/claude/tools')
d=open('/home/claude/orig/WSPLIB20.DL_','rb').read()
def rd(va,n):
    r=va-0x10000000
    for sva,soff,ssz in [(0x1000,0x400,0xdc00),(0xf000,0xe000,0x400),(0x10000,0xe400,0x1800)]:
        if sva<=r<sva+ssz: return d[r-sva+soff:r-sva+soff+n]
    return None
def cstr(va):
    b=rd(va,200)
    if b is None: return None
    s=b.split(b'\0')[0]
    return s.decode('latin1')
L=sys.stdin.read().split('\n')
out=[];i=0
PAT=set(['mov    ecx,0xffffffff','sub    eax,eax','repnz scas al,BYTE PTR es:[edi]','not    ecx','sub    edi,ecx','mov    esi,edi','dec    edi','shr    ecx,0x2','rep movs DWORD PTR es:[edi],DWORD PTR ds:[esi]','and    ecx,0x3','rep movs BYTE PTR es:[edi],BYTE PTR ds:[esi]'])
def body(l):
    m=re.match(r'\s+[0-9a-f]+\s+(.*)',l); return m.group(1) if m else None
while i<len(L):
    b=body(L[i])
    m=re.match(r'mov\s+edi,(0x1001[0-9a-f]{4}|\w+|DWORD PTR \[.*\]|e\w\w)$',b or '')
    if m:
        # scan ahead for strcat idiom
        j=i+1; extra=[]; reps=0; dst=None; ok=False; n2=0
        while j<len(L) and j<i+24:
            bb=body(L[j])
            if bb is None: break
            if bb.startswith('rep movs BYTE'): ok=True; break
            mm=re.match(r'mov\s+edi,(.*)',bb)
            if bb.startswith('repnz'): n2+=1
            if mm: dst=mm.group(1)
            elif bb in PAT or re.match(r'mov\s+(edx|ecx),(ecx|edx)$',bb) or re.match(r'mov\s+(DWORD PTR \[esp\+0x\w+\],ecx|ecx,DWORD PTR \[esp\+0x\w+\])$',bb) or re.match(r'lea\s+edi,',bb): 
                if bb.startswith('lea    edi'): dst=bb[4:].strip()
            else: extra.append(L[j])
            j+=1
        if ok and n2==2:
            src=m.group(1)
            s=cstr(int(src,16)) if src.startswith('0x1001') else None
            addr=L[i].split()[0]
            out.append(f'  {addr}  STRCAT({dst}, {src} "{s}")' if s is not None else f'  {addr}  STRCAT({dst}, {src})')
            out.extend(extra); i=j+1; continue
    out.append(L[i]); i+=1
print('\n'.join(out))
