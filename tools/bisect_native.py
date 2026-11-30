#!/usr/bin/env python3
"""Bisect which recompiled routine makes frame N of the native build differ from the interpreter.

usage: bisect_native.py REF_PPM FRAMES [--build DIR]

The reference image is produced by the same binary with --interpreter. Candidates are the
clean entries in src/native/native_profile.tsv; --native-only restricts the hook table to a
given set, so a set "diverges" when its routines alone reproduce the difference.
"""
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
build = root / "build"
rom = root / "work" / "elvactr.zip"


def entries():
    out = []
    for line in (root / "src/native/native_profile.tsv").read_text().splitlines():
        if line.startswith("#") or not line.strip():
            continue
        out.append(line.split("\t")[0])
    return sorted(out)


def run(addrs, frames, out):
    args = [str(build / "projectreddoor"), str(rom), "--headless", str(frames), str(out)]
    if addrs is not None:
        args += ["--native-only", ",".join(addrs)]
    subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True, timeout=1200)
    return out.read_bytes()


def main():
    frames = int(sys.argv[2]) if len(sys.argv) > 2 else 1800
    (root / "work").mkdir(exist_ok=True)
    ref = root / "work" / "bisect_ref.ppm"
    subprocess.run([str(build / "projectreddoor"), str(rom), "--interpreter", "--headless", str(frames), str(ref)],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True, timeout=1200)
    want = ref.read_bytes()
    cand = root / "work" / "bisect_cand.ppm"
    alladdrs = entries()

    def diverges(subset):
        got = run(subset, frames, cand)
        return got != want

    if not diverges(alladdrs):
        print(f"frame {frames}: the native build matches the interpreter with all {len(alladdrs)} entries")
        return 0
    print(f"frame {frames}: divergence reproduced with all {len(alladdrs)} entries")
    lo, hi = alladdrs, []
    while len(lo) > 1:
        mid = len(lo) // 2
        first, second = lo[:mid], lo[mid:]
        if diverges(first):
            lo = first
        elif diverges(second):
            lo = second
        else:
            print("no single half reproduces it: the divergence needs an interaction")
            print("first half:", " ".join(first))
            print("second half:", " ".join(second))
            return 1
        print(f"  narrowed to {len(lo)} entries")
    print("culprit:", lo[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
