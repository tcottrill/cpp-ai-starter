// arm7tdmi: ARM7TDMI (ARMv4T, ARM and Thumb) CPU core with bus-cycle timing.
//
// Clean-room: written from the ARM7TDMI Technical Reference Manual (ARM DDI
// 0210), the ARM7TDMI Data Sheet (ARM DDI 0029), the ARM Architecture
// Reference Manual (ARMv4T) and GBATEK's ARM chapters. No other emulator's CPU
// source was used. See README.md.
//
// The core keeps no clock. Every bus cycle goes to the host through the Bus
// callbacks, tagged with its width and its access type (N or S, code or data,
// locked), and every internal cycle through Bus::idle. The host charges the
// time (1 cycle plus waitstates) and advances the rest of the machine inside
// those calls, so the other hardware sees each access at its own cycle.
//
// MIT licence (see ../LICENSE).

#ifndef ARM7TDMI_H
#define ARM7TDMI_H

#include <cstdint>

class Arm7tdmi
{
public:
	// Access bits passed with every bus cycle. The values match the ones the
	// SingleStepTests ARM7TDMI suite records.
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
		// One internal (I) cycle: no memory access.
		void     (*idle)(void* user);
	};

	// Processor modes (CPSR bits 4-0).
	enum Mode : uint32_t {
		MODE_USR = 0x10, MODE_FIQ = 0x11, MODE_IRQ = 0x12, MODE_SVC = 0x13,
		MODE_ABT = 0x17, MODE_UND = 0x1B, MODE_SYS = 0x1F,
	};
	enum : uint32_t {
		FLAG_N = 1u << 31, FLAG_Z = 1u << 30, FLAG_C = 1u << 29, FLAG_V = 1u << 28,
		FLAG_I = 1u << 7,  FLAG_F = 1u << 6,  FLAG_T = 1u << 5,
	};
	// Register banks. USR is also SYS (and any invalid mode value).
	enum Bank { BANK_USR = 0, BANK_FIQ, BANK_SVC, BANK_ABT, BANK_IRQ, BANK_UND, BANK_COUNT };

	Arm7tdmi(const Bus& bus, void* user);

	// Reset: SVC mode, IRQ and FIQ masked, ARM state, PC = 0, pipeline filled
	// from address 0 (two code fetches).
	void reset();

	// One instruction, or one exception entry (IRQ/FIQ taken before the
	// instruction in the pipeline).
	void step();

	// Interrupt input lines (level). Sampled before each instruction.
	void set_irq(bool level) { irq_line = level; }
	void set_fiq(bool level) { fiq_line = level; }

	// Refill the pipeline from r[15] (word/halfword aligned by state): the
	// host changed PC directly. Two code fetches, N then S.
	void flush_pipeline();

	// ---- State (public for hosts, debuggers and tests) ----
	// r[] holds the registers the current mode sees. r[15] is the address of
	// the instruction after pipe[0] plus one instruction (pipe[0]'s address +
	// 8 in ARM state, + 4 in Thumb), as on the chip.
	uint32_t r[16] = {};
	uint32_t cpsr = MODE_SVC | FLAG_I | FLAG_F;
	uint32_t spsr[BANK_COUNT] = {};   // spsr[BANK_USR] is unused
	uint32_t pipe[2] = {};            // pipe[0] executes next, pipe[1] after it
	// Access type of the next code fetch: Seq, or NonSeq after a cycle that
	// leaves the bus at a new address (a store, an STM).
	uint32_t next_fetch = NonSeq;

	// Banked copies of the registers the current mode does not see. For the
	// current bank the live values are in r[]: use get_bank/set_bank.
	uint32_t r8_12_usr[5] = {};       // r8-r12 of every mode except FIQ
	uint32_t r8_12_fiq[5] = {};
	uint32_t r13_14[BANK_COUNT][2] = {};

	// Bank register access regardless of the current mode.
	// reg is 8..14; r8-r12 exist only in BANK_USR and BANK_FIQ.
	uint32_t get_bank(Bank b, int reg) const;
	void     set_bank(Bank b, int reg, uint32_t v);

	// Change the mode bits and swap the banked registers.
	void set_mode(uint32_t mode);
	// Write the whole CPSR (mode change included).
	void set_cpsr(uint32_t v);

	static Bank bank_of(uint32_t mode);
	bool thumb() const { return (cpsr & FLAG_T) != 0; }

	bool irq_line = false;
	bool fiq_line = false;

private:
	Bus   bus;
	void* user;

	typedef void (Arm7tdmi::*Handler)(uint32_t);
	static Handler arm_table[4096];
	static Handler thumb_table[1024];
	static bool    tables_built;
	static void    build_tables();

	// Bus helpers
	uint32_t rd(uint32_t addr, int size, uint32_t access) { return bus.read(user, addr, size, access); }
	void     wr(uint32_t addr, int size, uint32_t v, uint32_t access) { bus.write(user, addr, size, v, access); }
	// After an internal cycle the next code fetch is N.
	void     idle() { bus.idle(user); next_fetch = NonSeq; }

	// Pipeline
	void prefetch();                  // the instruction's own code fetch (cycle 1)
	void refill();                    // branch: fetch from r[15], N then S
	void branch_to(uint32_t target);  // r[15] = target (aligned by state), refill

	// Exceptions
	void exception(uint32_t mode, uint32_t vector, uint32_t lr, bool mask_fiq);

	bool cond_passed(uint32_t cond) const;

	// Flags
	void set_nz(uint32_t v) {
		cpsr = (cpsr & ~(FLAG_N | FLAG_Z)) | (v & FLAG_N) | (v == 0 ? FLAG_Z : 0);
	}
	void set_c(bool c) { cpsr = c ? (cpsr | FLAG_C) : (cpsr & ~FLAG_C); }
	void set_v(bool v) { cpsr = v ? (cpsr | FLAG_V) : (cpsr & ~FLAG_V); }
	bool carry() const { return (cpsr & FLAG_C) != 0; }

	uint32_t op_add(uint32_t a, uint32_t b, bool c, bool s);
	uint32_t op_sub(uint32_t a, uint32_t b, bool c, bool s);   // a - b - !c
	uint32_t shift_imm(uint32_t type, uint32_t v, uint32_t amount, bool& c);
	uint32_t shift_reg(uint32_t type, uint32_t v, uint32_t amount, bool& c);
	void     multiply_carry(uint32_t rm, uint32_t rs, uint64_t acc, bool sign, bool longmul);

	bool     spsr_valid() const;
	uint32_t& cur_spsr() { return spsr[bank_of(cpsr & 0x1F)]; }

	// ARM handlers
	void arm_data_proc(uint32_t op);
	void arm_mrs(uint32_t op);
	void arm_msr(uint32_t op);
	void arm_bx(uint32_t op);
	void arm_mul(uint32_t op);
	void arm_mull(uint32_t op);
	void arm_swp(uint32_t op);
	void arm_halfword(uint32_t op);
	void arm_single(uint32_t op);
	void arm_block(uint32_t op);
	void arm_branch(uint32_t op);
	void arm_swi(uint32_t op);
	void arm_undefined(uint32_t op);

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
	void th_b(uint32_t op);
	void th_bl_prefix(uint32_t op);
	void th_bl_suffix(uint32_t op);
	void th_undefined(uint32_t op);

	// Shared transfer bodies
	void load_word(int rd_idx, uint32_t addr, bool byte);          // after prefetch
	void block_transfer(uint32_t base_reg, uint32_t list, bool load, bool pre, bool up,
	                    bool writeback, bool user_bank);
};

#endif
