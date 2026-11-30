# ProjectRedDoor — Elevator Action Returns Recomp (Taito F3) — Plan

![banner](../assets/projectreddoor-banner.jpg)

## What we start from

| Source | What it gives us |
|---|---|
| [Taitof3Decomp](https://github.com/DanimanX/Taitof3Decomp) `elvactr/` | **1597/1597 functions** of the Elevator Action Returns maincpu in C (`elvactr/src`, 1540 `.c` files, all compile with gcc), accepted bit-exact against MAME RAM captures. Register-level ABI: `int Ea_XXXXXX(const f3mem_t*, f3regs_t*)`, the 68k stack kept in emulated RAM, `elvactr/tests/fn_auto.inc` = ROM address → C function + capture mask. |
| Taitof3Decomp `src/common` | Shared `f3mem.h` / `f3regs.h` (the decomp's memory and register contracts) and the 93C46 helpers. |
| ReplicantGaiden | The host/machine/packaging layer this project is built on: F3 machine, MAME-derived video and sound, SDL3 host with an in-game menu, CI matrix and PortMaster packaging. |

> [!WARNING]
> The decomp is "100 % verified" against captures, but the code still contains `return -1` bail-outs on paths the
> captures never reached (in elvactr, 257 of the 1540 files contain them). They are **not resumable** (side effects
> already done, no PC set), and 33 routines are *segments* that stop at a TRAP, a tail jump or an RTE rather than at an
> RTS. Both cases drive the architecture below.

## Architecture: recompiled code with the interpreter as safety net

```mermaid
flowchart TD
    ROM["elvactr.zip (BYOD)"] --> LOAD["romset loader: maincpu, audiocpu, gfx, ensoniq samples"]
    LOAD --> CORE
    subgraph CORE["Main CPU executive"]
      MUS["Musashi 68EC020 (MIT) - backbone, IRQ2/3, TRAPs, stacks"]
      HOOK["entry-PC hook table (1540 entries from fn_auto.inc)"]
      NAT["Native C from Taitof3Decomp/elvactr"]
      JRN["write journal + trial restore"]
      MUS -->|"PC hits a translated entry"| HOOK --> NAT
      NAT -->|"return 0 and a known continuation"| MUS
      NAT -->|"return -1, or no continuation"| JRN --> MUS
    end
    CORE --> MEM["F3 memory map: WRAM, palette, sprite, PF/text/line RAM, EEPROM 93C46, inputs"]
    MEM --> VID["F3 video (port of MAME taito_f3_v, BSD-3) - tilemaps, sprites, line RAM, alpha"]
    MEM --> SND["Taito EN sound: 68000 (Musashi ctx 2) + ES5505 + ES5510 ESP + MB87078"]
    VID --> REN["SDL3 renderer (CPU raster, GPU blit) / SDL2 for handhelds"]
    HOST["Host: window, input, menu, settings.ini"] --> CORE
```

- **Correctness first**: every native call runs inside a write journal. On `-1`, the RAM writes are rolled back and the
  interpreter runs that call instead, so a translation that reaches an untranslated path costs speed, never state.
- **Continuation rule**: a translation resumes either through the stack (RTS leaves `A7 = entry SP + 4`) or at the exit
  PC it reports in `r->pc` (tail jumps, TRAP yields, RTE handlers). A translation that does neither is reverted to the
  interpreter, because its next PC cannot be recovered from the register file alone.
- **Profiles**: `--native-verify` runs every hooked call natively *and* in the interpreter and diffs registers, RAM
  (work, palette, sprite, playfield, text, char, line, pivot RAM) and the MMIO write stream. The merged result is
  `src/native/native_profile.tsv`: clean routines run as native C with their measured cycle cost, dirty ones stay
  interpreted. Verification is what admits a routine, not the decomp's own acceptance.

## Targets

| Package | Arch | OS | Renderer | Toolchain |
|---|---|---|---|---|
| Desktop | x86_64, arm64 | Linux | SDL3 (Vulkan/GLES/software) | gcc/clang, tar.gz |
| Desktop | arm64 + x86_64 universal | macOS | SDL3 (SDL_GPU → Metal) | clang, zip |
| Desktop | x64 | Windows | SDL3 (D3D12/Vulkan) | MinGW-w64, zip |
| PortMaster | aarch64 | Linux handhelds | firmware SDL2 (GLES2) | ubuntu:18.04 container, glibc 2.17 |

Single CMake project; GitHub Actions builds all four and packages a release on a version tag.

## Phases

| # | Phase | Status |
|---|---|---|
| 1 | Repo scaffold: CMake, licence, decomp submodule, CI matrix | **Done** |
| 2 | Machine retargeted to elvactr: ROM set matched by CRC32, machine and sound board unchanged | **Done** — boots through the ROM's own RAM test, settings rebuild and EEPROM check |
| 3 | Native table for elvactr (one entry per translated routine, FN/SEG kinds) | **Done** — 1540 entries, 1540/1597 function addresses |
| 4 | Differential verification + profile | **Done** — `--native-verify`, profile merged from scripted play; dirty routines stay interpreted |
| 5 | Video: MAME's `f3_config` for this game (extend 1, 232 lines, sprite lag 2) | **Done** — 64×32 playfields, four maps, alternate-tilemap select disabled |
| 6 | Host UI: built-in SDL menu, settings.ini, keyboard + gamepad | **Partial** — resolution, aspect, filter, volume, audio boost, FPS; no rebinding or save states |
| 7 | Pixel-exact video comparison against MAME for this game | **Not started** — the renderer is the Darius Gaiden port plus the extend path; no elvactr reference dumps yet |
| 8 | Handheld (PortMaster) testing on real devices | **Not started** — built by CI, untested on hardware |

## Decisions

1. **Recompilation, not emulation**: the game's own code, decompiled to C, runs natively; Musashi stays as the
   safety net and as the reference for verification. `-DRD_NATIVE=OFF` builds an interpreter-only binary.
2. **Distribution ships no ROM and no ROM-derived code**: no program/graphics data and no generated table.
   `src/native/native_profile.tsv` holds registered addresses, status and cycle counts only — no ROM content.
3. **Decomp link**: git submodule `external/Taitof3Decomp`; the table is generated at configure time from
   `elvactr/tests/fn_auto.inc`, so a decomp update is a submodule bump, not a code change.
4. **"Enhanced pixels"** = re-rasterising geometry at 1x–4x, not AI-upscaled art packs.
