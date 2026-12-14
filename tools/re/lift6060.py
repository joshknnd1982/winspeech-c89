# Lifter for the letter-to-sound rule function (0x10006060) main loop.
# Produces C code. Symbolic register model: all w-relative pointers become integer offsets.
import re, sys, struct
d = open('/home/claude/orig/WSPLIB20.DL_', 'rb').read()
def rd(va, n):
    r = va - 0x10000000
    for sva, soff, ssz in [(0x1000, 0x400, 0xdc00), (0xf000, 0xe000, 0x400), (0x10000, 0xe400, 0x1800)]:
        if sva <= r < sva + ssz: return d[r - sva + soff:r - sva + soff + n]
def cstr(va): return rd(va, 64).split(b'\0')[0].decode('latin1')

lines = open('/home/claude/work/lib.asm').read().split('\n')
START, END = 0x10006158, 0x1000a53d
ins = []
for l in lines:
    m = re.match(r'^([0-9a-f]{8}):\s+((?:[0-9a-f]{2} )+)\s*\t(.*)', l)
    if not m: continue
    a = int(m.group(1), 16)
    if START <= a < END: ins.append((a, m.group(3).strip()))
# letter jump table
TB = 0x1000a554
cases = [struct.unpack('<I', rd(TB + 4 * k, 4))[0] for k in range(26)]
targets = set(cases) | {0x1000a52c, 0x1000a52d, 0x1000a52e}
for a, t in ins:
    m = re.match(r'j\w+\s+0x([0-9a-f]+)', t)
    if m: targets.add(int(m.group(1), 16))

def H(x): return int(x, 16)
out = []
depth = 0      # number of pushed dwords since function body baseline
args = []
FRAME = {0x10: 't', 0x18: 'W', 0x1c: 'OUT'}
def frame(off):
    k = off - 4 * depth
    return FRAME[k]
cond = None
ended = False
for idx, (a, t) in enumerate(ins):
    if a >= 0x1000a52c: break
    if a in targets:
        out.append(f'L{a:x}:')
    tt = t
    def emit(s): out.append('    ' + s)
    m = None
    if (m := re.match(r'push\s+0x([0-9a-f]+)$', tt)):
        v = H(m.group(1))
        if 0x10010000 <= v < 0x10012000: args.append(('str', cstr(v)))
        else: args.append(('num', v))
        depth += 1
    elif (m := re.match(r'push\s+(esi|eax|ecx|ebx)$', tt)):
        args.append(('reg', m.group(1))); depth += 1
    elif (m := re.match(r'mov\s+(esi|eax|ecx),DWORD PTR \[esp\+0x([0-9a-f]+)\]$', tt)):
        f = frame(H(m.group(2)))
        r = {'esi': 's', 'eax': 'a', 'ecx': 'c'}[m.group(1)]
        if f == 'W': emit(f'{r} = 0;  /* = word */')
        elif f == 't': emit(f'{r} = t;')
        else: emit(f'{r} = OUTPTR; /* out */')
    elif (m := re.match(r'add\s+(esi|eax),ebp$', tt)):
        r = {'esi': 's', 'eax': 'a'}[m.group(1)]; emit(f'{r} += pos;')
    elif (m := re.match(r'lea\s+(eax|esi),\[ebp([+-]0x[0-9a-f]+)\]$', tt)):
        r = {'esi': 's', 'eax': 'a'}[m.group(1)]; emit(f'{r} = pos {m.group(2)[0]} {H(m.group(2)[1:])};')
    elif (m := re.match(r'mov\s+DWORD PTR \[esp\+0x([0-9a-f]+)\],eax$', tt)):
        assert frame(H(m.group(1))) == 't'; emit('t = a;')
    elif (m := re.match(r'mov\s+ebp,DWORD PTR \[esp\+0x([0-9a-f]+)\]$', tt)):
        assert frame(H(m.group(1))) == 't'; emit('pos = t;')
    elif tt == 'mov    ebp,esi': emit('pos = s;')
    elif (m := re.match(r'call\s+0x([0-9a-f]+)$', tt)):
        fn = H(m.group(1))
        A = args[-3:][::-1]   # first pushed is last arg; args[-1] is first arg
        def val(x, isptr):
            k, v = x
            if k == 'num': return hex(v) if v > 9 else str(v)
            if k == 'str': return '"' + v + '"'
            r = {'esi': 's', 'eax': 'a', 'ecx': 'c', 'ebx': 'OUTPTR'}[v]
            return r
        if fn == 0x1000c060:
            emit(f'r = strncmp(w + {val(A[0],1)}, {val(A[1],0)}, {val(A[2],0)});')
        elif fn == 0x10005070:
            assert A[0] == ('reg', 'ecx') or A[0] == ('reg', 'eax'), A
            emit(f'r = lts_ctx(w, {val(A[1],0)}, {val(A[2],0)});')
        else:
            raise Exception(f'call {fn:x} at {a:x}')
    elif (m := re.match(r'add\s+esp,0x([0-9a-f]+)$', tt)):
        n = H(m.group(1)) // 4
        del args[-n:]; depth -= n
    elif tt == 'test   eax,eax': cond = ('r', 'r == 0')
    elif tt == 'test   ebp,ebp': cond = ('r', 'pos == 0')
    elif (m := re.match(r'cmp\s+BYTE PTR \[esi\+0x([0-9a-f]+)\],0x([0-9a-f]+)$', tt)):
        cond = ('r', f'w[s + {H(m.group(1))}] == {H(m.group(2))}')
    elif (m := re.match(r'je\s+0x([0-9a-f]+)$', tt)):
        emit(f'if ({cond[1]}) goto L{H(m.group(1)):x};')
    elif (m := re.match(r'jne\s+0x([0-9a-f]+)$', tt)):
        emit(f'if (!({cond[1]})) goto L{H(m.group(1)):x};')
    elif (m := re.match(r'jmp\s+0x([0-9a-f]+)$', tt)):
        emit(f'goto L{H(m.group(1)):x};')
    elif (m := re.match(r'mov\s+BYTE PTR \[ebx\+edi\*1(?:([+-])0x([0-9a-f]+))?\],0x([0-9a-f]+)$', tt)):
        off = 0 if not m.group(1) else (H(m.group(2)) if m.group(1) == '+' else -H(m.group(2)))
        emit(f'out[o{"" if off == 0 else (" + " + str(off) if off > 0 else " - " + str(-off))}] = {H(m.group(3))};')
    elif tt == 'inc    edi': emit('o++;')
    elif (m := re.match(r'add\s+ebp,0x([0-9a-f]+)$', tt)): emit(f'pos += {H(m.group(1))};')
    elif tt == 'mov    edi,edi' or tt.startswith('nop'): pass
    else:
        raise Exception(f'unhandled {a:x}: {tt}')
print('\n'.join(out))
print('/* cases */')
for k, c in enumerate(cases): print(f"case '{chr(65+k)}': goto L{c:x};")
