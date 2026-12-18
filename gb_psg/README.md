# gb_psg

The Game Boy's four sound channels for the Game Boy, Game Boy Color and Game
Boy Advance: pulse with sweep, pulse, wave and noise, with their registers,
length counters, envelopes, the 512 Hz frame sequencer and the NR52 master
switch. Plain C++17, two files (`gb_psg.h`, `gb_psg.cpp`), no dependencies.

Channel layer only: the module has no clock of its own and makes no samples.
Each host does its own mixing, because the two machines mix differently
(GB: NR50/NR51, analogue DACs and the output capacitor; GBA: SOUNDCNT_L/H,
SOUNDBIAS and the Direct Sound FIFOs).

## Use

```cpp
GbPsg psg(GbPsg::Model::Agb);      // Dmg, Cgb or Agb
psg.reset();
psg.write(0x26, 0x80);             // NR52: power on
psg.write(0x12, 0xF0);             // registers by GB number, 0x10-0x26, 0x30-0x3F
psg.step(clocks);                  // 4.194304 MHz clocks
psg.frame_sequencer_tick();        // 512 Hz
int level = psg.channel_output(1); // 0-15; mix with dac_on(), nr50_value(), nr51_value()
```

- GB: `step()` with T-states (4 per M-cycle, 2 in double speed), and
  `frame_sequencer_tick()` on the falling edge of DIV bit 4 (bit 5 in double
  speed).
- GBA: `step()` with CPU cycles / 4, `frame_sequencer_tick()` every 32768 CPU
  cycles. Map the GBA's sound bytes to GB numbers: 0x60→0x10, 0x62→0x11,
  0x63→0x12, 0x64→0x13, 0x65→0x14, 0x68→0x16, 0x69→0x17, 0x6C→0x18,
  0x6D→0x19, 0x70→0x1A, 0x72→0x1B, 0x73→0x1C, 0x74→0x1D, 0x75→0x1E,
  0x78→0x20, 0x79→0x21, 0x7C→0x22, 0x7D→0x23, 0x80→0x24, 0x81→0x25,
  0x84→0x26, 0x90-0x9F→0x30-0x3F. Write the bytes one at a time (a 16-bit
  write is low byte then high byte), never as a read-modify-write of the
  pair: rewriting NRx1 reloads the length counter.

## Models

| | Dmg | Cgb | Agb |
|---|---|---|---|
| Wave RAM while ch3 plays | only as it reads a byte | the byte being played | the bank not selected for playing |
| Retrigger corrupts wave RAM | yes | no | no |
| Length counters at power-off | kept; writable while off | cleared | cleared |
| Wave RAM | 16 bytes | 16 bytes | 2 banks of 16 (NR30 bit 6 bank, bit 5 64-sample mode) |
| NR32 bit 7 (75% volume) | no | no | yes |
| Unused register bits read | 1 | 1 | 0 |

## Tests

`tests\build_and_run.bat`:

- `gb_psg_tests.cpp`: hand-written checks of the Agb parts (banks, 64-sample
  mode, 75%, read masks, power-off).
- When the environment variable `GB_EMULATOR_DIR` names the folder of the
  author's Game Boy emulator (skipped otherwise): the Blargg `dmg_sound` and
  `cgb_sound` ROMs on both models (`sound.txt`), through that emulator's test
  runner built with `tests\gb_apu.cpp` (that project's `GbApu`, mixing kept, channels from here). On 2026-12-12 it gives
  the same result as the project's own runner, test by test: 40 of 52 pass,
  the other 12 being tests for the other model. Its 47-ROM regression gate
  also passes with this build.

## Provenance

Moved out of the author's Game Boy emulator (`gameboy/gb_apu.cpp`; not part of
the SameBoy-derived files listed there). The GBA parts are from GBATEK. MIT
(`..\LICENSE`).

Vendored by: the author's Game Boy Advance emulator (`gba\`). The Game Boy emulator is to switch its
`GbApu` to this module in a later, separate step.
