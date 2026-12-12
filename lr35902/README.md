# lr35902: Sharp LR35902 (Game Boy / Game Boy Color) CPU core, M-cycle timed

A C++17 core for the Game Boy's CPU, timed per M-cycle: before every bus access and every internal cycle it calls the program's tick callback, so the rest of the machine (PPU, timer, APU, DMA) advances in step and each read and write lands in the M-cycle it does on the chip. Memory is two callbacks. No dependencies beyond `sys_log` (optional). MIT.

Use this instead of writing another LR35902 or Game Boy CPU core.

| file | |
|---|---|
| `cpu_lr35902.h` / `cpu_lr35902.cpp` | the core |
| `tests\lr35902_tests.cpp` | timing of every opcode and CB opcode (both outcomes of each conditional), bus order, tricky flags, interrupts, EI, HALT, the HALT bug, STOP (784 checks) |
| `tests\lr35902_log_build.cpp` | builds the core the way a program does (own translation unit, real `sys_log`) and runs a short program |
| `tests\build_and_run.bat`, `tests\build_and_run_linux.sh` | build and run both |

## What it covers

- All documented opcodes and the CB block, with the LR35902 flag rules (DAA, ADD SP,r8, LD HL,SP+r8, F's low nibble always 0).
- Per-M-cycle bus timing: reads and writes happen at the end of their M-cycle, internal M-cycles tick too. Every instruction's length is checked against the documented table at run time (a mismatch logs an error).
- Interrupts: IF and IE live in the core, five vectors by priority, 20 T dispatch, the EI delay, IME.
- HALT with the chip's timing, including the HALT bug and the case where an interrupt arriving right after HALT returns to the HALT. DMG and CGB sample interrupts at different points in a halted M-cycle (`cgb_halt_timing`).
- STOP, with a host hook for the Game Boy Color's speed switch (the CPU then pauses for the switch, as on the chip).
- Hooks a Game Boy needs for exact hardware behaviour: the address the 16-bit inc/dec unit puts on the bus (DMG OAM corruption bug), the pending write during its own M-cycle (registers whose writes land early), a call after each opcode fetch (CGB HDMA).

The illegal opcodes ($D3, $DB, $DD, $E3, $E4, $EB, $EC, $ED, $F4, $FC, $FD) run as NOPs and are logged; the chip locks up.

Validated inside a Game Boy emulator: Blargg's `cpu_instrs`, `instr_timing`, `mem_timing`, `mem_timing-2`, `halt_bug` and `interrupt_time`, and Mooneye's acceptance tests for instruction timing, interrupts, HALT, EI/DI and the OAM bug, on DMG and CGB.

## API

```cpp
#include "cpu_lr35902.h"

static uint8_t rd(void* user, uint16_t addr)            { /* the whole 64 KB map */ }
static void    wr(void* user, uint16_t addr, uint8_t v) { /* ... */ }

cpu_lr35902 cpu(rd, wr, user);          // user goes to every callback
cpu.set_tick_callback(on_mcycle);       // void on_mcycle(void* user): advance the machine 4 T
cpu.reg_PC = 0x0100;                    // reset() leaves PC = 0, SP = $FFFE
int left = cpu.exec(cycles);            // whole steps; returns the residual (0 or negative)
cpu.request_interrupt(cpu_lr35902::INT_TIMER);
```

| Member | What it does |
|---|---|
| `exec(cycles)` | Runs steps until the budget (T-states) is used. A step is one instruction, one interrupt dispatch, or one halted or stopped M-cycle. `exec(1)` runs exactly one step. |
| `reset()` | Registers, IF, IE, IME and execution state to 0; SP = $FFFE, PC = 0. Set the registers you need after it (a Game Boy without a boot ROM starts at $0100 with model-specific values). |
| `get_ticks(reset)` | T-states run since the count was last reset. |
| `request_interrupt(mask)`, `get_IF/set_IF`, `get_IE/set_IE` | IF and IE. Wire $FF0F and $FFFF in your memory map to these. |
| `set_tick_callback(fn)` | Called once per M-cycle, before that M-cycle's access. Required for a machine; the core works without it. |
| `set_half_tick_callback(fn)` | `void fn(void*, int part)`: halves of a halted M-cycle (part 0 and 1), for the DMG's mid-M-cycle interrupt sampling. Without it the core calls the tick callback once per M-cycle as usual. |
| `cgb_halt_timing` | true on a Game Boy Color: halted M-cycles sample interrupts at their start. |
| `set_oam_bug_callback(fn)` | `void fn(void*, uint16_t addr)`: an M-cycle in which the inc/dec unit drives addr (INC/DEC rr, PUSH, CALL, RST, JR, LD SP,HL, interrupt entry). |
| `write_pending`, `write_addr`, `write_value` | Set while the tick callback runs for an M-cycle that ends in a write. |
| `set_stop_callback(fn)` | `bool fn(void*)` at STOP. Return true for a CGB speed switch: the core pauses for `speed_switch_halt` T-states (0x20008) or until an interrupt. Return false, or set no callback, for STOP mode: `stopped` stays true until the program clears it (a joypad press). |
| `set_post_fetch_callback(fn)` | Called after each executed opcode fetch, with the CPU paused there (CGB HDMA). For each M-cycle the callback runs the machine, it adds 4 to `access_clock`; that time counts towards `exec` but not towards the timing self-check. |

Registers are public: `reg8[B, C, D, E, H, L, M, A, FLAGS]` (M is unused storage), `reg_SP`, `reg_PC`, and the state `IME`, `halted`, `stopped`, `halt_bug`.

## Using it

1. Copy `cpu_lr35902.h` and `cpu_lr35902.cpp` into the project and compile `cpu_lr35902.cpp` (C++17).
2. Logging goes through the `sys_log` module: put `sys_log.h` on the include path and link `sys_log.cpp`. To build without it, define `CPU_LR35902_NO_LOG` for `cpu_lr35902.cpp`; the log lines then compile to nothing.
3. Give the constructor the read and write callbacks and the user pointer; set the tick callback; set the registers; call `exec` in slices (a frame is 70224 T at single speed).
4. Advance everything else from the tick callback, not between `exec` calls, or the accesses inside an instruction will not see the machine in the right state.

## Tests

Windows (MSVC):

```
tests\build_and_run.bat [c++17|c++20]
```

Linux (g++), from any folder; it builds into a temporary folder:

```
sh tests/build_and_run_linux.sh
```

Both print `784 checks, 0 failures` and `lr35902_log_build: ok`. No ROMs are needed. The timing table in the test is written from the documentation, not from the core. The test includes `cpu_lr35902.cpp` directly so it can count the core's own timing self-check messages.

## Rules and traps

- Every callback gets the one user pointer given to the constructor.
- The tick callback runs before the access of its M-cycle; a read callback sees the machine as it is at the end of that M-cycle.
- `exec()` runs whole steps and can return less than 0: keep the difference.
- A halted or stopped CPU still ticks: the machine keeps running through the tick callback.
- If the core lacks something, extend it here and keep the tests passing. Do not start a second LR35902 core.
