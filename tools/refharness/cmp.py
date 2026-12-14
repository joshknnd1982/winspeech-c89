#!/usr/bin/env python3
"""cmp.py MODE FLAGS TEMPO infile: run ref2 and mine, report mismatching records."""
import subprocess, sys, struct, os
mode, flags, tempo, inf = sys.argv[1:5]
data = open(inf, 'rb').read()
lines = data.split(b'\n')
if lines and lines[-1] == b'': lines.pop()
def run(cmd):
    p = subprocess.run(cmd, env=dict(os.environ, HSURVIVE='1'), input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out = p.stdout; recs = []; i = 0
    while i + 4 <= len(out):
        n = struct.unpack_from('<I', out, i)[0]
        if n == 0xffffffff: recs.append('CRASH'); i += 4; continue
        recs.append(out[i + 4:i + 4 + n]); i += 4 + n
    return recs, p.stderr.decode(errors='replace'), p.returncode
args = [mode, flags] + ([tempo] if tempo != '-' else [])
here = os.path.dirname(os.path.abspath(__file__))
r, re_, rc1 = run([os.environ.get('REF', os.path.join(here, 'ref2'))] + args)
m, me_, rc2 = run([os.environ.get('MINE', os.path.join(here, 'mine'))] + args)
bad = 0; crash = 0
for k in range(max(len(r), len(m))):
    a = r[k] if k < len(r) else None; b = m[k] if k < len(m) else None
    if a == 'CRASH': crash += 1; continue
    if a != b:
        bad += 1
        if bad <= int(os.environ.get('SHOW', '5')):
            ln = lines[k][:80] if k < len(lines) else b'?'
            if a is None or b is None: print('REC', k, ln, 'missing', a is None, b is None)
            else:
                d = next((j for j in range(min(len(a), len(b))) if a[j] != b[j]), min(len(a), len(b)))
                print('REC', k, ln, 'len ref', len(a), 'mine', len(b), 'first diff', d,
                      (a[max(0,d-4):d+8].hex(), b[max(0,d-4):d+8].hex()) if mode != 't' or d < 40 else '')
print(f'{len(lines)} records, ref {len(r)} mine {len(m)}, mismatches {bad}, original crashed on {crash}', ('ref stderr: ' + re_[-300:]) if rc1 else '', ('mine rc %d' % rc2) if rc2 else '')
