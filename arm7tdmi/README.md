# arm7tdmi: ARM7TDMI (ARMv4T) CPU core with bus-cycle timing

A C++17 core for the ARM7TDMI: the ARM and Thumb instruction sets of ARMv4T, the seven processor modes with their banked registers, IRQ/FIQ, SWI and the undefined-instruction trap, and the two-stage prefetch pipeline. Every bus cycle goes to the host with its width and access type (N or S, code or data, locked), and every internal cycle through its own callback, so the host can charge waitstates and run the rest of the machine at the exact cycle of each access. No dependencies. MIT.

Use this instead of writing another ARM7TDMI or ARMv4 core. The author's Game Boy Advance emulator vendors it.

| file | |
|---|---|
| `arm7tdmi.h` / `arm7tdmi.cpp` | the core |
| `tests\sst_runner.cpp` | runs the SingleStepTests ARM7TDMI suite |
| `tests\fetch_sst.ps1`, `tests\fetch_sst.sh` | download that suite (about 880 MB) into `tests\data\v1` (not committed) |
| `tests\build_and_run.bat` | build and run the tests (MSVC) |

## Provenance (clean-room)

Written from the ARM7TDMI Technical Reference Manual (ARM DDI 0210), the ARM7TDMI Data Sheet (ARM DDI 0029), the ARM Architecture Reference Manual (ARMv4T) and GBATEK's ARM chapters. No other emulator's CPU source was read. Where the documents leave behaviour open, the SingleStepTests results settle it (they are expected values, used as data).

## API

```cpp
#include "arm7tdmi.h"

static uint32_t rd(void* u, uint32_t addr, int size, uint32_t access) { /* 1, 2 or 4 bytes */ }
static void     wr(void* u, uint32_t addr, int size, uint32_t v, uint32_t access) { /* ... */ }
static void     idle(void* u) { /* one internal cycle */ }

Arm7tdmi cpu({ rd, wr, idle }, user);
cpu.reset();          // SVC mode, IRQ/FIQ masked, ARM state, fetches from 0
cpu.step();           // one instruction or one exception entry
cpu.set_irq(true);    // IRQ line (level), sampled before each instruction
```

- `access` is `Arm7tdmi::Seq` (else N), `| Code` for fetches, `| Lock` for the write of a SWP.
- Addresses are the ones the CPU drives, not aligned: a misaligned `LDR` passes the odd address and rotates the word it gets back, as the chip does. The memory system ignores the low bits it does not decode. Code fetches are aligned.
- The core keeps no clock. Each read or write costs the host 1 cycle plus its waitstates; each `idle` costs 1.
- Halting (the GBA's HALTCNT) is outside the core: stop calling `step()` and advance the machine.
- State is public: `r[16]` (the current mode's view), `cpsr`, `spsr[bank]`, `pipe[2]`, `next_fetch`, and the banked copies through `get_bank`/`set_bank`. After changing `r[15]` directly call `flush_pipeline()`.

## Timing

Each instruction starts with its own code fetch, whose N/S type the cycle before it decided (`next_fetch`). After an internal cycle or a store the next fetch is N; a branch refills with an N fetch and an S fetch. Internal cycles follow the TRM: register-specified shifts 1, loads 1, multiplies m (1-4 by the multiplier's significant bytes, +1 accumulate, +1 long), the undefined trap 1.

## Tests

```
tests\fetch_sst.ps1
tests\build_and_run.bat            (runner options: -v N failures shown per file, -q)
```

The runner compares every register of every bank, CPSR, the SPSRs, the pipeline, the next fetch type and every bus transaction in order (kind, size, address, data, N/S, code, lock).

Status (2026-12-12): 45 of 45 files pass (2,250,000 tests, 566 of them excluded as below).

### The multiply carry flag

After `MULS`/`MLAS`/`UMULLS`/`UMLALS`/`SMULLS`/`SMLALS` (and Thumb `MUL`) ARMv4 calls C unpredictable. The ARM7TDMI leaves in it one bit of the carry word of its carry-save multiplier: the last bit the barrel shifter moves out when it lines that word up for the final addition. `multiply_carry()` follows the multiplier far enough to know that bit, and runs only for flag-setting multiplies.

The rule:

- Rs is consumed two bits per adder row (one radix-4 Booth digit: 0, +Rm, +2Rm, -Rm or -2Rm), four rows per cycle, for the same 1 to 4 cycles the timing uses. A negative digit adds the inverted addend, and its +1 goes into the free low bit of that row's carry output.
- The digits are those of Rs shifted left by one. Bit 0 of Rs is dealt with before the first row: if it is set, NOT Rm starts in the carry word and the final addition supplies the +1. So row j looks at Rs bits 2j to 2j+2 and adds at bit 2j+1.
- The accumulator starts in the sum word.
- Each row compresses only a 33-bit slice that moves up two bits per row; the bits below it stay as they are in both words. Sign extension above the slice is folded into two bits per row (the inverted top bit of the carry word and of the addend), and in the long forms the accumulator bits above the slice enter two per row.
- C is bit 31 of the resulting carry word, or bit 63 when a long multiply runs all four cycles. For a 32-bit multiply that runs four cycles this is simply the +1 of the last row: C = Rs bit 31 AND NOT Rs bit 30.

Measured against the suite: with the first three points alone (rows of unlimited width, the low bits left uncompressed) bit 31 or 63 already matches every case except the accumulating long forms that run four cycles (84-86%); the slice and its extension bits of the fourth point settle those.

Sources: the write-up "Solving the Mystery of ARM7TDMI Multiply Carry Flag" (bmchtech.github.io/post/multiply, 2024), which describes the array after the ARM patents by Larri (1994) and Seal, Larri and Jaggar (1994) and Furber's *ARM System-on-Chip Architecture*; and the suite's expected values as data. No emulator source was used. The suite's random operands exercise the 3- and 4-cycle cases of every form; the 1- and 2-cycle cases follow the same code but have no test in the suite.

### Exclusions

Tests whose expected values come from encodings the ARMv4 ARM calls UNPREDICTABLE, where the suite reflects the emulator that generated it rather than hardware. They are counted and printed, not hidden:

- LDM/STM with the S bit and write-back where S selects the user bank (an STM, or an LDM without r15).
- LDM with S, r15 in the list, write-back and the base in the list.

### Behaviour of r15 edge cases (unpredictable in ARMv4, matched to the suite)

- A load into PC in ARM state keeps the low bits in r15; only the fetch address is aligned.
- Multiplies read all their operands after the fetch (r15 as an operand reads as the instruction's address + 12), and r15 as a destination branches, also as RdHi or RdLo of a long multiply (RdHi wins when both are r15).
- Write-back to r15 by LDR/STR/LDRH/STRH refills from the written value + 4; by LDM/STM from the written value.
- MRS into r15 does not branch; r15 ends 4 past the value.
- MSR forces CPSR bit 4 (no 26-bit modes).
- Thumb `Bcc` with condition 1110 (undefined in the Thumb tables) branches always, as the suite records.
- Thumb writes to PC (BX, ADD/MOV PC, POP {pc}, BL) clear bit 0.

## Rules

- If the core lacks something, extend it here and keep the tests passing. Do not start another ARM core: the ARMv5TE sibling for the Nintendo DS ARM9 is `..\arm946e`, built from this code. A fix here to behaviour the two share goes into `arm946e` too (and its tests).
