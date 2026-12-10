// SPDX-License-Identifier: MIT
// Copyright (C) 2025-2026 Tim Cottrill
// Builds cpu_m68000.cpp the way a program does: as its own translation unit, against
// the real sys_log, through the public header only. Runs a three-instruction program
// from a ROM image that is loaded big-endian and swapped as m68000_mem.h describes,
// with one handler entry, and checks the result. The timing and exception tests are
// in m68000_timing_tests.cpp.
#include "cpu_m68000.h"
#include "sys_log.h"
#include <cstdio>

static int g_failures = 0;
#define CHECK(cond, what) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); ++g_failures; } } while (0)

// The program as it sits in a ROM dump (big-endian), at $000000:
//   reset SSP = $00002000, reset PC = $00000008
//   $0008  MOVEQ  #$2A,D0
//   $000A  MOVE.W D0,$8000.L      (the handler below)
//   $0010  MOVE.B D0,$1001.L      (RAM, direct)
//   $0016  STOP   #$2700
static const uint8_t kRomBigEndian[] = {
	0x00, 0x00, 0x20, 0x00,  0x00, 0x00, 0x00, 0x08,
	0x70, 0x2A,
	0x33, 0xC0, 0x00, 0x00, 0x80, 0x00,
	0x13, 0xC0, 0x00, 0x00, 0x10, 0x01,
	0x4E, 0x72, 0x27, 0x00,
};

static uint8_t g_mem[0x4000];          // ROM + RAM, one direct area at $000000-$003FFF
static int      g_port_writes = 0;
static uint32_t g_port_offset = 0xFFFFFFFF;
static uint16_t g_port_value = 0;

static void port_w(uint32_t offset, uint16_t data, struct MemoryWriteWord*)
{
	++g_port_writes; g_port_offset = offset; g_port_value = data;
}

static MemoryReadByte  g_rb[] = { {0, 0x3FFF, nullptr, g_mem}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryWriteByte g_wb[] = { {0, 0x3FFF, nullptr, g_mem}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryReadWord  g_rw[] = { {0, 0x3FFF, nullptr, g_mem}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryWriteWord g_ww[] = { {0, 0x3FFF, nullptr, g_mem}, {0x8000, 0x8001, port_w, nullptr},
                                  {0xffffffff, 0xffffffff, nullptr, nullptr} };

static int g_slice_total = 0;
static void slice_end(int cycles, int) { g_slice_total += cycles; }

int main()
{
	// Load the big-endian image into a direct area: swap each pair of bytes.
	for (unsigned i = 0; i + 1 < sizeof(kRomBigEndian); i += 2) {
		g_mem[i] = kRomBigEndian[i + 1];
		g_mem[i + 1] = kRomBigEndian[i];
	}

	cpu_m68000 cpu(g_rb, g_wb, g_rw, g_ww, 0);
	cpu.set_slice_end_callback(slice_end);
	CHECK(cpu.GetPC() == 0x8, "reset PC");
	CHECK(cpu.GetSP() == 0x2000, "reset SSP");

	const int ran = cpu.exec(1000);
	CHECK(ran == 1000, "STOP idles out the slice");
	CHECK(g_slice_total == 1000, "slice-end callback saw the slice");
	CHECK(cpu.stopped, "CPU stopped");
	CHECK((cpu.dar[0] & 0xFF) == 0x2A, "MOVEQ");
	CHECK(g_port_writes == 1 && g_port_offset == 0 && g_port_value == 0x002A, "word write reached the handler with offset 0");
	CHECK(g_mem[0x1001 ^ 1] == 0x2A, "byte write landed at offset A^1 of the direct area");
	CHECK(cpu.GetSR() == 0x2700, "SR after STOP");

	Log::flush();
	std::printf("m68000_log_build: %s\n", g_failures ? "FAILED" : "ok");
	return g_failures ? 1 : 0;
}
