// SPDX-License-Identifier: MIT
// Copyright (C) 2025-2026 Tim Cottrill
// Builds cpu_lr35902.cpp the way a program does: as its own translation unit,
// against the real sys_log, through the public header only. Runs a short
// program (a call, a loop and a store) and checks the result. The timing and
// interrupt tests are in lr35902_tests.cpp.
#include "cpu_lr35902.h"
#include "sys_log.h"
#include <cstdio>
#include <cstring>

static int g_failures = 0;
#define CHECK(cond, what) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); ++g_failures; } } while (0)

struct Board {
	uint8_t mem[0x10000];
	int     ticks = 0;
	int     port_writes = 0;
	uint8_t port_value = 0;
};

static uint8_t rd(void* u, uint16_t a) { return static_cast<Board*>(u)->mem[a]; }
static void wr(void* u, uint16_t a, uint8_t v)
{
	Board* b = static_cast<Board*>(u);
	if (a == 0xFF01) { ++b->port_writes; b->port_value = v; return; }   // a "device"
	b->mem[a] = v;
}
static void tick(void* u) { ++static_cast<Board*>(u)->ticks; }

int main()
{
	static Board board;
	std::memset(board.mem, 0, sizeof(board.mem));
	// $0100  LD SP,$FFFE      31 FE FF
	// $0103  CALL $0110       CD 10 01
	// $0106  LDH ($01),A      E0 01      (the device)
	// $0108  HALT             76
	// $0110  LD B,5           06 05
	// $0112  XOR A            AF
	// $0113  ADD A,B          80
	// $0114  DEC B            05
	// $0115  JR NZ,-4         20 FC
	// $0117  RET              C9
	const uint8_t prog[] = { 0x31, 0xFE, 0xFF, 0xCD, 0x10, 0x01, 0xE0, 0x01, 0x76 };
	const uint8_t sub[]  = { 0x06, 0x05, 0xAF, 0x80, 0x05, 0x20, 0xFC, 0xC9 };
	std::memcpy(board.mem + 0x0100, prog, sizeof(prog));
	std::memcpy(board.mem + 0x0110, sub, sizeof(sub));

	cpu_lr35902 cpu(rd, wr, &board);
	cpu.set_tick_callback(tick);
	cpu.reg_PC = 0x0100;
	for (int i = 0; i < 100 && !cpu.halted; ++i) cpu.exec(1);

	CHECK(cpu.halted, "program reached HALT");
	CHECK(board.port_writes == 1 && board.port_value == 15, "device got 5+4+3+2+1");
	CHECK(cpu.reg_SP == 0xFFFE, "stack balanced");
	CHECK(board.ticks * 4 == cpu.get_ticks(0), "tick callback once per M-cycle");
	if (g_failures == 0) std::printf("lr35902_log_build: ok\n");
	return g_failures ? 1 : 0;
}
