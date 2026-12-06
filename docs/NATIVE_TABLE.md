# Native entry table

With `RD_NATIVE` enabled, `cmake/native.cmake` runs `tools/gen_native_table.py` at configure time. The generator reads
`elvactr/tests/fn_auto.inc` from the Taitof3Decomp checkout and writes `generated/rd_native_table.c` inside the CMake
build directory. The `rdnative` static library builds that table plus every routine in `elvactr/src`. The host supplies
the memory shim (`src/native/f3mem_shim.c`) in place of the decomp's `src/common/f3mem.c`.

`rd_native_table.h` is the contract: the library exports the address-sorted `rd_native_table[]` and `rd_native_count`.
Each entry has a unique ROM byte address, a kind, a function with the ABI `int fn(const f3mem_t *m, f3regs_t *r)` and a
display name. Masks for per-register comparison are not used yet: every accepted routine is compared on RAM, registers
and MMIO by `--native-verify`, which is stricter than a per-capture mask.

| Kind | Entries | How the runtime continues after the call |
| --- | ---: | --- |
| `RD_KIND_FN` | 1507 | Plain routine. The return PC is the longword at the entry SP and the translation leaves `A7 = entry SP + 4` (RTS). |
| `RD_KIND_SEG` | 33 | Segment: the routine resumes at the entry PC carried in `r->pc` and reports its exit PC there (a TRAP body, a loop back into the kernel, an RTE, or the popped return address). |
| **Total** | **1540** | Covers 1540 of the 1597 function addresses in `elvactr/work/functions.tsv` (minus `not_code.tsv`). |

## Continuation is decided per call, not per kind

The table's kind is documentation and reporting. At run time the machine uses what the translation actually produced:

1. `r->pc != entry` → the translation named its exit PC; continue there (and store SR, which RTE handlers change).
2. else `A7 == entry SP + 4` → the translation modelled its RTS; continue at the popped PC.
3. else → no known continuation. Roll back the RAM writes and let the interpreter run the call.

Rule 3 exists because some IRQ prologues fall through to an address that only exists in the ROM's own control flow;
running them natively and guessing "continue at the next instruction" corrupts the CPU state, as an early build did
(`PC = 0x3` after the first frame). The register-only captures in `elvactr/tests/` cannot record that PC, so the runtime
refuses to guess.

## Entry sources

- `elvactr/tests/fn_auto.inc` rows: `{ "Ea 0xADDR ...", "elvactr/work/ram/fn_ADDR", Ea_ADDR, ALLREGS|SEGREGS }`.
  The generator maps `ALLREGS` → `RD_KIND_FN`, `SEGREGS` → `RD_KIND_SEG`, rejects odd addresses, addresses above the
  2 MiB program ROM, unknown masks, duplicate captures with different kinds, and any symbol that does not match the
  address. A decomp change that breaks one of those assumptions fails the build instead of shipping a wrong table.

## Memory shim symbols

The decompiled routines call `rd8/rd16/rd32`, `wr8/wr16/wr32`, `f3_ptr`, `f3_eeprom_advance`, `f3_eeprom_do` and
`f3_set_mmio_ports` from `f3mem.h`. The shim forwards all of them to the machine bus, so the routines observe real WRAM,
video RAM, DPRAM and I/O ports, and their writes are journalled for rollback.

One subtlety: elvactr's settings routine (`0x006354`, `0x006614`) bit-bangs the 93C46 itself and keeps a private
`f3_eeprom_t`. It only uses that copy when `m->eeprom == NULL`, so the shim always supplies a device and every pin write
lands on the emulated board. A translation that models the chip twice would double-advance the ready line and turn a
passing settings check into a failing one.

## Verification mode

`--native-verify` runs each hooked call twice:

1. natively, with MMIO writes recorded instead of issued, but with the two memory-mapped regions the game reads back
   (sound DPRAM at `0xC00000`, video control at `0x660000`) and the EEPROM pin port (`0x4A0013`) applied, so branches
   inside the trial see what the routine just wrote;
2. then the interpreter, on the restored state.

Registers, the eight RAM regions and the two MMIO write streams are diffed; the EEPROM device state and the two
read-back regions are restored between the two runs. `--native-profile-out FILE` writes the per-routine result:

```
# addr   status  avg_cycles  verified  mismatches  name
000402  clean   721         197       0           Ea 0x000402 auto
```

`tools/merge_profiles.py` merges several runs (dirty is sticky, cycles are call-weighted) into
`src/native/native_profile.tsv`, which the binary embeds at build time with `tools/embed_profile.py`. A profile entry
means "this routine matched on the recorded runs": everything else stays in the interpreter. `--native-profile FILE`
loads one from disk instead, `--native-report` prints per-routine call counters, and `--native-only/--native-skip`
restrict which entries are hooked (debugging aids).

## Known reasons a routine is dirty

- **Sound command routines**: the decomp writes the DPRAM ring index twice, once at `0xC00480` and once at `0xC00482`,
  because the real 8-bit mailbox drops `A1`. The machine bus does not mirror the write, so the write streams differ even
  though the game behaves the same. These routines are left interpreted.
- **Private EEPROM model**: `0x006614` rebuilds the settings block and re-reads it through its own device instance, which
  advances its own ready timer; the interpreter charges the same loops to the board clock instead. Still interpreted.
- **Undecompiled paths**: a call that returns `-1` is rolled back and interpreted, and is counted as `bail`, not as a
  mismatch.

## Cycle accounting and the boot-timeline offset

`--native-verify` measures, per routine, the emulated cycles the interpreter spends in that call, and the merged profile
charges that average back to the emulated clock on every native call (`m68k_modify_timeslice`). This is what keeps the
machine at the arcade's pacing when the recompiled code runs faster than the 16 MHz 020 would.

Averages are still averages. While the ROM spins in its boot self-test the error accumulates, and with the shipped
profile the game reaches the end of its start-up sequence about 322 emulated frames after the pure interpreter does
(the frame counter word at `0x400142` is the measurement: 414 vs 736 at frame 2500, a constant offset from then on).
Hooking the frame service `0x000FE0` alone already produces a 28-frame shift, which is how `tools/bisect_native.py`
localised it.

Consequences worth knowing:

- The attract-mode timeline is offset with respect to the interpreter, so a frame-by-frame image comparison needs the
  offset taken into account, and comparing native frame N with interpreted frame N+322 does not produce a byte-identical
  state.
- Charging nothing (`--native-profile` with an empty file) makes the emulated machine run faster than real time, which
  shifts the timeline far more; that mode is only useful for speed measurements.
- `avg_cycles` is taken from the verify runs, so a routine that is rare during verification but common later gets a
  weakly supported cost. Re-measuring with longer, more varied input is the way to tighten it.

## Sampling

Verify mode compares the first 300 calls of a routine and then 1 in 256. `RD_VERIFY_RATE=N` changes that to 1 in N,
`RD_VERIFY_FROM=FRAME` compares every call from a frame on and `RD_VERIFY_ALL=1` compares every call (both very slow).
A verify call the interpreter never returns from (`VERIFY TIMEOUT`) and a routine that was called but never compared
both count as not verified. The shipped profile only ever shrinks: a routine that was dirty in any run stays out.

## Why a "clean" routine can still be wrong

The gate `0x0BF4B6` was in the shipped profile as clean: every call that ran natively matched the interpreter
exactly (checked with `RD_VERIFY_ALL`, zero mismatches). It still broke the game, and the reason is the
admission rule itself:

- `--native-verify` compares only the calls that ran natively. A call that returns `-1` was counted as
  "nothing to compare" and skipped, so a routine that bails is verified on a handful of samples at best.
- `0x0BF4B6` is the object gate: it is reached four times in a whole thousand frames, always with a different
  object state. The one call that mattered — the player object at the moment the stage installs it — was never
  compared, and running it natively made the gate reject the object, which installed the "delayed" handler
  `0x0BE43C` instead of `0x0BE400`. Its one-frame countdown then expired and the game jumped to the continue
  prompt.

Two changes follow from that:

1. `f3_native_profile_save` and `tools/merge_profiles.py` mark a routine `dirty` when its translation bails on more
   than 2 % of its calls (`BAIL_PERCENT_MAX`), and the profile files carry `calls`/`bails` columns so the merge can
   apply the same rule.
2. `0x0BF4B6` is written into `src/native/native_profile.tsv` as `dirty` on purpose. Re-verifying it does not make it
   safe: the interesting call is rare and state-dependent, so the gate runs in the interpreter until the translation
   is fixed at the source in Taitof3Decomp.

The general lesson: a per-call comparison only proves the calls it saw. For a routine whose calls are rare and
state-dependent, "clean" means "unproven", and the profile should say so.
