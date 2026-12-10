// SPDX-License-Identifier: MIT
// Copyright (C) 2025-2026 Tim Cottrill
// -----------------------------------------------------------------------------
// m68000_mem.h - memory handler tables for cpu_m68000 (plain C, also valid C++).
//
// The core reaches memory through four tables the program supplies: byte reads,
// byte writes, word reads and word writes. A table is an array of entries, each
// covering the address range lowAddr..highAddr (both inclusive, 24-bit bus
// addresses), searched from the top; the first entry that contains the address
// is used. The array ends with an entry whose lowAddr is 0xffffffff.
//
// An entry is one of two kinds:
//   - HANDLER: memoryCall is set. It is called with the OFFSET into the range
//     (address - lowAddr), not the bus address, and with the entry itself, so
//     one function can serve several ranges and find its data in pUserArea.
//   - DIRECT: memoryCall is NULL and pUserArea points at a byte array for the
//     range. The core reads and writes the array itself. The array holds each
//     16-bit word in LITTLE-ENDIAN byte order: the byte at 68000 address A is at
//     offset (A - lowAddr) ^ 1. A big-endian ROM image must therefore have each
//     pair of bytes swapped once after loading. The layout does not depend on
//     the host's byte order.
//
// A read that no entry covers returns 0; a write that no entry covers is
// dropped. Word tables are used for word and long accesses (a long is two word
// accesses, high word first) and for instruction fetches; byte tables for byte
// accesses only. The same range normally appears in all four tables.
//
// Example (64K of RAM at $000000, one write-only register at $800000):
//
//   static uint8_t ram[0x10000];
//   static void reg_w(uint32_t offset, uint16_t data, struct MemoryWriteWord*) { ... }
//   static MemoryReadWord  rw[] = { {0, 0xFFFF, NULL, ram}, {0xffffffff, 0xffffffff, NULL, NULL} };
//   static MemoryWriteWord ww[] = { {0, 0xFFFF, NULL, ram}, {0x800000, 0x800001, reg_w, NULL},
//                                   {0xffffffff, 0xffffffff, NULL, NULL} };
// -----------------------------------------------------------------------------

#ifndef M68000_MEM_H
#define M68000_MEM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MemoryWriteByte {
	uint32_t lowAddr;
	uint32_t highAddr;
	void (*memoryCall)(uint32_t, uint8_t, struct MemoryWriteByte*);
	void* pUserArea;
} MemoryWriteByte;

typedef struct MemoryWriteWord {
	uint32_t lowAddr;
	uint32_t highAddr;
	void (*memoryCall)(uint32_t, uint16_t, struct MemoryWriteWord*);
	void* pUserArea;
} MemoryWriteWord;

typedef struct MemoryReadByte {
	uint32_t lowAddr;
	uint32_t highAddr;
	uint8_t (*memoryCall)(uint32_t, struct MemoryReadByte*);
	void* pUserArea;
} MemoryReadByte;

typedef struct MemoryReadWord {
	uint32_t lowAddr;
	uint32_t highAddr;
	uint16_t (*memoryCall)(uint32_t, struct MemoryReadWord*);
	void* pUserArea;
} MemoryReadWord;

#ifdef __cplusplus
}
#endif

#endif // M68000_MEM_H
