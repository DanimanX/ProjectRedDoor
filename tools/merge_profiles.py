#!/usr/bin/env python3
"""Merge native verify profiles: dirty is sticky, verified/mismatch counts add up, cycles are call-weighted.
usage: merge_profiles.py OUT IN1 [IN2 ...]"""
import sys
acc = {}
for path in sys.argv[2:]:
    for l in open(path):
        if l.startswith('#') or not l.strip(): continue
        a, st, c, v, m, n = l.rstrip('\n').split('\t')
        v, m, c = int(v), int(m), int(c)
        o = acc.setdefault(a, [0, 0, 0, n])
        o[0] += v; o[1] += m; o[2] += c * v
with open(sys.argv[1], 'w') as f:
    f.write("# addr\tstatus\tavg_cycles\tverified\tmismatches\tname\n")
    for a, (v, m, cw, n) in sorted(acc.items()):
        f.write(f"{a}\t{'dirty' if m else 'clean'}\t{cw // v if v else 0}\t{v}\t{m}\t{n}\n")
print(len(acc), "entries,", sum(1 for x in acc.values() if x[1] == 0), "clean")
