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

Status (2026-12-12): 42 of 45 files pass; the three that fail (`arm_mul_mla`, `arm_mull_mlal`, `thumb_data_proc`) fail only on the multiply carry flag (below).

### Known gap: the multiply carry flag

After `MULS`/`MLAS`/`UMULLS`/`UMLALS`/`SMULLS`/`SMLALS` (and Thumb `MUL`) the ARM7TDMI leaves C with a value from its Booth multiplier array; ARMv4 calls it unpredictable. The core leaves C unchanged for now, which fails about 20% of `arm_mul_mla`, `arm_mull_mlal` and `thumb_data_proc`. No known game depends on it.

Tried 2026-12-12: a radix-4 Booth / carry-save simulation of my own (the
structure described at bmchtech.github.io/post/multiply: 8 multiplier bits
per cycle, 4 CSA rows, early termination), with addends sign-extended or 34
bits wide, the accumulator in the sum or carry row, the negation +1 folded in
or injected as a row, and widths 64/66/72/128, checking every bit of the final
sum and carry vectors against the 14,258 flag-setting multiplies in the suite.
No bit matched every case (best: 88% for 32-bit, 59-84% for the long forms),
so the real rule depends on internal bit placement that write-up does not pin
down. The next step would be the ARM patents it cites (Larri 1994, Seal/Larri/
Jaggar 1994) for the exact array layout.

### Exclusions

Tests whose expected values come from encodings the ARMv4 ARM calls UNPREDICTABLE, where the suite reflects the emulator that generated it rather than hardware. They are counted and printed, not hidden:

- LDM/STM with the S bit and write-back where S selects the user bank (an STM, or an LDM without r15).
- LDM with S, r15 in the list, write-back and the base in the list.

### Behaviour of r15 edge cases (unpredictable in ARMv4, matched to the suite)

- A load into PC in ARM state keeps the low bits in r15; only the fetch address is aligned.
- Write-back to r15 by LDR/STR/LDRH/STRH refills from the written value + 4; by LDM/STM from the written value.
- MRS into r15 does not branch; r15 ends 4 past the value.
- MSR forces CPSR bit 4 (no 26-bit modes).
- Thumb `Bcc` with condition 1110 (undefined in the Thumb tables) branches always, as the suite records.
- Thumb writes to PC (BX, ADD/MOV PC, POP {pc}, BL) clear bit 0.

## Rules

- If the core lacks something, extend it here and keep the tests passing. Do not start a second ARM core.
