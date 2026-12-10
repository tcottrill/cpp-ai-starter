// SPDX-License-Identifier: MIT
// Copyright (C) 2025-2026 Tim Cottrill
// Standalone assert-runner for the MC68000 base-cycle table (s_cycles) built by
// build_cycles() in cpu_m68000.cpp. Build & run with tests/build_and_run.bat
// (MSVC) or tests/build_and_run_linux.sh (g++). The test TU defines CPU_M68000_NO_LOG and includes the
// core's .cpp so its file-static tables are visible.
//
// Expected values are written from the Motorola M68000 User's Manual Section 8
// (Tables 8-1 .. 8-14), not from the core, so a wrong cell shows up as a
// mismatch instead of agreeing with itself. The table holds the static part of
// each instruction time (instruction + effective-address time); value-dependent
// extras (MOVEM 4n/8n, shift 2n, MULU/MULS 2n, taken/not-taken, exceptions)
// are charged at run time and are not in the table.
#define CPU_M68000_NO_LOG
#include <cstdio>
#include <cstdarg>
#include <cstring>

// Test hook: the core's LOG_INFO / LOG_DEBUG lines are counted here (the engine logger is not
// linked), and the last Info line is kept, so the fault-diagnostics tests can check what is logged.
static int  g_info_lines = 0, g_debug_lines = 0;
static char g_last_info[256];
static void test_log_info(const char* fmt, ...)
{
	va_list ap; va_start(ap, fmt);
	std::vsnprintf(g_last_info, sizeof(g_last_info), fmt, ap);
	va_end(ap);
	++g_info_lines;
}
#define LOG_INFO(...)  test_log_info(__VA_ARGS__)
#define LOG_DEBUG(...) (++g_debug_lines)

#include "../cpu_m68000.cpp"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK_EQ(got, want, ...) do { ++g_checks; \
    long long g_ = (long long)(got), w_ = (long long)(want); \
    if (g_ != w_) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
        std::printf(__VA_ARGS__); \
        std::printf("  got %lld, want %lld\n", g_, w_); \
        ++g_failures; } \
} while (0)

struct Row { uint16_t op; int cycles; const char* name; };

static const Row kRows[] = {
	// MOVE (Tables 8-2, 8-3)
	{0x2210, 12, "MOVE.L (A0),D1"}, {0x3080, 8, "MOVE.W D0,(A0)"}, {0x2F00, 12, "MOVE.L D0,-(A7)"},
	{0x23F9, 36, "MOVE.L abs.L,abs.L"}, {0x103C, 8, "MOVE.B #,D0"},
	// ADD / CMP / EOR (Table 8-4)
	{0xD081, 8, "ADD.L D1,D0"}, {0xD090, 14, "ADD.L (A0),D0"}, {0xD0BC, 16, "ADD.L #,D0"},
	{0xD150, 12, "ADD.W D0,(A0)"}, {0xD1C0, 8, "ADDA.L D0,A0"}, {0xD0C0, 8, "ADDA.W D0,A0"},
	{0xD1D0, 14, "ADDA.L (A0),A0"}, {0xB090, 14, "CMP.L (A0),D0"}, {0xB181, 8, "EOR.L D0,D1"},
	// Immediate (Table 8-5)
	{0x0280, 16, "ANDI.L #,D0 (hardware 16; manual prints 14)"}, {0x0080, 16, "ORI.L #,D0"}, {0x0C80, 14, "CMPI.L #,D0"},
	{0x0C90, 20, "CMPI.L #,(A0)"}, {0x0C50, 12, "CMPI.W #,(A0)"}, {0x5048, 8, "ADDQ.W #8,A0"},
	{0x5088, 8, "ADDQ.L #8,A0"}, {0x5050, 12, "ADDQ.W #8,(A0)"}, {0x7001, 4, "MOVEQ"},
	// LEA / JMP / JSR / PEA (Table 8-10)
	{0x41D0, 4, "LEA (A0),A0"}, {0x41F9, 12, "LEA abs.L,A0"}, {0x4ED0, 8, "JMP (A0)"},
	{0x4E90, 16, "JSR (A0)"}, {0x4EB9, 20, "JSR abs.L"}, {0x4850, 12, "PEA (A0)"}, {0x4868, 16, "PEA d(A0)"},
	// Single operand (Table 8-6)
	{0x4280, 6, "CLR.L D0"}, {0x4290, 20, "CLR.L (A0)"}, {0x4250, 12, "CLR.W (A0)"},
	{0x4AD0, 14, "TAS (A0) (10 = prefetch 4 + idle 2 + write 4; the read of the RMW cycle is the EA time; manual prints 14 + EA)"}, {0x4AC0, 4, "TAS D0"}, {0x4A90, 12, "TST.L (A0)"},
	{0x4800, 6, "NBCD D0"}, {0x4480, 6, "NEG.L D0"},
	// Shift / multiply / divide (Tables 8-7, 8-4)
	{0xE188, 8, "LSL.L #8,D0"}, {0xE1D0, 12, "ASL (A0)"}, {0xC0C1, 38, "MULU D1,D0"},
	{0xC0D0, 42, "MULU (A0),D0"}, {0x80C1, 140, "DIVU D1,D0"}, {0x81D0, 162, "DIVS (A0),D0"},
	// MOVEM (Table 8-10), base without 4n/8n
	{0x48E7, 8, "MOVEM.L regs,-(A7)"}, {0x4CDF, 12, "MOVEM.L (A7)+,regs"}, {0x4CA8, 16, "MOVEM.W d(A0),regs"},
	// Bit operations (Table 8-8), MOVEP (Table 8-13)
	{0x0100, 6, "BTST D0,D0"}, {0x0110, 8, "BTST D0,(A0)"}, {0x0800, 10, "BTST #,D0"},
	{0x08D0, 16, "BSET #,(A0)"}, {0x0180, 10, "BCLR D0,D0 (table = manual max; -2 for bit < 16 at run time)"}, {0x033C, 10, "BTST D1,#imm"}, {0x01C8, 24, "MOVEP.L D0,d(A0)"},
	// Multiprecision (Table 8-11)
	{0xD380, 8, "ADDX.L D0,D1"}, {0xD388, 30, "ADDX.L -(A0),-(A1)"}, {0xB348, 12, "CMPM.W (A0)+,(A1)+"},
	{0xC300, 6, "ABCD D0,D1"},
	// Miscellaneous (Table 8-12)
	{0x46C0, 12, "MOVE D0,SR"}, {0x40C0, 6, "MOVE SR,D0"}, {0x40D0, 12, "MOVE SR,(A0)"},
	{0x027C, 20, "ANDI #,SR"}, {0x4E50, 16, "LINK"}, {0x4E58, 12, "UNLK"}, {0x4840, 4, "SWAP"},
	{0xC141, 6, "EXG D0,D1"}, {0x48C0, 4, "EXT.L"},
	{0x4E75, 16, "RTS"}, {0x4E73, 20, "RTE"}, {0x4E77, 20, "RTR"}, {0x4E71, 4, "NOP"},
	{0x4E70, 132, "RESET"}, {0x4E72, 4, "STOP"}, {0x4180, 10, "CHK D0,D0"},
	// Conditional (Table 8-9)
	{0x6002, 10, "BRA.B"}, {0x6600, 10, "BNE.W"}, {0x6102, 18, "BSR.B"}, {0x51C8, 10, "DBF"},
	{0x50C0, 4, "ST D0"}, {0x50D0, 12, "ST (A0)"}, {0x51D0, 12, "SF (A0)"},
	// More single-operand, compare, quick, extended
	{0xB1C0, 6, "CMPA.L D0,A0"}, {0xB0D0, 10, "CMPA.W (A0),A0"}, {0x5348, 8, "SUBQ.W #1,A0"},
	{0x5380, 8, "SUBQ.L #1,D0"}, {0x9340, 4, "SUBX.W D0,D1"}, {0x8308, 18, "SBCD -(A0),-(A1)"},
	{0x4090, 20, "NEGX.L (A0)"}, {0x4640, 4, "NOT.W D0"},
	{0x44D0, 16, "MOVE (A0),CCR"}, {0x4E60, 4, "MOVE An,USP"}, {0x4880, 4, "EXT.W"},
	{0x0108, 16, "MOVEP.W d(A0),D0"},
	// Indexed / PC-relative addressing
	{0x3230, 14, "MOVE.W d(A0,D0),D1"}, {0x323A, 12, "MOVE.W d(PC),D1"}, {0x223B, 18, "MOVE.L d(PC,D0),D1"},
	{0x41FA, 8, "LEA d(PC),A0"}, {0x4EFB, 14, "JMP d(PC,D0)"},
	// Fallbacks for encodings the handlers run (or reject at run time) without a table row
	{0x4E40, 4, "TRAP #0 (fallback)"}, {0x7100, 4, "MOVEQ bit 8 set (fallback)"},
	{0x41C0, 4, "LEA D0,A0 ((An) column)"},
};

static void test_table_values()
{
	for (const Row& r : kRows)
		CHECK_EQ(s_cycles[r.op], r.cycles, "%04X %s", r.op, r.name);
}

static void test_table_coverage()
{
	int violations = 0;
	for (uint32_t i = 0; i < 65536; ++i) {
		const bool illegal = (s_optable[i] == op_illegal);
		const bool ok = illegal ? (s_cycles[i] == 0) : (s_cycles[i] != 0);
		++g_checks;
		if (!ok) {
			++g_failures;
			if (++violations <= 20)
				std::printf("FAIL coverage: op %04X dispatch %s, s_cycles = %d\n",
					(unsigned)i, illegal ? "illegal" : "legal", (int)s_cycles[i]);
		}
	}
	if (violations > 20) std::printf("... %d coverage violations in total\n", violations);
}

// ---------------------------------------------------------------------------
// Execution tests: run one instruction on a real core and check the cycles it
// charges (exec() return value). Expected values are from the M68000 User's
// Manual Section 8 and the settled totals in the timing design notes.
// ---------------------------------------------------------------------------
#include <functional>
#include <initializer_list>

static uint8_t g_ram[0x100000];
static MemoryReadByte  g_rb[] = { {0, 0xFFFFF, nullptr, g_ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryWriteByte g_wb[] = { {0, 0xFFFFF, nullptr, g_ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryReadWord  g_rw[] = { {0, 0xFFFFF, nullptr, g_ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };
static MemoryWriteWord g_ww[] = { {0, 0xFFFFF, nullptr, g_ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };

static void ram_word(uint32_t addr, uint32_t v) { M68K_MEM_WRITE_WORD(g_ram, addr, v); }

// Resets the RAM image: SP = 0x80000, PC = 0x1000, then the code at 0x1000.
static void load_image(std::initializer_list<uint16_t> code)
{
	std::memset(g_ram, 0, sizeof(g_ram));
	ram_word(0, 0x0008); ram_word(2, 0x0000);        // initial SP 0x00080000
	ram_word(4, 0x0000); ram_word(6, 0x1000);        // initial PC 0x00001000
	uint32_t a = 0x1000;
	for (uint16_t w : code) { ram_word(a, w); a += 2; }
}

// Runs exactly one instruction (A0 = 0x2000) and returns the cycles it charged.
static int run1(std::initializer_list<uint16_t> code, std::function<void(cpu_m68000&)> setup = nullptr)
{
	load_image(code);
	cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
	c.dar[8] = 0x2000;
	if (setup) setup(c);
	return c.exec(1);
}

// The code list and optional setup lambda travel together in __VA_ARGS__ (the
// braced list contains commas).
#define RUN1(want, name, ...) CHECK_EQ(run1(__VA_ARGS__), want, "%s", name)

static void test_execution()
{
	auto user = [](cpu_m68000& c) { c.set_sr(0x0000); };

	// MOVEM: base + 4n (word) / 8n (long) per register moved.
	RUN1(128, "MOVEM.L D0-D7/A0-A6,-(A7)", {0x48E7, 0xFFFE});
	RUN1(28,  "MOVEM.W (A7)+,D0-D3",       {0x4C9F, 0x000F});
	RUN1(28,  "MOVEM.L (A0),D0/D1",        {0x4CD0, 0x0003});

	// Shifts: table + 2n.
	RUN1(24,  "LSL.L #8,D0", {0xE188});
	RUN1(12,  "LSR.W D1,D0 (D1=3)",  {0xE268}, [](cpu_m68000& c) { c.dar[1] = 3; });
	RUN1(6,   "LSR.W D1,D0 (D1=0)",  {0xE268}, [](cpu_m68000& c) { c.dar[1] = 0; });
	RUN1(134, "ASL.L D1,D0 (D1=63)", {0xE3A0}, [](cpu_m68000& c) { c.dar[1] = 63; });

	// MULU / MULS: 38 + EA + 2n.
	RUN1(38, "MULU D1,D0 (0)",      {0xC0C1}, [](cpu_m68000& c) { c.dar[1] = 0; });
	RUN1(70, "MULU D1,D0 (FFFF)",   {0xC0C1}, [](cpu_m68000& c) { c.dar[1] = 0xFFFF; });
	RUN1(54, "MULU D1,D0 (5555)",   {0xC0C1}, [](cpu_m68000& c) { c.dar[1] = 0x5555; });
	RUN1(70, "MULS D1,D0 (5555)",   {0xC1C1}, [](cpu_m68000& c) { c.dar[1] = 0x5555; });
	RUN1(40, "MULS D1,D0 (FFFF)",   {0xC1C1}, [](cpu_m68000& c) { c.dar[1] = 0xFFFF; });
	RUN1(38, "MULS D1,D0 (0)",      {0xC1C1}, [](cpu_m68000& c) { c.dar[1] = 0; });

	// Bcc / BRA / BSR.
	RUN1(10, "BEQ.B taken",     {0x6702},         [](cpu_m68000& c) { c.flag_z = 1; });
	RUN1(8,  "BEQ.B not taken", {0x6702},         [](cpu_m68000& c) { c.flag_z = 0; });
	RUN1(10, "BEQ.W taken",     {0x6700, 0x0004}, [](cpu_m68000& c) { c.flag_z = 1; });
	RUN1(12, "BEQ.W not taken", {0x6700, 0x0004}, [](cpu_m68000& c) { c.flag_z = 0; });
	RUN1(10, "BRA.B",           {0x6002});
	RUN1(18, "BSR.W",           {0x6100, 0x0004});

	// DBcc.
	RUN1(10, "DBF D0=5",      {0x51C8, 0xFFFE}, [](cpu_m68000& c) { c.dar[0] = 5; });
	RUN1(14, "DBF D0=0",      {0x51C8, 0xFFFE}, [](cpu_m68000& c) { c.dar[0] = 0; });
	RUN1(12, "DBT (cc true)", {0x50C8, 0xFFFE});

	// Scc.
	RUN1(6,  "ST D0",   {0x50C0});
	RUN1(4,  "SF D0",   {0x51C0});
	RUN1(12, "ST (A0)", {0x50D0});

	// CHK.
	RUN1(10, "CHK D1,D0 in range", {0x4181}, [](cpu_m68000& c) { c.dar[0] = 1; c.dar[1] = 5; });

	// Exceptions: the settled totals replace base + exception.
	RUN1(34, "TRAP #0", {0x4E40});
	RUN1(4,  "TRAPV V=0", {0x4E76}, [](cpu_m68000& c) { c.flag_v = 0; });
	RUN1(34, "TRAPV V=1", {0x4E76}, [](cpu_m68000& c) { c.flag_v = 1; });
	RUN1(34, "ILLEGAL", {0x4AFC});
	RUN1(34, "line A",  {0xA000});
	RUN1(34, "line F",  {0xF000});
	RUN1(34, "MOVE D0,SR in user mode", {0x46C0}, user);
	RUN1(34, "STOP in user mode", {0x4E72, 0x2000}, user);
	RUN1(38, "DIVU D1,D0 by zero",   {0x80C1}, [](cpu_m68000& c) { c.dar[1] = 0; });
	RUN1(42, "DIVU (A0),D0 by zero", {0x80D0}, [](cpu_m68000&) { ram_word(0x2000, 0); });
	RUN1(38, "DIVS D1,D0 by zero",   {0x81C1}, [](cpu_m68000& c) { c.dar[1] = 0; });

	// Privileged and run-time illegal paths: 34 total.
	RUN1(34, "RESET in user mode",       {0x4E70}, user);
	RUN1(34, "MOVE A0,USP in user mode", {0x4E60}, user);
	RUN1(34, "MOVE USP,A0 in user mode", {0x4E68}, user);
	RUN1(34, "ORI #,SR in user mode",    {0x007C, 0x0000}, user);
	RUN1(34, "MOVEQ bit 8 set (run-time illegal)", {0x7100});
	RUN1(34, "OR opmode 5 mode 0 (run-time illegal)", {0x8140});

	// DIVU / DIVS: exact time (Dn source, EA = 0).
	RUN1(136, "DIVU D1,D0 0/1",        {0x80C1}, [](cpu_m68000& c) { c.dar[0] = 0; c.dar[1] = 1; });
	RUN1(10,  "DIVU D1,D0 overflow",   {0x80C1}, [](cpu_m68000& c) { c.dar[0] = 0x00010000; c.dar[1] = 1; });
	RUN1(150, "DIVS D1,D0 0/1",      {0x81C1}, [](cpu_m68000& c) { c.dar[0] = 0; c.dar[1] = 1; });
	RUN1(16,  "DIVS D1,D0 overflow",   {0x81C1}, [](cpu_m68000& c) { c.dar[0] = 0x00010000; c.dar[1] = 1; });
	RUN1(18,  "DIVS D1,D0 0x80000000/-1", {0x81C1}, [](cpu_m68000& c) { c.dar[0] = 0x80000000; c.dar[1] = 0xFFFF; });
	RUN1(divs_cycles(0x8000, 1), "DIVS D1,D0 0x8000/1 (signed overflow)", {0x81C1},
		[](cpu_m68000& c) { c.dar[0] = 0x8000; c.dar[1] = 1; });
	RUN1(140, "DIVU (A0),D0 0/1",      {0x80D0}, [](cpu_m68000& c) { c.dar[0] = 0; ram_word(0x2000, 1); });
	RUN1(42,  "DIVS (A0),D0 by zero",  {0x81D0}, [](cpu_m68000&) { ram_word(0x2000, 0); });

	// Plain table charging.
	RUN1(12, "MOVE.L D0,-(A0)", {0x2100});
	RUN1(4,  "LEA (A0),A1",     {0x43D0});
	RUN1(8,  "JMP (A0)",        {0x4ED0});
	RUN1(20, "JSR abs.L",       {0x4EB9, 0x0000, 0x2000});
	RUN1(4,  "NOP",             {0x4E71});
	RUN1(16, "RTS",             {0x4E75});

	// Interrupt: 44 cycles.
	{
		load_image({0x4E71});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.int_mask = 0;
		c.irq_line(4);
		CHECK_EQ(c.exec(1), 44, "interrupt");
	}

	// STOP: a whole slice counts on the odometer, with or without work before STOP.
	{
		load_image({0x4E72, 0x2000});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		CHECK_EQ(c.exec(100), 100, "STOP slice return");
		CHECK_EQ(c.get_ticks(0), 100, "STOP slice odometer");
		c.irq_line(4);
		CHECK_EQ(c.exec(1), 44, "STOP interrupt wake");
		CHECK_EQ(c.get_ticks(0), 144, "STOP odometer after wake");
	}
	{
		load_image({0x4E71, 0x4E72, 0x2000});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		CHECK_EQ(c.exec(100), 100, "NOP+STOP slice return");
		CHECK_EQ(c.get_ticks(0), 100, "NOP+STOP slice odometer");
	}
}

// Fixes from the SingleStepTests m68000 suite (generated from MAME's chip-microcode 68000).
static void test_singlestep_fixes()
{
	// Bit operations on Dn: the table holds the manual maximum; hardware is 2 clocks less for bit numbers 0-15.
	struct BitRow { uint16_t op; bool imm; int maxc; const char* name; };
	static const BitRow rows[] = {
		{0x0340, false, 8,  "BCHG D1,D0"}, {0x0380, false, 10, "BCLR D1,D0"}, {0x03C0, false, 8,  "BSET D1,D0"},
		{0x0840, true,  12, "BCHG #,D0"},  {0x0880, true,  14, "BCLR #,D0"},  {0x08C0, true,  12, "BSET #,D0"},
	};
	for (const BitRow& r : rows) {
		const int bits[] = { 0, 15, 16, 31, 32, 47, 48 };      // bit number mod 32: 0,15 | 16,31 | 0,15 | 16
		for (int b : bits) {
			const int want = ((b & 31) < 16) ? r.maxc - 2 : r.maxc;
			int got;
			if (r.imm) got = run1({ r.op, (uint16_t)b });
			else       got = run1({ r.op }, [b](cpu_m68000& c) { c.dar[1] = (uint32_t)b; });
			CHECK_EQ(got, want, "%s bit %d", r.name, b);
		}
	}
	// BTST on Dn does not vary with the bit number.
	RUN1(6,  "BTST D1,D0 bit 0",  {0x0300}, [](cpu_m68000& c) { c.dar[1] = 0; });
	RUN1(6,  "BTST D1,D0 bit 20", {0x0300}, [](cpu_m68000& c) { c.dar[1] = 20; });
	RUN1(10, "BTST #0,D0",        {0x0800, 0x0000});
	RUN1(10, "BTST #20,D0",       {0x0800, 0x0014});
	// BTST Dn,#imm: 10 (the 4 + ea_time formula gives 8).
	RUN1(10, "BTST D1,#imm", {0x033C, 0x0001});
	CHECK_EQ(s_cycles[0x033C], 10, "BTST D1,#imm table");
	CHECK_EQ(s_cycles[0x0F3C], 10, "BTST D7,#imm table");
	CHECK_EQ(s_cycles[0x033A], 12, "BTST D1,d(PC) table");

	// ANDI.L #,Dn is 16 like ORI/EORI/ADDI/SUBI.L (the manual prints 14).
	RUN1(16, "ANDI.L #,D0", {0x0280, 0x0000, 0x00FF});
	RUN1(16, "ORI.L #,D0",  {0x0080, 0x0000, 0x00FF});
	CHECK_EQ(s_cycles[0x0280], 16, "ANDI.L #,D0 table");
	CHECK_EQ(s_cycles[0x0287], 16, "ANDI.L #,D7 table");

	// CHK trap taken: Dn > bound is 38 + EA (hardware; the manual prints 40 + EA); Dn < 0 is 40 + EA.
	RUN1(40, "CHK D1,D0 negative (40)", {0x4181}, [](cpu_m68000& c) { c.dar[0] = (uint32_t)-1; c.dar[1] = 5; });
	RUN1(38, "CHK D1,D0 above bound (38)", {0x4181}, [](cpu_m68000& c) { c.dar[0] = 9; c.dar[1] = 5; });
	RUN1(44, "CHK (A0),D0 negative (40 + 4)", {0x4190}, [](cpu_m68000& c) { c.dar[0] = (uint32_t)-1; ram_word(0x2000, 5); });
	RUN1(42, "CHK (A0),D0 above bound (38 + 4)", {0x4190}, [](cpu_m68000& c) { c.dar[0] = 9; ram_word(0x2000, 5); });
	// Dn negative and above a negative bound: 38 + EA.
	RUN1(38, "CHK D1,D0 negative above negative bound (38)", {0x4181}, [](cpu_m68000& c) { c.dar[0] = (uint32_t)-1; c.dar[1] = (uint32_t)-5; });
	// Dn negative, bound - Dn overflows 16 bits (C367 vs 55E0): 38 + EA; no overflow (C354 vs 2BAB): 40 + EA.
	RUN1(38, "CHK D1,D0 C367 vs 55E0 (38)", {0x4181}, [](cpu_m68000& c) { c.dar[0] = 0xC367; c.dar[1] = 0x55E0; });
	RUN1(40, "CHK D1,D0 C354 vs 2BAB (40)", {0x4181}, [](cpu_m68000& c) { c.dar[0] = 0xC354; c.dar[1] = 0x2BAB; });

	// ASR by a register count above the operand width: C = X = the sign bit; LSR still gives 0.
	{
		load_image({ 0xE220 });                                  // ASR.B D1,D0
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 0x80; c.dar[1] = 9; c.flag_c = 0; c.flag_x = 0;
		c.exec(1);
		CHECK_EQ(c.dar[0] & 0xff, 0xFF, "ASR.B 0x80 by 9 result");
		CHECK_EQ(c.flag_c, 1, "ASR.B negative by 9: C");
		CHECK_EQ(c.flag_x, 1, "ASR.B negative by 9: X");
		CHECK_EQ(c.flag_n, 1, "ASR.B negative by 9: N");
	}
	{
		load_image({ 0xE220 });
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 0x7F; c.dar[1] = 9; c.flag_c = 1; c.flag_x = 1;
		c.exec(1);
		CHECK_EQ(c.dar[0] & 0xff, 0x00, "ASR.B 0x7F by 9 result");
		CHECK_EQ(c.flag_c, 0, "ASR.B positive by 9: C");
		CHECK_EQ(c.flag_x, 0, "ASR.B positive by 9: X");
		CHECK_EQ(c.flag_z, 1, "ASR.B positive by 9: Z");
	}
	{
		load_image({ 0xE260 });                                  // ASR.W D1,D0
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 0x8000; c.dar[1] = 40;
		c.exec(1);
		CHECK_EQ(c.flag_c, 1, "ASR.W negative by 40: C");
		CHECK_EQ(c.flag_x, 1, "ASR.W negative by 40: X");
	}
	{
		load_image({ 0xE2A0 });                                  // ASR.L D1,D0
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 0x80000000u; c.dar[1] = 33;
		c.exec(1);
		CHECK_EQ(c.flag_c, 1, "ASR.L negative by 33: C");
		CHECK_EQ(c.flag_x, 1, "ASR.L negative by 33: X");
	}
	{
		load_image({ 0xE228 });                                  // LSR.B D1,D0
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 0x80; c.dar[1] = 9;
		c.exec(1);
		CHECK_EQ(c.flag_c, 0, "LSR.B 0x80 by 9: C stays 0");
		CHECK_EQ(c.flag_x, 0, "LSR.B 0x80 by 9: X stays 0");
	}
	{
		load_image({ 0xE220 });                                  // ASR.B by exactly 8: last bit out is bit 7
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 0x80; c.dar[1] = 8;
		c.exec(1);
		CHECK_EQ(c.flag_c, 1, "ASR.B negative by 8: C");
	}

	// BCD (fx68k / chip microcode behavior): results and flags, including non-BCD inputs and V.
	struct BcdCase { uint16_t op; uint32_t d_dst, d_src; uint32_t ccr_in; uint32_t want_dst; uint32_t ccr_out; const char* name; };
	static const BcdCase bcd[] = {
		{0xC304, 0x7D, 0x1B, 0x10, 0x9F, 0x08, "ABCD D4,D1 7D+1B+X"},              // D1 = dst, D4 = src (Dn in both slots below)
		{0xC105, 0x06, 0xE3, 0x13, 0x50, 0x11, "ABCD D5,D0 06+E3 (non-BCD)"},
		{0xC105, 0x99, 0x01, 0x00, 0x00, 0x11, "ABCD 99+01 -> 00, X C set, Z stays clear (sticky)"},
	};
	for (const BcdCase& t : bcd) {
		const int rx = (t.op >> 9) & 7, ry = t.op & 7;
		load_image({ t.op });
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[rx] = t.d_dst; c.dar[ry] = t.d_src; c.set_sr((uint16_t)(0x2700 | t.ccr_in));
		c.exec(1);
		CHECK_EQ(c.dar[rx] & 0xff, t.want_dst, "%s result", t.name);
		CHECK_EQ(c.make_sr() & 0x1f, t.ccr_out, "%s CCR", t.name);
	}
	{
		load_image({ 0x8B01 });                                  // SBCD D1,D5: bit pattern check via 0x20 - 0x01
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[5] = 0x20; c.dar[1] = 0x01; c.set_sr(0x2704);
		c.exec(1);
		CHECK_EQ(c.dar[5] & 0xff, 0x19, "SBCD 20-01 result");
		CHECK_EQ(c.make_sr() & 0x1f, 0x00, "SBCD 20-01 CCR");
	}
	{
		load_image({ 0x4802 });                                  // NBCD D2, D2 = 80, SR 0004
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[2] = 0x80; c.set_sr(0x2704);
		c.exec(1);
		CHECK_EQ(c.dar[2] & 0xff, 0x20, "NBCD 80 result");
		CHECK_EQ(c.make_sr() & 0x1f, 0x13, "NBCD 80 CCR (X, V, C)");
	}
	{
		load_image({ 0x4802 });                                  // NBCD D2 = 00, X = 0: result 00, C = X = 0, Z kept
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[2] = 0x00; c.set_sr(0x2704);
		c.exec(1);
		CHECK_EQ(c.dar[2] & 0xff, 0x00, "NBCD 00 result");
		CHECK_EQ(c.make_sr() & 0x1f, 0x04, "NBCD 00 CCR (Z kept)");
	}

	// CHK with no trap: N, Z, V, C end up clear and X is kept (fx68k / suite).
	{
		load_image({ 0x4181 });                                  // CHK D1,D0
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 1; c.dar[1] = 5; c.set_sr(0x271F);
		c.exec(1);
		CHECK_EQ(c.make_sr() & 0x1f, 0x10, "CHK no trap: NZVC cleared, X kept");
	}

	// LINK A7,#d pushes the original A7; An other than A7 is unchanged.
	{
		load_image({ 0x4E57, 0xFFF0 });                          // LINK A7,#-16
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		const uint32_t sp0 = c.dar[15];
		c.exec(1);
		const uint32_t pushed = ((uint32_t)M68K_MEM_READ_WORD(g_ram, sp0 - 4) << 16) | M68K_MEM_READ_WORD(g_ram, sp0 - 2);
		CHECK_EQ(pushed, sp0, "LINK A7 pushes the original A7");
		CHECK_EQ(c.dar[15], sp0 - 4 - 16, "LINK A7 final A7");
	}
	{
		load_image({ 0x4E50, 0xFFF0 });                          // LINK A0,#-16
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[8] = 0x12345678;
		const uint32_t sp0 = c.dar[15];
		c.exec(1);
		const uint32_t pushed = ((uint32_t)M68K_MEM_READ_WORD(g_ram, sp0 - 4) << 16) | M68K_MEM_READ_WORD(g_ram, sp0 - 2);
		CHECK_EQ(pushed, 0x12345678u, "LINK A0 pushes A0");
		CHECK_EQ(c.dar[8], sp0 - 4, "LINK A0 frame pointer");
		CHECK_EQ(c.dar[15], sp0 - 4 - 16, "LINK A0 final A7");
	}
}

static void test_div_functions()
{
	CHECK_EQ(divu_cycles(0, 1), 136, "divu_cycles(0,1)");
	CHECK_EQ(divu_cycles(0x00010000, 1), 10, "divu_cycles overflow");
	CHECK_EQ(divu_cycles(0xFFFEFFFF, 0xFFFF), 76, "divu_cycles best case");
	CHECK_EQ(divs_cycles(0, 1), 150, "divs_cycles(0,1)");
	CHECK_EQ(divs_cycles(0x00010000, 1), 16, "divs_cycles overflow");
	CHECK_EQ(divs_cycles((int32_t)0x80000000, 1), 18, "divs_cycles INT_MIN/1");
	CHECK_EQ(divs_cycles((int32_t)0x80000000, -32768), 18, "divs_cycles INT_MIN/-32768");

	// Range sweep over pairs that do not overflow.
	uint32_t seed = 12345;
	auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8 ^ seed << 8; };
	int nu = 0, ns = 0;
	for (int i = 0; i < 100000 && (nu < 10000 || ns < 10000); ++i) {
		uint32_t dv = rnd() * 2654435761u ^ rnd();
		uint16_t dr = (uint16_t)(rnd() >> 3);
		if (dr && (dv >> 16) < dr && nu < 10000) {
			++nu; const int t = divu_cycles(dv, dr);
			CHECK_EQ(t >= 76 && t <= 136, 1, "divu range %08X/%04X = %d", dv, dr, t);
		}
		const int32_t sd = (int32_t)dv; const int16_t sr = (int16_t)dr;
		if (sr) {
			const uint64_t ad = sd < 0 ? (uint64_t)(-(int64_t)sd) : (uint64_t)sd;
			const uint64_t as = sr < 0 ? (uint64_t)(-(int64_t)sr) : (uint64_t)sr;
			if ((ad >> 16) < as && ns < 10000) {
				++ns; const int t = divs_cycles(sd, sr);
				CHECK_EQ(t >= 120 && t <= 156, 1, "divs range %d/%d = %d", sd, sr, t);
			}
		}
	}
	CHECK_EQ(nu >= 1000, 1, "divu sweep sample count %d", nu);
	CHECK_EQ(ns >= 1000, 1, "divs sweep sample count %d", ns);
}

// ---------------------------------------------------------------------------
// RESET hook, RTE privilege, divide-overflow flags, cooperative yield.
// ---------------------------------------------------------------------------
static int g_reset_calls = 0, g_reset_cpu = -1;
static void reset_cb(int cpu_num) { ++g_reset_calls; g_reset_cpu = cpu_num; }

static cpu_m68000* g_yield_cpu = nullptr;
static void yield_write(uint32_t, uint16_t, struct MemoryWriteWord*) { if (g_yield_cpu) g_yield_cpu->end_timeslice(); }
static MemoryWriteWord g_yww[] = {
	{0x3000, 0x3001, yield_write, nullptr},
	{0, 0xFFFFF, nullptr, g_ram}, {0xffffffff, 0xffffffff, nullptr, nullptr} };

static void test_round2()
{
	// RESET hook.
	{
		g_reset_calls = 0; g_reset_cpu = -1;
		load_image({0x4E70});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 3);
		c.set_reset_instr_callback(reset_cb);
		CHECK_EQ(c.exec(1), 132, "RESET supervisor cost with hook");
		CHECK_EQ(g_reset_calls, 1, "RESET hook called once");
		CHECK_EQ(g_reset_cpu, 3, "RESET hook cpu number");
		CHECK_EQ(c.pc, 0x1002u, "RESET leaves PC after the opcode");
	}
	{
		g_reset_calls = 0;
		load_image({0x4E70});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_reset_instr_callback(reset_cb);
		c.set_sr(0x0000);
		CHECK_EQ(c.exec(1), 34, "RESET user mode cost with hook");
		CHECK_EQ(g_reset_calls, 0, "RESET hook not called in user mode");
	}
	{
		load_image({0x4E70, 0x4E70});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		CHECK_EQ(c.exec(1), 132, "RESET without hook");
		CHECK_EQ(c.exec(1), 132, "RESET without hook again");
	}

	// RTE in user mode: privilege violation.
	{
		load_image({0x4E73});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		ram_word(0x20, 0x0000); ram_word(0x22, 0x3456);   // vector 8 handler
		c.set_sr(0x0000);
		c.dar[15] = 0x6000;                                // user SP, must not be popped
		CHECK_EQ(c.exec(1), 34, "RTE user mode cost");
		CHECK_EQ(c.pc, 0x3456u, "RTE user mode -> vector 8 handler");
		CHECK_EQ(c.sp_other, 0x6000u, "RTE user mode leaves USP alone");
		CHECK_EQ(c.dar[15], 0x80000u - 6, "RTE user mode pushed a 6-byte frame on SSP");
		CHECK_EQ(c.s_flag ? 1 : 0, 1, "RTE user mode enters supervisor");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, 0x80000 - 4), 0, "RTE frame PC high");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, 0x80000 - 2), 0x1000, "RTE frame PC is the RTE address");
	}
	RUN1(20, "RTE supervisor still 20", {0x4E73}, [](cpu_m68000& c) { c.dar[15] = 0x6000; ram_word(0x6000, 0x2000); ram_word(0x6002, 0); ram_word(0x6004, 0x1234); });

	// Divide overflow flags: N=1 Z=0 V=1 C=0, Dn unchanged.
	auto ovf_setup = [](uint32_t d0, uint32_t d1) {
		return [d0, d1](cpu_m68000& c) { c.dar[0] = d0; c.dar[1] = d1; c.flag_n = 0; c.flag_z = 1; c.flag_c = 1; c.flag_v = 0; };
	};
	struct Case { uint16_t op; uint32_t d0, d1; const char* name; };
	const Case ovf[] = {
		{0x80C1, 0x00010000, 1,      "DIVU overflow"},
		{0x81C1, 0x00010000, 1,      "DIVS overflow"},
		{0x81C1, 0x00008000, 1,      "DIVS signed overflow"},
		{0x81C1, 0x80000000, 0xFFFF, "DIVS 0x80000000/-1"},
	};
	for (const Case& k : ovf) {
		load_image({k.op});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		ovf_setup(k.d0, k.d1)(c);
		c.exec(1);
		CHECK_EQ(c.flag_n, 1, "%s N", k.name);
		CHECK_EQ(c.flag_z, 0, "%s Z", k.name);
		CHECK_EQ(c.flag_v, 1, "%s V", k.name);
		CHECK_EQ(c.flag_c, 0, "%s C", k.name);
		CHECK_EQ(c.dar[0], k.d0, "%s D0 unchanged", k.name);
	}
	{   // normal cases unchanged
		load_image({0x80C1});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = 100; c.dar[1] = 7; c.flag_v = 1; c.flag_n = 1; c.flag_z = 1; c.flag_c = 1;
		c.exec(1);
		CHECK_EQ(c.dar[0], (2u << 16) | 14u, "DIVU 100/7 result");
		CHECK_EQ(c.flag_n | (c.flag_z << 1) | (c.flag_v << 2) | (c.flag_c << 3), 0, "DIVU normal flags");
	}
	{
		load_image({0x81C1});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[0] = (uint32_t)-100; c.dar[1] = 7; c.flag_v = 1;
		c.exec(1);
		CHECK_EQ(c.dar[0], ((uint32_t)(-2) << 16) | (uint32_t)(-14 & 0xffff), "DIVS -100/7 result");
		CHECK_EQ(c.flag_n, 1, "DIVS normal N"); CHECK_EQ(c.flag_v, 0, "DIVS normal V");
	}

	// Cooperative yield.
	{
		load_image({0x4E71, 0x4E71, 0x3080, 0x4E71, 0x4E71});   // NOP NOP MOVE.W D0,(A0) NOP NOP
		cpu_m68000 c(g_rb, g_wb, g_rw, g_yww, 0);
		g_yield_cpu = &c;
		c.dar[8] = 0x3000;
		CHECK_EQ(c.exec(1000), 16, "yield: cycles actually run");
		CHECK_EQ(c.get_ticks(0), 16, "yield: odometer");
		CHECK_EQ(c.pc, 0x1006u, "yield: PC after the yielding instruction");
		CHECK_EQ(c.exec(8), 8, "yield: next exec runs normally");
		CHECK_EQ(c.pc, 0x100Au, "yield: next exec ran two NOPs");
		g_yield_cpu = nullptr;
	}
	{   // request_yield() before exec() is a stale request and is dropped
		load_image({0x4E71, 0x4E71});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.request_yield();
		CHECK_EQ(c.exec(8), 8, "stale yield cleared at exec start");
	}
}

// ---------------------------------------------------------------------------
// Trace exception (vector 9). The SingleStepTests cases end at the instruction
// boundary, so they only show that the traced instruction itself is unchanged;
// the trace exception is taken at the start of the next exec() step.
// ---------------------------------------------------------------------------
static uint32_t ram_long(uint32_t a) { return ((uint32_t)M68K_MEM_READ_WORD(g_ram, a) << 16) | M68K_MEM_READ_WORD(g_ram, a + 2); }

static void test_trace()
{
	const uint32_t SSP = 0x80000;
	auto vectors = []() {
		ram_word(0x24, 0x0000); ram_word(0x26, 0x3000);    // vector 9 (trace)  -> 0x3000
		ram_word(0x80, 0x0000); ram_word(0x82, 0x4000);    // vector 32 (TRAP #0) -> 0x4000
		ram_word(0x10, 0x0000); ram_word(0x12, 0x5000);    // vector 4 (illegal) -> 0x5000
		ram_word(0x20, 0x0000); ram_word(0x22, 0x5800);    // vector 8 (privilege) -> 0x5800
		ram_word(0x7C, 0x0000); ram_word(0x7E, 0x6000);    // vector 31 (level 7 autovector) -> 0x6000
	};
	{   // NOP traced: 4 clocks, then the trace exception at the next step: 34 clocks, PC and SR stacked.
		load_image({0x4E71, 0x4E71});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0xA700);
		CHECK_EQ(c.exec(1), 4, "trace NOP: the NOP itself");
		CHECK_EQ(c.pc, 0x1002u, "trace NOP: PC after the NOP");
		CHECK_EQ(c.trace_pending ? 1 : 0, 1, "trace NOP: trace pending");
		CHECK_EQ(c.exec(1), 34, "trace exception cost");
		CHECK_EQ(c.pc, 0x3000u, "trace exception -> vector 9 handler");
		CHECK_EQ(c.make_sr(), 0x2700, "trace exception clears T");
		CHECK_EQ(c.dar[15], SSP - 6, "trace frame size");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, SSP - 6), 0xA700, "trace frame SR (T still set)");
		CHECK_EQ(ram_long(SSP - 4), 0x1002u, "trace frame PC = next instruction");
		c.exec(1);                                         // first handler instruction (T now clear)
		CHECK_EQ(c.trace_pending ? 1 : 0, 0, "trace handler runs untraced");
	}
	{   // NOP without T: no trace.
		load_image({0x4E71});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.exec(1);
		CHECK_EQ(c.trace_pending ? 1 : 0, 0, "no T: no trace pending");
	}
	{   // TRAP #0 traced: the TRAP exception first (34), then the trace with PC = TRAP handler.
		load_image({0x4E40});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0xA700);
		CHECK_EQ(c.exec(1), 34, "trace TRAP: TRAP exception cost");
		CHECK_EQ(c.pc, 0x4000u, "trace TRAP: in the TRAP handler");
		CHECK_EQ(c.trace_pending ? 1 : 0, 1, "trace TRAP: trace still pending");
		CHECK_EQ(c.exec(1), 34, "trace TRAP: trace exception cost");
		CHECK_EQ(c.pc, 0x3000u, "trace TRAP: trace handler");
		CHECK_EQ(c.dar[15], SSP - 12, "trace TRAP: two frames");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, SSP - 12), 0x2700, "trace TRAP: trace frame SR (T cleared by the TRAP exception)");
		CHECK_EQ(ram_long(SSP - 10), 0x4000u, "trace TRAP: trace frame PC = TRAP handler");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, SSP - 6), 0xA700, "trace TRAP: TRAP frame SR");
		CHECK_EQ(ram_long(SSP - 4), 0x1002u, "trace TRAP: TRAP frame PC");
	}
	{   // ILLEGAL with T: the instruction does not execute, so no trace.
		load_image({0x4AFC});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0xA700);
		CHECK_EQ(c.exec(1), 34, "trace ILLEGAL: illegal exception cost");
		CHECK_EQ(c.pc, 0x5000u, "trace ILLEGAL: illegal handler");
		CHECK_EQ(c.trace_pending ? 1 : 0, 0, "trace ILLEGAL: not traced");
	}
	{   // Privilege violation with T (RESET in user mode): not traced.
		load_image({0x4E70});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0x8000);
		c.exec(1);
		CHECK_EQ(c.pc, 0x5800u, "trace privilege: privilege handler");
		CHECK_EQ(c.trace_pending ? 1 : 0, 0, "trace privilege: not traced");
	}
	{   // RTE that sets T: the RTE itself is not traced (T was clear when it started).
		load_image({0x4E73});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.dar[15] = 0x6000; ram_word(0x6000, 0xA700); ram_word(0x6002, 0); ram_word(0x6004, 0x2000);
		c.exec(1);
		CHECK_EQ(c.t_flag ? 1 : 0, 1, "RTE sets T");
		CHECK_EQ(c.trace_pending ? 1 : 0, 0, "RTE that sets T is not traced");
	}
	{   // MOVE #,SR clearing T: traced, because T was set when it started.
		load_image({0x46FC, 0x2700});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0xA700);
		c.exec(1);
		CHECK_EQ(c.t_flag ? 1 : 0, 0, "MOVE to SR clears T");
		CHECK_EQ(c.trace_pending ? 1 : 0, 1, "MOVE to SR clearing T is still traced");
		CHECK_EQ(c.exec(1), 34, "MOVE to SR: trace exception");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, SSP - 6), 0x2700, "MOVE to SR: trace frame SR has T clear");
	}
	{   // Trace and a level-7 interrupt pending together: trace frame first, interrupt on top.
		load_image({0x4E71});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0xA700);
		c.exec(1);
		c.irq_line(7);
		CHECK_EQ(c.exec(40), 34 + 44, "trace + interrupt: both exceptions");
		CHECK_EQ(c.pc, 0x6000u, "trace + interrupt: interrupt handler runs first");
		CHECK_EQ(ram_long(SSP - 10), 0x3000u, "trace + interrupt: interrupt frame PC = trace handler");
		CHECK_EQ(ram_long(SSP - 4), 0x1002u, "trace + interrupt: trace frame PC");
	}
	{   // STOP with T: the trace exception ends the stopped state.
		load_image({0x4E72, 0xA700});
		vectors();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_sr(0xA700);
		c.exec(1);
		CHECK_EQ(c.stopped ? 1 : 0, 1, "STOP traced: stopped after STOP");
		CHECK_EQ(c.exec(1), 34, "STOP traced: trace exception");
		CHECK_EQ(c.stopped ? 1 : 0, 0, "STOP traced: running again");
		CHECK_EQ(c.pc, 0x3000u, "STOP traced: trace handler");
		CHECK_EQ(ram_long(SSP - 4), 0x1004u, "STOP traced: frame PC after STOP");
	}
}

// ---------------------------------------------------------------------------
// Address error (vector 3). Expected frames and clocks are the SingleStepTests
// m68000 values for the same instruction forms (clocks = time before the
// faulting bus cycle + 58).
// ---------------------------------------------------------------------------
struct AeFrame { uint16_t ssw; uint32_t addr; uint16_t ir, sr; uint32_t pc; };
static const cpu_m68000::AddressErrorMode STRICT = cpu_m68000::AddressErrorMode::Strict;
static AeFrame read_ae_frame(uint32_t sp)
{
	return { (uint16_t)M68K_MEM_READ_WORD(g_ram, sp), ram_long(sp + 2), (uint16_t)M68K_MEM_READ_WORD(g_ram, sp + 6),
		(uint16_t)M68K_MEM_READ_WORD(g_ram, sp + 8), ram_long(sp + 10) };
}

static void test_address_error()
{
	const uint32_t SSP = 0x80000;
	auto vector3 = []() { ram_word(0x0C, 0x0000); ram_word(0x0E, 0x7000); };
	{   // Word read: ADD.W (A0),D0 with A0 odd. Faults on the first access: 0 + 58 clocks, PC = opcode + 2.
		load_image({0xD050, 0x4E71});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x2001; c.dar[0] = 0x11112222;
		CHECK_EQ(c.exec(1), 58, "AE word read: cycles");
		CHECK_EQ(c.pc, 0x7000u, "AE word read: vector 3 handler");
		CHECK_EQ(c.dar[15], SSP - 14, "AE word read: 7-word frame");
		const AeFrame f = read_ae_frame(SSP - 14);
		CHECK_EQ(f.ssw, 0xD055, "AE word read: status word (IR bits, read, supervisor data)");
		CHECK_EQ(f.addr, 0x2001u, "AE word read: access address");
		CHECK_EQ(f.ir, 0xD050, "AE word read: IR");
		CHECK_EQ(f.sr, 0x2700, "AE word read: SR");
		CHECK_EQ(f.pc, 0x1002u, "AE word read: stacked PC");
		CHECK_EQ(c.dar[0], 0x11112222u, "AE word read: D0 untouched");
		CHECK_EQ(c.dar[8], 0x2001u, "AE word read: A0 untouched");
	}
	{   // Word read through (An)+ keeps the increment; a long one does not (suite data).
		load_image({0xD058});                              // ADD.W (A0)+,D0
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x2001;
		c.exec(1);
		CHECK_EQ(c.dar[8], 0x2003u, "AE (An)+ word: A0 incremented");
		load_image({0xD098});                              // ADD.L (A0)+,D0
		vector3();
		cpu_m68000 c2(g_rb, g_wb, g_rw, g_ww, 0); c2.set_address_error_mode(STRICT);
		c2.dar[8] = 0x2001;
		c2.exec(1);
		CHECK_EQ(c2.dar[8], 0x2001u, "AE (An)+ long: A0 unchanged");
	}
	{   // Long write: MOVE.L D1,(A0) in user mode. Register source to (An): the write comes before the
		// flags, so the stacked CCR is the old one; PC = opcode + 4; nothing is written.
		load_image({0x2081});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.set_sr(0x0000); c.set_ccr(0x03);
		c.dar[15] = 0x6000;                                // USP
		c.dar[8] = 0x2001; c.dar[1] = 0x80000000;
		CHECK_EQ(c.exec(1), 58, "AE long write: cycles");
		const AeFrame f = read_ae_frame(SSP - 14);
		CHECK_EQ(f.ssw, 0x2081, "AE long write: status word (write, user data)");
		CHECK_EQ(f.addr, 0x2001u, "AE long write: access address");
		CHECK_EQ(f.sr, 0x0003, "AE long write: SR with the old flags");
		CHECK_EQ(f.pc, 0x1004u, "AE long write: stacked PC");
		CHECK_EQ(c.make_sr(), 0x2003, "AE long write: supervisor, flags kept");
		CHECK_EQ(c.sp_other, 0x6000u, "AE long write: USP kept");
		CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, 0x2000) | (int)M68K_MEM_READ_WORD(g_ram, 0x2002), 0, "AE long write: nothing written");
	}
	{   // Odd PC fetch: JMP (A0) to an odd address. Stacked PC = opcode + 2, program space, 0 + 58 clocks.
		load_image({0x4ED0});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x3001;
		CHECK_EQ(c.exec(1), 58, "AE JMP odd: cycles");
		const AeFrame f = read_ae_frame(SSP - 14);
		CHECK_EQ(f.ssw, 0x4ED6, "AE JMP odd: status word (read, supervisor program)");
		CHECK_EQ(f.addr, 0x3001u, "AE JMP odd: access address = target");
		CHECK_EQ(f.ir, 0x4ED0, "AE JMP odd: IR");
		CHECK_EQ(f.pc, 0x1002u, "AE JMP odd: stacked PC");
		CHECK_EQ(c.pc, 0x7000u, "AE JMP odd: handler");
	}
	{   // RTS to an odd return address: 8 clocks of stack reads, then the fetch faults (66).
		load_image({0x4E75});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6000; ram_word(0x6000, 0x0000); ram_word(0x6002, 0x4001);
		CHECK_EQ(c.exec(1), 66, "AE RTS odd: cycles");
		const AeFrame f = read_ae_frame(0x6004 - 14);
		CHECK_EQ(f.addr, 0x4001u, "AE RTS odd: access address");
		CHECK_EQ(f.pc, 0x1002u, "AE RTS odd: stacked PC");
	}
	{   // BSR to an odd target: the return address is pushed first (10 clocks), the target is stacked.
		load_image({0x6105});                              // BSR *+7
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		CHECK_EQ(c.exec(1), 68, "AE BSR odd: cycles");
		CHECK_EQ(ram_long(SSP - 4), 0x1002u, "AE BSR odd: return address pushed");
		const AeFrame f = read_ae_frame(SSP - 4 - 14);
		CHECK_EQ(f.pc, 0x1007u, "AE BSR odd: stacked PC = target");
	}
	{   // -(An) word write: MOVE.W D1,-(A0). The prefetch comes before the write (4 + 58), A0 is
		// decremented, and IR already holds the next opcode.
		load_image({0x3101, 0x4E71});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x2003;
		CHECK_EQ(c.exec(1), 62, "AE -(An) word: cycles");
		const AeFrame f = read_ae_frame(SSP - 14);
		CHECK_EQ(f.addr, 0x2001u, "AE -(An) word: access address");
		CHECK_EQ(f.ir, 0x4E71, "AE -(An) word: IR = next opcode");
		CHECK_EQ(f.ssw, 0x4E65, "AE -(An) word: status word from that IR (write, supervisor data)");
		CHECK_EQ(f.pc, 0x1004u, "AE -(An) word: stacked PC");
		CHECK_EQ(c.dar[8], 0x2001u, "AE -(An) word: A0 decremented");
	}
	{   // -(An) long push: MOVE.L D1,-(A1). The low word at A1-2 is written first; A1 not decremented.
		load_image({0x2301});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[9] = 0x2005;
		CHECK_EQ(c.exec(1), 62, "AE -(An) long: cycles");
		const AeFrame f = read_ae_frame(SSP - 14);
		CHECK_EQ(f.addr, 0x2003u, "AE -(An) long: access address = An - 2");
		CHECK_EQ(f.ir, 0x2301, "AE -(An) long: IR");
		CHECK_EQ(c.dar[9], 0x2005u, "AE -(An) long: A1 unchanged");
	}
	{   // Byte accesses never fault.
		RUN1(8, "MOVE.B (A0),D0 at an odd address", {0x1010}, [](cpu_m68000& c) { c.dar[8] = 0x2001; });
	}
	{   // Traced instruction that takes an address error: not traced; the frame keeps T, the handler runs with T clear.
		load_image({0xD050});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.set_sr(0xA700);
		c.dar[8] = 0x2001;
		c.exec(1);
		CHECK_EQ(c.trace_pending ? 1 : 0, 0, "AE traced: no trace");
		CHECK_EQ(read_ae_frame(SSP - 14).sr, 0xA700, "AE traced: frame SR has T");
		CHECK_EQ(c.make_sr(), 0x2700, "AE traced: T cleared");
	}
	{   // Double fault: the address-error frame itself goes to an odd SSP -> halt.
		load_image({0xD050, 0x4E71});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6001; c.dar[8] = 0x2001;
		c.exec(1);
		CHECK_EQ(c.halted ? 1 : 0, 1, "double fault: halted");
		const uint32_t halted_pc = c.pc;
		c.irq_line(7);
		CHECK_EQ(c.exec(100), 100, "double fault: the slice is idle");
		CHECK_EQ(c.pc, halted_pc, "double fault: no further execution, interrupts ignored");
	}
	{   // TRAP with an odd SSP: the group 1/2 frame faults, then the address-error frame does -> halt.
		load_image({0x4E40});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6001;
		c.exec(1);
		CHECK_EQ(c.halted ? 1 : 0, 1, "TRAP odd SSP: halted");
	}
	{   // Odd address-error vector: double fault -> halt.
		load_image({0xD050});
		ram_word(0x0C, 0x0000); ram_word(0x0E, 0x7001);
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x2001;
		c.exec(1);
		CHECK_EQ(c.halted ? 1 : 0, 1, "odd vector 3: halted");
	}
	{   // TRAP with an odd handler: the handler prefetch takes an address error (frame PC = handler).
		load_image({0x4E40});
		vector3();
		ram_word(0x80, 0x0000); ram_word(0x82, 0x4001);
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.exec(1);
		CHECK_EQ(c.pc, 0x7000u, "TRAP odd handler: address error taken");
		CHECK_EQ(read_ae_frame(SSP - 6 - 14).addr, 0x4001u, "TRAP odd handler: access address");
	}
}

// ---------------------------------------------------------------------------
// Review fixes: long pushes to an odd SP, halt accounting, interrupts into an
// odd SSP / odd vector, a trace that spends the budget with an interrupt pending.
// ---------------------------------------------------------------------------
static void test_fault_edges()
{
	const uint32_t SSP = 0x80000;
	auto vector3 = []() { ram_word(0x0C, 0x0000); ram_word(0x0E, 0x7000); };
	{   // PEA (A0) with an odd USP: as MOVE.L -(An), the low word at SP-2 faults first and SP is not decremented.
		load_image({0x4850});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.set_sr(0x0000);
		c.dar[15] = 0x6001;                                // USP
		c.dar[8] = 0x2000;
		CHECK_EQ(c.exec(1), 62, "PEA odd USP: cycles (4 + 58)");
		CHECK_EQ(c.pc, 0x7000u, "PEA odd USP: vector 3 handler");
		CHECK_EQ(c.sp_other, 0x6001u, "PEA odd USP: USP not decremented");
		const AeFrame f = read_ae_frame(SSP - 14);
		CHECK_EQ(f.addr, 0x5FFFu, "PEA odd USP: access address = SP - 2");
		CHECK_EQ(f.ssw, 0x4841, "PEA odd USP: status word (write, user data)");
	}
	{   // BSR with an odd USP: same rule.
		load_image({0x6102});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.set_sr(0x0000);
		c.dar[15] = 0x6001;
		c.exec(1);
		CHECK_EQ(c.sp_other, 0x6001u, "BSR odd USP: USP not decremented");
		CHECK_EQ(read_ae_frame(SSP - 14).addr, 0x5FFFu, "BSR odd USP: access address = SP - 2");
	}
	{   // A halt in the middle of a slice: the whole slice counts, get_ticks agrees, reset() clears it.
		load_image({0x4E71, 0x4E71, 0xD050});              // NOP, NOP, ADD.W (A0),D0 with A0 and SSP odd
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6001; c.dar[8] = 0x2001;
		c.get_ticks(1);
		CHECK_EQ(c.exec(100), 100, "halt mid-slice: whole slice returned");
		CHECK_EQ(c.get_ticks(0), 100, "halt mid-slice: get_ticks matches");
		CHECK_EQ(c.halted ? 1 : 0, 1, "halt mid-slice: halted");
		CHECK_EQ(c.cycles_run_this_slice(), 0, "halt mid-slice: no intra-slice remainder");
		c.reset();
		CHECK_EQ(c.halted ? 1 : 0, 0, "reset() clears halted");
		CHECK_EQ(c.pc, 0x1000u, "reset() after a halt: PC from the reset vector");
		CHECK_EQ(c.exec(4), 4, "reset() after a halt: runs again (NOP)");
		CHECK_EQ(c.pc, 0x1002u, "reset() after a halt: NOP executed");
	}
	{   // The halt lands after the budget is spent (the address-error frame overshoots it): still the whole slice.
		load_image({0x4E71, 0x4E71, 0xD050});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6001; c.dar[8] = 0x2001;
		c.get_ticks(1);
		CHECK_EQ(c.exec(9), 9, "halt at the end of a slice: whole slice returned");
		CHECK_EQ(c.get_ticks(0), 9, "halt at the end of a slice: get_ticks matches");
		CHECK_EQ(c.halted ? 1 : 0, 1, "halt at the end of a slice: halted");
	}
	{   // Interrupt with an odd SSP: the frame would fault on the same stack, so the CPU halts.
		load_image({0x4E71});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6001;
		c.irq_line(7);
		CHECK_EQ(c.exec(50), 50, "interrupt odd SSP: whole slice");
		CHECK_EQ(c.halted ? 1 : 0, 1, "interrupt odd SSP: halted");
		CHECK_EQ(c.dar[15], 0x6001u, "interrupt odd SSP: nothing pushed");
		CHECK_EQ(c.pc, 0x1000u, "interrupt odd SSP: nothing executed");
	}
	{   // Interrupt with an odd handler address: the handler prefetch takes an address error (44 - 8 + 58 clocks).
		load_image({0x4E71});
		vector3();
		ram_word(0x7C, 0x0000); ram_word(0x7E, 0x6001);    // level 7 autovector -> odd handler
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.irq_line(7);
		CHECK_EQ(c.exec(1), 94, "interrupt odd vector: cycles");
		CHECK_EQ(c.pc, 0x7000u, "interrupt odd vector: address error handler");
		CHECK_EQ(c.halted ? 1 : 0, 0, "interrupt odd vector: not halted");
		CHECK_EQ(ram_long(SSP - 4), 0x1000u, "interrupt odd vector: interrupt frame PC");
		const AeFrame f = read_ae_frame(SSP - 6 - 14);
		CHECK_EQ(f.addr, 0x6001u, "interrupt odd vector: access address = handler");
		CHECK_EQ(f.pc, 0x6001u, "interrupt odd vector: stacked PC = handler");
		CHECK_EQ(f.ssw & 0x1F, 0x16, "interrupt odd vector: read, supervisor program");
	}
	{   // Trace that spends the budget with an interrupt pending: the interrupt waits for the next slice.
		load_image({0x4E71});
		ram_word(0x24, 0x0000); ram_word(0x26, 0x3000);    // vector 9 (trace) -> 0x3000
		ram_word(0x7C, 0x0000); ram_word(0x7E, 0x6000);    // level 7 autovector -> 0x6000
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.set_sr(0xA700);
		CHECK_EQ(c.exec(1), 4, "trace + pending interrupt: the traced NOP");
		c.irq_line(7);
		CHECK_EQ(c.exec(1), 34, "trace + pending interrupt: only the trace fits the budget");
		CHECK_EQ(c.pc, 0x3000u, "trace + pending interrupt: in the trace handler");
		CHECK_EQ(c.irq_pending, 0x80, "trace + pending interrupt: interrupt still pending");
		CHECK_EQ(c.exec(1), 44, "trace + pending interrupt: interrupt in the next slice");
		CHECK_EQ(c.pc, 0x6000u, "trace + pending interrupt: interrupt handler");
		CHECK_EQ(ram_long(SSP - 10), 0x3000u, "trace + pending interrupt: interrupt frame PC = trace handler");
	}
}

// ---------------------------------------------------------------------------
// Fault diagnostics: Info only for the first address error / trace of a core and
// once per halt event; counters exposed. Lines are counted by the test hook at the top.
// ---------------------------------------------------------------------------
static void test_fault_logging()
{
	auto vector3 = []() { ram_word(0x0C, 0x0000); ram_word(0x0E, 0x7000); };
	{   // First address error at Info, the next one at Debug only.
		load_image({0xD050});
		vector3();
		ram_word(0x7000, 0xD050);                          // the handler faults again
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x2001;
		const int info0 = g_info_lines, dbg0 = g_debug_lines;
		c.exec(1);
		CHECK_EQ(c.address_error_count(), 1, "log AE: count 1");
		CHECK_EQ(g_info_lines - info0, 1, "log AE: first one at Info");
		CHECK_EQ(std::strcmp(g_last_info, "cpu_m68000[0]: address error: read word data at $002001, PC=$001000 IR=$D050 (vector 3)"), 0,
			"log AE: message (%s)", g_last_info);
		c.exec(1);
		c.exec(1);
		CHECK_EQ(c.address_error_count(), 3, "log AE: count 3");
		CHECK_EQ(g_info_lines - info0, 1, "log AE: later ones not at Info");
		CHECK_EQ(g_debug_lines - dbg0, 2, "log AE: later ones at Debug");
	}
	{   // Long write and instruction-fetch wording.
		load_image({0x2081});                              // MOVE.L D1,(A0)
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[8] = 0x2001;
		c.exec(1);
		CHECK_EQ(std::strstr(g_last_info, "address error: write long data at $002001,") != nullptr ? 1 : 0, 1, "log AE: write long (%s)", g_last_info);
		load_image({0x4ED0});                              // JMP (A0)
		vector3();
		cpu_m68000 c2(g_rb, g_wb, g_rw, g_ww, 0); c2.set_address_error_mode(STRICT);
		c2.dar[8] = 0x3001;
		c2.exec(1);
		CHECK_EQ(std::strstr(g_last_info, "address error: read word instruction fetch at $003001,") != nullptr ? 1 : 0, 1, "log AE: fetch (%s)", g_last_info);
	}
	{   // One Info line per halt event; a halted core logs nothing more; reset() allows a new halt.
		load_image({0xD050, 0x4E71});
		vector3();
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.dar[15] = 0x6001; c.dar[8] = 0x2001;
		const int info0 = g_info_lines;
		c.exec(10);
		CHECK_EQ(c.halt_count(), 1, "log halt: count 1");
		CHECK_EQ(g_info_lines - info0, 2, "log halt: the address error line and the halt line");
		CHECK_EQ(std::strstr(g_last_info, "CPU halted: address error frame pushed to an odd SSP") != nullptr ? 1 : 0, 1, "log halt: reason (%s)", g_last_info);
		c.irq_line(7);
		c.exec(100); c.exec(100);
		CHECK_EQ(c.halt_count(), 1, "log halt: still one halt event");
		CHECK_EQ(g_info_lines - info0, 2, "log halt: nothing more while halted");
		c.reset();
		CHECK_EQ(g_info_lines - info0, 2, "log halt: reset() logs nothing");
		c.dar[15] = 0x6001;
		c.irq_line(7);
		c.exec(10);                                        // interrupt frame to an odd SSP
		CHECK_EQ(c.halt_count(), 2, "log halt: second halt event after reset()");
		CHECK_EQ(g_info_lines - info0, 3, "log halt: one more line");
		CHECK_EQ(std::strstr(g_last_info, "exception frame pushed to an odd SSP") != nullptr ? 1 : 0, 1, "log halt: interrupt reason (%s)", g_last_info);
	}
	{   // Odd reset vector: the default (Warn) mode warns at construction; Strict halts at reset(), one halt line.
		load_image({0x4E71});
		ram_word(6, 0x1001);
		const int info0 = g_info_lines;
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		CHECK_EQ(c.halted ? 1 : 0, 0, "odd reset vector, Warn: not halted");
		CHECK_EQ(c.address_error_count(), 1, "odd reset vector, Warn: counted");
		CHECK_EQ(g_info_lines - info0, 2, "odd reset vector, Warn: warning line + init line");
		c.set_address_error_mode(STRICT);
		c.reset();
		CHECK_EQ(c.halted ? 1 : 0, 1, "odd reset vector, Strict: halted");
		CHECK_EQ(c.halt_count(), 1, "odd reset vector, Strict: one halt event");
		CHECK_EQ(g_info_lines - info0, 3, "odd reset vector, Strict: one halt line");
		CHECK_EQ(c.exec(20), 20, "odd reset vector, Strict: idle slice");
	}
	{   // First trace exception at Info, later ones silent.
		load_image({0x4E71, 0x4E71});
		ram_word(0x24, 0x0000); ram_word(0x26, 0x3000);    // vector 9 (trace) -> 0x3000: RTE back with T set
		ram_word(0x3000, 0x4E73);
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0); c.set_address_error_mode(STRICT);
		c.set_sr(0xA700);
		const int info0 = g_info_lines;
		c.exec(1);                                         // NOP (traced)
		c.exec(1);                                         // trace exception
		CHECK_EQ(c.trace_count(), 1, "log trace: count 1");
		CHECK_EQ(g_info_lines - info0, 1, "log trace: first one at Info");
		c.exec(1);                                         // RTE: back to 0x1002 with T set
		c.exec(1);                                         // NOP (traced)
		c.exec(1);                                         // trace exception
		CHECK_EQ(c.trace_count(), 2, "log trace: count 2");
		CHECK_EQ(c.pc, 0x3000u, "log trace: second trace taken");
		CHECK_EQ(g_info_lines - info0, 1, "log trace: later ones not at Info");
	}
}

// ---------------------------------------------------------------------------
// Address-error modes Off and Warn: the odd access happens misaligned, as in the
// core before address errors (M68K_MEM_READ_WORD / M68K_MEM_WRITE_WORD at the odd offset),
// with no exception and no halt; Warn counts and logs it (first at Info).
// ---------------------------------------------------------------------------
static void test_address_error_modes()
{
	const cpu_m68000::AddressErrorMode OFF = cpu_m68000::AddressErrorMode::Off;
	auto vector3 = []() { ram_word(0x0C, 0x0000); ram_word(0x0E, 0x7000); };
	{   // Default is Warn.
		load_image({0x4E71});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		CHECK_EQ((int)c.address_error_mode(), (int)cpu_m68000::AddressErrorMode::Warn, "mode: default Warn");
	}
	for (int warn = 0; warn < 2; ++warn) {
		const char* m = warn ? "Warn" : "Off";
		{   // ADD.W (A0),D0 twice with A0 odd: misaligned reads, normal timing, no exception.
			load_image({0xD050, 0xD050});
			vector3();
			ram_word(0x2000, 0x1234); ram_word(0x2002, 0x5678);
			cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
			if (!warn) c.set_address_error_mode(OFF);
			c.dar[8] = 0x2001; c.dar[0] = 0;
			const uint32_t want = (uint32_t)M68K_MEM_READ_WORD(g_ram, 0x2001);
			const int info0 = g_info_lines, dbg0 = g_debug_lines;
			CHECK_EQ(c.exec(1), 8, "%s: odd ADD.W runs with its normal time", m);
			CHECK_EQ(c.pc, 0x1002u, "%s: no exception", m);
			CHECK_EQ(c.dar[0], want, "%s: misaligned read value", m);
			CHECK_EQ(c.dar[15], 0x80000u, "%s: nothing stacked", m);
			CHECK_EQ(c.address_error_count(), warn ? 1 : 0, "%s: count after one", m);
			CHECK_EQ(g_info_lines - info0, warn ? 1 : 0, "%s: Info lines after one", m);
			if (warn) CHECK_EQ(std::strstr(g_last_info, "misaligned read word data at $002001, PC=$001000 IR=$D050") != nullptr ? 1 : 0, 1, "Warn: message (%s)", g_last_info);
			c.exec(1);
			CHECK_EQ(c.address_error_count(), warn ? 2 : 0, "%s: count after two", m);
			CHECK_EQ(g_info_lines - info0, warn ? 1 : 0, "%s: second one not at Info", m);
			CHECK_EQ(g_debug_lines - dbg0, warn ? 1 : 0, "%s: second one at Debug", m);
		}
		{   // MOVE.L D1,(A0) with A0 odd: the long is written misaligned, flags set, one warning.
			load_image({0x2081});
			vector3();
			cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
			if (!warn) c.set_address_error_mode(OFF);
			c.dar[8] = 0x2001; c.dar[1] = 0x8765ABCD;
			CHECK_EQ(c.exec(1), 12, "%s: odd MOVE.L write runs with its normal time", m);
			CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, 0x2001), 0x8765, "%s: high word written misaligned", m);
			CHECK_EQ((int)M68K_MEM_READ_WORD(g_ram, 0x2003), 0xABCD, "%s: low word written misaligned", m);
			CHECK_EQ(c.flag_n, 1, "%s: MOVE.L flags set", m);
			CHECK_EQ(c.address_error_count(), warn ? 1 : 0, "%s: one count per long write", m);
		}
		{   // JMP (A0) to an odd address: PC goes odd, no exception.
			load_image({0x4ED0});
			vector3();
			cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
			if (!warn) c.set_address_error_mode(OFF);
			c.dar[8] = 0x3001;
			CHECK_EQ(c.exec(1), 8, "%s: odd JMP normal time", m);
			CHECK_EQ(c.pc, 0x3001u, "%s: odd JMP target taken", m);
			CHECK_EQ(c.address_error_count(), warn ? 1 : 0, "%s: odd JMP counted", m);
			if (warn) CHECK_EQ(std::strstr(g_last_info, "misaligned read word instruction fetch at $003001") != nullptr ? 1 : 0, 1, "Warn: fetch message (%s)", g_last_info);
		}
		{   // Interrupt with an odd SSP: the frame is pushed misaligned, no halt.
			load_image({0x4E71});
			ram_word(0x7C, 0x0000); ram_word(0x7E, 0x6000);
			cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
			if (!warn) c.set_address_error_mode(OFF);
			c.dar[15] = 0x5001;
			c.irq_line(7);
			CHECK_EQ(c.exec(1), 44, "%s: odd SSP interrupt normal time", m);
			CHECK_EQ(c.halted ? 1 : 0, 0, "%s: odd SSP interrupt: not halted", m);
			CHECK_EQ(c.pc, 0x6000u, "%s: odd SSP interrupt: handler", m);
			CHECK_EQ(c.dar[15], 0x5001u - 6, "%s: odd SSP interrupt: frame pushed", m);
			CHECK_EQ(c.address_error_count(), warn ? 2 : 0, "%s: odd SSP interrupt: PC and SR pushes counted", m);
		}
	}
}

// Slice-end callback: called once per exec() with the cycles the slice ran and the CPU
// number, after the slice has been absorbed (cycles_run_this_slice() reads 0 inside it).
static int g_slice_calls = 0, g_slice_cycles = -1, g_slice_cpu = -1, g_slice_mid = -1;
static cpu_m68000* g_slice_core = nullptr;
static void slice_cb(int cycles, int cpu_num)
{
	++g_slice_calls; g_slice_cycles = cycles; g_slice_cpu = cpu_num;
	if (g_slice_core) g_slice_mid = g_slice_core->cycles_run_this_slice();
}

static void test_slice_end_callback()
{
	{   // No callback set: exec() runs as before.
		load_image({0x4E71});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		CHECK_EQ(c.exec(1), 4, "slice end: no callback, NOP");
	}
	{   // Normal slice: two NOPs for a budget of 8.
		g_slice_calls = 0; g_slice_cycles = g_slice_cpu = g_slice_mid = -1;
		load_image({0x4E71, 0x4E71, 0x4E71});
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 5);
		g_slice_core = &c;
		c.set_slice_end_callback(slice_cb);
		CHECK_EQ(g_slice_calls, 0, "slice end: not called by construction / reset");
		const int ran = c.exec(8);
		CHECK_EQ(ran, 8, "slice end: two NOPs");
		CHECK_EQ(g_slice_calls, 1, "slice end: called once per exec()");
		CHECK_EQ(g_slice_cycles, ran, "slice end: cycles = exec() return value");
		CHECK_EQ(g_slice_cpu, 5, "slice end: cpu number");
		CHECK_EQ(g_slice_mid, 0, "slice end: cycles_run_this_slice() is 0 inside the callback");
		g_slice_core = nullptr;
	}
	{   // Stopped CPU: the whole slice is reported.
		g_slice_calls = 0; g_slice_cycles = -1;
		load_image({0x4E72, 0x2000});                  // STOP #$2000
		cpu_m68000 c(g_rb, g_wb, g_rw, g_ww, 0);
		c.set_slice_end_callback(slice_cb);
		CHECK_EQ(c.exec(100), 100, "slice end: STOP idles out the slice");
		CHECK_EQ(g_slice_calls, 1, "slice end: called once for a stopped slice");
		CHECK_EQ(g_slice_cycles, 100, "slice end: stopped slice reports the whole budget");
	}
}

int main()
{
	build_optable();
	build_cycles();
	test_table_values();
	test_table_coverage();
	test_execution();
	test_singlestep_fixes();
	test_div_functions();
	test_round2();
	test_trace();
	test_address_error();
	test_fault_edges();
	test_fault_logging();
	test_address_error_modes();
	test_slice_end_callback();
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
