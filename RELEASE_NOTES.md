## ProjectRedDoor 0.1.0 — first release: Elevator Action Returns

ProjectRedDoor starts as a separate project, built on ReplicantGaiden's host/machine layer and on the Elevator Action
Returns decompilation in [Taitof3Decomp](https://github.com/DanimanX/Taitof3Decomp).

**Recompiled game code**
- The game's own program, translated to C, is hooked at **1540 ROM entry points**: 1507 plain routines and 33 segments
  (task resumptions that stop at a TRAP, a tail jump or an RTE and report their exit PC).
- A routine runs as native C only if `--native-verify` matched it against the Musashi interpreter on every recorded call
  (registers, all eight RAM regions and the MMIO write stream). Everything else — undecompiled paths, routines that
  differ, routines whose continuation cannot be reconstructed — rolls back its writes and runs in the interpreter.
- New continuation rule for this game: a translation resumes through the stack (RTS) or at the PC it reports in `r->pc`;
  neither means "revert and interpret", instead of guessing a PC. Segments and IRQ prologues that only the ROM's own
  control flow knows how to continue no longer corrupt the CPU state.

**Machine and video**
- ROM set retargeted to `elvactr` (Ver 2.2O 1995/02/20), matched by CRC32, so renamed files and merged sets load.
- F3 playfield configuration for this game (`f3_config`: **extend 1**, 232 lines from line 24, sprite lag 2): four 64×32
  playfields of `0x2000` bytes, no alternate-tilemap select. The renderer takes the layout as an input
  (`playfield_extend`), so the Darius Gaiden 8×32×32 layout still works unchanged.
- Boots through the board's own start-up: 128 KiB RAM test, settings rebuild, 93C46 settings check, video init.

**Verification**
- The 93C46 is the emulated board's device for both paths: routines that carry their own EEPROM model see the board's
  pins and ready line, which is what makes the settings check pass natively as it does interpreted.
- Trial runs apply the memory the game reads back inside one call (sound DPRAM, video control words, EEPROM pins) and
  restore it afterwards, so a native trial takes the same branches as the interpreter.
- `--native-report` now reports the share of emulated cycles that ran as recompiled code.

**Packaging**
- Same four targets as ReplicantGaiden: Linux x86_64, Linux arm64, Windows x64 (static MinGW runtime), macOS universal,
  plus a PortMaster zip built against glibc 2.17.
- `src/native/native_profile.tsv` (addresses, status and cycle costs; no ROM content) ships so the first run already
  uses the verified subset.

**Known limits**
- No frame-exact comparison against MAME for this game yet (the renderer's raster path was validated on ReplicantGaiden).
- No handheld testing on real devices yet.
- See `docs/NATIVE_TABLE.md` for the routines that stay interpreted, and why.
