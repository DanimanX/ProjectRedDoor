#!/usr/bin/env python3
"""Merge native verify profiles: dirty is sticky, verified/mismatch counts add up, cycles are call-weighted.
A run also carries the routine's call and bail counts, so a routine whose translation bails out on more
than BAIL_PERCENT_MAX of its calls is written as dirty even when every compared call matched: the
comparison only ever sees the calls that ran natively, and those are the minority in that case.
usage: merge_profiles.py OUT IN1 [IN2 ...]"""
BAIL_PERCENT_MAX = 2
import sys
acc = {}
for path in sys.argv[2:]:
    for l in open(path):
        if l.startswith('#') or not l.strip(): continue
        f = l.rstrip('\n').split('\t')
        a, st, c, v, m = f[:5]
        v, m, c = int(v), int(m), int(c)
        if st == 'dirty' and not m: m = 1   # dirty is sticky, also for hand-marked entries
        calls = int(f[6]) if len(f) > 6 else None
        bails = int(f[7]) if len(f) > 7 else 0
        o = acc.setdefault(a, [0, 0, 0, f[5] if len(f) > 5 else a, 0, 0])
        o[0] += v; o[1] += m; o[2] += c * v
        if calls is not None: o[4] += calls; o[5] += bails
with open(sys.argv[1], 'w') as f:
    f.write("# addr\tstatus\tavg_cycles\tverified\tmismatches\tname\n")
    for a, (v, m, cw, n, calls, bails) in sorted(acc.items()):
        bails_out = calls and bails * 100 > calls * BAIL_PERCENT_MAX
        f.write(f"{a}\t{'dirty' if (m or bails_out or not v) else 'clean'}\t{cw // v if v else 0}\t{v}\t{m}\t{n}\n")
print(len(acc), "entries,", sum(1 for x in acc.values() if x[1] == 0), "clean by comparison")
