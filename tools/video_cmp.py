#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare rendered RGB pixels with the MAME snapshots."""

import argparse
from pathlib import Path
import sys

from PIL import Image, ImageChops


def compare(directory, frame):
    name = f"f{frame:04d}"
    try:
        with Image.open(directory / f"{name}.png") as reference:
            with Image.open(directory / f"out_{name}.ppm") as output:
                if reference.size != output.size:
                    print(f"{name}: size mismatch ({reference.size} vs {output.size})",
                          file=sys.stderr)
                    return False
                expected = reference.convert("RGB")
                actual = output.convert("RGB")
    except OSError as exc:
        print(f"{name}: {exc}", file=sys.stderr)
        return False

    red, green, blue = ImageChops.difference(expected, actual).split()
    identical = ImageChops.lighter(ImageChops.lighter(red, green), blue).histogram()[0]
    total = expected.width * expected.height
    print(f"{name}: {100 * identical / total:.4f}% identical ({identical}/{total})")
    return identical * 1000 >= total * 999


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=int, nargs="*", default=[300, 700, 1100, 1500])
    parser.add_argument("--ref", type=Path, default=Path("ref"))
    args = parser.parse_args()
    results = [compare(args.ref, frame) for frame in args.frames]
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
