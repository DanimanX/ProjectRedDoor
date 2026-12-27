## ProjectRedDoor 0.4.3 — native ROM dialog and file picker

- **Interactive ROM prompt & file picker (Closes #3):** When launched interactively on desktop (e.g. from Explorer or
  a launcher) without `elvactr.zip`, ProjectRedDoor now shows a native SDL message box explaining that you must supply
  your own legally obtained ROM and offers a file picker that validates the chosen `.zip` and saves the path to
  `settings.ini`.
- **Executable-relative ROM lookup:** Searches for `elvactr.zip` and `roms/elvactr.zip` next to the executable via
  `SDL_GetBasePath()` in addition to the current working directory.
- **Unchanged CLI/automated behavior:** `--headless`, `--handheld`, `--no-dialog`, `CI`, and `RD_NO_DIALOG=1` runs keep
  the existing `stderr` message and exit code `1`.

## ProjectRedDoor 0.4.2 — Mission 2 fix and Windows Work RAM speed

- **Mission 2 loads again (PR #1):** Fixed `0x0C5778` stage clamp `cmp2` bounds (`0x0C5774`) and `0x0BD9C8` / `0x0BD9F2`
  off-map probe exits in `Taitof3Decomp`, and moved three diverging routines (`0x0C80DE`, `0x0C7A40`, `0x0CE004`) out
  of the native profile (verified across missions 1–7 and the ending).
- **Windows speed fix (Fixes #2):** Cached `RD_WTRACE` in `src/machine/f3.c` instead of calling `getenv()` on every
  Work RAM byte write (eliminating ~47 ms/frame overhead on Windows UCRT), while preserving programmatic `wtrace_on`.
- Added `RD_POKE` debug aid for `--headless` runs.

## ProjectRedDoor 0.4.1 — no more reset after dying, tighter native profile

A game could fall apart a short while into the stage (wild reads from `0x0A86A8`, emulation dropping to 25 fps) and
end in the continue prompt and a restart. The profile of recompiled routines was the cause.

- **52 routines leave the native profile** (407 → 355). They matched the interpreter in the original captures, which
  were mostly boot and attract mode, and diverge under real play. They were found with 19 scripted `--native-verify`
  games on a formatted EEPROM that include dying, the continue prompt and continuing. Recompiled code still covers
  about 67 % of the emulated cycles.
- **`0x0A4EE0` was listed as clean with zero compared calls** and blanked the attract mode once the EEPROM was
  formatted. A routine that was never compared, or whose verify call times out, is now written as `dirty`, and the
  profile loader ignores a `clean` entry with zero compared calls.
- `RD_VERIFY_RATE=N` compares 1 call in N after the first 300 (default 256) for denser verify runs.
- Taitof3Decomp submodule moved to `c4fb45a` (one elvactr change: `0x150E10` keeps D0's high word).

The test games stay in the first screen of mission 1, so later stages can still hide routines with the same problem.

## ProjectRedDoor 0.4.0 — audio remaster, HD textures, scanlines, tabbed menu and a 16:9 bezel

Host features brought over from ReplicantGaiden and adapted to Elevator Action Returns. The machine, the recompiled
code and the native profile are unchanged.

- **Audio remaster** (on by default, *Audio* tab): DC blocker, 3-band EQ, exciter, bass-safe stereo widener, plate
  reverb and a soft-knee compressor ahead of the soft limiter. *Original* keeps the previous path (boost, volume,
  limiter) and the two crossfade over 20 ms. `--wav` is still the raw board mix.
- **HD textures** (off by default, *Video* tab): native frame upscaled 2x–4x by a multi-threaded edge-directed filter.
- **CRT scanlines**: off / subtle / strong.
- **Tabbed menu**: Video, Audio, Bezel, System; Q / E or L1 / R1 change tab; fullscreen toggle and *Reset Defaults*.
- **16:9 bezel** (on by default; draws nothing on a 4:3 output): live P1 controls, an agent panel per player
  (character, lives, bombs, life bar, score), the credit counter, and two animated set pieces. The panels read the
  game's Work RAM; the addresses and how each was checked are in `src/host/telemetry.h`:
  credits `0x400090`, player blocks at `0x4077C0` (1P) and `0x40809C` (2P) with character `+0x4C`, lives `+0x4E`,
  life `+0x50` (16.16), score `+0x5C`, bombs `+0x850`.
- New `settings.ini` keys: `audio_remaster`, `hd_textures`, `bezel`, `bezel_controls`, `bezel_hud`, `scanlines`.
  With the bezel on, a new window opens at 16:9 instead of 4:3.
- Dev aids: `--bezel-preview out.bmp [--with-menu]`, `RD_GAME_SHOT=out.bmp[:SECONDS]`.

## ProjectRedDoor 0.3.2 — fix turbo/stuttering forward & backward movement (`0C273C`, `0C2750`, `0C2776`, `0C2872`, `0C2ECC`)

**Fixed at the source in Taitof3Decomp:**

- `0x0C273C`, `0x0C2750`, `0x0C2776`, `0x0C2872`, and `0x0C2ECC` (called by the `0x0BFB50` state-transition
  dispatcher while moving left/right) now update `r->sr` CCR flags on return so `beq $bfb46` sees the callee's `Z`
  flag instead of stale `SR`.
- Verified 2,870 calls with `RD_VERIFY=1 RD_VERIFY_ALL=1 RD_VERIFY_SR=1`: 0 mismatches.

## ProjectRedDoor 0.3.1 — fix continuous auto-fire on stage entry (`0x0BFF1A` and state predicates)

**Fixed at the source in Taitof3Decomp:**

- `Ea_0BFF1A` had `spl.b` inverted (`(v & 0x8000u) ? 0xFFFFu : 0x0000u` instead of `0x0000u : 0xFFFFu`), returning
  "fire held" when the fire button (`A4+0x38`) was released (`0xFFFF`).
- The `0x0BFB50` state-transition dispatcher calls predicate handlers via `jsr ([A3])` and branches directly on `Z`
  (`beq $bfb46`). `0BFF10`, `0BFF1A`, `0BFF6C`, `0BFF74`, `0BFF7E`, `0BFF86`, `0C0080` (and `0C2948`, `0C296C`,
  `0C29D8`) now update `r->sr` CCR flags on return.
- `Ea_0C29AE` now scales `D0.w` by 2 (`tst.w $36(A4,D0.w*2)`).
- Verified 11,528 calls across all 11 predicates with `RD_VERIFY=1 RD_VERIFY_ALL=1 RD_VERIFY_SR=1`: 0 mismatches.

## ProjectRedDoor 0.3.0 — root-cause CCR fix for `0x0BF4B6`, `0x0BD516` and 9 helpers

**Fixed at the source in Taitof3Decomp:** `0x0BF4B6` (object gate) and `0x0BD516` (map probe) no longer need to be
pinned `dirty` in the native profile. Both routines — along with 9 other flag-returning helpers in the shipped profile
(`0x0C20D6`, `0x0C216E`, `0x0C2904`, `0x0C2922`, `0x0C29AE`, `0x0C29C0`, `0x0C2A0C`, `0x0C5572`, `0x14EE18`) — are
called by ROM code that branches directly on the 68020 CCR flags (`bne`/`beq`/`bmi`) immediately after `bsr`/`jsr`
without a `tst`/`cmp`. The C translations left `r->sr` untouched, so callers branched on stale flags:

- `0x0BF4B6`: caller `0x0BE492` saw stale `Z=0` after `moveq #0, d0`, rejecting the player object on stage entry.
- `0x0BD516`: caller `0x0BD546` (`movem.w (a7)+,d0-d1 ; bne $bd59c`) saw stale CCR after `ext.w`/`moveq #0`, causing
  misrouted map probes and the exception-storm reboot. `Ea_0BD516` also now stores `r->d[1]` on the out-of-bounds
  `zero` exit.

**Verifier and profile updates:**

- `verify_finish()` in `src/machine/f3_native.c` now checks all 16 general registers (`D0-D7`, `A0-A7`) by default
  (previously skipped when `check_mask` was zero) and supports `RD_VERIFY_SR=1` to verify CCR flags (`N/Z/V/C`).
- All 11 fixed routines verified bit-exact across 41,872 calls in a 9200-frame Stage 1 playthrough with 0 mismatches.
- `0x0BD516` and `0x0BF4B6` are re-enabled as `clean` in `src/native/native_profile.tsv`.

## ProjectRedDoor 0.2.1 — no more reboot during play

**Fixed: the board rebooted about 1600 frames into the first stage.** The map probe `0x0BD516` ran as recompiled code
and, on one particular position, returned a continuation that sent the CPU to `0x00070010` — a data address inside
the program ROM. From there every instruction raised an exception, the address-error handler at `0x000400` pushed
another frame, and the stack walked down over `0x401EF0`-`0x401F06`, where the game keeps its mode and event flags.
The result was the reboot to the attract sequence.

## ProjectRedDoor 0.2.0 — the stage plays
