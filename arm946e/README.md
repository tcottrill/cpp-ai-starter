# arm946e: ARM946E-S (ARMv5TE) CPU core with CP15 and TCMs

A C++17 core for the ARM946E-S, the ARM9 of the Nintendo DS: the ARM and Thumb instruction sets of ARMv5TE, the seven processor modes with their banked registers, IRQ/FIQ, SWI, BKPT and the undefined-instruction trap, the CP15 system control coprocessor, the instruction and data TCMs, and the high exception vectors. Every bus cycle goes to the host with its width and access type, as in `arm7tdmi`. No dependencies. MIT.

It is built from `..\arm7tdmi` (same bus model, same register and pipeline layout, same r15 behaviour) and is its ARMv5TE sibling. Use `arm7tdmi` for an ARM7TDMI (GBA, the DS's ARM7) and this one for the DS's ARM9. Do not start a third ARM core: extend one of these.

| file | |
|---|---|
| `arm946e.h` / `arm946e.cpp` | the core |
| `tests\arm946e_tests.cpp` | hand-written checks of the ARMv5TE and ARM946E-S parts |
| `tests\sst_runner.cpp` | runs the SingleStepTests ARM7TDMI suite against the ARMv4T subset |
| `tests\build_and_run.bat` | build and run both (MSVC) |

## Provenance (clean-room)

The ARMv4T part is the `arm7tdmi` code (see its README). The ARMv5TE and ARM946E-S parts were written from the ARM Architecture Reference Manual (ARMv5TE), the ARM946E-S Technical Reference Manual (ARM DDI 0201) and GBATEK's ARM and DS chapters. No other emulator's CPU source was read.

## API

```cpp
#include "arm946e.h"

static uint32_t rd(void* u, uint32_t addr, int size, uint32_t access) { /* 1, 2 or 4 bytes */ }
static void     wr(void* u, uint32_t addr, int size, uint32_t v, uint32_t access) { /* ... */ }
static void     idle(void* u) { /* one internal cycle, or one TCM access */ }

Arm946e cpu({ rd, wr, idle, nullptr }, user);   // 4th: optional CP15 write hook
cpu.reset();          // SVC, IRQ/FIQ masked, ARM, high vectors: fetches from 0xFFFF0000
cpu.step();           // one instruction or one exception entry
cpu.set_irq(true);    // IRQ line (level), sampled before each instruction
```

- `access`, addresses and the bus contract are those of `arm7tdmi`: `Seq` (else N), `| Code` for fetches, `| Lock` for the write of a SWP; addresses as the CPU drives them, the memory system ignores the low bits it does not decode.
- The third constructor argument is the VINITHI pin: `true` (the default, as on the DS) resets with high vectors at `0xFFFF0000`; `false` resets to 0 with low vectors.
- `Bus::cp15_written(user, crn, crm, op2, value)` is optional. It is called after every MCR to CP15, once the core has applied it.
- State is public, as in `arm7tdmi`: `r[16]`, `cpsr` (with `FLAG_Q`), `spsr[bank]`, `pipe[2]`, `next_fetch`, `get_bank`/`set_bank`, plus `cp15` (the registers), `itcm[32 KB]`, `dtcm[16 KB]` and `halted`. After changing `r[15]` call `flush_pipeline()`. Change CP15 through `cp15_write` so the TCM layout follows.
- Halting: an MCR to `c7,c0,4` or `c7,c8,2` (wait for interrupt) sets `halted`. While halted `step()` costs one `idle` and returns; it resumes once IRQ or FIQ is asserted, masked or not (a masked one is then not taken).

## What ARMv5TE adds or changes (compared with arm7tdmi)

- New instructions: `BLX` (immediate, ARM; register, ARM and Thumb; Thumb `BL`/`BLX` suffix `0xE800`), `CLZ`, `QADD`/`QSUB`/`QDADD`/`QDSUB` with the sticky Q flag, `SMLAxy`, `SMLAWy`, `SMULWy`, `SMLALxy`, `SMULxy`, `LDRD`/`STRD`, `PLD` (no bus access), `BKPT` (ARM and Thumb: prefetch abort, ABT mode, vector `0x0C`).
- Condition `1111` is the unconditional space: `BLX` imm and `PLD`; everything else there is undefined. Thumb `0xDExx` is undefined (the ARM7TDMI suite records it as a branch).
- A load into PC (`LDR`, `LDM`, `POP`) interworks: bit 0 selects Thumb. CP15 control bit 15 (L4) turns that off. Data processing into PC does not interwork. `LDM ^` with PC, in a mode with an SPSR, copies the SPSR and does not interwork.
- Multiplies with S leave C unchanged.
- `LDRH` and `LDRSH` from an odd address read the aligned halfword, not rotated and (for `LDRSH`) not reduced to a byte.
- `LDM`/`STM`: an empty list transfers nothing and moves the base by 0x40; `STM` with write-back and the base in the list stores the old base; `LDM` with write-back and the base in the list writes back when the base is the only register or not the last one, otherwise the loaded value stays.
- MCR/MRC reach CP15 only, from privileged modes, with op1 = 0; other coprocessors, `CDP`, `LDC`/`STC` and user-mode access are undefined. MRC into r15 sets N, Z, C, V from bits 31-28.

## CP15

| Register | Kept as |
|---|---|
| `c0,c0,0/1/2` | main ID `0x41059461`, cache type `0x0F0D2112`, TCM size `0x00140180` (read-only) |
| `c1,c0,0` control | bits 0, 2, 7, 12-19 writable; bits 3-6 read as one. Reset `0x2078` (high vectors) or `0x0078` |
| `c2`, `c3` | cacheable and write-bufferable bits (stored) |
| `c5,c0,0/1` and `c5,c0,2/3` | access permissions, the legacy forms packing the low two bits of each extended field |
| `c6,c0..c7,0` | the eight protection regions (stored) |
| `c7` | cache operations accepted and ignored; `c7,c0,4` and `c7,c8,2` halt |
| `c9,c0,0/1` | cache lockdown (stored) |
| `c9,c1,0` DTCM, `c9,c1,1` ITCM | base (bits 31-12) and size (bits 5-1: 512 << N bytes). ITCM's base is fixed at 0 |
| `c13,c0,1` / `c13,c1,1` | trace process ID |

TCMs: ITCM (32 KB, mirrored through its virtual size from 0) serves code fetches and data; DTCM (16 KB, mirrored through its size from its base) serves data only. ITCM wins where they overlap. Load mode (control bits 17 and 19) sends data reads to the bus and keeps writes in the TCM. A TCM access never reaches `Bus::read`/`write`; it costs one `Bus::idle`.

## Timing

The bus cycles follow the ARM7TDMI pattern (`arm7tdmi` README): each instruction starts with its own code fetch, loads add an internal cycle, multiplies take 1-4 internal cycles by the multiplier's significant bytes. The ARM946E-S has a five-stage pipeline, caches and different multiply and load timings, and the DS's ARM9 runs on a 66/33 MHz split. None of that is modelled yet: the host gets every access and can charge its own costs, but instruction timings are approximate. Fine for a first DS emulator; see Gaps.

## Tests

```
..\arm7tdmi\tests\fetch_sst.ps1     (once: the SingleStepTests data, about 880 MB, kept in arm7tdmi\tests\data)
tests\build_and_run.bat             (runner options: -v N failures shown per file, -q, -d)
```

`arm946e_tests` (97 checks, no data needed) covers every ARMv5TE instruction above, the interworking loads and L4, the LDM/STM rules, the multiply C flag, odd `LDRH`/`LDRSH`, PLD, BKPT, the NV space, CP15 identification, the control register reset values, high vectors, DTCM store/load without bus traffic, code running from an ITCM mirror, wait for interrupt, user-mode CP15 access and MRC into r15. Expected values are worked out from the manuals.

`sst_runner` runs the ARM7TDMI suite (there is no ARMv5 SingleStepTests set). It compares every register of every bank, CPSR, the SPSRs, the pipeline, the next fetch type and every bus transaction. Where the ARM7TDMI's recorded result is one that ARMv5 defines differently, a failing test is counted under "v5" instead of failing, by class:

| Class | How it is still checked |
|---|---|
| multiply with S: C | not a class: the expected C is taken from the initial state and the test is compared in full |
| LDR pc, LDM pc, POP pc interworking | re-run with CP15 L4 (ARMv4 behaviour), where it must match the suite exactly |
| LDM/STM base in list with write-back, empty list | hand tests only |
| LDRH/LDRSH from an odd address | hand tests only |
| Thumb `BLX Rm`, Thumb `0xDExx`, condition `1111`, DSP/`CLZ`/`BLX`/`BKPT` encodings, `LDRD`/`STRD`, MCR/MRC p15 | hand tests only |

The ARMv4 exclusions of `arm7tdmi` (LDM/STM user bank with write-back) apply here too.

Status (2026-12-13): `arm946e_tests` 97 of 97; `sst_runner` 45 of 45 files, 2,250,000 tests, of them 2,791 excluded as unpredictable and 151,705 in the v5 classes (8,197 of those re-checked exactly with L4).

## Gaps

- The protection unit is stored, not enforced: no data or prefetch aborts from region permissions. DS games run with it on and rely on it rarely.
- No cache model: cache operations are ignored, so code that relies on stale cache lines (self-modifying code without a flush) behaves as if the cache were coherent.
- Timing is the ARM7TDMI pattern (see Timing).
- Big-endian mode (control bit 7) is stored but the core stays little-endian.
- No test ROMs run yet: armwrestler-nds and the ARMv5 parts of other test ROM sets need a DS host (memory map, display) before they can report results.

## Rules

- If the core lacks something, extend it here and keep both test programs passing. A fix to the shared ARMv4T code belongs in `arm7tdmi` too (and its tests): the two files are siblings and should not drift apart where the architecture is the same.
