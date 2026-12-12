// SPDX-License-Identifier: MIT
// Copyright (C) 2025-2026 Tim Cottrill
// -----------------------------------------------------------------------------
// lr35902_tests.cpp - checks for the cpu_lr35902 core that need no ROM.
//
//   - Timing: every documented opcode and every CB opcode, both outcomes of
//     each conditional, counted in M-cycles through the tick callback and
//     compared with a table written from the Game Boy CPU manual / Pan Docs
//     (not from the core).
//   - Bus order: in which M-cycle each read and write lands, and that the
//     tick callback sees the write that ends its M-cycle.
//   - Instructions with tricky flags (DAA, ADD SP,r8, LD HL,SP+r8, POP AF).
//   - Interrupts: dispatch time and stack, EI delay, HALT wake with IME off,
//     the HALT bug, STOP with and without the speed-switch callback.
//
// The core is included directly with logging stubbed; LOG_ERROR is counted so
// the core's own documented-timing self-check also has to stay silent.
// -----------------------------------------------------------------------------

#include <cstdio>
#include <cstring>
#include <vector>

static int g_log_errors = 0;
#define LOG_INFO(...)  ((void)0)
#define LOG_ERROR(...) (++g_log_errors, std::printf("core: "), std::printf(__VA_ARGS__), std::printf("\n"))
#define CPU_LR35902_NO_LOG
#include "../cpu_lr35902.cpp"

static int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...) do { ++g_checks; if (!(cond)) { ++g_failures; \
	std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// -----------------------------------------------------------------------------
// A flat 64 KB machine that records the bus.
// -----------------------------------------------------------------------------
struct Bus {
	uint8_t mem[0x10000];
	int     mcycles = 0;
	struct Access { int mcycle; bool write; uint16_t addr; uint8_t v; };
	std::vector<Access> log;
	bool    saw_write_pending = false;
	uint16_t pending_addr = 0;
	uint8_t  pending_value = 0;
	int      stop_calls = 0;
	bool     stop_result = false;
	cpu_lr35902* cpu = nullptr;
};

static uint8_t bus_read(void* u, uint16_t a)
{
	Bus* b = static_cast<Bus*>(u);
	b->log.push_back({ b->mcycles, false, a, b->mem[a] });
	return b->mem[a];
}
static void bus_write(void* u, uint16_t a, uint8_t v)
{
	Bus* b = static_cast<Bus*>(u);
	b->log.push_back({ b->mcycles, true, a, v });
	b->mem[a] = v;
}
static void bus_tick(void* u)
{
	Bus* b = static_cast<Bus*>(u);
	++b->mcycles;
	if (b->cpu && b->cpu->write_pending) {
		b->saw_write_pending = true;
		b->pending_addr  = b->cpu->write_addr;
		b->pending_value = b->cpu->write_value;
	}
}
static void bus_pause(void* u)   // a host that stalls the CPU after a fetch (CGB HDMA)
{
	Bus* b = static_cast<Bus*>(u);
	for (int i = 0; i < 8; ++i) { bus_tick(b); b->cpu->access_clock += 4; }
}
static bool bus_stop(void* u)
{
	Bus* b = static_cast<Bus*>(u);
	++b->stop_calls;
	return b->stop_result;
}

struct Machine {
	Bus bus;
	cpu_lr35902 cpu;
	Machine() : cpu(bus_read, bus_write, &bus)
	{
		std::memset(bus.mem, 0, sizeof(bus.mem));
		bus.cpu = &cpu;
		cpu.set_tick_callback(bus_tick);
		cpu.reg_PC = 0xC000;
		cpu.reg_SP = 0xD000;
	}
	void load(std::initializer_list<uint8_t> bytes, uint16_t at = 0xC000)
	{
		for (uint8_t v : bytes) bus.mem[at++] = v;
	}
	// One instruction (or one interrupt dispatch, or one halted M-cycle).
	int step()
	{
		bus.log.clear();
		int before = bus.mcycles;
		cpu.exec(1);
		return (bus.mcycles - before) * 4;
	}
	uint8_t& r(int i) { return cpu.reg8[i]; }
};

// -----------------------------------------------------------------------------
// Timing tables (T-states), from the documentation. 0 = not a plain opcode
// here (illegal, HALT, STOP, CB prefix: tested on their own).
// For conditionals the table holds the not-taken time; TAKEN holds the other.
// -----------------------------------------------------------------------------
static const int T_MAIN[256] = {
//   0   1   2   3   4   5   6   7   8   9   A   B   C   D   E   F
	 4, 12,  8,  8,  4,  4,  8,  4, 20,  8,  8,  8,  4,  4,  8,  4,   // 0x
	 0, 12,  8,  8,  4,  4,  8,  4, 12,  8,  8,  8,  4,  4,  8,  4,   // 1x
	 8, 12,  8,  8,  4,  4,  8,  4,  8,  8,  8,  8,  4,  4,  8,  4,   // 2x
	 8, 12,  8,  8, 12, 12, 12,  4,  8,  8,  8,  8,  4,  4,  8,  4,   // 3x
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // 4x
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // 5x
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // 6x
	 8,  8,  8,  8,  8,  8,  0,  8,  4,  4,  4,  4,  4,  4,  8,  4,   // 7x
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // 8x
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // 9x
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // Ax
	 4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,   // Bx
	 8, 12, 12, 16, 12, 16,  8, 16,  8, 16, 12,  0, 12, 24,  8, 16,   // Cx
	 8, 12, 12,  0, 12, 16,  8, 16,  8, 16, 12,  0, 12,  0,  8, 16,   // Dx
	12, 12,  8,  0,  0, 16,  8, 16, 16,  4, 16,  0,  0,  0,  8, 16,   // Ex
	12, 12,  8,  4,  0, 16,  8, 16, 12,  8, 16,  4,  0,  0,  8, 16,   // Fx
};

struct Cond { uint8_t op; int cc; int taken; };   // cc: 0 NZ, 1 Z, 2 NC, 3 C
static const Cond CONDS[] = {
	{0x20,0,12},{0x28,1,12},{0x30,2,12},{0x38,3,12},   // JR cc
	{0xC0,0,20},{0xC8,1,20},{0xD0,2,20},{0xD8,3,20},   // RET cc
	{0xC2,0,16},{0xCA,1,16},{0xD2,2,16},{0xDA,3,16},   // JP cc
	{0xC4,0,24},{0xCC,1,24},{0xD4,2,24},{0xDC,3,24},   // CALL cc
};

static bool cond_true(int cc, uint8_t f)
{
	switch (cc) {
	case 0: return !(f & 0x80);
	case 1: return  (f & 0x80) != 0;
	case 2: return !(f & 0x10);
	default: return (f & 0x10) != 0;
	}
}

static void test_timing()
{
	for (int op = 0; op < 256; ++op) {
		if (!T_MAIN[op]) continue;
		for (uint8_t f : { (uint8_t)0x00, (uint8_t)0xF0 }) {
			Machine m;
			m.load({ (uint8_t)op, 0x00, 0x00 });
			m.r(cpu_lr35902::FLAGS) = f;
			int expect = T_MAIN[op];
			for (const Cond& c : CONDS)
				if (c.op == op && cond_true(c.cc, f)) expect = c.taken;
			int got = m.step();
			CHECK(got == expect, "opcode %02X with F=%02X: %d T, expected %d", op, f, got, expect);
		}
	}
	for (int op = 0; op < 256; ++op) {
		Machine m;
		m.load({ 0xCB, (uint8_t)op });
		m.r(cpu_lr35902::H) = 0xC1;   // (HL) somewhere harmless
		int expect = (op & 7) != 6 ? 8 : (op >= 0x40 && op < 0x80) ? 12 : 16;
		int got = m.step();
		CHECK(got == expect, "opcode CB %02X: %d T, expected %d", op, got, expect);
	}
}

// -----------------------------------------------------------------------------
// Bus order
// -----------------------------------------------------------------------------
static void test_bus_order()
{
	{	// LD A,(a16): fetch, low, high, data read - one per M-cycle, at its end.
		Machine m;
		m.load({ 0xFA, 0x34, 0x12 });
		m.bus.mem[0x1234] = 0x5A;
		m.step();
		CHECK(m.r(cpu_lr35902::A) == 0x5A, "LD A,(a16) loaded %02X", m.r(cpu_lr35902::A));
		CHECK(m.bus.log.size() == 4, "LD A,(a16): %d accesses", (int)m.bus.log.size());
		if (m.bus.log.size() == 4) {
			for (int i = 0; i < 4; ++i)
				CHECK(m.bus.log[i].mcycle == i + 1, "LD A,(a16) access %d in M-cycle %d", i, m.bus.log[i].mcycle);
			CHECK(m.bus.log[3].addr == 0x1234 && !m.bus.log[3].write, "LD A,(a16) data access");
		}
	}
	{	// PUSH BC: internal M-cycle, then high byte to SP-1, then low byte to SP-2.
		Machine m;
		m.load({ 0xC5 });
		m.r(cpu_lr35902::B) = 0x12; m.r(cpu_lr35902::C) = 0x34;
		m.step();
		std::vector<Bus::Access> w;
		for (auto& a : m.bus.log) if (a.write) w.push_back(a);
		CHECK(w.size() == 2 && w[0].addr == 0xCFFF && w[0].v == 0x12 && w[1].addr == 0xCFFE && w[1].v == 0x34,
		      "PUSH BC writes");
		CHECK(w.size() == 2 && w[0].mcycle == 3 && w[1].mcycle == 4, "PUSH BC writes in M-cycles 3 and 4");
		CHECK(m.cpu.reg_SP == 0xCFFE, "PUSH BC SP=%04X", m.cpu.reg_SP);
	}
	{	// The tick before a write sees it as pending.
		Machine m;
		m.load({ 0xE0, 0x47 });   // LDH ($FF47),A
		m.r(cpu_lr35902::A) = 0xE4;
		m.step();
		CHECK(m.bus.saw_write_pending && m.bus.pending_addr == 0xFF47 && m.bus.pending_value == 0xE4,
		      "write_pending seen by the tick of the write's M-cycle");
		CHECK(!m.cpu.write_pending, "write_pending cleared after the write");
	}
}

// -----------------------------------------------------------------------------
// Instructions with tricky flags
// -----------------------------------------------------------------------------
static void test_alu()
{
	{	// ADD A then DAA: $15 + $27 = $42 in BCD.
		Machine m;
		m.load({ 0xC6, 0x27, 0x27 });
		m.r(cpu_lr35902::A) = 0x15;
		m.step(); m.step();
		CHECK(m.r(cpu_lr35902::A) == 0x42, "DAA after ADD: A=%02X", m.r(cpu_lr35902::A));
	}
	{	// SUB then DAA: $42 - $15 = $27, N set.
		Machine m;
		m.load({ 0xD6, 0x15, 0x27 });
		m.r(cpu_lr35902::A) = 0x42;
		m.step(); m.step();
		CHECK(m.r(cpu_lr35902::A) == 0x27, "DAA after SUB: A=%02X", m.r(cpu_lr35902::A));
		CHECK((m.r(cpu_lr35902::FLAGS) & 0x40) != 0, "DAA keeps N");
	}
	{	// $99 + $01 = $00 with carry.
		Machine m;
		m.load({ 0xC6, 0x01, 0x27 });
		m.r(cpu_lr35902::A) = 0x99;
		m.step(); m.step();
		CHECK(m.r(cpu_lr35902::A) == 0x00 && (m.r(cpu_lr35902::FLAGS) & 0x90) == 0x90,
		      "DAA $99+$01: A=%02X F=%02X", m.r(cpu_lr35902::A), m.r(cpu_lr35902::FLAGS));
	}
	{	// ADD SP,r8: flags from the low byte, Z and N always clear.
		Machine m;
		m.load({ 0xE8, 0x01 });
		m.cpu.reg_SP = 0x00FF;
		m.r(cpu_lr35902::FLAGS) = 0xC0;
		m.step();
		CHECK(m.cpu.reg_SP == 0x0100 && m.r(cpu_lr35902::FLAGS) == 0x30,
		      "ADD SP,1 from $00FF: SP=%04X F=%02X", m.cpu.reg_SP, m.r(cpu_lr35902::FLAGS));
	}
	{
		Machine m;
		m.load({ 0xE8, 0xFF });   // -1
		m.cpu.reg_SP = 0x0000;
		m.step();
		CHECK(m.cpu.reg_SP == 0xFFFF && m.r(cpu_lr35902::FLAGS) == 0x00,
		      "ADD SP,-1 from $0000: SP=%04X F=%02X", m.cpu.reg_SP, m.r(cpu_lr35902::FLAGS));
	}
	{	// LD HL,SP+r8
		Machine m;
		m.load({ 0xF8, 0xFE });   // -2: $02 + $FE carries out of bits 3 and 7
		m.cpu.reg_SP = 0x1002;
		m.step();
		uint16_t hl = (uint16_t)(m.r(cpu_lr35902::H) << 8 | m.r(cpu_lr35902::L));
		CHECK(hl == 0x1000 && m.r(cpu_lr35902::FLAGS) == 0x30 && m.cpu.reg_SP == 0x1002,
		      "LD HL,SP-2 from $1002: HL=%04X F=%02X", hl, m.r(cpu_lr35902::FLAGS));
	}
	{	// POP AF: the low nibble of F reads back as 0.
		Machine m;
		m.load({ 0xF1, 0xF5 });   // POP AF, PUSH AF
		m.bus.mem[0xD000] = 0xFF; m.bus.mem[0xD001] = 0x12;
		m.step();
		CHECK(m.r(cpu_lr35902::A) == 0x12 && (m.r(cpu_lr35902::FLAGS) & 0xF0) == 0xF0, "POP AF");
		m.step();
		CHECK(m.bus.mem[0xD000] == 0xF0, "PUSH AF after POP AF of $FF pushes F=%02X", m.bus.mem[0xD000]);
	}
	{	// A small loop: sum 1..10 into A.
		Machine m;
		m.load({ 0xAF, 0x06, 0x0A, 0x80, 0x05, 0x20, 0xFC, 0x76 });   // XOR A; LD B,10; ADD B; DEC B; JR NZ,-4; HALT
		for (int i = 0; i < 64 && !m.cpu.halted; ++i) m.step();
		CHECK(m.r(cpu_lr35902::A) == 55, "loop sum: A=%d", m.r(cpu_lr35902::A));
	}
}

// -----------------------------------------------------------------------------
// Interrupts, EI, HALT, STOP
// -----------------------------------------------------------------------------
static void test_interrupts()
{
	{	// Dispatch: 20 T, PC to the vector, IF bit cleared, IME off, PC pushed.
		Machine m;
		m.load({ 0x00 });
		m.cpu.IME = true; m.cpu.IE = 0x04; m.cpu.IF = 0x04;   // timer
		int t = m.step();
		CHECK(t == 20, "interrupt dispatch %d T", t);
		CHECK(m.cpu.reg_PC == 0x0050, "dispatch PC=%04X", m.cpu.reg_PC);
		CHECK(m.cpu.IF == 0 && !m.cpu.IME, "dispatch clears IF bit and IME");
		CHECK(m.cpu.reg_SP == 0xCFFE && m.bus.mem[0xCFFF] == 0xC0 && m.bus.mem[0xCFFE] == 0x00,
		      "dispatch pushes $C000");
	}
	{	// Priority: the lowest bit wins.
		Machine m;
		m.load({ 0x00 });
		m.cpu.IME = true; m.cpu.IE = 0x1F; m.cpu.IF = 0x12;
		m.step();
		CHECK(m.cpu.reg_PC == 0x0048 && m.cpu.IF == 0x10, "priority: PC=%04X IF=%02X", m.cpu.reg_PC, m.cpu.IF);
	}
	{	// EI takes effect after the next instruction.
		Machine m;
		m.load({ 0xFB, 0x00, 0x00 });
		m.cpu.IE = 0x01; m.cpu.IF = 0x01;
		m.step();   // EI
		CHECK(m.cpu.reg_PC == 0xC001, "after EI PC=%04X", m.cpu.reg_PC);
		m.step();   // the NOP after EI still runs
		CHECK(m.cpu.reg_PC == 0xC002, "instruction after EI runs: PC=%04X", m.cpu.reg_PC);
		m.step();   // now the interrupt
		CHECK(m.cpu.reg_PC == 0x0040 && m.bus.mem[0xCFFE] == 0x02, "interrupt after EI+1: PC=%04X", m.cpu.reg_PC);
	}
	{	// DI right after EI: no interrupt.
		Machine m;
		m.load({ 0xFB, 0xF3, 0x00 });
		m.cpu.IE = 0x01; m.cpu.IF = 0x01;
		m.step(); m.step(); m.step();
		CHECK(m.cpu.reg_PC == 0xC003, "EI DI: no interrupt, PC=%04X", m.cpu.reg_PC);
	}
	{	// HALT with IME off wakes on a pending interrupt and goes on without dispatch.
		Machine m;
		m.load({ 0x76, 0x3C });   // HALT; INC A
		m.cpu.IE = 0x01;
		m.step();
		CHECK(m.cpu.halted, "HALT halts");
		for (int i = 0; i < 4; ++i) m.step();
		CHECK(m.cpu.halted, "still halted with nothing pending");
		m.cpu.IF = 0x01;
		for (int i = 0; i < 4 && m.cpu.reg_PC != 0xC002; ++i) m.step();
		CHECK(!m.cpu.halted && m.cpu.reg_PC == 0xC002 && m.r(cpu_lr35902::A) == 1,
		      "HALT wake, IME off: PC=%04X A=%d", m.cpu.reg_PC, m.r(cpu_lr35902::A));
	}
	{	// HALT, IME on, interrupt in the M-cycle right after HALT: it counts as
		// arriving during HALT, so the dispatch returns to the HALT itself.
		Machine m;
		m.load({ 0x76, 0x00 });
		m.cpu.IME = true; m.cpu.IE = 0x01;
		m.step();
		m.cpu.IF = 0x01;
		for (int i = 0; i < 6 && m.cpu.reg_PC != 0x0040; ++i) m.step();
		CHECK(m.cpu.reg_PC == 0x0040 && m.bus.mem[0xCFFE] == 0x00 && m.bus.mem[0xCFFF] == 0xC0,
		      "HALT, IME on, early interrupt: pushed %02X%02X", m.bus.mem[0xCFFF], m.bus.mem[0xCFFE]);
	}
	{	// HALT bug: IME off with an interrupt already pending - the next byte is read twice.
		Machine m;
		m.load({ 0x76, 0x3C, 0x00 });   // HALT; INC A; NOP
		m.cpu.IE = 0x01; m.cpu.IF = 0x01;
		m.step(); m.step(); m.step();
		CHECK(!m.cpu.halted && m.r(cpu_lr35902::A) == 2 && m.cpu.reg_PC == 0xC002,
		      "HALT bug: A=%d PC=%04X", m.r(cpu_lr35902::A), m.cpu.reg_PC);
	}
	{	// HALT with IME on: wake and dispatch; the return address is after HALT.
		Machine m;
		m.load({ 0x76, 0x00 });
		m.cpu.IME = true; m.cpu.IE = 0x01;
		m.step();
		for (int i = 0; i < 4; ++i) m.step();
		m.cpu.IF = 0x01;
		for (int i = 0; i < 6 && m.cpu.reg_PC != 0x0040; ++i) m.step();
		CHECK(m.cpu.reg_PC == 0x0040 && m.bus.mem[0xCFFE] == 0x01 && m.bus.mem[0xCFFF] == 0xC0,
		      "HALT, IME on: PC=%04X, pushed %02X%02X", m.cpu.reg_PC, m.bus.mem[0xCFFF], m.bus.mem[0xCFFE]);
	}
	{	// Post-fetch pause: the time counts, the self-check does not report it.
		Machine m;
		m.cpu.set_post_fetch_callback(bus_pause);
		m.load({ 0x00 });
		int t = m.step();
		CHECK(t == 4 + 32, "NOP with an 8 M-cycle post-fetch pause: %d T", t);
	}
	{	// STOP without a callback: stopped, one M-cycle per step.
		Machine m;
		m.load({ 0x10, 0x00 });
		int t = m.step();
		CHECK(t == 8, "STOP: %d T (the fetch and the byte after it)", t);
		CHECK(m.cpu.stopped && m.cpu.reg_PC == 0xC002, "STOP: stopped=%d PC=%04X", m.cpu.stopped, m.cpu.reg_PC);
		CHECK(m.step() == 4, "stopped step is one M-cycle");
	}
	{	// STOP with the callback returning true (CGB speed switch): halted for the pause.
		Machine m;
		m.cpu.set_stop_callback(bus_stop);
		m.bus.stop_result = true;
		m.cpu.cgb_halt_timing = true;
		m.load({ 0x10, 0x00 });
		m.step();
		CHECK(m.bus.stop_calls == 1 && !m.cpu.stopped && m.cpu.halted && m.cpu.speed_switch_halt > 0,
		      "STOP speed switch: halted=%d pause=%d", m.cpu.halted, m.cpu.speed_switch_halt);
	}
	{	// STOP with the callback returning false: an ordinary STOP.
		Machine m;
		m.cpu.set_stop_callback(bus_stop);
		m.load({ 0x10, 0x00 });
		m.step();
		CHECK(m.bus.stop_calls == 1 && m.cpu.stopped, "STOP, callback false: stopped=%d", m.cpu.stopped);
	}
}

int main()
{
	test_timing();
	test_bus_order();
	test_alu();
	test_interrupts();
	CHECK(g_log_errors == 0, "the core's timing self-check reported %d mismatches", g_log_errors);
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
