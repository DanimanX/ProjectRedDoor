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
  <img src="assets/projectreddoor-demo.gif" alt="ProjectRedDoor 0.4.0 running with the 16:9 bezel: the mission 1 briefing and fly-in, the stage with the live agent panel, a bomb, the tabbed menu and the stage again with scanlines" width="852">
</p>
<p align="center"><sub>0.4.0 with the 16:9 bezel — mission 1 briefing and helicopter fly-in, the stage with the live
controls and agent panel, a bomb, the tabbed menu (Video, Audio, Bezel, System) and the stage again with CRT scanlines
switched on. Recorded from the Linux build's own window output (recompiled code, scripted input).</sub></p>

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

The first boot without an existing `eeprom.nv` (or with an empty one) runs the board's RAM test and settings rebuild:
the ROM briefly shows `EEPROM ERROR` while formatting the blank 93C46 and can restart on the watchdog before entering
attract mode (around 35–40 seconds on the first run; once it finishes and exits cleanly, `eeprom.nv` is saved and
subsequent boots go straight to the game). Do not close the window during that first `EEPROM ERROR` screen, or the
uninitialized `0xFF` image will be written to `eeprom.nv`.

| Input | Keyboard | Gamepad |
|---|---|---|
| Move | Arrow keys | D-pad / left stick |
| Buttons 1–4 | Z X C V | A B X Y |
| Coin | 5 | Back (inserted on release, so Select+Start never adds a coin) |
| Start | 1 (P1), 2 (P2) | Start |
| Service / test | F1 / F2 | — |
| Menu | Esc or Tab; Q / E (or PgUp / PgDn) change tab | **Select + Start** (Guide also works). In the menu: D-pad to move/change, L1 / R1 change tab, A to select, B to close |
| Pause / fullscreen | P / F11 | — |

`settings.ini` keys: `rom`, `window_scale`, `render_scale` (1–4), `aspect` (0 = 4:3, 1 = integer, 2 = stretch),
`linear`, `show_fps`, `fullscreen`, `volume`, `boost_db`, `audio_remaster`, `hd_textures`, `bezel`, `bezel_controls`,
`bezel_hud`, `scanlines` (0 = off, 1 = subtle, 2 = strong), `renderer`.

### Audio, video and bezel options (0.4.0)

The menu has four tabs — **Video**, **Audio**, **Bezel**, **System** — and every option switches live.

- **Audio remaster** (`audio_remaster`, on by default). A DSP chain on the Taito EN output: DC blocker, 3-band EQ,
  high-frequency exciter, bass-safe mid/side widener, a short stereo plate reverb, and a soft-knee compressor into the
  soft limiter. *Original* bypasses the chain (boost, volume and limiter only) with a 20 ms crossfade, so switching does
  not click. `--wav` output is always the raw board mix.
- **HD textures** (`hd_textures`, off by default). The frame is rendered at native 320×232 and upscaled 2x–4x by a
  multi-threaded edge-directed (xBR-style) filter; the scale is `render_scale`, at least 2x. With it off,
  `render_scale` re-rasterises the geometry as before.
- **CRT scanlines** (`scanlines`): off, subtle or strong, one dark band per source line. Works with or without the bezel.
- **16:9 bezel** (`bezel`, on by default). On an output of aspect 1.48 or wider the 4:3 picture takes ~94 % of the
  height and the side panels show:
  - *left:* the live P1 stick and buttons (`bezel_controls`), agent 1P, an animated elevator shaft;
  - *right:* the credit counter, agent 2P, the red door.

  Each agent panel (`bezel_hud`) shows the chosen character, lives, bombs, the life bar and the score, read every
  frame from the game's Work RAM — the same values as the game's own HUD. On a 4:3 output (most handhelds) the bezel
  draws nothing and `aspect` applies. With the bezel on, a new window opens at 16:9.

The RAM addresses behind the agent panels are listed in `src/host/telemetry.h`; each one was found by diffing RAM dumps
of scripted runs and checked against the HUD in the rendered frames. Game state that was not checked that way (mission
number, doors left, special weapons) is not displayed.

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

## Tested devices

The arcade runs at `58.94 FPS` (100 % speed). The numbers below come from the `[..s] fps ...` lines the port writes to
`log.txt` every 10 s: emulation fps, frames actually shown per second, and per-phase milliseconds (emulation, render,
texture upload, present). "Emulation" is the game speed; "shown" is how many new frames reach the screen.

### Real hardware (release 0.1.0, PortMaster package)

| Device | CPU / GPU | Video driver, renderer | OS / session | Tested performance |
|---|---|---|---|---|
| **Anbernic RG34XX** | Allwinner H700 (4× Cortex-A53, 1.5 GHz) / ARM Mali-G31 MP2 | SDL 2, firmware `libSDL2`: video driver `mali`, `opengles2`, window 720×480; audio `alsa` (PulseAudio on PipeWire 1.4.6) | **Knulli** (Batocera 42, kernel 4.9.170), launched from the Ports menu and from a shell | **x1: 58.9–59.0 frames/s shown at 59.0 emulation fps** — full speed. Emulation 10.3–10.7 ms avg / 14.5–15.9 ms max, render 8.1–10.3 ms avg / 17.2 ms max, upload 1.1–1.4 ms, present 0.2–0.3 ms avg. Audio queue steady at 64–92 ms, 0 drops / 0 underruns after start-up. **x3: 14.1–15.7 frames/s shown** (render 58–66 ms avg, up to 104 ms): the CPU rasteriser is the limit, not the GPU. |

Release install and verification: the `ProjectRedDoor-0.1.0-portmaster.zip` asset was downloaded on the console itself and
its SHA-256 checked against the GitHub release digest (`5aa16c53…be82e`, match), then unpacked into
`/userdata/roms/ports/` next to an `elvactr.zip`. The launcher (`ProjectRedDoor.sh`) starts the game on the panel.

Details worth knowing on this hardware:

| Measurement (RG34XX, x1) | Result |
|---|---|
| 3000 headless frames, recompiled code | 26 s |
| 3000 headless frames, `--interpreter` | 25 s |
| Port while EmulationStation is still drawing | 35.6 frames/s shown, `present` 26.0 ms avg |
| Port with EmulationStation stopped or paused | 58.9 frames/s shown, `present` 0.2–0.3 ms avg |
| Same console, ReplicantGaiden at x3 (for comparison) | 11.6–12.5 frames/s shown, render 74.7–79.5 ms |
| 0.2.1, service menu → coin → start → stage (on screen) | 57.6–58.5 frames/s shown at 59.0 emulation fps, emulation 15.9 ms avg / 27.9 ms max, render 11.9–12.1 ms, upload 1.1 ms, present 0.2–0.3 ms, 1 bail in 22.8 M calls; 190 s of continuous stage, no reboot, no unmapped reads |

EmulationStation keeps the GPU and competes with the port's `present`: with it still drawing, `present` costs 26 ms and
a third of the frames never reach the screen. With it stopped (`/etc/init.d/S31emulationstation stop`) or paused
(`SIGSTOP`), `present` drops to 0.2–0.3 ms. Whether ES steps aside on its own when a port is started from its menu was
**not** measured here — the runs above started the port by hand.

**Audio over SSH.** A port started from a shell on this firmware needs `XDG_RUNTIME_DIR=/var/run` in the environment
(EmulationStation exports it); without it ALSA reports `Host is down` and the port runs silent. This is the launcher
environment, not the port: the same happens with ReplicantGaiden's binary on the same console.

### Not tested yet

- **Other handhelds and firmwares** (Powkiddy RGB30/ArkOS, TrimUI Smart Pro/spruce, ROCKNIX, muOS, …). ReplicantGaiden's
  numbers for those devices are in its README; the host layer is the same, but nothing here has been verified on them.
- **macOS and real Windows hardware**: both build and pass their tests in CI only.
- **A frame-exact comparison against MAME on any device** (see [Verification](#verification)).

## Limitations

- Native coverage is partial by design: only routines that matched the interpreter run as native C; the rest are
  interpreted (see `docs/NATIVE_TABLE.md` for the classes and the counts). With the shipped profile 562 of 1540 entries
  are hooked, covering 22.4 % of emulated cycles in attract mode.
- **FIXED in 0.2.0: the stage no longer ends on entry.** The object gate `0x0BF4B6` ran as recompiled code and,
  as a native call, rejected the player object: the actor was installed with the "delayed" handler `0x0BE43C` instead
  of `0x0BE400`, its one-frame countdown expired and the game jumped to `INSERT COIN TO CONTINUE` with a 20 s timer.
  `0x0BF4B6` is now forced to the interpreter (`dirty` in `src/native/native_profile.tsv`); the stage plays, the player
  walks and shoots, and both of the scripts below survive it:
  `--press 5:4300-4306 --press 1:6300-6308` and `--press 5:3400-3406 --press 1:5060-5068`.
  The reason it escaped verification for so long is recorded below, because the lesson is about the method.
- **A routine that matches on every compared call can still be wrong.** `--native-verify` only compares the calls that
  ran natively, and it counted a `return -1` as "nothing to compare" instead of a rejection. `0x0BF4B6` was reached
  four times in a whole run and was never sampled in the frame that mattered, so it looked clean. The verifier and
  `tools/merge_profiles.py` now mark as `dirty` any routine whose translation bails on more than 2 % of its calls
  (and the profile files carry `calls`/`bails` so the merge can apply the rule).
- **FIXED in 0.2.1: the reboot during play.** The map probe `0x0BD516` ran as recompiled code and, on one particular
  position, returned a continuation that sent the CPU to `0x00070010`, a data address inside the program ROM. Every
  instruction from there raised an exception, the address-error handler pushed another frame, and the stack walked
  down over `0x401EF0`-`0x401F06` — the game's mode and event flags. The result was the reboot to the attract
  sequence. The probe runs in the interpreter now; the stage plays for minutes with movement and fire, four runs out
  of four, no reset.
- **The board's start-up settings check never passes.** The check at `0x006354` compares the rebuilt settings block with
  the 93C46 and resets the board when a rewritten word does not read back, so boot loops on the watchdog 5-6 times
  (frames ~322-1939, all at `pc=01016E`) before the game proceeds — including with an `eeprom.nv` from a previous
  converged boot. The settings block itself ends up self-consistent (both checksums in `0x4001F0` sum to zero), so this
  is most likely the 93C46 ready/read-back timing in `src/machine/eeprom93c46.c` rather than the settings data. Open.
- Per-call cycle costs are averages, so the boot self-test finishes ~322 emulated frames later than under the
  interpreter and the attract timeline is offset accordingly; state beyond that offset is close to, but not proven
  identical to, the interpreter (see [Recompiled code](#recompiled-code)).
- No frame-exact MAME comparison for this game yet, and no handheld testing on real devices.
- No key rebinding, save states or HD asset packs. The HD option is a real-time upscale filter, not redrawn art.
- The bezel's agent panels cover lives, life, bombs, score and credits only (see above).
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

Debug aids used to chase the stage bug below (all off unless the variable is set):

| Variable / flag | Effect |
|---|---|
| `--movie DIR[:STEP]` | Dump the rendered frame every STEP-th frames as PPM (the README GIF is made this way). |
| `--press i<N>:A-B`, `--press j<N>:A-B` | Hold raw IN.0 / IN.1 bit N over a frame range (`c`/`v` also reach buttons 3/4). |
| `RD_RAMDUMP=prefix` | Write Work RAM after every frame, `prefix_00000.bin` … |
| `--bezel-preview out.bmp [--with-menu]` | Draw the bezel with sample values on a software renderer and save it (no ROM needed). |
| `RD_GAME_SHOT=out.bmp[:SECONDS]` | Save the window's output, bezel included, after SECONDS (default 10) and quit. |
| `RD_REC=DIR:FROM:TO[:EVERY]` | Save every EVERY-th presented frame (default 4) between FROM and TO seconds as `DIR/r00000.bmp` …, then quit (the README GIF is made this way). |
| `RD_KEYS=SEC:key,...` | Press host keys at wall-clock seconds (`esc q e up down left right enter`), to drive the menu in a recording. |
| `RD_WATCH=start-end` | Log every write in a RAM range with the writing PC and frame. |
| `RD_WATCH_RD=start-end` | Log every read in a RAM range with the reading PC. |
| `RD_TRACE_RESET=1` | Log watchdog kicks and any watchdog reset. |
| `RD_PRESS` in `f3run` | Replay the same scripted input in the interpreter-only tool. |
