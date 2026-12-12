// arm7tdmi: ARM7TDMI (ARMv4T) CPU core. See arm7tdmi.h and README.md.
//
// Bus timing follows the ARM7TDMI TRM's cycle tables. Each instruction starts
// with its own code fetch (cycle 1, "prefetch"), whose access type was decided
// by the cycle before it (next_fetch). A branch refills the pipeline with an
// N fetch of the target and an S fetch of the one after it.
//
// MIT licence (see ../LICENSE).

#include "arm7tdmi.h"

Arm7tdmi::Handler Arm7tdmi::arm_table[4096];
Arm7tdmi::Handler Arm7tdmi::thumb_table[1024];
bool              Arm7tdmi::tables_built = false;

static inline uint32_t ror32(uint32_t v, uint32_t n)
{
	n &= 31;
	return n ? (v >> n) | (v << (32 - n)) : v;
}

static inline int popcount16(uint32_t v)
{
	int n = 0;
	for (; v; v &= v - 1) n++;
	return n;
}

// Internal cycles of a multiply for the multiplier operand (TRM: m).
static inline int mul_cycles(uint32_t rs, bool sign)
{
	uint32_t hi8 = rs >> 8, hi16 = rs >> 16, hi24 = rs >> 24;
	if (hi8 == 0 || (sign && hi8 == 0x00FFFFFF)) return 1;
	if (hi16 == 0 || (sign && hi16 == 0xFFFF)) return 2;
	if (hi24 == 0 || (sign && hi24 == 0xFF)) return 3;
	return 4;
}

// ---------------------------------------------------------------------------
// Construction, reset, modes
// ---------------------------------------------------------------------------

Arm7tdmi::Arm7tdmi(const Bus& b, void* u) : bus(b), user(u)
{
	if (!tables_built) build_tables();
}

void Arm7tdmi::reset()
{
	for (auto& v : r) v = 0;
	for (auto& v : r8_12_usr) v = 0;
	for (auto& v : r8_12_fiq) v = 0;
	for (auto& b : r13_14) b[0] = b[1] = 0;
	for (auto& v : spsr) v = 0;
	cpsr = MODE_SVC | FLAG_I | FLAG_F;
	r[15] = 0;
	refill();
}

Arm7tdmi::Bank Arm7tdmi::bank_of(uint32_t mode)
{
	switch (mode & 0x1F) {
	case MODE_FIQ: return BANK_FIQ;
	case MODE_IRQ: return BANK_IRQ;
	case MODE_SVC: return BANK_SVC;
	case MODE_ABT: return BANK_ABT;
	case MODE_UND: return BANK_UND;
	default:       return BANK_USR;
	}
}

void Arm7tdmi::set_mode(uint32_t mode)
{
	Bank ob = bank_of(cpsr), nb = bank_of(mode);
	cpsr = (cpsr & ~0x1Fu) | (mode & 0x1F);
	if (ob == nb) return;
	r13_14[ob][0] = r[13];
	r13_14[ob][1] = r[14];
	if (ob == BANK_FIQ || nb == BANK_FIQ) {
		uint32_t* save = (ob == BANK_FIQ) ? r8_12_fiq : r8_12_usr;
		uint32_t* load = (nb == BANK_FIQ) ? r8_12_fiq : r8_12_usr;
		for (int i = 0; i < 5; i++) { save[i] = r[8 + i]; r[8 + i] = load[i]; }
	}
	r[13] = r13_14[nb][0];
	r[14] = r13_14[nb][1];
}

void Arm7tdmi::set_cpsr(uint32_t v)
{
	set_mode(v & 0x1F);
	cpsr = v;
}

uint32_t Arm7tdmi::get_bank(Bank b, int reg) const
{
	Bank cur = bank_of(cpsr);
	if (reg >= 8 && reg <= 12) {
		bool fiq = (b == BANK_FIQ);
		if (fiq == (cur == BANK_FIQ)) return r[reg];
		return fiq ? r8_12_fiq[reg - 8] : r8_12_usr[reg - 8];
	}
	if (reg == 13 || reg == 14) {
		if (b == cur) return r[reg];
		return r13_14[b][reg - 13];
	}
	return r[reg & 15];
}

void Arm7tdmi::set_bank(Bank b, int reg, uint32_t v)
{
	Bank cur = bank_of(cpsr);
	if (reg >= 8 && reg <= 12) {
		bool fiq = (b == BANK_FIQ);
		if (fiq == (cur == BANK_FIQ)) r[reg] = v;
		else (fiq ? r8_12_fiq : r8_12_usr)[reg - 8] = v;
		return;
	}
	if (reg == 13 || reg == 14) {
		if (b == cur) r[reg] = v;
		else r13_14[b][reg - 13] = v;
		return;
	}
	r[reg & 15] = v;
}

bool Arm7tdmi::spsr_valid() const
{
	return bank_of(cpsr) != BANK_USR;
}

// ---------------------------------------------------------------------------
// Pipeline
// ---------------------------------------------------------------------------

// Code fetches drive an aligned address. r15 itself keeps whatever low bits
// were written to it (a load of an odd value into PC in ARM state leaves them),
// as the SingleStepTests results show.
void Arm7tdmi::prefetch()
{
	pipe[0] = pipe[1];
	if (cpsr & FLAG_T) {
		pipe[1] = rd(r[15] & ~1u, 2, Code | next_fetch) & 0xFFFF;
		r[15] += 2;
	} else {
		pipe[1] = rd(r[15] & ~3u, 4, Code | next_fetch);
		r[15] += 4;
	}
	next_fetch = Seq;
}

void Arm7tdmi::refill()
{
	if (cpsr & FLAG_T) {
		pipe[0] = rd(r[15] & ~1u, 2, Code | NonSeq) & 0xFFFF;
		r[15] += 2;
		pipe[1] = rd(r[15] & ~1u, 2, Code | Seq) & 0xFFFF;
		r[15] += 2;
	} else {
		pipe[0] = rd(r[15] & ~3u, 4, Code | NonSeq);
		r[15] += 4;
		pipe[1] = rd(r[15] & ~3u, 4, Code | Seq);
		r[15] += 4;
	}
	next_fetch = Seq;
}

void Arm7tdmi::flush_pipeline()
{
	refill();
}

void Arm7tdmi::branch_to(uint32_t target)
{
	// Thumb state clears bit 0; ARM state keeps the low bits in r15 (only the
	// fetch address is aligned).
	r[15] = (cpsr & FLAG_T) ? (target & ~1u) : target;
	refill();
}

void Arm7tdmi::exception(uint32_t mode, uint32_t vector, uint32_t lr, bool mask_fiq)
{
	uint32_t old = cpsr;
	set_mode(mode);
	spsr[bank_of(mode)] = old;
	cpsr = (cpsr & ~FLAG_T) | FLAG_I | (mask_fiq ? FLAG_F : 0);
	r[14] = lr;
	branch_to(vector);
}

bool Arm7tdmi::cond_passed(uint32_t cond) const
{
	uint32_t f = cpsr;
	bool n = f & FLAG_N, z = f & FLAG_Z, c = f & FLAG_C, v = f & FLAG_V;
	switch (cond & 15) {
	case 0x0: return z;
	case 0x1: return !z;
	case 0x2: return c;
	case 0x3: return !c;
	case 0x4: return n;
	case 0x5: return !n;
	case 0x6: return v;
	case 0x7: return !v;
	case 0x8: return c && !z;
	case 0x9: return !c || z;
	case 0xA: return n == v;
	case 0xB: return n != v;
	case 0xC: return !z && n == v;
	case 0xD: return z || n != v;
	case 0xE: return true;
	default:  return false;   // NV: never on ARMv4
	}
}

// ---------------------------------------------------------------------------
// Step
// ---------------------------------------------------------------------------

void Arm7tdmi::step()
{
	bool t = (cpsr & FLAG_T) != 0;
	if (fiq_line && !(cpsr & FLAG_F)) {
		uint32_t lr = t ? r[15] : r[15] - 4;
		prefetch();
		exception(MODE_FIQ, 0x1C, lr, true);
		return;
	}
	if (irq_line && !(cpsr & FLAG_I)) {
		uint32_t lr = t ? r[15] : r[15] - 4;
		prefetch();
		exception(MODE_IRQ, 0x18, lr, false);
		return;
	}
	uint32_t op = pipe[0];
	if (t) {
		(this->*thumb_table[(op >> 6) & 0x3FF])(op);
	} else {
		if (!cond_passed(op >> 28)) {
			prefetch();
			return;
		}
		(this->*arm_table[((op >> 16) & 0xFF0) | ((op >> 4) & 0xF)])(op);
	}
}

// ---------------------------------------------------------------------------
// ALU helpers
// ---------------------------------------------------------------------------

uint32_t Arm7tdmi::op_add(uint32_t a, uint32_t b, bool c, bool s)
{
	uint64_t wide = (uint64_t)a + b + (c ? 1 : 0);
	uint32_t res = (uint32_t)wide;
	if (s) {
		set_nz(res);
		set_c((wide >> 32) != 0);
		set_v(((~(a ^ b) & (a ^ res)) >> 31) != 0);
	}
	return res;
}

uint32_t Arm7tdmi::op_sub(uint32_t a, uint32_t b, bool c, bool s)
{
	uint32_t borrow = c ? 0 : 1;
	uint32_t res = a - b - borrow;
	if (s) {
		set_nz(res);
		set_c((uint64_t)a >= (uint64_t)b + borrow);
		set_v((((a ^ b) & (a ^ res)) >> 31) != 0);
	}
	return res;
}

// Shift by an immediate amount (0-31), with the encodings of amount 0.
uint32_t Arm7tdmi::shift_imm(uint32_t type, uint32_t v, uint32_t amount, bool& c)
{
	switch (type & 3) {
	case 0: // LSL
		if (amount == 0) return v;
		c = (v >> (32 - amount)) & 1;
		return v << amount;
	case 1: // LSR (#0 means #32)
		if (amount == 0) { c = v >> 31; return 0; }
		c = (v >> (amount - 1)) & 1;
		return v >> amount;
	case 2: // ASR (#0 means #32)
		if (amount == 0) { c = v >> 31; return (uint32_t)((int32_t)v >> 31); }
		c = (v >> (amount - 1)) & 1;
		return (uint32_t)((int32_t)v >> amount);
	default: // ROR (#0 means RRX)
		if (amount == 0) {
			uint32_t res = (c ? 0x80000000u : 0) | (v >> 1);
			c = v & 1;
			return res;
		}
		c = (v >> (amount - 1)) & 1;
		return ror32(v, amount);
	}
}

// Shift by a register amount (bottom byte of Rs, 0-255).
uint32_t Arm7tdmi::shift_reg(uint32_t type, uint32_t v, uint32_t amount, bool& c)
{
	if (amount == 0) return v;
	switch (type & 3) {
	case 0: // LSL
		if (amount < 32) { c = (v >> (32 - amount)) & 1; return v << amount; }
		c = (amount == 32) ? (v & 1) : 0;
		return 0;
	case 1: // LSR
		if (amount < 32) { c = (v >> (amount - 1)) & 1; return v >> amount; }
		c = (amount == 32) ? (v >> 31) : 0;
		return 0;
	case 2: // ASR
		if (amount < 32) { c = (v >> (amount - 1)) & 1; return (uint32_t)((int32_t)v >> amount); }
		c = v >> 31;
		return (uint32_t)((int32_t)v >> 31);
	default: // ROR
		amount &= 31;
		if (amount == 0) { c = v >> 31; return v; }
		c = (v >> (amount - 1)) & 1;
		return ror32(v, amount);
	}
}

// C after a flag-setting multiply. ARMv4 calls it unpredictable; the ARM7TDMI
// leaves there one bit of the carry word of its carry-save multiplier, the
// last bit the barrel shifter moves out when it lines that word up for the
// final addition. This follows the multiplier far enough to know that bit.
//
// The multiplier works on Rs two bits (one radix-4 Booth digit) per adder row,
// four rows per cycle, on a 33-bit slice that moves up two bits per row:
//  - bit 0 of Rs is dealt with before the first row: if it is set, NOT Rm
//    starts in the carry word (and the final addition supplies the +1);
//  - the accumulator starts in the sum word; in the long forms its bits above
//    the slice enter two per row;
//  - row j adds 0, Rm, 2Rm or the inverse of Rm or 2Rm, chosen by Rs bits
//    2j..2j+2, and puts the +1 of an inverted addend in the free low bit of
//    its carry output;
//  - sign extension above the slice is folded into two bits per row (the
//    inverted top bits of the carry word and of the addend).
// C is bit 31 of the complete carry word, or bit 63 when a long multiply runs
// all four cycles. Sources and test coverage: README.
void Arm7tdmi::multiply_carry(uint32_t rm, uint32_t rs, uint64_t acc, bool sign, bool longmul)
{
	const int cycles = mul_cycles(rs, sign);
	if (cycles == 4 && !longmul) {
		// Bit 31 is the +1 of the last row: set when its digit is negative.
		set_c((rs >> 30) == 2);
		return;
	}

	const uint64_t SLICE = 0x1FFFFFFFFull;                 // 33 bits
	const uint64_t a = sign ? (uint64_t)(int64_t)(int32_t)rm : rm;   // multiplicand
	const uint64_t m = sign ? (uint64_t)(int64_t)(int32_t)rs : rs;   // multiplier
	// The slice starts at bit 1 of the result.
	uint64_t sum   = (acc >> 1) & SLICE;
	uint64_t carry = (m & 1) ? (~a >> 1) & SLICE : 0;
	uint64_t acc_hi = acc >> 34;                           // not yet in the slice

	for (int row = 0; row < 4 * cycles; row++) {
		uint64_t addend;
		uint64_t plus1 = 0;
		switch ((m >> (2 * row)) & 7) {
		case 1: case 2: addend = a; break;
		case 3:         addend = a << 1; break;
		case 4:         addend = ~(a << 1); plus1 = 1; break;
		case 5: case 6: addend = ~a; plus1 = 1; break;
		default:        addend = 0; break;
		}
		const uint64_t x = addend & SLICE;
		uint64_t s = sum ^ x ^ carry;
		uint64_t c = (((sum & x) | (x & carry) | (carry & sum)) << 1) | plus1;
		// Above the slice: the next accumulator bit and the two inverted sign
		// bits go into the sum word, the accumulator bit after it (inverted)
		// to the top of the carry word.
		s |= ((acc_hi & 1) + ((~carry >> 32) & 1) + ((~addend >> 33) & 1)) << 33;
		c |= ((~acc_hi >> 1) & 1) << 34;
		acc_hi >>= 2;
		sum   = s >> 2;
		carry = c >> 2;
	}
	// The slice now starts at bit 8*cycles + 1 of the result.
	set_c((carry >> (cycles == 4 ? 30 : 30 - 8 * cycles)) & 1);
}

// ---------------------------------------------------------------------------
// ARM instructions
// ---------------------------------------------------------------------------

void Arm7tdmi::arm_data_proc(uint32_t op)
{
	uint32_t opc = (op >> 21) & 15;
	bool     s   = (op >> 20) & 1;
	uint32_t rn  = (op >> 16) & 15;
	uint32_t rdi = (op >> 12) & 15;
	bool     c   = carry();
	uint32_t op2, a;

	if (op & (1u << 25)) {
		uint32_t rot = ((op >> 8) & 15) * 2;
		op2 = ror32(op & 0xFF, rot);
		if (rot) c = op2 >> 31;
		a = r[rn];
		prefetch();
	} else if (op & 0x10) {
		// Register-specified shift: Rs is read in cycle 1, then an internal
		// cycle; Rm and Rn are read after the fetch, so r15 reads as +12.
		uint32_t amount = r[(op >> 8) & 15] & 0xFF;
		prefetch();
		idle();
		op2 = shift_reg((op >> 5) & 3, r[op & 15], amount, c);
		a = r[rn];
	} else {
		op2 = shift_imm((op >> 5) & 3, r[op & 15], (op >> 7) & 31, c);
		a = r[rn];
		prefetch();
	}

	uint32_t res = 0;
	bool write = true, logical = false;
	switch (opc) {
	case 0x0: res = a & op2; logical = true; break;                 // AND
	case 0x1: res = a ^ op2; logical = true; break;                 // EOR
	case 0x2: res = op_sub(a, op2, true, s); break;                 // SUB
	case 0x3: res = op_sub(op2, a, true, s); break;                 // RSB
	case 0x4: res = op_add(a, op2, false, s); break;                // ADD
	case 0x5: res = op_add(a, op2, carry(), s); break;              // ADC
	case 0x6: res = op_sub(a, op2, carry(), s); break;              // SBC
	case 0x7: res = op_sub(op2, a, carry(), s); break;              // RSC
	case 0x8: res = a & op2; logical = true; write = false; break;  // TST
	case 0x9: res = a ^ op2; logical = true; write = false; break;  // TEQ
	case 0xA: res = op_sub(a, op2, true, s); write = false; break;  // CMP
	case 0xB: res = op_add(a, op2, false, s); write = false; break; // CMN
	case 0xC: res = a | op2; logical = true; break;                 // ORR
	case 0xD: res = op2; logical = true; break;                     // MOV
	case 0xE: res = a & ~op2; logical = true; break;                // BIC
	default:  res = ~op2; logical = true; break;                    // MVN
	}
	if (s && logical) {
		set_nz(res);
		set_c(c);
	}

	if (rdi == 15) {
		if (s && spsr_valid()) set_cpsr(cur_spsr());
		if (write) {
			branch_to(res);
			return;
		}
	} else if (write) {
		r[rdi] = res;
	}
}

void Arm7tdmi::arm_mrs(uint32_t op)
{
	uint32_t v = (op & (1u << 22)) ? (spsr_valid() ? cur_spsr() : cpsr) : cpsr;
	uint32_t rdi = (op >> 12) & 15;
	prefetch();
	// MRS into r15 does not branch; r15 ends 4 past the value (unpredictable
	// in ARMv4; the SST results show this).
	r[rdi] = (rdi == 15) ? v + 4 : v;
}

void Arm7tdmi::arm_msr(uint32_t op)
{
	uint32_t v;
	if (op & (1u << 25)) v = ror32(op & 0xFF, ((op >> 8) & 15) * 2);
	else v = r[op & 15];
	prefetch();

	uint32_t mask = 0;
	if (op & (1u << 16)) mask |= 0x000000FF;
	if (op & (1u << 17)) mask |= 0x0000FF00;
	if (op & (1u << 18)) mask |= 0x00FF0000;
	if (op & (1u << 19)) mask |= 0xFF000000;

	if (op & (1u << 22)) {
		if (spsr_valid()) {
			uint32_t& sp = cur_spsr();
			sp = (sp & ~mask) | (v & mask);
		}
	} else {
		if ((cpsr & 0x1F) == MODE_USR) mask &= 0xFF000000;
		// Mode bit 4 always reads as 1 on the ARM7TDMI (no 26-bit modes).
		set_cpsr(((cpsr & ~mask) | (v & mask)) | 0x10);
	}
}

void Arm7tdmi::arm_bx(uint32_t op)
{
	uint32_t target = r[op & 15];
	prefetch();
	if (target & 1) { cpsr |= FLAG_T; target &= ~1u; }
	else cpsr &= ~FLAG_T;
	branch_to(target);
}

void Arm7tdmi::arm_mul(uint32_t op)
{
	bool     acc = (op >> 21) & 1;
	bool     s   = (op >> 20) & 1;
	uint32_t rdi = (op >> 16) & 15;
	uint32_t rn  = (op >> 12) & 15;
	prefetch();
	// The operands are read after the fetch: r15 as +12.
	uint32_t rs  = r[(op >> 8) & 15];
	uint32_t rm  = r[op & 15];
	uint32_t addend = acc ? r[rn] : 0;
	uint32_t res = rm * rs + addend;
	int m = mul_cycles(rs, true) + (acc ? 1 : 0);
	for (int i = 0; i < m; i++) idle();
	if (s) {
		set_nz(res);
		multiply_carry(rm, rs, addend, true, false);
	}
	if (rdi == 15) { branch_to(res); return; }
	r[rdi] = res;
}

void Arm7tdmi::arm_mull(uint32_t op)
{
	bool     sign = (op >> 22) & 1;
	bool     acc  = (op >> 21) & 1;
	bool     s    = (op >> 20) & 1;
	uint32_t hi   = (op >> 16) & 15;
	uint32_t lo   = (op >> 12) & 15;
	prefetch();
	// The operands are read after the fetch: r15 as +12.
	uint32_t rs   = r[(op >> 8) & 15];
	uint32_t rm   = r[op & 15];
	uint64_t res;
	if (sign) res = (uint64_t)((int64_t)(int32_t)rm * (int64_t)(int32_t)rs);
	else      res = (uint64_t)rm * rs;
	uint64_t addend = acc ? ((uint64_t)r[hi] << 32) | r[lo] : 0;
	res += addend;
	int m = mul_cycles(rs, sign) + 1 + (acc ? 1 : 0);
	for (int i = 0; i < m; i++) idle();
	r[lo] = (uint32_t)res;
	r[hi] = (uint32_t)(res >> 32);
	if (s) {
		cpsr = (cpsr & ~(FLAG_N | FLAG_Z)) | ((uint32_t)(res >> 32) & FLAG_N) | (res == 0 ? FLAG_Z : 0);
		multiply_carry(rm, rs, addend, sign, true);
	}
	// r15 as a destination (unpredictable in ARMv4) branches, as the suite records.
	if (hi == 15 || lo == 15) branch_to(r[15]);
}

void Arm7tdmi::arm_swp(uint32_t op)
{
	bool     byte = (op >> 22) & 1;
	uint32_t rdi  = (op >> 12) & 15;
	uint32_t rmi  = op & 15;
	prefetch();
	uint32_t addr = r[(op >> 16) & 15];   // read after the fetch: r15 as +12
	uint32_t v;
	if (byte) {
		v = rd(addr, 1, NonSeq) & 0xFF;
		wr(addr, 1, r[rmi] & 0xFF, NonSeq | Lock);
	} else {
		v = ror32(rd(addr, 4, NonSeq), (addr & 3) * 8);
		wr(addr, 4, r[rmi], NonSeq | Lock);
	}
	idle();
	if (rdi == 15) { branch_to(v); return; }
	r[rdi] = v;
}

void Arm7tdmi::arm_halfword(uint32_t op)
{
	bool     pre  = (op >> 24) & 1;
	bool     up   = (op >> 23) & 1;
	bool     imm  = (op >> 22) & 1;
	bool     wb   = (op >> 21) & 1;
	bool     load = (op >> 20) & 1;
	uint32_t rn   = (op >> 16) & 15;
	uint32_t rdi  = (op >> 12) & 15;
	uint32_t sh   = (op >> 5) & 3;
	uint32_t off  = imm ? (((op >> 4) & 0xF0) | (op & 0xF)) : r[op & 15];
	uint32_t base = r[rn];
	uint32_t moved = up ? base + off : base - off;
	uint32_t addr = pre ? moved : base;
	bool     writeback = !pre || wb;
	prefetch();

	if (load) {
		uint32_t v;
		switch (sh) {
		case 1:  // LDRH: a halfword from an odd address comes rotated by 8
			v = ror32(rd(addr, 2, NonSeq) & 0xFFFF, (addr & 1) * 8);
			break;
		case 2:  // LDRSB
			v = (uint32_t)(int32_t)(int8_t)rd(addr, 1, NonSeq);
			break;
		default: // LDRSH: from an odd address, the byte there, sign-extended
			if (addr & 1) v = (uint32_t)(int32_t)(int8_t)(rd(addr, 2, NonSeq) >> 8);
			else          v = (uint32_t)(int32_t)(int16_t)rd(addr, 2, NonSeq);
			break;
		}
		if (writeback) r[rn] = moved;
		idle();
		if (rdi == 15) { branch_to(v); return; }
		r[rdi] = v;
		if (writeback && rn == 15) branch_to(moved + 4);   // see README: r15 write-back
	} else {
		// STRH (sh 2/3 without L are not ARMv4 instructions; treated as STRH)
		uint32_t v = r[rdi] & 0xFFFF;
		wr(addr, 2, v, NonSeq);
		next_fetch = NonSeq;
		if (writeback) {
			if (rn == 15) { branch_to(moved + 4); return; }   // see README: r15 write-back
			r[rn] = moved;
		}
	}
}

void Arm7tdmi::arm_single(uint32_t op)
{
	bool     regoff = (op >> 25) & 1;
	bool     pre    = (op >> 24) & 1;
	bool     up     = (op >> 23) & 1;
	bool     byte   = (op >> 22) & 1;
	bool     wb     = (op >> 21) & 1;
	bool     load   = (op >> 20) & 1;
	uint32_t rn     = (op >> 16) & 15;
	uint32_t rdi    = (op >> 12) & 15;
	uint32_t off;
	if (regoff) {
		bool c = carry();
		off = shift_imm((op >> 5) & 3, r[op & 15], (op >> 7) & 31, c);
	} else {
		off = op & 0xFFF;
	}
	uint32_t base  = r[rn];
	uint32_t moved = up ? base + off : base - off;
	uint32_t addr  = pre ? moved : base;
	bool     writeback = !pre || wb;
	prefetch();

	if (load) {
		uint32_t v;
		if (byte) v = rd(addr, 1, NonSeq) & 0xFF;
		else      v = ror32(rd(addr, 4, NonSeq), (addr & 3) * 8);
		if (writeback) r[rn] = moved;
		idle();
		if (rdi == 15) { branch_to(v); return; }
		r[rdi] = v;
		if (writeback && rn == 15) branch_to(moved + 4);   // see README: r15 write-back
	} else {
		uint32_t v = r[rdi];   // r15 reads as +12 here
		if (byte) wr(addr, 1, v & 0xFF, NonSeq);
		else      wr(addr, 4, v, NonSeq);
		next_fetch = NonSeq;
		if (writeback) {
			if (rn == 15) { branch_to(moved + 4); return; }   // see README: r15 write-back
			r[rn] = moved;
		}
	}
}

// LDM/STM and the Thumb forms. Registers move in ascending order from the
// lowest address. The base is written back after the first transfer, so an
// STM stores the old base only if the base is the first register in the list;
// an LDM that loads the base keeps the loaded value. An empty list moves r15
// and changes the base by 0x40.
void Arm7tdmi::block_transfer(uint32_t rn, uint32_t list, bool load, bool pre, bool up,
                              bool writeback, bool user_bank)
{
	uint32_t base = r[rn];
	uint32_t bytes;
	bool empty = (list == 0);
	if (empty) { list = 0x8000; bytes = 0x40; }
	else bytes = (uint32_t)popcount16(list) * 4;

	uint32_t addr, final_base;
	if (up) { addr = base + (pre ? 4 : 0);         final_base = base + bytes; }
	else    { addr = base - bytes + (pre ? 0 : 4); final_base = base - bytes; }

	// S bit: the user-mode registers, unless it is an LDM that loads r15
	// (then it means CPSR = SPSR).
	bool usr = user_bank && !(load && (list & 0x8000));
	bool cur_is_usr_bank = bank_of(cpsr) == BANK_USR;

	prefetch();
	uint32_t access = NonSeq;
	bool first = true;
	for (int i = 0; i < 16; i++) {
		if (!(list & (1u << i))) continue;
		if (load) {
			uint32_t v = rd(addr, 4, access);
			if (first && writeback) r[rn] = final_base;
			if (usr && i >= 8 && i <= 14 && !cur_is_usr_bank) set_bank(BANK_USR, i, v);
			else r[i] = v;
		} else {
			uint32_t v = (usr && i >= 8 && i <= 14 && !cur_is_usr_bank) ? get_bank(BANK_USR, i) : r[i];
			wr(addr, 4, v, access);
			if (first && writeback) r[rn] = final_base;
		}
		first = false;
		access = Seq;
		addr += 4;
	}

	if (load) {
		idle();
		if (list & 0x8000) {
			if (user_bank && spsr_valid()) set_cpsr(cur_spsr());
			// ARM: r15 keeps the loaded low bits (fetches are aligned). Thumb
			// (POP {pc}): bit 0 is cleared, except by the empty-list quirk.
			if ((cpsr & FLAG_T) && !empty) r[15] &= ~1u;
			refill();
			return;
		}
	} else {
		next_fetch = NonSeq;
	}
	if (writeback && rn == 15) branch_to(final_base);   // see README: r15 write-back
}

void Arm7tdmi::arm_block(uint32_t op)
{
	block_transfer((op >> 16) & 15, op & 0xFFFF, (op >> 20) & 1, (op >> 24) & 1,
	               (op >> 23) & 1, (op >> 21) & 1, (op >> 22) & 1);
}

void Arm7tdmi::arm_branch(uint32_t op)
{
	uint32_t off = (uint32_t)(((int32_t)(op << 8)) >> 6);
	uint32_t target = r[15] + off;
	if (op & (1u << 24)) r[14] = r[15] - 4;
	prefetch();
	branch_to(target);
}

void Arm7tdmi::arm_swi(uint32_t)
{
	uint32_t lr = r[15] - 4;
	prefetch();
	exception(MODE_SVC, 0x08, lr, false);
}

void Arm7tdmi::arm_undefined(uint32_t)
{
	uint32_t lr = r[15] - 4;
	prefetch();
	idle();
	exception(MODE_UND, 0x04, lr, false);
}

// ---------------------------------------------------------------------------
// Thumb instructions
// ---------------------------------------------------------------------------

void Arm7tdmi::th_shift_imm(uint32_t op)
{
	uint32_t rdi = op & 7;
	bool c = carry();
	uint32_t res = shift_imm((op >> 11) & 3, r[(op >> 3) & 7], (op >> 6) & 31, c);
	prefetch();
	r[rdi] = res;
	set_nz(res);
	set_c(c);
}

void Arm7tdmi::th_add_sub(uint32_t op)
{
	uint32_t rdi = op & 7;
	uint32_t a   = r[(op >> 3) & 7];
	uint32_t b   = (op & (1u << 10)) ? ((op >> 6) & 7) : r[(op >> 6) & 7];
	prefetch();
	r[rdi] = (op & (1u << 9)) ? op_sub(a, b, true, true) : op_add(a, b, false, true);
}

void Arm7tdmi::th_imm8(uint32_t op)
{
	uint32_t rdi = (op >> 8) & 7;
	uint32_t imm = op & 0xFF;
	uint32_t a   = r[rdi];
	prefetch();
	switch ((op >> 11) & 3) {
	case 0: r[rdi] = imm; set_nz(imm); break;           // MOV
	case 1: op_sub(a, imm, true, true); break;          // CMP
	case 2: r[rdi] = op_add(a, imm, false, true); break; // ADD
	default: r[rdi] = op_sub(a, imm, true, true); break; // SUB
	}
}

void Arm7tdmi::th_alu(uint32_t op)
{
	uint32_t rdi = op & 7;
	uint32_t a = r[rdi];
	uint32_t b = r[(op >> 3) & 7];
	bool c = carry();
	uint32_t res;
	switch ((op >> 6) & 15) {
	case 0x0: res = a & b; r[rdi] = res; prefetch(); set_nz(res); return;             // AND
	case 0x1: res = a ^ b; r[rdi] = res; prefetch(); set_nz(res); return;             // EOR
	case 0x2: case 0x3: case 0x4: case 0x7: {                                         // LSL LSR ASR ROR
		static const uint8_t type[16] = { 0, 0, 0, 1, 2, 0, 0, 3 };
		prefetch();
		idle();
		res = shift_reg(type[(op >> 6) & 15], a, b & 0xFF, c);
		r[rdi] = res;
		set_nz(res);
		set_c(c);
		return;
	}
	case 0x5: prefetch(); r[rdi] = op_add(a, b, carry(), true); return;               // ADC
	case 0x6: prefetch(); r[rdi] = op_sub(a, b, carry(), true); return;               // SBC
	case 0x8: prefetch(); set_nz(a & b); return;                                      // TST
	case 0x9: prefetch(); r[rdi] = op_sub(0, b, true, true); return;                  // NEG
	case 0xA: prefetch(); op_sub(a, b, true, true); return;                           // CMP
	case 0xB: prefetch(); op_add(a, b, false, true); return;                          // CMN
	case 0xC: res = a | b; prefetch(); r[rdi] = res; set_nz(res); return;             // ORR
	case 0xD: {                                                                       // MUL
		res = a * b;
		prefetch();
		int m = mul_cycles(a, true);
		for (int i = 0; i < m; i++) idle();
		r[rdi] = res;
		set_nz(res);
		multiply_carry(b, a, 0, true, false);
		return;
	}
	case 0xE: res = a & ~b; prefetch(); r[rdi] = res; set_nz(res); return;            // BIC
	default:  res = ~b; prefetch(); r[rdi] = res; set_nz(res); return;                // MVN
	}
}

void Arm7tdmi::th_hireg(uint32_t op)
{
	uint32_t rdi = (op & 7) | ((op >> 4) & 8);
	uint32_t rs  = (op >> 3) & 15;
	uint32_t b   = r[rs];
	switch ((op >> 8) & 3) {
	case 0: {   // ADD
		uint32_t res = r[rdi] + b;
		prefetch();
		if (rdi == 15) { branch_to(res); return; }
		r[rdi] = res;
		return;
	}
	case 1:     // CMP
		op_sub(r[rdi], b, true, true);
		prefetch();
		return;
	case 2:     // MOV
		prefetch();
		if (rdi == 15) { branch_to(b); return; }
		r[rdi] = b;
		return;
	default:    // BX
		prefetch();
		if (b & 1) { cpsr |= FLAG_T; b &= ~1u; }
		else cpsr &= ~FLAG_T;
		branch_to(b);
		return;
	}
}

void Arm7tdmi::th_ldr_pc(uint32_t op)
{
	uint32_t rdi  = (op >> 8) & 7;
	uint32_t addr = (r[15] & ~3u) + (op & 0xFF) * 4;
	prefetch();
	uint32_t v = rd(addr, 4, NonSeq);
	idle();
	r[rdi] = v;
}

void Arm7tdmi::th_ldst_reg(uint32_t op)
{
	uint32_t rdi  = op & 7;
	uint32_t addr = r[(op >> 3) & 7] + r[(op >> 6) & 7];
	bool load = (op >> 11) & 1, byte = (op >> 10) & 1;
	prefetch();
	if (load) {
		uint32_t v = byte ? (rd(addr, 1, NonSeq) & 0xFF) : ror32(rd(addr, 4, NonSeq), (addr & 3) * 8);
		idle();
		r[rdi] = v;
	} else {
		if (byte) wr(addr, 1, r[rdi] & 0xFF, NonSeq);
		else      wr(addr, 4, r[rdi], NonSeq);
		next_fetch = NonSeq;
	}
}

void Arm7tdmi::th_ldst_sign(uint32_t op)
{
	uint32_t rdi  = op & 7;
	uint32_t addr = r[(op >> 3) & 7] + r[(op >> 6) & 7];
	prefetch();
	uint32_t v;
	switch ((op >> 10) & 3) {
	case 0: // STRH
		wr(addr, 2, r[rdi] & 0xFFFF, NonSeq);
		next_fetch = NonSeq;
		return;
	case 1: // LDSB
		v = (uint32_t)(int32_t)(int8_t)rd(addr, 1, NonSeq);
		break;
	case 2: // LDRH
		v = ror32(rd(addr, 2, NonSeq) & 0xFFFF, (addr & 1) * 8);
		break;
	default: // LDSH
		if (addr & 1) v = (uint32_t)(int32_t)(int8_t)(rd(addr, 2, NonSeq) >> 8);
		else          v = (uint32_t)(int32_t)(int16_t)rd(addr, 2, NonSeq);
		break;
	}
	idle();
	r[rdi] = v;
}

void Arm7tdmi::th_ldst_imm(uint32_t op)
{
	uint32_t rdi  = op & 7;
	bool byte = (op >> 12) & 1, load = (op >> 11) & 1;
	uint32_t off  = ((op >> 6) & 31) * (byte ? 1 : 4);
	uint32_t addr = r[(op >> 3) & 7] + off;
	prefetch();
	if (load) {
		uint32_t v = byte ? (rd(addr, 1, NonSeq) & 0xFF) : ror32(rd(addr, 4, NonSeq), (addr & 3) * 8);
		idle();
		r[rdi] = v;
	} else {
		if (byte) wr(addr, 1, r[rdi] & 0xFF, NonSeq);
		else      wr(addr, 4, r[rdi], NonSeq);
		next_fetch = NonSeq;
	}
}

void Arm7tdmi::th_ldst_half(uint32_t op)
{
	uint32_t rdi  = op & 7;
	uint32_t addr = r[(op >> 3) & 7] + ((op >> 6) & 31) * 2;
	prefetch();
	if (op & (1u << 11)) {
		uint32_t v = ror32(rd(addr, 2, NonSeq) & 0xFFFF, (addr & 1) * 8);
		idle();
		r[rdi] = v;
	} else {
		wr(addr, 2, r[rdi] & 0xFFFF, NonSeq);
		next_fetch = NonSeq;
	}
}

void Arm7tdmi::th_ldst_sp(uint32_t op)
{
	uint32_t rdi  = (op >> 8) & 7;
	uint32_t addr = r[13] + (op & 0xFF) * 4;
	prefetch();
	if (op & (1u << 11)) {
		uint32_t v = ror32(rd(addr, 4, NonSeq), (addr & 3) * 8);
		idle();
		r[rdi] = v;
	} else {
		wr(addr, 4, r[rdi], NonSeq);
		next_fetch = NonSeq;
	}
}

void Arm7tdmi::th_add_pc_sp(uint32_t op)
{
	uint32_t rdi = (op >> 8) & 7;
	uint32_t base = (op & (1u << 11)) ? r[13] : (r[15] & ~3u);
	uint32_t res = base + (op & 0xFF) * 4;
	prefetch();
	r[rdi] = res;
}

void Arm7tdmi::th_add_sp(uint32_t op)
{
	uint32_t off = (op & 0x7F) * 4;
	uint32_t res = (op & 0x80) ? r[13] - off : r[13] + off;
	prefetch();
	r[13] = res;
}

void Arm7tdmi::th_push_pop(uint32_t op)
{
	bool load = (op >> 11) & 1;
	uint32_t list = op & 0xFF;
	if (op & (1u << 8)) list |= load ? 0x8000 : 0x4000;
	if (load) block_transfer(13, list, true, false, true, true, false);
	else      block_transfer(13, list, false, true, false, true, false);
}

void Arm7tdmi::th_ldm_stm(uint32_t op)
{
	block_transfer((op >> 8) & 7, op & 0xFF, (op >> 11) & 1, false, true, true, false);
}

void Arm7tdmi::th_bcc(uint32_t op)
{
	if (!cond_passed((op >> 8) & 15)) {
		prefetch();
		return;
	}
	uint32_t target = r[15] + (uint32_t)((int32_t)(int8_t)(op & 0xFF) * 2);
	prefetch();
	branch_to(target);
}

void Arm7tdmi::th_swi(uint32_t)
{
	uint32_t lr = r[15] - 2;
	prefetch();
	exception(MODE_SVC, 0x08, lr, false);
}

void Arm7tdmi::th_b(uint32_t op)
{
	uint32_t off = (uint32_t)(((int32_t)(op << 21)) >> 20);
	uint32_t target = r[15] + off;
	prefetch();
	branch_to(target);
}

void Arm7tdmi::th_bl_prefix(uint32_t op)
{
	uint32_t off = (uint32_t)(((int32_t)(op << 21)) >> 9);
	r[14] = r[15] + off;
	prefetch();
}

void Arm7tdmi::th_bl_suffix(uint32_t op)
{
	uint32_t target = r[14] + ((op & 0x7FF) << 1);
	uint32_t lr = (r[15] - 2) | 1;
	prefetch();
	r[14] = lr;
	branch_to(target);
}

void Arm7tdmi::th_undefined(uint32_t)
{
	uint32_t lr = r[15] - 2;
	prefetch();
	idle();
	exception(MODE_UND, 0x04, lr, false);
}

// ---------------------------------------------------------------------------
// Decode tables
// ---------------------------------------------------------------------------

void Arm7tdmi::build_tables()
{
	for (uint32_t i = 0; i < 4096; i++) {
		uint32_t hi = i >> 4;      // bits 27-20
		uint32_t lo = i & 15;      // bits 7-4
		Handler h = &Arm7tdmi::arm_undefined;
		switch (hi >> 5) {
		case 0: // 000
			if (lo == 0x9) {
				if ((hi & 0xFC) == 0x00)      h = &Arm7tdmi::arm_mul;
				else if ((hi & 0xF8) == 0x08) h = &Arm7tdmi::arm_mull;
				else if ((hi & 0xFB) == 0x10) h = &Arm7tdmi::arm_swp;
				else                          h = &Arm7tdmi::arm_undefined;
			} else if ((lo & 0x9) == 0x9) {
				h = &Arm7tdmi::arm_halfword;
			} else if (hi == 0x12 && lo == 0x1) {
				h = &Arm7tdmi::arm_bx;
			} else if ((hi & 0xFB) == 0x10 && lo == 0) {
				h = &Arm7tdmi::arm_mrs;
			} else if ((hi & 0xFB) == 0x12 && lo == 0) {
				h = &Arm7tdmi::arm_msr;
			} else {
				h = &Arm7tdmi::arm_data_proc;
			}
			break;
		case 1: // 001
			if ((hi & 0xFB) == 0x32) h = &Arm7tdmi::arm_msr;
			else                     h = &Arm7tdmi::arm_data_proc;
			break;
		case 2: // 010
			h = &Arm7tdmi::arm_single;
			break;
		case 3: // 011
			h = (lo & 1) ? &Arm7tdmi::arm_undefined : &Arm7tdmi::arm_single;
			break;
		case 4: // 100
			h = &Arm7tdmi::arm_block;
			break;
		case 5: // 101
			h = &Arm7tdmi::arm_branch;
			break;
		case 6: // 110: coprocessor data transfer (no coprocessor)
			h = &Arm7tdmi::arm_undefined;
			break;
		default: // 111
			h = (hi & 0x10) ? &Arm7tdmi::arm_swi : &Arm7tdmi::arm_undefined;
			break;
		}
		arm_table[i] = h;
	}

	for (uint32_t i = 0; i < 1024; i++) {
		uint32_t op = i << 6;
		Handler h = &Arm7tdmi::th_undefined;
		if ((op & 0xF800) == 0x1800)      h = &Arm7tdmi::th_add_sub;
		else if ((op & 0xE000) == 0x0000) h = &Arm7tdmi::th_shift_imm;
		else if ((op & 0xE000) == 0x2000) h = &Arm7tdmi::th_imm8;
		else if ((op & 0xFC00) == 0x4000) h = &Arm7tdmi::th_alu;
		else if ((op & 0xFC00) == 0x4400) h = &Arm7tdmi::th_hireg;
		else if ((op & 0xF800) == 0x4800) h = &Arm7tdmi::th_ldr_pc;
		else if ((op & 0xF200) == 0x5000) h = &Arm7tdmi::th_ldst_reg;
		else if ((op & 0xF200) == 0x5200) h = &Arm7tdmi::th_ldst_sign;
		else if ((op & 0xE000) == 0x6000) h = &Arm7tdmi::th_ldst_imm;
		else if ((op & 0xF000) == 0x8000) h = &Arm7tdmi::th_ldst_half;
		else if ((op & 0xF000) == 0x9000) h = &Arm7tdmi::th_ldst_sp;
		else if ((op & 0xF000) == 0xA000) h = &Arm7tdmi::th_add_pc_sp;
		else if ((op & 0xFF00) == 0xB000) h = &Arm7tdmi::th_add_sp;
		else if ((op & 0xF600) == 0xB400) h = &Arm7tdmi::th_push_pop;
		else if ((op & 0xF000) == 0xC000) h = &Arm7tdmi::th_ldm_stm;
		else if ((op & 0xFF00) == 0xDF00) h = &Arm7tdmi::th_swi;
		// Bcc with condition 1110 branches always (SST results), like AL.
		else if ((op & 0xF000) == 0xD000) h = &Arm7tdmi::th_bcc;
		else if ((op & 0xF800) == 0xE000) h = &Arm7tdmi::th_b;
		else if ((op & 0xF800) == 0xF000) h = &Arm7tdmi::th_bl_prefix;
		else if ((op & 0xF800) == 0xF800) h = &Arm7tdmi::th_bl_suffix;
		thumb_table[i] = h;
	}
	tables_built = true;
}
