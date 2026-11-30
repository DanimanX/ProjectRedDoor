#!/usr/bin/env python3
"""Random but reproducible --press script for projectreddoor --headless (coverage runs).
usage: gen_inputs.py SEED FRAMES > args   (one line of --press options)"""
import random, sys
seed, frames = int(sys.argv[1]), int(sys.argv[2])
r = random.Random(seed)
out = []
def p(k, a, b):
    if a < frames: out.append(f"--press {k}:{a}-{min(b, frames)}")
p('5', 700, 708)
f = 760
while f < frames:
    if (f - 760) % 1400 < 30:            # (re)start / continue now and then
        p('5', f, f + 6); p('1', f + 20, f + 28); f += 40
    n = r.randint(15, 70)
    if r.random() < 0.85: p(r.choice('udlr'), f, f + n)
    if r.random() < 0.80: p('z', f, f + r.randint(10, 60))
    if r.random() < 0.15: p('x', f + r.randint(0, 20), f + r.randint(20, 30))
    f += n
print(" ".join(out))
