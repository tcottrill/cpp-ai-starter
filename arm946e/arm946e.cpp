// arm946e: ARM946E-S (ARMv5TE) CPU core. See arm946e.h and README.md.
//
// The ARMv4T part is the arm7tdmi core's code (same pipeline model, same r15
// behaviour, same bus cycles). What ARMv5TE and the ARM946E-S change is
// marked "v5" below.
//
// MIT licence (see ../LICENSE).

#include "arm946e.h"

#include <cstring>

Arm946e::Handler Arm946e::arm_table[4096];
Arm946e::Handler Arm946e::thumb_table[1024];
bool             Arm946e::tables_built = false;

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

static inline uint32_t clz32(uint32_t v)
{
	if (v == 0) return 32;
	uint32_t n = 0;
	while (!(v & 0x80000000u)) { v <<= 1; n++; }
	return n;
}

// Internal cycles of a multiply by the multiplier's significant bytes (the
// ARM7TDMI rule; the ARM946E-S is faster, see README: Timing).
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

Arm946e::Arm946e(const Bus& b, void* u, bool hivecs_at_reset)
	: bus(b), user(u), hivecs_reset(hivecs_at_reset)
{
	if (!tables_built) build_tables();
	cp15.control = CTRL_FIXED | (hivecs_reset ? CTRL_HIVECS : 0);
	update_tcm();
}

void Arm946e::reset()
{
	for (auto& v : r) v = 0;
	for (auto& v : r8_12_usr) v = 0;
	for (auto& v : r8_12_fiq) v = 0;
	for (auto& b : r13_14) b[0] = b[1] = 0;
	for (auto& v : spsr) v = 0;
	cpsr = MODE_SVC | FLAG_I | FLAG_F;
	cp15 = Cp15();
	cp15.control = CTRL_FIXED | (hivecs_reset ? CTRL_HIVECS : 0);
	update_tcm();
	halted = false;
	r[15] = vector_base();
	refill();
}

Arm946e::Bank Arm946e::bank_of(uint32_t mode)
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

void Arm946e::set_mode(uint32_t mode)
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

void Arm946e::set_cpsr(uint32_t v)
{
	set_mode(v & 0x1F);
	cpsr = v;
}

uint32_t Arm946e::get_bank(Bank b, int reg) const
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

void Arm946e::set_bank(Bank b, int reg, uint32_t v)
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

bool Arm946e::spsr_valid() const
{
	return bank_of(cpsr) != BANK_USR;
}

// ---------------------------------------------------------------------------
// CP15 and the TCMs (v5: ARM946E-S)
// ---------------------------------------------------------------------------

// Region size field (bits 5-1): 512 << N bytes.
static inline uint64_t region_bytes(uint32_t reg)
{
	return 512ull << ((reg >> 1) & 31);
}

void Arm946e::update_tcm()
{
	// ITCM: base fixed at 0; addresses below its virtual size hit it.
	itcm_end = region_bytes(cp15.itcm_region);
	// DTCM: base aligned to its size.
	uint64_t dsize = region_bytes(cp15.dtcm_region);
	dtcm_mask = dsize >= (1ull << 32) ? 0 : ~(uint32_t)(dsize - 1);
	dtcm_base = cp15.dtcm_region & 0xFFFFF000u & dtcm_mask;
}

uint8_t* Arm946e::tcm_ptr(uint32_t addr, bool code, bool write)
{
	uint32_t c = cp15.control;
	// ITCM has priority over DTCM where they overlap. Load mode sends data
	// reads to the bus and keeps writes in the TCM.
	if ((c & CTRL_ITCM) && addr < itcm_end && (write || code || !(c & CTRL_ITCM_LD)))
		return &itcm[addr & (ITCM_BYTES - 1)];
	if (!code && (c & CTRL_DTCM) && (addr & dtcm_mask) == dtcm_base && (write || !(c & CTRL_DTCM_LD)))
		return &dtcm[addr & (DTCM_BYTES - 1)];
	return nullptr;
}

uint32_t Arm946e::rd(uint32_t addr, int size, uint32_t access)
{
	if (cp15.control & (CTRL_ITCM | CTRL_DTCM)) {
		if (uint8_t* p = tcm_ptr(addr & ~(uint32_t)(size - 1), (access & Code) != 0, false)) {
			bus.idle(user);
			uint32_t v = 0;
			memcpy(&v, p, size);   // little-endian host
			return v;
		}
	}
	return bus.read(user, addr, size, access);
}

void Arm946e::wr(uint32_t addr, int size, uint32_t v, uint32_t access)
{
	if (cp15.control & (CTRL_ITCM | CTRL_DTCM)) {
		if (uint8_t* p = tcm_ptr(addr & ~(uint32_t)(size - 1), false, true)) {
			bus.idle(user);
			memcpy(p, &v, size);
			return;
		}
	}
	bus.write(user, addr, size, v, access);
}

// Legacy access permissions (c5,c0,0/1) are the low two bits of each
// four-bit field of the extended ones.
static uint32_t perm_compact(uint32_t ext)
{
	uint32_t v = 0;
	for (int i = 0; i < 8; i++) v |= ((ext >> (4 * i)) & 3) << (2 * i);
	return v;
}

static uint32_t perm_expand(uint32_t leg)
{
	uint32_t v = 0;
	for (int i = 0; i < 8; i++) v |= ((leg >> (2 * i)) & 3) << (4 * i);
	return v;
}

uint32_t Arm946e::cp15_read(uint32_t crn, uint32_t crm, uint32_t op2) const
{
	switch (crn) {
	case 0:
		if (crm != 0) return 0;
		if (op2 == 1) return CACHE_TYPE;
		if (op2 == 2) return TCM_SIZE;
		return MAIN_ID;   // op2 0 and the unused ones
	case 1:
		return (crm == 0 && op2 == 0) ? cp15.control : 0;
	case 2:
		if (crm != 0) return 0;
		return op2 == 0 ? cp15.dcache_cfg : op2 == 1 ? cp15.icache_cfg : 0;
	case 3:
		return (crm == 0 && op2 == 0) ? cp15.wbuf_cfg : 0;
	case 5:
		if (crm != 0) return 0;
		switch (op2) {
		case 0: return perm_compact(cp15.dperm);
		case 1: return perm_compact(cp15.iperm);
		case 2: return cp15.dperm;
		case 3: return cp15.iperm;
		default: return 0;
		}
	case 6:
		return op2 == 0 ? cp15.region[crm & 7] : 0;
	case 9:
		if (crm == 0) return op2 == 0 ? cp15.dcache_lock : op2 == 1 ? cp15.icache_lock : 0;
		if (crm == 1) return op2 == 0 ? cp15.dtcm_region : op2 == 1 ? cp15.itcm_region : 0;
		return 0;
	case 13:
		return (op2 == 1 && (crm == 0 || crm == 1)) ? cp15.trace_pid : 0;
	default:
		return 0;
	}
}

void Arm946e::cp15_write(uint32_t crn, uint32_t crm, uint32_t op2, uint32_t v)
{
	switch (crn) {
	case 1:
		if (crm == 0 && op2 == 0) {
			cp15.control = (v & CTRL_WRITABLE) | CTRL_FIXED;
			update_tcm();
		}
		break;
	case 2:
		if (crm == 0 && op2 == 0) cp15.dcache_cfg = v & 0xFF;
		if (crm == 0 && op2 == 1) cp15.icache_cfg = v & 0xFF;
		break;
	case 3:
		if (crm == 0 && op2 == 0) cp15.wbuf_cfg = v & 0xFF;
		break;
	case 5:
		if (crm != 0) break;
		if (op2 == 0) cp15.dperm = perm_expand(v);
		if (op2 == 1) cp15.iperm = perm_expand(v);
		if (op2 == 2) cp15.dperm = v;
		if (op2 == 3) cp15.iperm = v;
		break;
	case 6:
		if (op2 == 0) cp15.region[crm & 7] = v;
		break;
	case 7:
		// Cache maintenance: no cache model. Wait for interrupt.
		if ((crm == 0 && op2 == 4) || (crm == 8 && op2 == 2)) halted = true;
		break;
	case 9:
		if (crm == 0 && op2 == 0) cp15.dcache_lock = v;
		if (crm == 0 && op2 == 1) cp15.icache_lock = v;
		if (crm == 1 && op2 == 0) { cp15.dtcm_region = v & 0xFFFFF03Eu; update_tcm(); }
		if (crm == 1 && op2 == 1) { cp15.itcm_region = v & 0xFFFFF03Eu; update_tcm(); }
		break;
	case 13:
		if (op2 == 1 && (crm == 0 || crm == 1)) cp15.trace_pid = v;
		break;
	default:
		break;
	}
}

// ---------------------------------------------------------------------------
// Pipeline
// ---------------------------------------------------------------------------

void Arm946e::prefetch()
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

void Arm946e::refill()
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

void Arm946e::flush_pipeline()
{
	refill();
}

void Arm946e::branch_to(uint32_t target)
{
	r[15] = (cpsr & FLAG_T) ? (target & ~1u) : target;
	refill();
}

// v5: a load into PC (LDR, LDM, POP) is an interworking branch: bit 0 of the
// value selects Thumb. CTRL_L4 turns that off (ARMv4 behaviour).
void Arm946e::load_pc(uint32_t v)
{
	if (!(cp15.control & CTRL_L4)) {
		if (v & 1) cpsr |= FLAG_T;
		else       cpsr &= ~FLAG_T;
	}
	branch_to(v);
}

void Arm946e::exception(uint32_t mode, uint32_t vector, uint32_t lr, bool mask_fiq)
{
	uint32_t old = cpsr;
	set_mode(mode);
	spsr[bank_of(mode)] = old;
	cpsr = (cpsr & ~FLAG_T) | FLAG_I | (mask_fiq ? FLAG_F : 0);
	r[14] = lr;
	branch_to(vector_base() + vector);
}

bool Arm946e::cond_passed(uint32_t cond) const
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
	default:  return true;    // 1110; 1111 is dispatched before this
	}
}

// ---------------------------------------------------------------------------
// Step
// ---------------------------------------------------------------------------

void Arm946e::step()
{
	if (halted) {
		if (!irq_line && !fiq_line) { bus.idle(user); return; }
		halted = false;
	}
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
		uint32_t cond = op >> 28;
		if (cond == 0xF) { arm_unconditional(op); return; }   // v5
		if (!cond_passed(cond)) {
			prefetch();
			return;
		}
		(this->*arm_table[((op >> 16) & 0xFF0) | ((op >> 4) & 0xF)])(op);
	}
}

// ---------------------------------------------------------------------------
// ALU helpers
// ---------------------------------------------------------------------------

uint32_t Arm946e::op_add(uint32_t a, uint32_t b, bool c, bool s)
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

uint32_t Arm946e::op_sub(uint32_t a, uint32_t b, bool c, bool s)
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

uint32_t Arm946e::shift_imm(uint32_t type, uint32_t v, uint32_t amount, bool& c)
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

uint32_t Arm946e::shift_reg(uint32_t type, uint32_t v, uint32_t amount, bool& c)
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

// v5: signed saturation to 32 bits; Q is sticky.
uint32_t Arm946e::sat_add(int64_t v)
{
	if (v > INT32_MAX) { cpsr |= FLAG_Q; return 0x7FFFFFFFu; }
	if (v < INT32_MIN) { cpsr |= FLAG_Q; return 0x80000000u; }
	return (uint32_t)(int32_t)v;
}

// ---------------------------------------------------------------------------
// ARM instructions
// ---------------------------------------------------------------------------

void Arm946e::arm_data_proc(uint32_t op)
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
			branch_to(res);   // data processing does not interwork, even on v5
			return;
		}
	} else if (write) {
		r[rdi] = res;
	}
}

void Arm946e::arm_mrs(uint32_t op)
{
	uint32_t v = (op & (1u << 22)) ? (spsr_valid() ? cur_spsr() : cpsr) : cpsr;
	uint32_t rdi = (op >> 12) & 15;
	prefetch();
	r[rdi] = (rdi == 15) ? v + 4 : v;
}

void Arm946e::arm_msr(uint32_t op)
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
		set_cpsr(((cpsr & ~mask) | (v & mask)) | 0x10);
	}
}

void Arm946e::arm_bx(uint32_t op)
{
	uint32_t target = r[op & 15];
	prefetch();
	if (target & 1) { cpsr |= FLAG_T; target &= ~1u; }
	else cpsr &= ~FLAG_T;
	branch_to(target);
}

// v5: BLX Rm. LR = the next instruction.
void Arm946e::arm_blx_reg(uint32_t op)
{
	uint32_t target = r[op & 15];
	uint32_t lr = r[15] - 4;
	prefetch();
	r[14] = lr;
	if (target & 1) { cpsr |= FLAG_T; target &= ~1u; }
	else cpsr &= ~FLAG_T;
	branch_to(target);
}

// v5: CLZ Rd, Rm.
void Arm946e::arm_clz(uint32_t op)
{
	uint32_t v = clz32(r[op & 15]);
	uint32_t rdi = (op >> 12) & 15;
	prefetch();
	if (rdi == 15) { branch_to(v); return; }
	r[rdi] = v;
}

// v5TE: QADD, QSUB, QDADD, QDSUB Rd, Rm, Rn.
void Arm946e::arm_qalu(uint32_t op)
{
	int64_t m = (int32_t)r[op & 15];
	int64_t n = (int32_t)r[(op >> 16) & 15];
	uint32_t rdi = (op >> 12) & 15;
	prefetch();
	if (op & (1u << 22)) n = (int32_t)sat_add(n * 2);   // QDADD/QDSUB: saturate 2*Rn first
	uint32_t res = (op & (1u << 21)) ? sat_add(m - n) : sat_add(m + n);
	if (rdi == 15) { branch_to(res); return; }
	r[rdi] = res;
}

// v5TE: SMLA<x><y>, SMLAW<y>, SMULW<y>, SMLAL<x><y>, SMUL<x><y>.
// Bits 22-21 pick the form, bit 5 (x) the half of Rm, bit 6 (y) the half of Rs.
void Arm946e::arm_dsp_mul(uint32_t op)
{
	uint32_t form = (op >> 21) & 3;
	uint32_t rdi  = (op >> 16) & 15;   // Rd, or RdHi
	uint32_t rni  = (op >> 12) & 15;   // Rn, or RdLo
	uint32_t rmv  = r[op & 15];
	uint32_t rsv  = r[(op >> 8) & 15];
	bool x = (op >> 5) & 1, y = (op >> 6) & 1;
	int32_t hs = (int16_t)(y ? rsv >> 16 : rsv);
	prefetch();

	uint32_t res;
	switch (form) {
	case 0: { // SMLAxy: Q on overflow of the accumulate
		int32_t hm = (int16_t)(x ? rmv >> 16 : rmv);
		int64_t sum = (int64_t)(hm * hs) + (int32_t)r[rni];
		res = (uint32_t)(int32_t)sum;
		if (sum != (int32_t)sum) cpsr |= FLAG_Q;
		break;
	}
	case 1: { // SMLAWy (x = 0) / SMULWy (x = 1): top 32 bits of the 48-bit product
		int32_t prod = (int32_t)(((int64_t)(int32_t)rmv * hs) >> 16);
		if (x) { res = (uint32_t)prod; break; }
		int64_t sum = (int64_t)prod + (int32_t)r[rni];
		res = (uint32_t)(int32_t)sum;
		if (sum != (int32_t)sum) cpsr |= FLAG_Q;
		break;
	}
	case 2: { // SMLALxy: 64-bit accumulate, no flags
		int32_t hm = (int16_t)(x ? rmv >> 16 : rmv);
		uint64_t acc = ((uint64_t)r[rdi] << 32) | r[rni];
		acc += (uint64_t)(int64_t)(hm * hs);
		idle();
		r[rni] = (uint32_t)acc;
		r[rdi] = (uint32_t)(acc >> 32);
		if (rdi == 15 || rni == 15) branch_to(r[15]);
		return;
	}
	default: { // SMULxy
		int32_t hm = (int16_t)(x ? rmv >> 16 : rmv);
		res = (uint32_t)(hm * hs);
		break;
	}
	}
	if (rdi == 15) { branch_to(res); return; }
	r[rdi] = res;
}

// v5: BKPT is a prefetch abort. LR = the instruction's address + 4.
void Arm946e::arm_bkpt(uint32_t)
{
	uint32_t lr = r[15] - 4;
	prefetch();
	exception(MODE_ABT, 0x0C, lr, false);
}

// v5: multiplies leave C (and V) alone.
void Arm946e::arm_mul(uint32_t op)
{
	bool     acc = (op >> 21) & 1;
	bool     s   = (op >> 20) & 1;
	uint32_t rdi = (op >> 16) & 15;
	uint32_t rn  = (op >> 12) & 15;
	prefetch();
	uint32_t rs  = r[(op >> 8) & 15];
	uint32_t rm  = r[op & 15];
	uint32_t res = rm * rs + (acc ? r[rn] : 0);
	int m = mul_cycles(rs, true) + (acc ? 1 : 0);
	for (int i = 0; i < m; i++) idle();
	if (s) set_nz(res);
	if (rdi == 15) { branch_to(res); return; }
	r[rdi] = res;
}

void Arm946e::arm_mull(uint32_t op)
{
	bool     sign = (op >> 22) & 1;
	bool     acc  = (op >> 21) & 1;
	bool     s    = (op >> 20) & 1;
	uint32_t hi   = (op >> 16) & 15;
	uint32_t lo   = (op >> 12) & 15;
	prefetch();
	uint32_t rs   = r[(op >> 8) & 15];
	uint32_t rm   = r[op & 15];
	uint64_t res;
	if (sign) res = (uint64_t)((int64_t)(int32_t)rm * (int64_t)(int32_t)rs);
	else      res = (uint64_t)rm * rs;
	if (acc) res += ((uint64_t)r[hi] << 32) | r[lo];
	int m = mul_cycles(rs, sign) + 1 + (acc ? 1 : 0);
	for (int i = 0; i < m; i++) idle();
	r[lo] = (uint32_t)res;
	r[hi] = (uint32_t)(res >> 32);
	if (s) cpsr = (cpsr & ~(FLAG_N | FLAG_Z)) | ((uint32_t)(res >> 32) & FLAG_N) | (res == 0 ? FLAG_Z : 0);
	if (hi == 15 || lo == 15) branch_to(r[15]);
}

void Arm946e::arm_swp(uint32_t op)
{
	bool     byte = (op >> 22) & 1;
	uint32_t rdi  = (op >> 12) & 15;
	uint32_t rmi  = op & 15;
	prefetch();
	uint32_t addr = r[(op >> 16) & 15];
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

// LDRH/STRH/LDRSB/LDRSH and (v5TE) LDRD/STRD.
void Arm946e::arm_halfword(uint32_t op)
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

	if (!load && sh >= 2) {
		// v5TE: LDRD (sh 2) / STRD (sh 3) of Rd and Rd+1 (Rd even).
		uint32_t r1 = rdi & ~1u, r2 = r1 + 1;
		if (sh == 2) {
			uint32_t v1 = rd(addr, 4, NonSeq);
			uint32_t v2 = rd(addr + 4, 4, Seq);
			if (writeback) r[rn] = moved;
			idle();
			r[r1] = v1;
			if (r2 == 15) { branch_to(v2); return; }
			r[r2] = v2;
		} else {
			wr(addr, 4, r[r1], NonSeq);
			wr(addr + 4, 4, r[r2], Seq);
			next_fetch = NonSeq;
			if (writeback) {
				if (rn == 15) { branch_to(moved + 4); return; }
				r[rn] = moved;
			}
		}
		return;
	}

	if (load) {
		uint32_t v;
		switch (sh) {
		case 1:  // LDRH (v5: an odd address reads the aligned halfword, not rotated)
			v = rd(addr, 2, NonSeq) & 0xFFFF;
			break;
		case 2:  // LDRSB
			v = (uint32_t)(int32_t)(int8_t)rd(addr, 1, NonSeq);
			break;
		default: // LDRSH (v5: the aligned halfword, sign-extended)
			v = (uint32_t)(int32_t)(int16_t)rd(addr, 2, NonSeq);
			break;
		}
		if (writeback) r[rn] = moved;
		idle();
		if (rdi == 15) { branch_to(v); return; }
		r[rdi] = v;
		if (writeback && rn == 15) branch_to(moved + 4);
	} else {
		uint32_t v = r[rdi] & 0xFFFF;
		wr(addr, 2, v, NonSeq);
		next_fetch = NonSeq;
		if (writeback) {
			if (rn == 15) { branch_to(moved + 4); return; }
			r[rn] = moved;
		}
	}
}

void Arm946e::arm_single(uint32_t op)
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
		if (rdi == 15) {
			if (byte) branch_to(v);
			else      load_pc(v);   // v5: LDR PC interworks
			return;
		}
		r[rdi] = v;
		if (writeback && rn == 15) branch_to(moved + 4);
	} else {
		uint32_t v = r[rdi];
		if (byte) wr(addr, 1, v & 0xFF, NonSeq);
		else      wr(addr, 4, v, NonSeq);
		next_fetch = NonSeq;
		if (writeback) {
			if (rn == 15) { branch_to(moved + 4); return; }
			r[rn] = moved;
		}
	}
}

// LDM/STM and the Thumb forms. v5 differences from the ARM7TDMI:
//  - an empty list transfers nothing (the base still moves by 0x40);
//  - STM with the base in the list always stores the old base;
//  - LDM with the base in the list and write-back writes back when the base
//    is the only register or not the last one; else the loaded value stays;
//  - a load of r15 interworks (bit 0 sets T), unless CTRL_L4.
void Arm946e::block_transfer(uint32_t rn, uint32_t list, bool load, bool pre, bool up,
                             bool writeback, bool user_bank)
{
	uint32_t base = r[rn];
	uint32_t bytes = list ? (uint32_t)popcount16(list) * 4 : 0x40;
	uint32_t addr, final_base;
	if (up) { addr = base + (pre ? 4 : 0);         final_base = base + bytes; }
	else    { addr = base - bytes + (pre ? 0 : 4); final_base = base - bytes; }

	prefetch();
	if (list == 0) {
		if (load) idle();
		else      next_fetch = NonSeq;
		if (writeback) {
			if (rn == 15) { branch_to(final_base); return; }
			r[rn] = final_base;
		}
		return;
	}

	bool usr = user_bank && !(load && (list & 0x8000));
	bool cur_is_usr_bank = bank_of(cpsr) == BANK_USR;

	uint32_t access = NonSeq;
	bool first = true;
	for (int i = 0; i < 16; i++) {
		if (!(list & (1u << i))) continue;
		bool other_bank = usr && i >= 8 && i <= 14 && !cur_is_usr_bank;
		if (load) {
			uint32_t v = rd(addr, 4, access);
			if (first && writeback) r[rn] = final_base;
			if (other_bank) set_bank(BANK_USR, i, v);
			else r[i] = v;
		} else {
			bool old_base = writeback && (uint32_t)i == rn && rn != 15;
			uint32_t v = other_bank ? get_bank(BANK_USR, i) : (old_base ? base : r[i]);
			wr(addr, 4, v, access);
			if (first && writeback) r[rn] = final_base;
		}
		first = false;
		access = Seq;
		addr += 4;
	}

	if (load) {
		if (writeback && (list & (1u << rn)) && rn != 15) {
			bool only = list == (1u << rn);
			bool last = (list >> rn) == 1;
			if (only || !last) r[rn] = final_base;
		}
		idle();
		if (list & 0x8000) {
			if (user_bank && spsr_valid()) {
				set_cpsr(cur_spsr());
				if (cpsr & FLAG_T) r[15] &= ~1u;
				refill();
			} else {
				load_pc(r[15]);
			}
			return;
		}
	} else {
		next_fetch = NonSeq;
	}
	if (writeback && rn == 15) branch_to(final_base);
}

void Arm946e::arm_block(uint32_t op)
{
	block_transfer((op >> 16) & 15, op & 0xFFFF, (op >> 20) & 1, (op >> 24) & 1,
	               (op >> 23) & 1, (op >> 21) & 1, (op >> 22) & 1);
}

void Arm946e::arm_branch(uint32_t op)
{
	uint32_t off = (uint32_t)(((int32_t)(op << 8)) >> 6);
	uint32_t target = r[15] + off;
	if (op & (1u << 24)) r[14] = r[15] - 4;
	prefetch();
	branch_to(target);
}

// MCR/MRC. Only CP15 exists, and only in privileged modes; anything else is
// the undefined-instruction trap. MRC to r15 sets N, Z, C, V.
void Arm946e::arm_coproc_reg(uint32_t op)
{
	uint32_t cp  = (op >> 8) & 15;
	uint32_t op1 = (op >> 21) & 7;
	if (cp != 15 || op1 != 0 || (cpsr & 0x1F) == MODE_USR) { arm_undefined(op); return; }
	uint32_t crn = (op >> 16) & 15, crm = op & 15, op2 = (op >> 5) & 7;
	uint32_t rdi = (op >> 12) & 15;
	if (op & (1u << 20)) {   // MRC
		prefetch();
		idle();
		uint32_t v = cp15_read(crn, crm, op2);
		if (rdi == 15) cpsr = (cpsr & 0x0FFFFFFFu) | (v & 0xF0000000u);
		else r[rdi] = v;
	} else {                 // MCR
		uint32_t v = r[rdi];
		prefetch();
		idle();
		cp15_write(crn, crm, op2, v);
		if (bus.cp15_written) bus.cp15_written(user, crn, crm, op2, v);
	}
}

void Arm946e::arm_swi(uint32_t)
{
	uint32_t lr = r[15] - 4;
	prefetch();
	exception(MODE_SVC, 0x08, lr, false);
}

void Arm946e::arm_undefined(uint32_t)
{
	uint32_t lr = r[15] - 4;
	prefetch();
	idle();
	exception(MODE_UND, 0x04, lr, false);
}

// v5: condition 1111. BLX <imm> and PLD; everything else (including the
// coprocessor "2" forms: there are no coprocessors besides CP15) is undefined.
void Arm946e::arm_unconditional(uint32_t op)
{
	if ((op & 0x0E000000) == 0x0A000000) {   // BLX imm: H is bit 24
		uint32_t off = (uint32_t)(((int32_t)(op << 8)) >> 6) | ((op >> 23) & 2);
		uint32_t target = r[15] + off;
		r[14] = r[15] - 4;
		prefetch();
		cpsr |= FLAG_T;
		branch_to(target);
		return;
	}
	if ((op & 0x0D70F000) == 0x0550F000) {   // PLD: a hint, no bus access
		prefetch();
		return;
	}
	arm_undefined(op);
}

// ---------------------------------------------------------------------------
// Thumb instructions
// ---------------------------------------------------------------------------

void Arm946e::th_shift_imm(uint32_t op)
{
	uint32_t rdi = op & 7;
	bool c = carry();
	uint32_t res = shift_imm((op >> 11) & 3, r[(op >> 3) & 7], (op >> 6) & 31, c);
	prefetch();
	r[rdi] = res;
	set_nz(res);
	set_c(c);
}

void Arm946e::th_add_sub(uint32_t op)
{
	uint32_t rdi = op & 7;
	uint32_t a   = r[(op >> 3) & 7];
	uint32_t b   = (op & (1u << 10)) ? ((op >> 6) & 7) : r[(op >> 6) & 7];
	prefetch();
	r[rdi] = (op & (1u << 9)) ? op_sub(a, b, true, true) : op_add(a, b, false, true);
}

void Arm946e::th_imm8(uint32_t op)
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

void Arm946e::th_alu(uint32_t op)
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
	case 0xD: {                                                                       // MUL (v5: C kept)
		res = a * b;
		prefetch();
		int m = mul_cycles(a, true);
		for (int i = 0; i < m; i++) idle();
		r[rdi] = res;
		set_nz(res);
		return;
	}
	case 0xE: res = a & ~b; prefetch(); r[rdi] = res; set_nz(res); return;            // BIC
	default:  res = ~b; prefetch(); r[rdi] = res; set_nz(res); return;                // MVN
	}
}

void Arm946e::th_hireg(uint32_t op)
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
	default: {  // BX, or (v5) BLX when bit 7 is set
		uint32_t lr = (r[15] - 2) | 1;
		prefetch();
		if (op & 0x80) r[14] = lr;
		if (b & 1) { cpsr |= FLAG_T; b &= ~1u; }
		else cpsr &= ~FLAG_T;
		branch_to(b);
		return;
	}
	}
}

void Arm946e::th_ldr_pc(uint32_t op)
{
	uint32_t rdi  = (op >> 8) & 7;
	uint32_t addr = (r[15] & ~3u) + (op & 0xFF) * 4;
	prefetch();
	uint32_t v = rd(addr, 4, NonSeq);
	idle();
	r[rdi] = v;
}

void Arm946e::th_ldst_reg(uint32_t op)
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

void Arm946e::th_ldst_sign(uint32_t op)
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
	case 2: // LDRH (v5: aligned, not rotated)
		v = rd(addr, 2, NonSeq) & 0xFFFF;
		break;
	default: // LDSH (v5: aligned halfword)
		v = (uint32_t)(int32_t)(int16_t)rd(addr, 2, NonSeq);
		break;
	}
	idle();
	r[rdi] = v;
}

void Arm946e::th_ldst_imm(uint32_t op)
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

void Arm946e::th_ldst_half(uint32_t op)
{
	uint32_t rdi  = op & 7;
	uint32_t addr = r[(op >> 3) & 7] + ((op >> 6) & 31) * 2;
	prefetch();
	if (op & (1u << 11)) {
		uint32_t v = rd(addr, 2, NonSeq) & 0xFFFF;   // v5: aligned, not rotated
		idle();
		r[rdi] = v;
	} else {
		wr(addr, 2, r[rdi] & 0xFFFF, NonSeq);
		next_fetch = NonSeq;
	}
}

void Arm946e::th_ldst_sp(uint32_t op)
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

void Arm946e::th_add_pc_sp(uint32_t op)
{
	uint32_t rdi = (op >> 8) & 7;
	uint32_t base = (op & (1u << 11)) ? r[13] : (r[15] & ~3u);
	uint32_t res = base + (op & 0xFF) * 4;
	prefetch();
	r[rdi] = res;
}

void Arm946e::th_add_sp(uint32_t op)
{
	uint32_t off = (op & 0x7F) * 4;
	uint32_t res = (op & 0x80) ? r[13] - off : r[13] + off;
	prefetch();
	r[13] = res;
}

void Arm946e::th_push_pop(uint32_t op)
{
	bool load = (op >> 11) & 1;
	uint32_t list = op & 0xFF;
	if (op & (1u << 8)) list |= load ? 0x8000 : 0x4000;
	if (load) block_transfer(13, list, true, false, true, true, false);
	else      block_transfer(13, list, false, true, false, true, false);
}

void Arm946e::th_ldm_stm(uint32_t op)
{
	block_transfer((op >> 8) & 7, op & 0xFF, (op >> 11) & 1, false, true, true, false);
}

void Arm946e::th_bcc(uint32_t op)
{
	if (!cond_passed((op >> 8) & 15)) {
		prefetch();
		return;
	}
	uint32_t target = r[15] + (uint32_t)((int32_t)(int8_t)(op & 0xFF) * 2);
	prefetch();
	branch_to(target);
}

void Arm946e::th_swi(uint32_t)
{
	uint32_t lr = r[15] - 2;
	prefetch();
	exception(MODE_SVC, 0x08, lr, false);
}

// v5: Thumb BKPT. LR = the instruction's address + 4.
void Arm946e::th_bkpt(uint32_t)
{
	uint32_t lr = r[15];
	prefetch();
	exception(MODE_ABT, 0x0C, lr, false);
}

void Arm946e::th_b(uint32_t op)
{
	uint32_t off = (uint32_t)(((int32_t)(op << 21)) >> 20);
	uint32_t target = r[15] + off;
	prefetch();
	branch_to(target);
}

void Arm946e::th_bl_prefix(uint32_t op)
{
	uint32_t off = (uint32_t)(((int32_t)(op << 21)) >> 9);
	r[14] = r[15] + off;
	prefetch();
}

void Arm946e::th_bl_suffix(uint32_t op)
{
	uint32_t target = r[14] + ((op & 0x7FF) << 1);
	uint32_t lr = (r[15] - 2) | 1;
	prefetch();
	r[14] = lr;
	branch_to(target);
}

// v5: the BLX suffix switches to ARM; the target is word-aligned. Bit 0 set
// is undefined.
void Arm946e::th_blx_suffix(uint32_t op)
{
	if (op & 1) { th_undefined(op); return; }
	uint32_t target = (r[14] + ((op & 0x7FF) << 1)) & ~3u;
	uint32_t lr = (r[15] - 2) | 1;
	prefetch();
	r[14] = lr;
	cpsr &= ~FLAG_T;
	branch_to(target);
}

void Arm946e::th_undefined(uint32_t)
{
	uint32_t lr = r[15] - 2;
	prefetch();
	idle();
	exception(MODE_UND, 0x04, lr, false);
}

// ---------------------------------------------------------------------------
// Decode tables
// ---------------------------------------------------------------------------

void Arm946e::build_tables()
{
	for (uint32_t i = 0; i < 4096; i++) {
		uint32_t hi = i >> 4;      // bits 27-20
		uint32_t lo = i & 15;      // bits 7-4
		Handler h = &Arm946e::arm_undefined;
		switch (hi >> 5) {
		case 0: // 000
			if (lo == 0x9) {
				if ((hi & 0xFC) == 0x00)      h = &Arm946e::arm_mul;
				else if ((hi & 0xF8) == 0x08) h = &Arm946e::arm_mull;
				else if ((hi & 0xFB) == 0x10) h = &Arm946e::arm_swp;
				else                          h = &Arm946e::arm_undefined;
			} else if ((lo & 0x9) == 0x9) {
				h = &Arm946e::arm_halfword;
			} else if ((hi & 0xF9) == 0x10 && (lo & 0x9) == 0x8) {
				h = &Arm946e::arm_dsp_mul;                         // v5TE
			} else if ((hi & 0xF9) == 0x10 && lo == 0x5) {
				h = &Arm946e::arm_qalu;                            // v5TE
			} else if (hi == 0x12 && lo == 0x1) {
				h = &Arm946e::arm_bx;
			} else if (hi == 0x12 && lo == 0x3) {
				h = &Arm946e::arm_blx_reg;                         // v5
			} else if (hi == 0x12 && lo == 0x7) {
				h = &Arm946e::arm_bkpt;                            // v5
			} else if (hi == 0x16 && lo == 0x1) {
				h = &Arm946e::arm_clz;                             // v5
			} else if ((hi & 0xFB) == 0x10 && lo == 0) {
				h = &Arm946e::arm_mrs;
			} else if ((hi & 0xFB) == 0x12 && lo == 0) {
				h = &Arm946e::arm_msr;
			} else {
				h = &Arm946e::arm_data_proc;
			}
			break;
		case 1: // 001
			if ((hi & 0xFB) == 0x32) h = &Arm946e::arm_msr;
			else                     h = &Arm946e::arm_data_proc;
			break;
		case 2: // 010
			h = &Arm946e::arm_single;
			break;
		case 3: // 011
			h = (lo & 1) ? &Arm946e::arm_undefined : &Arm946e::arm_single;
			break;
		case 4: // 100
			h = &Arm946e::arm_block;
			break;
		case 5: // 101
			h = &Arm946e::arm_branch;
			break;
		case 6: // 110: LDC/STC (no such coprocessor)
			h = &Arm946e::arm_undefined;
			break;
		default: // 111
			if (hi & 0x10)  h = &Arm946e::arm_swi;
			else if (lo & 1) h = &Arm946e::arm_coproc_reg;           // MCR/MRC
			else            h = &Arm946e::arm_undefined;             // CDP
			break;
		}
		arm_table[i] = h;
	}

	for (uint32_t i = 0; i < 1024; i++) {
		uint32_t op = i << 6;
		Handler h = &Arm946e::th_undefined;
		if ((op & 0xF800) == 0x1800)      h = &Arm946e::th_add_sub;
		else if ((op & 0xE000) == 0x0000) h = &Arm946e::th_shift_imm;
		else if ((op & 0xE000) == 0x2000) h = &Arm946e::th_imm8;
		else if ((op & 0xFC00) == 0x4000) h = &Arm946e::th_alu;
		else if ((op & 0xFC00) == 0x4400) h = &Arm946e::th_hireg;
		else if ((op & 0xF800) == 0x4800) h = &Arm946e::th_ldr_pc;
		else if ((op & 0xF200) == 0x5000) h = &Arm946e::th_ldst_reg;
		else if ((op & 0xF200) == 0x5200) h = &Arm946e::th_ldst_sign;
		else if ((op & 0xE000) == 0x6000) h = &Arm946e::th_ldst_imm;
		else if ((op & 0xF000) == 0x8000) h = &Arm946e::th_ldst_half;
		else if ((op & 0xF000) == 0x9000) h = &Arm946e::th_ldst_sp;
		else if ((op & 0xF000) == 0xA000) h = &Arm946e::th_add_pc_sp;
		else if ((op & 0xFF00) == 0xB000) h = &Arm946e::th_add_sp;
		else if ((op & 0xF600) == 0xB400) h = &Arm946e::th_push_pop;
		else if ((op & 0xFF00) == 0xBE00) h = &Arm946e::th_bkpt;           // v5
		else if ((op & 0xF000) == 0xC000) h = &Arm946e::th_ldm_stm;
		else if ((op & 0xFF00) == 0xDF00) h = &Arm946e::th_swi;
		else if ((op & 0xFF00) == 0xDE00) h = &Arm946e::th_undefined;      // v5: undefined
		else if ((op & 0xF000) == 0xD000) h = &Arm946e::th_bcc;
		else if ((op & 0xF800) == 0xE000) h = &Arm946e::th_b;
		else if ((op & 0xF800) == 0xE800) h = &Arm946e::th_blx_suffix;     // v5
		else if ((op & 0xF800) == 0xF000) h = &Arm946e::th_bl_prefix;
		else if ((op & 0xF800) == 0xF800) h = &Arm946e::th_bl_suffix;
		thumb_table[i] = h;
	}
	tables_built = true;
}
