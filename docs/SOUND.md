# Taito EN sound board

The board runs the Elevator Action Returns sound program on a 15,238,090 Hz 68000. The ES5505 generates four native stereo pairs with up to 32 PCM voices. Pair 0 bypasses the ES5510. Pairs 1 through 3 feed its serial inputs, and serial pair 3 returns the processed stereo signal. The ES5510 executes the firmware-uploaded program against delay RAM, including the reverb. The MB87078 supplies the left and right gains used by the MAME board model. The mixer generates native-rate samples, initially 29,761 Hz, and converts them to interleaved 48 kHz signed 16-bit stereo by linear interpolation.

The C11 port follows the MAME references under `deps/mame-ref`. The derived files retain their BSD-3-Clause terms in [LICENSE-MAME](../src/sound/LICENSE-MAME). The public integration header and test harness use MIT. [MC68681 reference](https://github.com/mamedev/mame/blob/master/src/devices/machine/mc68681.cpp), [MB87078 reference](https://github.com/mamedev/mame/blob/master/src/devices/sound/mb87077.cpp).

## Main CPU integration

- Call `en_create(rs.audiocpu, rs.ensoniq)` after loading the ROM set. It borrows the big-endian 0x180000-byte program and 0x800000-byte PCM arrays. Destroy the board before freeing the ROMs.
- The main bus owns all global Musashi memory callbacks. In each callback, call `en_musashi_active()` first. If it returns a board, forward the access to the matching member of `en_musashi_bus` and return. Otherwise dispatch to the 68020 bus. Forward whole 16-bit and 32-bit operations so ES5505 register side effects occur at the correct access width. Use `write32_pd` if predecrement callbacks are enabled. If Musashi is built with separate opcode and PC-relative reads, dispatch those callbacks the same way.
- Build the shared Musashi core with `-DM68K_EMULATE_INT_ACK=1`. The sound 68000 needs the DUART-programmed IRQ6 vector. Main CPU callbacks, including its interrupt acknowledge callback, are part of the saved caller context. The main CPU can keep its own autovector policy.
- Map the 68020's `0xC00000..0xC007FF` to `en_dpram_read8` and `en_dpram_write8` with byte offsets. Split wider main CPU accesses into big-endian byte lanes. Any write to `0xC80000..0xC80003` releases CPU reset. Any write to `0xC80100..0xC80103` asserts it. The board powers on held in reset. These lines control the 68000 only, so the peripherals and shared RAM continue to hold state.
- Interleave the CPUs in short slices on the same emulation thread. Call `en_run` outside a Musashi execution or callback and pass elapsed board-clock cycles, including while reset is asserted. Retain the fractional remainder when converting main CPU cycles to sound CPU cycles. `en_run` returns the board cycles advanced and accounts for instruction-boundary overshoot internally. Musashi is global and the interface assumes serialized access.
- Drain audio with `en_render` on the emulation thread. It returns the number of frames produced, which can be less than requested. Send those frames to the host audio queue. The board FIFO holds 65,536 stereo frames and drops the oldest frames on overrun.

### Sound CPU address map

| 68000 address | Device |
| --- | --- |
| `000000–03FFFF` and `FF0000–FFFFFF` | Mirrored 64 KiB RAM, seeded with the reset vectors at board creation |
| `140000–140FFF` | MB8421 dual-port RAM on the upper byte lane |
| `200000–20001F` | ES5505 word registers |
| `260000–2601FF` | ES5510 host port on the lower byte lane |
| `280000–28001F` | MC68681 DUART on the lower byte lane |
| `300000–30003F` | Per-voice PCM bank selectors |
| `340000–340003` | MB87078 channel select and gain on the upper byte lane |
| `C00000–C7FFFF` | Program ROM mapped from audio region offset `0x100000` |

The mailbox flags follow MB8421 read and write semantics. The Taito EN reference leaves both MB8421 interrupt pins and the ES5505 voice interrupt pin disconnected. Firmware can read the ES5505 voice interrupt vector register. The DUART drives IRQ6 and its output bit 6 controls ESP HALT.

## Standalone verification

Build from the repository root. The existing Musashi sources emit warnings under `-Wall -Wextra`.

```sh
gcc -std=c11 -O2 -Wall -Wextra -DM68K_EMULATE_INT_ACK=1 \
  -Isrc/sound -Isrc/host -Ithird_party/musashi -Ithird_party/miniz \
  tools/sound_test.c src/sound/*.c src/host/romset.c third_party/miniz/miniz.c \
  third_party/musashi/{m68kcpu.c,m68kops.c,softfloat/softfloat.c} \
  -lm -o /tmp/rd_sound_test
```

Use `tools/sound_dump.lua` as the headless MAME autoboot script. It emits one record per active 68020 byte lane, in big-endian order. Each record contains emulated seconds, frames counted since script startup, the absolute hex address, and the byte value. It logs one record per reset access. The tap handles stay alive until capture stops. The script sits under `tools/sound_*` to respect the file-scope rule.

```sh
sound_ref="$PWD/ref/sound-mame"
mkdir -p "$sound_ref/cfg" "$sound_ref/nvram"
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy RD_REF_DIR="$PWD/ref" \
  timeout 85s mame elvactr -rompath /mnt/DISK01/ROMS/arcade \
  -video none -sound sdl -noplugins -nothrottle -skip_gameinfo -samplerate 48000 \
  -noreadconfig -nowriteconfig -inipath "$sound_ref" \
  -cfg_directory "$sound_ref/cfg" -nvram_directory "$sound_ref/nvram" \
  -snapshot_directory "$sound_ref" -input_directory "$sound_ref" \
  -autoboot_delay 0 -autoboot_script "$PWD/tools/sound_dump.lua" \
  -seconds_to_run 45 -wavwrite "$PWD/ref/sound.wav"

/tmp/rd_sound_test /mnt/DISK01/ROMS/arcade/elvactr.zip \
  ref/sound_commands.txt ref/sound.wav ref/sound_replay.wav
```

The test loads the game ROMs by CRC, replays writes in timestamp order and writes a 48 kHz stereo WAV of the same length as the reference. It reports per-channel Pearson correlation, RMS error in PCM units and each signal's RMS. It fails on a silent channel and checks that running the sound CPU preserved the caller's Musashi context.

## Results and remaining differences

The completed MAME 0.289 run produced 2,160,001 stereo frames and 2,117 captured writes. Lua collected the original tap handles after the startup writes at 14.137 s. The reference first crossed 10 PCM units at 18.404 s. Replaying the captured prefix alone therefore produced silence. The updated script retains the handles in its frame callback.

A supplemental comparison used the MAME reset and startup writes followed by the local F3 main CPU's later attract-mode writes, using the captured EEPROM with the local CPU. The local write times were mapped to MAME time using two matching DPRAM ring pointer updates at 11.079 s and 14.133 s. That replay processed 2,126 writes and produced the following same-timestamp comparison against `ref/sound.wav`.

| Channel | Pearson r | RMS error | Replay RMS | MAME RMS |
| --- | ---: | ---: | ---: | ---: |
| Left | 0.880623 | 113.34 | 232.63 | 231.47 |
| Right | 0.881633 | 113.35 | 233.63 | 232.49 |

The first audible onset agreed within three 48 kHz frames. In one-second left-channel windows starting at 18, 20, 25, 30 and 35 s, shifting the replay eight frames later yielded Pearson r above 0.9994. At 40 s that window measured 0.694 with the same shift. A complete MAME command capture is needed to distinguish late command differences from device emulation differences. The supplemental WAV is `ref/sound_hybrid.wav`.

The DUART models the counter/timer, vector acknowledgement and transmit status needed by the board. Its UART receive datapath and serial bit timing are incomplete. The ESP implements the arithmetic, pipeline and delay-RAM paths used for effects. External DSP I/O and serial format timing remain unmodeled. MB8421 collision/BUSY timing and intra-instruction bus timing are approximate or absent. The resampler and end-to-end output latency differ from MAME's audio graph.
