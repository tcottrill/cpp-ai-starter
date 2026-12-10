/* klaus_test.c - run Klaus Dormann's 6502 functional test against ref6502.
 *
 *   cl /nologo /W4 /std:c11 /O2 klaus_test.c ref6502.c
 *   klaus_test.exe 6502_functional_test.bin
 *
 * The test image is a 64 KB memory dump; execution starts at $0400 and the
 * suite parks at $3469 on success.  Any other trap (PC stops advancing) is
 * a failure at that address; look it up in 6502_functional_test.lst.
 * Test source: https://github.com/Klaus2m5/6502_65C02_functional_tests
 * (bin_files/6502_functional_test.bin there; it is GPL-3.0 and is not shipped
 * in this repository - copy it next to this file).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ref6502.h"

static uint8_t mem[0x10000];
static uint8_t rd(uint16_t a) { return mem[a]; }
static void wr(uint16_t a, uint8_t v) { mem[a] = v; }

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "6502_functional_test.bin";
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return 2; }
    size_t n = fread(mem, 1, sizeof mem, f);
    fclose(f);
    if (n < 0x4000) { fprintf(stderr, "short image (%zu bytes)\n", n); return 2; }

    cpu c;
    memset(&c, 0, sizeof c);
    c.read = rd;
    c.write = wr;
    cpu_reset(&c);
    c.pc = 0x0400;

    uint16_t last = 0xFFFF;
    unsigned same = 0;
    for (unsigned long steps = 0; steps < 200000000UL; steps++) {
        cpu_step(&c);
        if (c.pc == last) {
            if (++same > 8) break;          /* parked: success or failure trap */
        } else {
            same = 0;
            last = c.pc;
        }
    }
    if (c.pc == 0x3469) {
        printf("SUCCESS: Klaus 6502 functional test passed (parked at $3469)\n");
        return 0;
    }
    printf("FAILED: trapped at $%04X  A=%02X X=%02X Y=%02X S=%02X P=%02X\n",
           c.pc, c.a, c.x, c.y, c.s, c.p);
    return 1;
}
