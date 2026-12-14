# Structure lifted 6060.c (goto form) into sequential rule if-chains.
import re, sys
src = open(sys.argv[1]).read().split('\n')
blocks = []
cases = {}
for l in src:
    if l.startswith('case '):
        m = re.match(r"case '(.)': goto (L\w+);", l); cases.setdefault(m.group(2), []).append(m.group(1)); continue
    if l.startswith('/*'): continue
    m = re.match(r'(L[0-9a-f]+):$', l)
    if m: blocks.append([m.group(1), []]); continue
    if l.strip(): blocks[-1][1].append(l.strip())
EXITS = {'L1000a52e': 'NEXT', 'L1000a52c': 'EMIT1', 'L1000a52d': 'SKIP1', 'L1000a528': 'Z'}

def norm(e):
    e = e.replace('(', '').replace(')', '')
    toks = re.findall(r'[+-]?\s*\w+', e)
    k = 0; hasp = False
    for t in toks:
        t = t.replace(' ', '')
        sg = -1 if t.startswith('-') else 1
        t = t.lstrip('+-')
        if t == 'pos': hasp = True
        else: k += sg * int(t, 0)
    if not hasp: return str(k)
    return 'pos' if k == 0 else (f'pos + {k}' if k > 0 else f'pos - {-k}')

def chr_lit(v):
    v = int(v, 0)
    return "'" + chr(v) + "'" if 32 < v < 127 and chr(v) not in "'\\" else str(v)

def neg(c):
    if c.startswith('!'): return c[1:]
    if c.startswith('MATCH') or c.startswith('CTX'): return '!' + c
    if ' == ' in c: return c.replace(' == ', ' != ')
    if ' != ' in c: return c.replace(' != ', ' == ')
    raise Exception('neg ' + c)

def run(lab, st, nxt):
    env = {'s': 'pos', 'a': None, 't': None}
    conds = []; writes = {}; o = 0; posv = 'pos'
    rules = []; F = None; pend = None; ended = False
    def S(e): return re.sub(r'\b([sat])\b', lambda m: '(' + env[m.group(1)] + ')', e)
    def cond_true(c):
        # truth of the jump condition c
        c = c.strip(); n = False
        if c.startswith('!(') and c.endswith(')'): c = c[2:-1]; n = True
        if c == 'r == 0': x = neg(pend) if pend.startswith('CTX') else pend   # r==0: MATCH true / CTX false
        else:
            m = re.fullmatch(r'w\[s \+ (\d+)\] == (\d+)', c)
            if m: x = f'w[{norm(env["s"] + " + " + m.group(1))}] == {chr_lit(m.group(2))}'
            elif c == 'pos == 0': x = 'pos == 0'
            else: raise Exception(c)
        return neg(x) if n else x
    def exitbody(ex, wr, oo, pv):
        if ex == 'Z': wr = dict(wr); wr[oo] = 40; ex = 'EMIT1'
        if ex == 'EMIT1': oo = oo + 1; pv = norm(pv + ' + 1')
        elif ex == 'SKIP1': pv = norm(pv + ' + 1')
        assert sorted(wr) == list(range(oo)), (lab, wr, oo)
        b = []
        if oo: b.append(f'EMIT{oo}(' + ', '.join(str(wr[k]) for k in range(oo)) + ');')
        if pv != 'pos':
            m = re.fullmatch(r'pos \+ (\d+)', pv)
            b.append('pos++;' if m and m.group(1) == '1' else (f'pos += {m.group(1)};' if m else f'pos = {pv};'))
        b.append('continue;')
        return ' '.join(b)
    for s in st:
        m = re.match(r'([sat]) = (.*?);', s)
        if m and '/* = word */' in s: env[m.group(1)] = '0'; continue
        if re.match(r'c = ', s): continue
        if m: env[m.group(1)] = norm(S(m.group(2))); continue
        m = re.match(r'([sa]) \+= pos;', s)
        if m: env[m.group(1)] = norm(env[m.group(1)] + ' + pos'); continue
        m = re.match(r'r = strncmp\(w \+ (\w), "(.*)", (\d+)\);', s)
        if m:
            assert norm(env[m.group(1)]) == 'pos' and len(m.group(2)) == int(m.group(3)) and posv == 'pos', s
            pend = f'MATCH("{m.group(2)}")'; continue
        m = re.match(r'r = lts_ctx\(w, (\w), (\w+)\);', s)
        if m:
            assert posv == 'pos'
            pend = f'CTX({norm(env[m.group(1)])}, {"0x%04x" % int(m.group(2), 0)})'; continue
        m = re.match(r'if \((.*)\) goto (L\w+);$', s)
        if m:
            assert posv == 'pos'
            jc = cond_true(m.group(1)); tgt = m.group(2)
            if tgt in EXITS:
                rules.append((conds + [jc], exitbody(EXITS[tgt], writes, o, posv)))
            else:
                if F is None: F = tgt
                if tgt != F or writes: raise Exception('fail-target')
                conds.append(neg(jc))
            continue
        m = re.match(r'goto (L\w+);', s)
        if m:
            if m.group(1) not in EXITS: raise Exception('goto')
            rules.append((list(conds), exitbody(EXITS[m.group(1)], writes, o, posv))); ended = True; break
        m = re.match(r'out\[o(?: ([+-]) (\d+))?\] = (\d+);', s)
        if m:
            off = 0 if not m.group(1) else int(m.group(2)) * (1 if m.group(1) == '+' else -1)
            writes[o + off] = int(m.group(3)); continue
        if s == 'o++;': o += 1; continue
        m = re.match(r'pos \+= (\d+);', s)
        if m: posv = norm(posv + ' + ' + m.group(1)); continue
        m = re.match(r'pos = (\w);', s)
        if m: posv = env[m.group(1)]; continue
        raise Exception('stmt ' + s)
    if F is not None and F != nxt: raise Exception('F not next')
    if not ended and nxt is None: raise Exception('no end')
    return rules

out = []
order = [b[0] for b in blocks]
for i, (lab, st) in enumerate(blocks):
    nxt = order[i + 1] if i + 1 < len(order) else None
    if lab in cases:
        out.append('')
        for c in cases[lab]: out.append(f"case '{c}':  /* {lab} */")
    try:
        rules = run(lab, st, nxt)
    except Exception as ex:
        out.append(f'/* UNSTRUCTURED {lab}: {ex} */')
        for s in st: out.append('    ' + s)
        continue
    for cs, body in rules:
        if cs: out.append(f'    if ({" && ".join(cs)}) {{ {body} }}')
        else: out.append(f'    {body}')
print('\n'.join(out))
