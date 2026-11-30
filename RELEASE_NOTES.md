## ProjectRedDoor 0.2.1 — no more reboot during play

**Fixed: the board rebooted about 1600 frames into the first stage.** The map probe `0x0BD516` ran as recompiled code
and, on one particular position, returned a continuation that sent the CPU to `0x00070010` — a data address inside
the program ROM. From there every instruction raised an exception, the address-error handler at `0x000400` pushed
another frame, and the stack walked down over `0x401EF0`-`0x401F06`, where the game keeps its mode and event flags.
The result was the reboot to the attract sequence. The probe now runs in the interpreter; the stage plays for
minutes with movement and fire, no reset, and `0xBD516` is pinned `dirty` in the shipped profile.

**How it was found, after the previous attempt missed it:**

- `RD_WTRACE` (every Work RAM write with the game clock and the writer) showed the exception frames overwriting the
  game state, and `RD_PCTRACE_FRAME` showed no translated entry jumping there, so the jump came from the interpreter
  after a native call left a bad continuation.
- a bisect by *skipping* halves of the hooked set, with "the game clock restarts" as the failure signal, converged on
  `0x0BD516`; skipping it alone keeps the clock running up to 9200 frames, four runs out of four.

## ProjectRedDoor 0.2.1 — no more reboot during play

**Fixed: the board rebooted about 1600 frames into the first stage.** The map probe `0x0BD516` ran as recompiled code
and, on one particular position, returned a continuation that sent the CPU to `0x00070010` — a data address inside
the program ROM. From there every instruction raised an exception, the address-error handler at `0x000400` pushed
another frame, and the stack walked down over `0x401EF0`-`0x401F06`, where the game keeps its mode and event flags.
The result was the reboot to the attract sequence. The probe now runs in the interpreter; the stage plays for
minutes with movement and fire, no reset, and `0xBD516` is pinned `dirty` in the shipped profile.

**How it was found, after the previous attempt missed it:**

- `RD_WTRACE` (every Work RAM write with the game clock and the writer) showed the exception frames overwriting the
  game state, and `RD_PCTRACE_FRAME` showed no translated entry jumping there, so the jump came from the interpreter
  after a native call left a bad continuation.
- a bisect by *skipping* halves of the hooked set, with "the game clock restarts" as the failure signal, converged on
  `0x0BD516`; skipping it alone keeps the clock running up to 9200 frames, four runs out of four.

## ProjectRedDoor 0.2.0 — the stage plays
