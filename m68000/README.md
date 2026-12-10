# m68000: Motorola MC68000 CPU core with cycle timing

A from-scratch C++17 implementation of the original MC68000. Every instance is independent (no globals apart from two read-only tables), so a program can run as many CPUs as it likes. It charges the documented instruction times, takes trace and address-error exceptions, and reaches memory through handler tables the program supplies. MIT.

Use this instead of writing another 68000 core or pulling one in.

| file | |
|---|---|
| `cpu_m68000.h` / `cpu_m68000.cpp` | the core |
| `m68000_mem.h` | the four memory handler table types (plain C, also valid C++), with a description and an example at the top |
| `tests\m68000_timing_tests.cpp` | cycle table, execution times, exceptions, trace, address error, logging, callbacks (about 86,000 checks) |
| `tests\m68000_log_build.cpp` | builds the core the way a program does (own translation unit, real `sys_log`) and runs a small ROM image |
| `tests\build_and_run.bat`, `tests\build_and_run_linux.sh` | build and run both |

## What it covers

- The MC68000 only. No 68008, 68010, 68020 or later instructions, addressing modes or registers.
- All documented instructions and addressing modes; illegal, line A and line F opcodes, privilege violation, TRAP, TRAPV, CHK and divide by zero take their exceptions.
- Timing from the M68000 User's Manual, Section 8: a 65536-entry table holds each opcode's instruction plus effective-address time, and the handlers add the value-dependent part (MOVEM per register, shift counts, MULU/MULS, DIVU/DIVS, taken or not-taken branches). Where the manual and the chip disagree, the chip's value is used and the test names the case.
- Interrupts on levels 1 to 7 with autovectors or a vector from an acknowledge callback. Each level latches separately; level 7 is always taken.
- Trace (vector 9), in the chip's order against a pending interrupt.
- Address error (vector 3) with the full 7-word frame, in `Strict` mode. A double fault halts the CPU until `reset()`.
- STOP, and the RESET instruction with a hook for the board's devices.

Not covered: bus error (vector 2; a read no table entry covers returns 0), bus-cycle accuracy inside an instruction (time is charged per instruction), and a disassembler.

## API

```cpp
#include "cpu_m68000.h"

cpu_m68000 cpu(read8_table, write8_table, read16_table, write16_table, cpu_num);

cpu.reset();                 // SSP from $000000, PC from $000004, supervisor, mask 7
int ran = cpu.exec(cycles);  // run about that many cycles; returns the cycles used
cpu.irq_line(level);         // 1..7 asserts that level, 0 clears every pending level
cpu.end_timeslice();         // from a handler: stop exec() after this instruction
```

| Call | What it does |
|---|---|
| `exec(cycles)` | Runs whole instructions until the budget is used, so it can overrun by part of one instruction; the return value is what ran. A stopped or halted CPU uses the whole budget. |
| `get_ticks(reset)` | Cycles run since the last call with `reset` non-zero. |
| `cycles_run_this_slice()` | Cycles used so far inside the current `exec()`; for a device that reads the clock from a handler. |
| `set_irq_ack_callback(cb)` | `int cb(int level)` returns a vector number, or `CPU_M68000_INT_ACK_AUTOVECTOR`. Without it every interrupt is autovectored. |
| `set_reset_instr_callback(cb)` | Called when the program executes RESET. The CPU itself is not reset. |
| `set_slice_end_callback(cb)` | `void cb(int cycles, int cpu_num)`, called once at the end of every `exec()` with the cycles that slice ran. Drive a timer system from it. |
| `set_address_error_mode(m)` | `Off`: odd word and long accesses happen misaligned. `Warn` (default): the same, logged and counted. `Strict`: the real exception. |
| `GetPC()`, `GetPPC()`, `GetSP()`, `GetSR()` | Program counter, start of the current instruction, active stack pointer, status register. |
| `address_error_count()`, `halt_count()`, `trace_count()` | Fault counters. |

The registers (`dar[0..7]` = D0 to D7, `dar[8..15]` = A0 to A7, `pc`, flags) are public members because the opcode handlers are free functions; a debugger or a test may read and seed them between `exec()` calls. `reset68k`, `exec68k`, `get68kticks`, `cause_interrupt` and `clear_pending_interrupts` are older names for the same calls.

## Memory

`m68000_mem.h` defines `MemoryReadByte`, `MemoryWriteByte`, `MemoryReadWord` and `MemoryWriteWord`. Each table is an array of address ranges ending with an entry whose `lowAddr` is `0xffffffff`; the first range that contains the address is used. A range either has a handler function, which receives the offset into the range (not the bus address), or points at a byte array the core reads and writes itself.

```cpp
static uint8_t ram[0x10000];
static void reg_w(uint32_t offset, uint16_t data, MemoryWriteWord*) { /* hardware */ }

static MemoryReadByte  rb[] = { {0, 0xFFFF, nullptr, ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryWriteByte wb[] = { {0, 0xFFFF, nullptr, ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryReadWord  rw[] = { {0, 0xFFFF, nullptr, ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryWriteWord ww[] = { {0, 0xFFFF, nullptr, ram}, {0x800000, 0x800001, reg_w, nullptr},
                                {0xffffffff, 0xffffffff, nullptr, nullptr} };
```

A byte array used directly holds each 16-bit word in little-endian byte order: the byte at 68000 address A is at offset `A ^ 1`. A ROM dump is big-endian, so swap each pair of bytes once after loading it (`tests\m68000_log_build.cpp` does this). Handlers receive and return plain values and need no swapping.

Byte accesses use the byte tables; word and long accesses and instruction fetches use the word tables. A long is two word accesses, high word first. Put each range in all four tables unless the hardware really is byte-only or word-only there.

## Using it

1. Copy `cpu_m68000.h`, `cpu_m68000.cpp` and `m68000_mem.h` into the project and compile `cpu_m68000.cpp`. C++17, with C++ exceptions enabled (`/EHsc`; the address-error path uses one).
2. Logging goes through the `sys_log` module: put `sys_log.h` on the include path and link `sys_log.cpp`. To build without it, define `CPU_M68000_NO_LOG` for `cpu_m68000.cpp`; the log lines then compile to nothing.
3. Build the tables first, then construct the core. The constructor resets the CPU, which reads the two reset vectors through the tables. The tables must outlive the core.
4. Call `exec()` in slices and assert interrupts with `irq_line()` between slices, or from the slice-end callback or a handler.
5. Optional: for a direct call at the end of each slice instead of the callback, put a header named `cpu_m68000_host.h` on the include path of `cpu_m68000.cpp`. It is included when present (`__has_include`) and defines `CPU_M68000_SLICE_END(cycles, cpu_num)`, for example `#include "timer.h"` and `#define CPU_M68000_SLICE_END(c, n) timer_update((c), (n))`. The header belongs to the program, not to this module.
6. A program that already defines the four table types itself must use the ones in `m68000_mem.h` instead (include it from the program's own header); two definitions in one translation unit do not compile.

## Tests

Windows (MSVC):

```
tests\build_and_run.bat [c++17|c++20]
```

Linux (g++), from any folder; it builds into a temporary folder:

```
sh tests/build_and_run_linux.sh
```

Both print `86067 checks, 0 failures` and `m68000_log_build: ok`. No ROMs or data files are needed. The timing test includes `cpu_m68000.cpp` directly so it can read the two file-static tables.

Expected times in the table test are written from the manual, not from the core. Expected values for flags the manual leaves undefined, for the address-error frame and for the clocks spent before a fault were checked against the SingleStepTests 68000 data; the numbers are written into the test, the data set is not needed and is not here.

## Rules and traps

- A direct memory area is word-swapped (see Memory). Loading a ROM dump without the swap runs garbage from the first instruction.
- Handlers get an offset into their range, not the address.
- `exec()` can return a few cycles more than asked: keep the difference, do not assume the two are equal.
- The first construction builds the opcode and cycle tables (a function-local static, so it is thread-safe). After that, separate instances may run on separate threads; one instance belongs to one thread at a time.
- `irq_line(level)` latches. The level stays pending until it is serviced or `irq_line(0)` clears everything, so a level-triggered device must be modelled by the caller.
- The default address-error mode is `Warn`, which is not what the chip does. Set `Strict` for software that relies on the exception.
- Callbacks and handlers may call `irq_line()` and `end_timeslice()`. They must not call `exec()` or `reset()` on the CPU that is running.
- MSVC reports three C4244 conversion warnings in `cpu_m68000.cpp` at `/W4`. They are known and harmless.
- If the core lacks something (bus error, another CPU in the family), extend it here and keep the tests passing. Do not start a second 68000 core.
