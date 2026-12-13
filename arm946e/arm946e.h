// arm946e: ARM946E-S (ARMv5TE, ARM and Thumb) CPU core with bus-cycle
// callbacks, CP15, tightly coupled memories and the high exception vectors.
// It is the ARM9 of the Nintendo DS.
//
// Built from the clean-room arm7tdmi core in ../arm7tdmi (same bus model,
// same register and pipeline layout) and extended from the ARM Architecture
// Reference Manual (ARMv5TE), the ARM946E-S Technical Reference Manual (ARM
// DDI 0201) and GBATEK's ARM and DS chapters. No other emulator's CPU source
// was used. See README.md.
//
// The core keeps no clock. Every bus cycle goes to the host through the Bus
// callbacks, tagged with its width and access type (N or S, code or data,
// locked), and every internal cycle through Bus::idle. An access that hits a
// TCM does not reach Bus::read/write; it costs one Bus::idle instead.
// Timing follows the ARM7TDMI pattern (see README: Timing), not the
// ARM946E-S pipeline and caches.
//
// MIT licence (see ../LICENSE).

#ifndef ARM946E_H
#define ARM946E_H

#include <cstdint>

class Arm946e
{
public:
	// Access bits passed with every bus cycle (the same values as arm7tdmi).
	enum Access : uint32_t {
		NonSeq = 0,   // N cycle: a new address
		Seq    = 1,   // S cycle: the address after the previous one
		Code   = 2,   // instruction fetch
		Lock   = 8,   // SWP: read and write are one locked pair
	};

	struct Bus {
		// size is 1, 2 or 4. addr is the address the CPU drives, not aligned:
		// the memory system ignores the low bits it does not decode. Narrow
		// reads return the value in the low bits.
		uint32_t (*read)(void* user, uint32_t addr, int size, uint32_t access);
		void     (*write)(void* user, uint32_t addr, int size, uint32_t value, uint32_t access);
		// One internal (I) cycle, or one TCM access: no bus access.
		void     (*idle)(void* user);
		// Optional (may be null): called after every MCR to CP15, with the
		// register it named and the value written. The core has already
		// applied the write (TCM layout, vector base, halt).
		void     (*cp15_written)(void* user, uint32_t crn, uint32_t crm, uint32_t op2, uint32_t value);
	};

	// Processor modes (CPSR bits 4-0).
	enum Mode : uint32_t {
		MODE_USR = 0x10, MODE_FIQ = 0x11, MODE_IRQ = 0x12, MODE_SVC = 0x13,
		MODE_ABT = 0x17, MODE_UND = 0x1B, MODE_SYS = 0x1F,
	};
	enum : uint32_t {
		FLAG_N = 1u << 31, FLAG_Z = 1u << 30, FLAG_C = 1u << 29, FLAG_V = 1u << 28,
		FLAG_Q = 1u << 27,   // sticky saturation flag (ARMv5TE)
		FLAG_I = 1u << 7,  FLAG_F = 1u << 6,  FLAG_T = 1u << 5,
	};
	// Register banks. USR is also SYS (and any invalid mode value).
	enum Bank { BANK_USR = 0, BANK_FIQ, BANK_SVC, BANK_ABT, BANK_IRQ, BANK_UND, BANK_COUNT };

	// CP15 control register (c1,c0,0) bits.
	enum : uint32_t {
		CTRL_PU       = 1u << 0,    // protection unit enable (stored, not enforced)
		CTRL_DCACHE   = 1u << 2,    // data cache enable (stored; no cache model)
		CTRL_BIGEND   = 1u << 7,    // stored; the core is little-endian only
		CTRL_ICACHE   = 1u << 12,
		CTRL_HIVECS   = 1u << 13,   // exception vectors at 0xFFFF0000
		CTRL_RR       = 1u << 14,   // round-robin cache replacement (stored)
		CTRL_L4       = 1u << 15,   // loads into PC do not set T (ARMv4 behaviour)
		CTRL_DTCM     = 1u << 16,   // DTCM enable
		CTRL_DTCM_LD  = 1u << 17,   // DTCM load mode: reads go to the bus, writes to DTCM
		CTRL_ITCM     = 1u << 18,
		CTRL_ITCM_LD  = 1u << 19,
		CTRL_WRITABLE = 0x000FF085u,
		CTRL_FIXED    = 0x00000078u, // bits 3-6 read as one
	};

	// CP15 registers this core keeps. Read and write them through
	// cp15_read/cp15_write so the TCM layout and vector base follow.
	struct Cp15 {
		uint32_t control      = CTRL_FIXED | CTRL_HIVECS;
		uint32_t dcache_cfg   = 0;   // c2,c0,0: cacheable bits, data
		uint32_t icache_cfg   = 0;   // c2,c0,1: cacheable bits, instruction
		uint32_t wbuf_cfg     = 0;   // c3,c0,0: write-bufferable bits
		uint32_t dperm        = 0;   // c5,c0,2: extended access permissions, data
		uint32_t iperm        = 0;   // c5,c0,3: extended access permissions, instruction
		uint32_t region[8]    = {};  // c6,c0..c7,0: protection regions
		uint32_t dcache_lock  = 0;   // c9,c0,0
		uint32_t icache_lock  = 0;   // c9,c0,1
		uint32_t dtcm_region  = 0;   // c9,c1,0: base (31-12) and size (5-1)
		uint32_t itcm_region  = 0;   // c9,c1,1: size (5-1); the base is fixed at 0
		uint32_t trace_pid    = 0;   // c13,c0,1 (and c13,c1,1)
	};

	// The ARM946E-S identification values (c0,c0,0/1/2) of the DS's ARM9.
	static constexpr uint32_t MAIN_ID   = 0x41059461u;
	static constexpr uint32_t CACHE_TYPE = 0x0F0D2112u;
	static constexpr uint32_t TCM_SIZE  = 0x00140180u;   // 32 KB ITCM, 16 KB DTCM

	static constexpr uint32_t ITCM_BYTES = 0x8000;
	static constexpr uint32_t DTCM_BYTES = 0x4000;

	// hivecs_at_reset is the VINITHI pin: the DS ties it high, so the core
	// resets to 0xFFFF0000 with high vectors.
	Arm946e(const Bus& bus, void* user, bool hivecs_at_reset = true);

	// Reset: SVC mode, IRQ and FIQ masked, ARM state, CP15 to its reset values
	// (TCMs off), PC = the vector base, pipeline filled (two code fetches).
	// TCM contents are kept.
	void reset();

	// One instruction, or one exception entry. While halted (CP15 wait for
	// interrupt) it costs one Bus::idle and returns, until IRQ or FIQ is
	// asserted (masked or not); then the core resumes.
	void step();

	// Interrupt input lines (level). Sampled before each instruction.
	void set_irq(bool level) { irq_line = level; }
	void set_fiq(bool level) { fiq_line = level; }

	// Refill the pipeline from r[15]: the host changed PC directly.
	void flush_pipeline();

	// CP15 by register number (op1 is always 0 on the ARM946E-S). Unknown
	// registers read as 0 and ignore writes.
	uint32_t cp15_read(uint32_t crn, uint32_t crm, uint32_t op2) const;
	void     cp15_write(uint32_t crn, uint32_t crm, uint32_t op2, uint32_t value);

	// Exception vector base from the control register.
	uint32_t vector_base() const { return (cp15.control & CTRL_HIVECS) ? 0xFFFF0000u : 0; }

	// ---- State (public for hosts, debuggers and tests) ----
	// r[] holds the registers the current mode sees. r[15] is pipe[0]'s
	// address + 8 in ARM state, + 4 in Thumb.
	uint32_t r[16] = {};
	uint32_t cpsr = MODE_SVC | FLAG_I | FLAG_F;
	uint32_t spsr[BANK_COUNT] = {};   // spsr[BANK_USR] is unused
	uint32_t pipe[2] = {};
	uint32_t next_fetch = NonSeq;

	uint32_t r8_12_usr[5] = {};
	uint32_t r8_12_fiq[5] = {};
	uint32_t r13_14[BANK_COUNT][2] = {};

	uint32_t get_bank(Bank b, int reg) const;
	void     set_bank(Bank b, int reg, uint32_t v);
	void     set_mode(uint32_t mode);
	void     set_cpsr(uint32_t v);
	static Bank bank_of(uint32_t mode);
	bool thumb() const { return (cpsr & FLAG_T) != 0; }

	bool irq_line = false;
	bool fiq_line = false;
	bool halted   = false;   // CP15 wait for interrupt (c7,c0,4 or c7,c8,2)

	Cp15 cp15;
	// Tightly coupled memories. ITCM is mirrored through its virtual size
	// from address 0; DTCM through its size from its base. Code fetches see
	// ITCM only.
	uint8_t itcm[ITCM_BYTES] = {};
	uint8_t dtcm[DTCM_BYTES] = {};

private:
	Bus   bus;
	void* user;
	bool  hivecs_reset;

	// TCM layout, derived from cp15 on every write.
	uint32_t itcm_mask = 0;          // addresses below itcm_end hit ITCM
	uint64_t itcm_end  = 0;
	uint32_t dtcm_base = 0, dtcm_mask = 0;
	void     update_tcm();
	uint8_t* tcm_ptr(uint32_t addr, bool code, bool write);

	typedef void (Arm946e::*Handler)(uint32_t);
	static Handler arm_table[4096];
	static Handler thumb_table[1024];
	static bool    tables_built;
	static void    build_tables();

	uint32_t rd(uint32_t addr, int size, uint32_t access);
	void     wr(uint32_t addr, int size, uint32_t v, uint32_t access);
	void     idle() { bus.idle(user); next_fetch = NonSeq; }

	void prefetch();
	void refill();
	void branch_to(uint32_t target);
	void load_pc(uint32_t v);        // LDR/LDM/POP into PC: bit 0 sets T unless CTRL_L4

	void exception(uint32_t mode, uint32_t vector, uint32_t lr, bool mask_fiq);

	bool cond_passed(uint32_t cond) const;

	void set_nz(uint32_t v) {
		cpsr = (cpsr & ~(FLAG_N | FLAG_Z)) | (v & FLAG_N) | (v == 0 ? FLAG_Z : 0);
	}
	void set_c(bool c) { cpsr = c ? (cpsr | FLAG_C) : (cpsr & ~FLAG_C); }
	void set_v(bool v) { cpsr = v ? (cpsr | FLAG_V) : (cpsr & ~FLAG_V); }
	bool carry() const { return (cpsr & FLAG_C) != 0; }

	uint32_t op_add(uint32_t a, uint32_t b, bool c, bool s);
	uint32_t op_sub(uint32_t a, uint32_t b, bool c, bool s);
	uint32_t shift_imm(uint32_t type, uint32_t v, uint32_t amount, bool& c);
	uint32_t shift_reg(uint32_t type, uint32_t v, uint32_t amount, bool& c);
	uint32_t sat_add(int64_t v);      // saturate to int32, set Q when clipped

	bool     spsr_valid() const;
	uint32_t& cur_spsr() { return spsr[bank_of(cpsr & 0x1F)]; }

	// ARM handlers
	void arm_data_proc(uint32_t op);
	void arm_mrs(uint32_t op);
	void arm_msr(uint32_t op);
	void arm_bx(uint32_t op);
	void arm_blx_reg(uint32_t op);
	void arm_clz(uint32_t op);
	void arm_qalu(uint32_t op);
	void arm_dsp_mul(uint32_t op);
	void arm_bkpt(uint32_t op);
	void arm_mul(uint32_t op);
	void arm_mull(uint32_t op);
	void arm_swp(uint32_t op);
	void arm_halfword(uint32_t op);
	void arm_single(uint32_t op);
	void arm_block(uint32_t op);
	void arm_branch(uint32_t op);
	void arm_coproc_reg(uint32_t op);
	void arm_swi(uint32_t op);
	void arm_undefined(uint32_t op);
	void arm_unconditional(uint32_t op);   // condition 1111: BLX imm, PLD

	// Thumb handlers
	void th_shift_imm(uint32_t op);
	void th_add_sub(uint32_t op);
	void th_imm8(uint32_t op);
	void th_alu(uint32_t op);
	void th_hireg(uint32_t op);
	void th_ldr_pc(uint32_t op);
	void th_ldst_reg(uint32_t op);
	void th_ldst_sign(uint32_t op);
	void th_ldst_imm(uint32_t op);
	void th_ldst_half(uint32_t op);
	void th_ldst_sp(uint32_t op);
	void th_add_pc_sp(uint32_t op);
	void th_add_sp(uint32_t op);
	void th_push_pop(uint32_t op);
	void th_ldm_stm(uint32_t op);
	void th_bcc(uint32_t op);
	void th_swi(uint32_t op);
	void th_bkpt(uint32_t op);
	void th_b(uint32_t op);
	void th_bl_prefix(uint32_t op);
	void th_bl_suffix(uint32_t op);
	void th_blx_suffix(uint32_t op);
	void th_undefined(uint32_t op);

	void block_transfer(uint32_t base_reg, uint32_t list, bool load, bool pre, bool up,
	                    bool writeback, bool user_bank);
};

#endif
