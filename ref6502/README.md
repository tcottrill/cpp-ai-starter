# ref6502 — the reusable NMOS 6502 interpreter

Plain C11, no dependencies. Use this instead of writing another 6502 core.

| file | |
|---|---|
| `ref6502.h` / `ref6502.c` | the core: all 151 documented opcodes, NMOS decimal-mode ADC/SBC, zero-page and (zp,X)/(zp),Y pointer wraparound, JMP-indirect page bug, correct stack. No cycle counting. Undocumented opcode → prints PC/opcode, `exit(2)`. |
| `klaus_test.c` | runner for Klaus Dormann's functional test (`6502_functional_test.bin`, success parks at `$3469`) |
| `build_klaus.bat` | builds and runs the test |

## API

```c
typedef struct cpu {
    uint16_t pc;
    uint8_t  a, x, y, s, p;
    uint8_t (*read)(uint16_t addr);
    void    (*write)(uint16_t addr, uint8_t value);
} cpu;
void cpu_reset(cpu *c);   /* PC from $FFFC */
void cpu_step(cpu *c);    /* one instruction */
void cpu_nmi(cpu *c);     /* push PC/P, set I, PC from $FFFA */
```

Memory, ROM and hardware all live in the caller's `read`/`write` callbacks; the core has no memory of its own. Interrupt timing is the caller's job too: decide when an NMI is due and call `cpu_nmi`.

## Using it

Copy the two core files into a project's tests directory, or add this directory to the include path. If the core needs something new (cycle counts, IRQ, undocumented opcodes), extend it here and keep `klaus_test` passing.

## The test image

`6502_functional_test.bin` is Klaus Dormann's work under GPL-3.0 and is not part of this repository. Get `bin_files/6502_functional_test.bin` from https://github.com/Klaus2m5/6502_65C02_functional_tests and put it in this folder before running `build_klaus.bat`.
