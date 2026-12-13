// Hand-written checks of the ARMv5TE and ARM946E-S parts of the arm946e core.
// Expected values are worked out from the ARM Architecture Reference Manual
// (ARMv5TE), the ARM946E-S TRM and GBATEK, not taken from another emulator.
// The ARMv4T subset is covered by sst_runner.cpp.
//
// Build: build_and_run.bat. Exit code 0 when every check passes.

#include "../arm946e.h"

#include <cstdio>
#include <cstring>
#include <vector>

// ---- A flat 1 MB test bus (addresses wrap), counting accesses ----

struct Mem {
	std::vector<uint8_t> ram = std::vector<uint8_t>(1u << 20);
	int reads = 0, writes = 0, idles = 0;
	uint32_t last_cp15[4] = {};
	uint8_t* at(uint32_t a) { return &ram[a & 0xFFFFF]; }
	void w32(uint32_t a, uint32_t v) { memcpy(at(a & ~3u), &v, 4); }
	void w16(uint32_t a, uint16_t v) { memcpy(at(a & ~1u), &v, 2); }
	uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, at(a & ~3u), 4); return v; }
};

static uint32_t m_read(void* u, uint32_t a, int size, uint32_t access)
{
	Mem* m = (Mem*)u;
	if (!(access & Arm946e::Code)) m->reads++;
	uint32_t v = 0;
	memcpy(&v, m->at(a & ~(uint32_t)(size - 1)), size);
	return v;
}
static void m_write(void* u, uint32_t a, int size, uint32_t v, uint32_t)
{
	Mem* m = (Mem*)u;
	m->writes++;
	memcpy(m->at(a & ~(uint32_t)(size - 1)), &v, size);
}
static void m_idle(void* u) { ((Mem*)u)->idles++; }
static void m_cp15(void* u, uint32_t crn, uint32_t crm, uint32_t op2, uint32_t v)
{
	Mem* m = (Mem*)u;
	m->last_cp15[0] = crn; m->last_cp15[1] = crm; m->last_cp15[2] = op2; m->last_cp15[3] = v;
}

static int g_fail = 0, g_pass = 0;

static void check(bool ok, const char* what, uint32_t got, uint32_t want)
{
	if (ok) { g_pass++; return; }
	g_fail++;
	printf("FAIL %-44s got %08X want %08X\n", what, got, want);
}
#define EQ(what, got, want) do { uint32_t g_ = (got), w_ = (want); check(g_ == w_, what, g_, w_); } while (0)

struct Rig {
	Mem mem;
	Arm946e cpu;
	Rig() : cpu(Arm946e::Bus{ m_read, m_write, m_idle, m_cp15 }, &mem, false) { cpu.reset(); }
	// ARM code at addr; PC there; run n instructions.
	void arm(uint32_t addr, std::initializer_list<uint32_t> ops) {
		uint32_t a = addr;
		for (uint32_t op : ops) { mem.w32(a, op); a += 4; }
		cpu.cpsr &= ~Arm946e::FLAG_T;
		cpu.r[15] = addr;
		cpu.flush_pipeline();
	}
	void thumb(uint32_t addr, std::initializer_list<uint16_t> ops) {
		uint32_t a = addr;
		for (uint16_t op : ops) { mem.w16(a, op); a += 2; }
		cpu.cpsr |= Arm946e::FLAG_T;
		cpu.r[15] = addr;
		cpu.flush_pipeline();
	}
	void run(int n) { for (int i = 0; i < n; i++) cpu.step(); }
	// Address of the instruction that executes next.
	uint32_t pc() const { return cpu.r[15] - (cpu.thumb() ? 4 : 8); }
};

// MRC/MCR p15, 0, Rd, CRn, CRm, op2
static uint32_t mrc(uint32_t rd, uint32_t crn, uint32_t crm, uint32_t op2)
{ return 0xEE100F10u | (crn << 16) | (rd << 12) | (op2 << 5) | crm; }
static uint32_t mcr(uint32_t rd, uint32_t crn, uint32_t crm, uint32_t op2)
{ return 0xEE000F10u | (crn << 16) | (rd << 12) | (op2 << 5) | crm; }

static void test_clz()
{
	const uint32_t in[]  = { 0, 1, 0x80000000u, 0x00F00000u, 0xFFFFFFFFu };
	const uint32_t out[] = { 32, 31, 0, 8, 0 };
	for (int i = 0; i < 5; i++) {
		Rig t;
		t.cpu.r[1] = in[i];
		t.arm(0x100, { 0xE16F0F11 });   // CLZ r0, r1
		t.run(1);
		EQ("CLZ", t.cpu.r[0], out[i]);
	}
}

static void test_qalu()
{
	{
		Rig t;   // QADD r0, r1, r2: 0x7FFFFFFF + 1 saturates, Q set
		t.cpu.r[1] = 0x7FFFFFFF; t.cpu.r[2] = 1;
		t.arm(0x100, { 0xE1020051 });
		t.run(1);
		EQ("QADD saturates", t.cpu.r[0], 0x7FFFFFFF);
		EQ("QADD sets Q", t.cpu.cpsr & Arm946e::FLAG_Q, Arm946e::FLAG_Q);
	}
	{
		Rig t;   // QADD without overflow leaves Q clear
		t.cpu.r[1] = 5; t.cpu.r[2] = 0xFFFFFFFE;
		t.arm(0x100, { 0xE1020051 });
		t.run(1);
		EQ("QADD 5 + -2", t.cpu.r[0], 3);
		EQ("QADD leaves Q", t.cpu.cpsr & Arm946e::FLAG_Q, 0);
	}
	{
		Rig t;   // QSUB r0, r1, r2: 0x80000000 - 1 saturates
		t.cpu.r[1] = 0x80000000u; t.cpu.r[2] = 1;
		t.arm(0x100, { 0xE1220051 });
		t.run(1);
		EQ("QSUB saturates", t.cpu.r[0], 0x80000000u);
		EQ("QSUB sets Q", t.cpu.cpsr & Arm946e::FLAG_Q, Arm946e::FLAG_Q);
	}
	{
		Rig t;   // QDADD r0, r1, r2: 1 + sat(2 * 0x40000000) = 0x7FFFFFFF, Q from the doubling
		t.cpu.r[1] = 1; t.cpu.r[2] = 0x40000000;
		t.arm(0x100, { 0xE1420051 });
		t.run(1);
		EQ("QDADD", t.cpu.r[0], 0x7FFFFFFF);
		EQ("QDADD sets Q", t.cpu.cpsr & Arm946e::FLAG_Q, Arm946e::FLAG_Q);
	}
	{
		Rig t;   // QDSUB r0, r1, r2: 100 - 2*30 = 40
		t.cpu.r[1] = 100; t.cpu.r[2] = 30;
		t.arm(0x100, { 0xE1620051 });
		t.run(1);
		EQ("QDSUB", t.cpu.r[0], 40);
	}
}

static void test_dsp_mul()
{
	// r1 = 0x0003FFFE (top 3, bottom -2), r2 = 0x00050007 (top 5, bottom 7)
	auto rig = [](Rig& t) { t.cpu.r[1] = 0x0003FFFE; t.cpu.r[2] = 0x00050007; };
	{ Rig t; rig(t); t.arm(0x100, { 0xE1600281 }); t.run(1); EQ("SMULBB", t.cpu.r[0], (uint32_t)-14); }
	{ Rig t; rig(t); t.arm(0x100, { 0xE16002A1 }); t.run(1); EQ("SMULTB", t.cpu.r[0], 21); }
	{ Rig t; rig(t); t.arm(0x100, { 0xE16002C1 }); t.run(1); EQ("SMULBT", t.cpu.r[0], (uint32_t)-10); }
	{ Rig t; rig(t); t.arm(0x100, { 0xE16002E1 }); t.run(1); EQ("SMULTT", t.cpu.r[0], 15); }
	{
		Rig t; rig(t); t.cpu.r[3] = 100;   // SMLABB r0, r1, r2, r3
		t.arm(0x100, { 0xE1003281 }); t.run(1);
		EQ("SMLABB", t.cpu.r[0], 86);
		EQ("SMLABB no Q", t.cpu.cpsr & Arm946e::FLAG_Q, 0);
	}
	{
		Rig t; t.cpu.r[1] = 2; t.cpu.r[2] = 7; t.cpu.r[3] = 0x7FFFFFFF;
		t.arm(0x100, { 0xE1003281 }); t.run(1);
		EQ("SMLABB overflow wraps", t.cpu.r[0], 0x8000000D);
		EQ("SMLABB overflow sets Q", t.cpu.cpsr & Arm946e::FLAG_Q, Arm946e::FLAG_Q);
	}
	{
		Rig t; t.cpu.r[1] = 0x00010000; t.cpu.r[2] = 7;   // SMULWB r0, r1, r2: (65536*7)>>16
		t.arm(0x100, { 0xE12002A1 }); t.run(1);
		EQ("SMULWB", t.cpu.r[0], 7);
	}
	{
		Rig t; t.cpu.r[1] = 0xFFFF0000; t.cpu.r[2] = 0x00070000;   // SMULWT: (-65536*7)>>16
		t.arm(0x100, { 0xE12002E1 }); t.run(1);
		EQ("SMULWT", t.cpu.r[0], (uint32_t)-7);
	}
	{
		Rig t; t.cpu.r[1] = 0x00010000; t.cpu.r[2] = 7; t.cpu.r[3] = 10;   // SMLAWB r0, r1, r2, r3
		t.arm(0x100, { 0xE1203281 }); t.run(1);
		EQ("SMLAWB", t.cpu.r[0], 17);
	}
	{
		Rig t; rig(t); t.cpu.r[4] = 5; t.cpu.r[5] = 0;   // SMLALBB r4, r5, r1, r2: 5 + -14
		t.arm(0x100, { 0xE1454281 }); t.run(1);
		EQ("SMLALBB lo", t.cpu.r[4], 0xFFFFFFF7);
		EQ("SMLALBB hi", t.cpu.r[5], 0xFFFFFFFF);
	}
}

static void test_ldrd_strd()
{
	Rig t;
	t.cpu.r[0] = 0x2000; t.cpu.r[2] = 0x11111111; t.cpu.r[3] = 0x22222222;
	t.arm(0x100, {
		0xE1C020F8,   // STRD r2, [r0, #8]
		0xE1E040D8,   // LDRD r4, [r0, #8]!
	});
	t.run(2);
	EQ("STRD low word", t.mem.r32(0x2008), 0x11111111);
	EQ("STRD high word", t.mem.r32(0x200C), 0x22222222);
	EQ("LDRD r4", t.cpu.r[4], 0x11111111);
	EQ("LDRD r5", t.cpu.r[5], 0x22222222);
	EQ("LDRD write-back", t.cpu.r[0], 0x2008);
}

static void test_blx()
{
	{
		Rig t;   // BLX +8 with H=1 at 0x100: target 0x108 + 8 + 2 = 0x112, Thumb
		t.mem.w16(0x112, 0x2005);   // MOVS r0, #5
		t.arm(0x100, { 0xFB000002 });
		t.run(1);
		EQ("BLX imm LR", t.cpu.r[14], 0x104);
		EQ("BLX imm T", t.cpu.thumb(), 1);
		EQ("BLX imm target", t.pc(), 0x112);
		t.run(1);
		EQ("BLX imm runs Thumb", t.cpu.r[0], 5);
	}
	{
		Rig t;   // BLX r1 to Thumb
		t.cpu.r[1] = 0x201;
		t.arm(0x100, { 0xE12FFF31 });
		t.run(1);
		EQ("BLX reg LR", t.cpu.r[14], 0x104);
		EQ("BLX reg T", t.cpu.thumb(), 1);
		EQ("BLX reg target", t.pc(), 0x200);
	}
	{
		Rig t;   // Thumb BLX r1 to ARM
		t.cpu.r[1] = 0x300;
		t.thumb(0x200, { 0x4788 });
		t.run(1);
		EQ("Thumb BLX reg LR", t.cpu.r[14], 0x203);
		EQ("Thumb BLX reg ARM", t.cpu.thumb(), 0);
		EQ("Thumb BLX reg target", t.pc(), 0x300);
	}
	{
		Rig t;   // BL prefix (offset 0) at 0x202: LR = 0x206; BLX suffix: target (0x206 + 0x10) & ~3
		t.thumb(0x202, { 0xF000, 0xE808 });
		t.run(2);
		EQ("Thumb BLX suffix ARM", t.cpu.thumb(), 0);
		EQ("Thumb BLX suffix target", t.pc(), 0x214);
		EQ("Thumb BLX suffix LR", t.cpu.r[14], 0x207);
	}
}

static void test_interworking_loads()
{
	{
		Rig t;   // LDR pc, [r0] with an odd value: Thumb
		t.cpu.r[0] = 0x2000; t.mem.w32(0x2000, 0x401);
		t.arm(0x100, { 0xE590F000 });
		t.run(1);
		EQ("LDR pc odd -> Thumb", t.cpu.thumb(), 1);
		EQ("LDR pc target", t.pc(), 0x400);
	}
	{
		Rig t;   // ... unless CP15 L4 is set
		t.cpu.cp15_write(1, 0, 0, t.cpu.cp15.control | Arm946e::CTRL_L4);
		t.cpu.r[0] = 0x2000; t.mem.w32(0x2000, 0x400);
		t.arm(0x100, { 0xE590F000 });
		t.run(1);
		EQ("LDR pc with L4 stays ARM", t.cpu.thumb(), 0);
	}
	{
		Rig t;   // LDMIA r0, {r1, pc} with an odd PC value
		t.cpu.r[0] = 0x2000; t.mem.w32(0x2000, 7); t.mem.w32(0x2004, 0x501);
		t.arm(0x100, { 0xE8908002 });
		t.run(1);
		EQ("LDM r1", t.cpu.r[1], 7);
		EQ("LDM pc -> Thumb", t.cpu.thumb(), 1);
		EQ("LDM pc target", t.pc(), 0x500);
	}
	{
		Rig t;   // Thumb POP {pc} with an even value: ARM
		t.cpu.r[13] = 0x3000; t.mem.w32(0x3000, 0x600);
		t.thumb(0x200, { 0xBD00 });
		t.run(1);
		EQ("POP pc even -> ARM", t.cpu.thumb(), 0);
		EQ("POP pc target", t.pc(), 0x600);
		EQ("POP sp", t.cpu.r[13], 0x3004);
	}
}

static void test_block_rules()
{
	{
		Rig t;   // STMIA r1!, {r0, r1}: v5 stores the old base even though r1 is not first
		t.cpu.r[0] = 0xAA; t.cpu.r[1] = 0x2000;
		t.arm(0x100, { 0xE8A10003 });
		t.run(1);
		EQ("STM stores old base", t.mem.r32(0x2004), 0x2000);
		EQ("STM write-back", t.cpu.r[1], 0x2008);
	}
	{
		Rig t;   // LDMIA r0!, {r0, r1}: base not last -> write-back wins
		t.cpu.r[0] = 0x2000; t.mem.w32(0x2000, 0x1111); t.mem.w32(0x2004, 0x2222);
		t.arm(0x100, { 0xE8B00003 });
		t.run(1);
		EQ("LDM base not last: write-back", t.cpu.r[0], 0x2008);
		EQ("LDM r1", t.cpu.r[1], 0x2222);
	}
	{
		Rig t;   // LDMIA r1!, {r0, r1}: base last -> loaded value stays
		t.cpu.r[1] = 0x2000; t.mem.w32(0x2000, 0x1111); t.mem.w32(0x2004, 0x2222);
		t.arm(0x100, { 0xE8B10003 });
		t.run(1);
		EQ("LDM base last: loaded value", t.cpu.r[1], 0x2222);
	}
	{
		Rig t;   // LDMIA r0!, {r0}: base only -> write-back
		t.cpu.r[0] = 0x2000; t.mem.w32(0x2000, 0x1111);
		t.arm(0x100, { 0xE8B00001 });
		t.run(1);
		EQ("LDM base only: write-back", t.cpu.r[0], 0x2004);
	}
	{
		Rig t;   // LDMIA r0!, {}: nothing moves, base + 0x40
		t.cpu.r[0] = 0x2000;
		t.arm(0x100, { 0xE8B00000 });
		int reads = t.mem.reads;
		t.run(1);
		EQ("empty LDM no reads", t.mem.reads - reads, 0);
		EQ("empty LDM base + 0x40", t.cpu.r[0], 0x2040);
	}
}

static void test_misc_v5()
{
	{
		Rig t;   // MULS keeps C
		t.cpu.cpsr |= Arm946e::FLAG_C;
		t.cpu.r[1] = 0x80000001; t.cpu.r[2] = 0xC0000000;
		t.arm(0x100, { 0xE0100291 });   // MULS r0, r1, r2
		t.run(1);
		EQ("MULS keeps C", t.cpu.cpsr & Arm946e::FLAG_C, Arm946e::FLAG_C);
	}
	{
		Rig t;   // LDRH from an odd address: the aligned halfword, not rotated
		t.cpu.r[0] = 0x2001; t.mem.w32(0x2000, 0xBBBBA1B2);
		t.arm(0x100, { 0xE1D010B0, 0xE1D020F0 });   // LDRH r1, [r0]; LDRSH r2, [r0]
		t.run(2);
		EQ("LDRH odd", t.cpu.r[1], 0xA1B2);
		EQ("LDRSH odd", t.cpu.r[2], 0xFFFFA1B2);
	}
	{
		Rig t;   // PLD: no data access
		t.cpu.r[0] = 0x2000;
		t.arm(0x100, { 0xF5D0F000, 0xE3A01001 });   // PLD [r0]; MOV r1, #1
		int reads = t.mem.reads;
		t.run(2);
		EQ("PLD no read", t.mem.reads - reads, 0);
		EQ("after PLD", t.cpu.r[1], 1);
	}
	{
		Rig t;   // BKPT: prefetch abort
		t.arm(0x100, { 0xE1200070 });
		t.run(1);
		EQ("BKPT mode", t.cpu.cpsr & 0x1F, Arm946e::MODE_ABT);
		EQ("BKPT vector", t.pc(), 0x0C);
		EQ("BKPT LR", t.cpu.r[14], 0x104);
	}
	{
		Rig t;   // Thumb BKPT
		t.thumb(0x200, { 0xBE01 });
		t.run(1);
		EQ("Thumb BKPT mode", t.cpu.cpsr & 0x1F, Arm946e::MODE_ABT);
		EQ("Thumb BKPT LR", t.cpu.r[14], 0x204);
		EQ("Thumb BKPT ARM", t.cpu.thumb(), 0);
	}
	{
		Rig t;   // other NV encodings are undefined
		t.arm(0x100, { 0xF0000000 });
		t.run(1);
		EQ("NV undefined", t.cpu.cpsr & 0x1F, Arm946e::MODE_UND);
	}
}

static void test_cp15()
{
	{
		Rig t;
		t.arm(0x100, { mrc(0, 0, 0, 0), mrc(1, 0, 0, 1), mrc(2, 0, 0, 2), mrc(3, 1, 0, 0) });
		t.run(4);
		EQ("main ID", t.cpu.r[0], Arm946e::MAIN_ID);
		EQ("cache type", t.cpu.r[1], Arm946e::CACHE_TYPE);
		EQ("TCM size", t.cpu.r[2], Arm946e::TCM_SIZE);
		EQ("control (low vectors)", t.cpu.r[3], 0x78);
	}
	{
		// The DS resets with high vectors at 0xFFFF0000.
		Mem m;
		Arm946e cpu(Arm946e::Bus{ m_read, m_write, m_idle, nullptr }, &m);
		cpu.reset();
		EQ("hivecs reset PC", cpu.r[15] - 8, 0xFFFF0000u);
		EQ("hivecs control", cpu.cp15.control, 0x2078);
	}
	{
		Rig t;   // SWI with high vectors on
		t.cpu.cp15_write(1, 0, 0, t.cpu.cp15.control | Arm946e::CTRL_HIVECS);
		t.arm(0x100, { 0xEF000000 });
		t.run(1);
		EQ("SWI high vector", t.pc(), 0xFFFF0008u);
	}
	{
		Rig t;   // DTCM at 0x00800000, 16 KB, then a store/load through it
		t.cpu.r[0] = 0x0080000A;                       // base 0x00800000, size 512 << 5
		t.cpu.r[1] = 0x78 | Arm946e::CTRL_DTCM;
		t.cpu.r[2] = 0x00800010;
		t.cpu.r[3] = 0xCAFEF00D;
		t.arm(0x100, {
			mcr(0, 9, 1, 0),        // DTCM region
			mcr(1, 1, 0, 0),        // control: DTCM on
			0xE5823000,             // STR r3, [r2]
			0xE5924000,             // LDR r4, [r2]
		});
		int w = 0, rds = 0;
		t.run(2);
		w = t.mem.writes; rds = t.mem.reads;
		t.run(2);
		EQ("DTCM read back", t.cpu.r[4], 0xCAFEF00D);
		EQ("DTCM no bus write", t.mem.writes - w, 0);
		EQ("DTCM no bus read", t.mem.reads - rds, 0);
		EQ("DTCM array", t.cpu.dtcm[0x10] | (t.cpu.dtcm[0x13] << 24), 0xCA00000D);
		EQ("DTCM bus untouched", t.mem.r32(0x00800010), 0);
		EQ("cp15 hook crn", t.mem.last_cp15[0], 1);
		EQ("cp15 hook value", t.mem.last_cp15[3], 0x78 | Arm946e::CTRL_DTCM);
	}
	{
		Rig t;   // ITCM 32 KB physical mirrored through a 64 KB region; code runs from it
		t.cpu.cp15_write(9, 1, 1, 0x0000000E);   // size 512 << 7 = 64 KB
		t.cpu.cp15_write(1, 0, 0, 0x78 | Arm946e::CTRL_ITCM);
		uint32_t mov = 0xE3A00042;   // MOV r0, #0x42 at 0x8100 (mirror of ITCM 0x100)
		memcpy(&t.cpu.itcm[0x100], &mov, 4);
		t.cpu.r[15] = 0x8100;
		t.cpu.flush_pipeline();
		t.run(1);
		EQ("code from ITCM mirror", t.cpu.r[0], 0x42);
	}
	{
		Rig t;   // wait for interrupt: halts until IRQ
		t.arm(0x100, { mcr(0, 7, 0, 4), 0xE3A01001 });
		t.run(1);
		EQ("WFI halted", t.cpu.halted, 1);
		t.run(5);
		EQ("halted does nothing", t.cpu.r[1], 0);
		t.cpu.set_irq(true);   // masked IRQ (I set after reset) still wakes it
		t.run(1);
		EQ("woken", t.cpu.halted, 0);
		EQ("resumes", t.cpu.r[1], 1);
	}
	{
		Rig t;   // CP15 from user mode is undefined
		t.cpu.set_cpsr(Arm946e::MODE_USR);
		t.arm(0x100, { mrc(0, 0, 0, 0) });
		t.run(1);
		EQ("user MRC undefined", t.cpu.cpsr & 0x1F, Arm946e::MODE_UND);
	}
	{
		Rig t;   // MRC to r15 sets flags
		t.cpu.cp15.dcache_cfg = 0;
		t.cpu.r[0] = 0x0;
		t.arm(0x100, { 0xEE10FF10 });   // MRC p15,0,pc,c0,c0,0 -> 0x41... : N=0 Z=1 C=0 V=0
		t.run(1);
		EQ("MRC pc flags", t.cpu.cpsr >> 28, 0x4);
	}
}

// The loop from the original arm946e.cpp demo: Thumb counts r0 to 10.
static void test_thumb_loop()
{
	Rig t;
	t.thumb(0x00, { 0x2000, 0x3001, 0x280A, 0xD1FC, 0x4770 });   // MOVS; ADDS #1; CMP #10; BNE; BX lr
	t.cpu.r[14] = 0x100;
	t.mem.w32(0x100, 0xEAFFFFFE);   // B . (ARM)
	for (int i = 0; i < 100 && !(t.cpu.thumb() == 0 && t.pc() == 0x100); i++) t.cpu.step();
	EQ("Thumb loop r0", t.cpu.r[0], 10);
	EQ("back in ARM", t.cpu.thumb(), 0);
}

int main()
{
	test_clz();
	test_qalu();
	test_dsp_mul();
	test_ldrd_strd();
	test_blx();
	test_interworking_loads();
	test_block_rules();
	test_misc_v5();
	test_cp15();
	test_thumb_loop();
	printf("arm946e_tests: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
