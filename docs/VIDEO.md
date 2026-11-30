# Taito F3 video

`f3v_render` draws the visible area from raw graphics ROMs and 68020 bus-order video RAM. For Elevator Action Returns the
MAME configuration (`f3`, the base `GAME()` for the board) starts scanout at (46, 24) and displays 320 × 232 pixels. Pass
the eight control longwords as host-order integers. Output pixels are packed as `0xRRGGBBAA`, with alpha set to 255.

The renderer decodes 16 × 16 ROM tiles and sprites and 8 × 8 RAM characters. It composites four playfields, the shared
text/pivot layer, and four sprite priority groups. It follows MAME's line latches for row and column scroll, zoom,
alternate tilemaps, palette addition, clipping, mosaic, priority, and alpha. At higher scales it evaluates playfield
coordinates at subpixel positions and rasterises sprite zoom at the output resolution. Line RAM latches and clip edges
retain their native scanline and pixel timing.

## Per-game configuration

MAME's `f3_config_table` is per game, and two of its fields change the picture. `f3v_inputs_t.playfield_extend` selects
the playfield layout:

| `playfield_extend` | Games | Playfield RAM | Maps | Alternate tilemaps |
| --- | --- | --- | --- | --- |
| 0 | Darius Gaiden, Puzzle Bobble 2, Cleopatra Fortune, … | 8 × 32×32 tiles (0x1000 bytes each) | 8 | `0x200` bit of the column scroll selects maps 2–5 |
| 1 | **Elevator Action Returns**, Gunlock, Kaiser Knuckle, … | 4 × 64×32 tiles (0x2000 bytes each) | 4 | not used |

The host sets `playfield_extend = 1` (`kPlayfieldExtend` in `src/host/main.cpp`, and `.playfield_extend = 1` in
`tools/video_test.c`), matching `{ EACTION2, extend 1, sprite_lag 2 }`. The other half of that row is MAME's two-update
sprite pipeline, which the host models with a four-frame sprite RAM history and a lag of 2 (`RD_SPRLAG`).

## Build and compare

Run from the repository root. The comparator uses Pillow.

```sh
gcc -std=c11 -O2 -Wall -Wextra \
  -Isrc/video -Isrc/host -Ithird_party/miniz \
  tools/video_test.c src/video/f3_video.c src/host/romset.c \
  third_party/miniz/miniz.c -o /tmp/rd-video-test

/tmp/rd-video-test /mnt/DISK01/ROMS/arcade/elvactr.zip
python3 tools/video_cmp.py
```

The loader expects the RAM and control dumps in `ref/` and writes `ref/out_fNNNN.ppm` at 1×. The comparator checks exact
RGB equality against `ref/fNNNN.png` and exits with an error if an image is missing, the dimensions differ, or the match
is below 99.9%. To render 2×, pass `ref 2` after the ROM path. The scaled files have a `_2x.ppm` suffix.

`tools/video_dump.lua` captures the same file format with a retained control write tap. Use the existing MAME launch
configuration with this helper as its autoboot script and set `RD_REF_DIR` to the absolute path of the `ref/` directory.
The helper calls the screen's Lua snapshot method and also captures `fNNNN_spr_lag2.bin`. The test loader uses that file
when available to model MAME's sprite pipeline. [MAME Lua snapshot binding](https://github.com/mamedev/mame/blob/master/src/frontend/mame/luaengine.cpp), [MAME Lua write tap binding](https://github.com/mamedev/mame/blob/master/src/frontend/mame/luaengine_mem.cpp).

## Validation status

The machine, the renderer and the sound board were carried over from
[ReplicantGaiden](https://github.com/DanimanX/ReplicantGaiden), where the raster path was proven **pixel-identical to
MAME 0.289** on four attract-mode frames of Darius Gaiden (the `extend = 0` layout). For Elevator Action Returns this
project has **not** yet run a frame-exact comparison: what has been checked is that the game boots through its own
self-test and renders the attract sequence, the character-select panel and gameplay with the `extend = 1` layout
(the panel's 64-column playfield is the test: with `extend = 0` the same frame renders as garbage). Building `ref/` with
`tools/video_dump.lua` and running `tools/video_cmp.py` is the next step (phase 7 in `docs/PLAN.md`).

- Pivot attributes use the supplied scroll and text RAM on each call. MAME's cached pixel tilemap can retain earlier
  attributes when only scroll changes.
- The port follows the reference driver's omissions for the undocumented pivot control at line RAM `0x7000` and the
  palette-format and blur controls in `0x6400`.

## Upstream license

`src/video/f3_video.c` is based on MAME's Taito F3 video code and is distributed under BSD-3-Clause. Copyright holders
include Bryan McPhail, ywy, 12Me21, and MAME contributors. The graphics layouts follow MAME's packed graphics definitions
and bitplane decoder. [MAME packed graphics definitions](https://github.com/mamedev/mame/blob/master/src/emu/video/generic.cpp), [MAME graphics decoder](https://github.com/mamedev/mame/blob/master/src/emu/drawgfx.cpp).

> Redistribution and use in source and binary forms, with or without
> modification, are permitted provided that the following conditions are met:
>
> 1. Redistributions of source code must retain the above copyright notice, this
>    list of conditions and the following disclaimer.
> 2. Redistributions in binary form must reproduce the above copyright notice,
>    this list of conditions and the following disclaimer in the documentation
>    and/or other materials provided with the distribution.
> 3. Neither the name of the copyright holder nor the names of its contributors
>    may be used to endorse or promote products derived from this software
>    without specific prior written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS “AS IS”
> AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
> IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
> ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
> LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
> CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
> SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
> INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
> CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
> ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
> POSSIBILITY OF SUCH DAMAGE.
