<p align="center">
  <img src="assets/projectreddoor-banner.jpg" alt="ProjectRedDoor — Elevator Action Returns Recomp" width="100%">
</p>

# ProjectRedDoor — Elevator Action Returns Recomp (Taito F3)

**ProjectRedDoor** is a native PC / handheld recompilation of **Elevator Action Returns** (Taito F3, 1994): the game's
own program, decompiled to C by [Taitof3Decomp](https://github.com/DanimanX/Taitof3Decomp), runs as host code on top of a
Musashi 68EC020 interpreter that stays in place as the reference and the safety net. The machine, video, sound and
packaging layers come from [ReplicantGaiden](https://github.com/DanimanX/ReplicantGaiden) (Darius Gaiden).

Follow development and release news on X: **[@DanimanX](https://x.com/DanimanX)**.

<p align="center">
  <img src="assets/projectreddoor-demo.gif" alt="ProjectRedDoor running: the attract montage, the title, character select, the stage map, the mission 1 briefing and the first frames of the stage" width="480">
</p>
<p align="center"><sub>Attract sequence and the opening of mission 1 — intro montage, title, character select, stage map,
briefing, helicopter fly-in and the first frames of the stage. Recorded from the Linux build.</sub></p>

> **You must own an original copy of the game.** ProjectRedDoor does not include *Elevator Action Returns*: supply your
> own `elvactr.zip` (from your own board or a legally obtained dump). The recompiled routines are derived from that
> game's program; do not redistribute them or the ROM. The program prints this notice at start-up.

**Status: 0.1.0 — first release.** The game boots through the board's own self-test and runs; the recompiled routines
cover the whole translated program, admitted routine by routine by differential testing against the interpreter
(see [Recompiled code](#recompiled-code) and [Verification](#verification)).

## What works in 0.1.0

- **Recompiled game code.** 1540 translated routines are hooked (1507 plain functions + 33 segments), covering 1540 of
  the 1597 function addresses of the decompiled program. A routine runs as native C only after `--native-verify` matched
  it against the interpreter; the verified subset is `src/native/native_profile.tsv`. Anything else — undecompiled paths,
  routines that differ, routines whose continuation cannot be reconstructed — rolls back its RAM writes and runs in the
  interpreter. `--interpreter` runs everything interpreted; `--native-verify` diffs every call.
- **Machine.** Musashi 68EC020, the F3 memory map, IRQ2/IRQ3 timing, 93C46 EEPROM (MAME-compatible `eeprom.nv`) and the
  watchdog reset the game relies on at first boot.
- **Video.** C port of MAME's Taito F3 renderer with this game's configuration: `extend 1` (four 64×32 playfields of
  `0x2000` bytes), 320×232 from line 24, sprite lag 2, line RAM effects and alpha blending. The playfield layout is an
  input to the renderer, so the eight-map layout other F3 games use still works.
- **Sound.** Taito EN board — 68000 sound CPU, ES5505, ES5510 reverb, MB87078 — ported from MAME, 48 kHz output, with an
  adjustable audio boost (default +18 dB, `boost_db` in `settings.ini`) and a soft limiter. The board's own mix is quiet
  (peaks around -21 dBFS).
- **Host.** SDL3 window, keyboard and gamepad, in-game settings menu, `settings.ini`. Internal resolution 1x–4x
  (geometry is re-rasterised, not upscaled), 4:3 / integer / stretch aspect, nearest / bilinear filtering. An SDL2 build
  (`projectreddoor-sdl2`, PortMaster zip) for handhelds whose firmware has no SDL3 video driver.

## Running

You need your own legally dumped MAME `elvactr.zip` (files are matched by CRC32, so renamed files are fine).

```sh
./projectreddoor path/to/elvactr.zip     # or put elvactr.zip next to the binary / in roms/, or set rom= in settings.ini
```

The first boot with an empty `eeprom.nv` runs the board's RAM test and settings rebuild; like the arcade board (and
MAME), the watchdog can restart the machine once while the EEPROM is initialised.

| Input | Keyboard | Gamepad |
|---|---|---|
| Move | Arrow keys | D-pad / left stick |
| Buttons 1–4 | Z X C V | A B X Y |
| Coin | 5 | Back (inserted on release, so Select+Start never adds a coin) |
| Start | 1 (P1), 2 (P2) | Start |
| Service / test | F1 / F2 | — |
| Menu | Esc or Tab | **Select + Start** (Guide also works). In the menu: D-pad to move/change, A to select, B to close |
| Pause / fullscreen | P / F11 | — |

`settings.ini` keys: `rom`, `window_scale`, `render_scale` (1–4), `aspect` (0 = 4:3, 1 = integer, 2 = stretch),
`linear`, `show_fps`, `fullscreen`, `volume`, `boost_db`, `renderer`.

Headless mode (used by the tests below):
`projectreddoor elvactr.zip --headless FRAMES out.ppm [SCALE] [--wav out.wav] [--press KEY:FROM-TO ...]`.

## Recompiled code

The native table is generated at configure time from `elvactr/tests/fn_auto.inc`, the decomp's own registry of accepted
routines. Each entry is either a plain function (returns through the stack) or a segment (resumes at the entry PC in
`r->pc` and reports its exit PC there). At run time the machine decides the continuation per call, and refuses to guess:
a translation that neither modelled its RTS nor reported an exit PC is rolled back and interpreted.

The verified subset ships in `src/native/native_profile.tsv` (address, `clean`/`dirty`, measured cycle cost — no ROM
content) and is embedded at build time, so the first run already uses it. `--native-report` prints per-routine call
counters and the share of emulated cycles that ran as recompiled code: **22.4 %** over 3000 attract-mode frames with the
shipped profile (`native: 1540 hooks, 2269311 calls, 7 bailouts, recompiled code ran 22.4 % of all emulated cycles`).

**Known consequence of cycle accounting.** Each native call charges its measured average cost to the emulated clock so
the machine keeps the arcade's pacing. Averages are not exact, and the error accumulates while the ROM spins in its
boot self-test: with the shipped profile the game reaches the end of its start-up sequence about **322 emulated frames
later** than the pure interpreter (frame counter word at 0x400142: 414 vs 736 at frame 2500, 3914 vs 4236 at frame 6000
— a constant offset after boot). Hooking only the frame service `0x000FE0` reproduces a 28-frame shift by itself at
frame 1800. Comparing native frame N with interpreted frame N+322 does **not** give a byte-identical state, so the
native path is close to, but not proven equal to, the interpreter over long runs; frame-exact comparison with MAME is
open (see [Verification](#verification)).

## Verification

`--native-verify` runs each hooked call twice: natively (with hardware writes recorded instead of issued, except the
memory the game reads back inside the same routine) and then in the interpreter on the restored state. Registers, all
eight RAM regions, the sound mailbox, the video control words and the MMIO write stream are compared.

```sh
# one pass with scripted input, writing a per-routine profile
./projectreddoor elvactr.zip --native-verify --native-profile-out p.tsv --headless 8000 out.ppm \
    $(python3 tools/gen_inputs.py 1 8000)
python3 tools/merge_profiles.py src/native/native_profile.tsv p*.tsv
```

The shipped profile is the merge of eight such passes. `docs/NATIVE_TABLE.md` lists the reasons a routine can stay
interpreted, including the sound routines that deliberately store the DPRAM ring index twice.

`tools/bisect_native.py` finds which recompiled routine makes a given frame differ from the interpreter: it renders the
frame with `--interpreter`, then bisects the clean entries with `--native-only` until one address reproduces the
difference. It is how the cycle-accounting effect above was traced to `0x000FE0`.

Frame-exact comparison against MAME for this game is **not done**. The renderer's raster path was validated on
ReplicantGaiden (pixel-identical frames of Darius Gaiden); for this game the check so far is that the attract sequence,
the character-select panel and gameplay render with the `extend = 1` layout, and that the interpreter-only build is
deterministic and identical across configurations. `tools/video_dump.lua` and `tools/video_cmp.py` are the harness for
doing it properly.

## Building

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

SDL3 is used from the system if present, otherwise downloaded and linked statically (`-DRD_FETCH_SDL=OFF` forbids that).
Linux dependencies for static SDL3: the usual X11/Wayland/ALSA/Pulse development packages (exact list in
`.github/workflows/build.yml`).

The build needs the `external/Taitof3Decomp` submodule (fetched automatically by CMake; `git clone --recursive` also
works) and Python 3 for the table generator. `-DRD_NATIVE=OFF` builds the interpreter-only fallback without them.

## Platforms

GitHub Actions builds the same four targets the project started with:

| Target | Runner | Package |
|---|---|---|
| `linux-x86_64` | `ubuntu-24.04` | `tar.gz` |
| `linux-arm64` | `ubuntu-24.04-arm`, plus the SDL2 handheld build and the PortMaster zip | `tar.gz` + `PortMaster zip` |
| `windows-x64` | `windows-latest`, MSYS2/MinGW-w64 | `zip` (static runtime, CI rejects non-system DLL imports) |
| `macos-universal` | `macos-15`, arm64 + x86_64 | `zip` |

A version tag creates a GitHub release with the four packages. The PortMaster binary is built in an `ubuntu:18.04`
container so it needs only glibc 2.17 and the firmware's SDL2 ≥ 2.0.12.

**Tested here:** Linux x86-64 (build, tests, headless runs, verification passes) — nothing else yet. macOS, Windows and
the handhelds build and pass their tests in CI but have not been played on this project's behalf.

## Limitations

- Native coverage is partial by design: only routines that matched the interpreter run as native C; the rest are
  interpreted (see `docs/NATIVE_TABLE.md` for the classes and the counts). With the shipped profile 562 of 1540 entries
  are hooked, covering 22.4 % of emulated cycles in attract mode.
- **The stage does not play out yet.** After the mission briefing the game shows the playfield for a few frames and then
  drops to the "YOU LOST IN THE ELEVATOR" continue prompt (or straight to the score table in attract mode). It happens
  with `--interpreter` too, so it is a machine-level defect — most likely the mission timer or the start-up state — not a
  recompilation mismatch. The demo GIF above stops at that point for this reason. This is the first thing to fix.
- Per-call cycle costs are averages, so the boot self-test finishes ~322 emulated frames later than under the
  interpreter and the attract timeline is offset accordingly; state beyond that offset is close to, but not proven
  identical to, the interpreter (see [Recompiled code](#recompiled-code)).
- No frame-exact MAME comparison for this game yet, and no handheld testing on real devices.
- The menu is a minimal built-in one: no key rebinding, save states, CRT/xBRZ filters or HD asset packs.
- Only the World set (`elvactr`, Ver 2.2O) is supported; the Japanese (`elvactrj`) and US (`elvact2u`) program ROMs are
  different programs and are not accepted.
- No timing compensation: the machine paces itself at 58.94 Hz from the host clock.

## Bring your own data

No ROMs and no ROM-derived code are included. You must supply your own legally dumped MAME `elvactr.zip`.

*"Elevator Action Returns"* and *"Taito F3"* are trademarks of Taito Corporation. This project is independent and not
affiliated with Taito.

## Contact

News, test reports and questions: **[@DanimanX on X](https://x.com/DanimanX)** or
[GitHub issues](https://github.com/DanimanX/ProjectRedDoor/issues).

## Licence

[MIT](LICENSE) for ProjectRedDoor's own code. Third-party components keep their own licences (MAME: BSD-3-Clause,
Musashi: MIT, SDL: zlib) — see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

## Development

```
docs/PLAN.md           architecture, targets, phases, decisions
docs/NATIVE_TABLE.md   how the native table is generated and verified, and why routines stay interpreted
docs/VIDEO.md          the F3 renderer and this game's f3_config
docs/SOUND.md          the Taito EN sound board
docs/PORTS.md          handhelds, renderer selection, PortMaster packaging
```

Diagnostics: `--interpreter`, `--native-verify`, `--native-report`, `--native-profile FILE`, `--native-profile-out FILE`,
`--native-only A,B`, `--native-skip A,B`; environment: `RD_SPRLAG`, `RD_RENDERER`, `RD_NATIVE_TRACE`.
