// Runs the SingleStepTests ARM7TDMI suite (github.com/SingleStepTests/ARM7TDMI,
// MIT) against the arm946e core, for the ARMv4T subset. Reads the binary
// .json.bin files directly. There is no ARMv5 suite; the ARMv5TE parts are
// checked by arm946e_tests.cpp.
//
// Usage: sst_runner [-v N] [-q] [-d] [files or a folder...]
//   default folder: ../../arm7tdmi/tests/data/v1 (the arm7tdmi module's copy;
//                   fetch it with arm7tdmi/tests/fetch_sst.ps1)
//   -v N  print the first N failures of each file in full (default 2)
//   -q    one line per file only
//   -d    also print the first N tests of each file that ARMv5 changes
//
// Per test: load the initial state, run one step(), compare every register of
// every bank, CPSR, the five SPSRs, the pipeline, the next fetch type and the
// bus transactions in order (kind, size, address, data, N/S, code, lock).
//
// The suite records an ARM7TDMI. Where ARMv5 defines a different result, a
// failing test is counted as "v5" (see v5_differs) and not as a failure; the
// README lists the classes. After a flag-setting multiply ARMv5 leaves C
// unchanged, so there the expected C is taken from the initial state and the
// test is still compared in full.

#include "../arm946e.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

struct State {
	uint32_t R[16], fiq[7], svc[2], abt[2], irq[2], und[2], cpsr, spsr[5], pipe[2], access;
};

struct Trans {
	uint32_t kind, size, addr, data, cycle, access;
};

struct Test {
	State init, fin;
	std::vector<Trans> trans;
	uint32_t opcode, base;
};

static uint32_t u32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static size_t load_state(const uint8_t* p, State& s)
{
	uint32_t sz = u32(p);
	const uint8_t* v = p + 8;
	uint32_t w[40];
	for (int i = 0; i < 40; i++) w[i] = u32(v + 4 * i);
	memcpy(s.R, w, 16 * 4);
	memcpy(s.fiq, w + 16, 7 * 4);
	memcpy(s.svc, w + 23, 2 * 4);
	memcpy(s.abt, w + 25, 2 * 4);
	memcpy(s.irq, w + 27, 2 * 4);
	memcpy(s.und, w + 29, 2 * 4);
	s.cpsr = w[31];
	memcpy(s.spsr, w + 32, 5 * 4);
	s.pipe[0] = w[37];
	s.pipe[1] = w[38];
	s.access = w[39];
	return sz;
}

static bool load_file(const fs::path& path, std::vector<Test>& tests)
{
	std::ifstream f(path, std::ios::binary);
	if (!f) return false;
	std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	if (buf.size() < 8 || u32(&buf[0]) != 0xD33DBAE0u) return false;
	uint32_t n = u32(&buf[4]);
	size_t p = 8;
	tests.resize(n);
	for (uint32_t i = 0; i < n; i++) {
		Test& t = tests[i];
		uint32_t full = u32(&buf[p]);
		size_t q = p + 4;
		q += load_state(&buf[q], t.init);
		q += load_state(&buf[q], t.fin);
		uint32_t tsz = u32(&buf[q]);
		uint32_t cnt = u32(&buf[q + 8]);
		t.trans.resize(cnt);
		for (uint32_t k = 0; k < cnt; k++) {
			const uint8_t* e = &buf[q + 12 + 24 * k];
			t.trans[k] = { u32(e), u32(e + 4), u32(e + 8), u32(e + 12), u32(e + 16), u32(e + 20) };
		}
		q += tsz;
		t.opcode = u32(&buf[q + 8]);
		t.base   = u32(&buf[q + 12]);
		p += full;
	}
	return true;
}

// ---- Test bus ----

struct TestBus {
	const Test* t = nullptr;
	std::vector<Trans> seen;
	std::vector<bool> used;
};

static uint32_t bus_read(void* u, uint32_t addr, int size, uint32_t access)
{
	TestBus* b = (TestBus*)u;
	uint32_t v;
	uint32_t kind = (access & Arm946e::Code) ? 0 : 1;
	if (kind == 0) {
		v = (addr == b->t->base) ? b->t->opcode : addr;
		if (size == 2) v &= 0xFFFF;
	} else {
		v = 0;
		for (size_t i = 0; i < b->t->trans.size(); i++) {
			const Trans& e = b->t->trans[i];
			if (!b->used[i] && e.kind == 1 && e.addr == addr) { v = e.data; b->used[i] = true; break; }
		}
	}
	b->seen.push_back({ kind, (uint32_t)size, addr, v, 0, access });
	return v;
}

static void bus_write(void* u, uint32_t addr, int size, uint32_t value, uint32_t access)
{
	TestBus* b = (TestBus*)u;
	b->seen.push_back({ 2, (uint32_t)size, addr, value, 0, access });
}

static void bus_idle(void*) {}

// ---- State load / compare ----

static void set_state(Arm946e& cpu, const State& s)
{
	cpu.cpsr = s.cpsr;   // set first: set_bank uses the current mode
	for (int i = 0; i < 8; i++) cpu.r[i] = s.R[i];
	cpu.r[15] = s.R[15];
	for (int i = 8; i < 15; i++) cpu.set_bank(Arm946e::BANK_USR, i, s.R[i]);
	for (int i = 0; i < 7; i++) cpu.set_bank(Arm946e::BANK_FIQ, 8 + i, s.fiq[i]);
	const uint32_t* b2[4] = { s.svc, s.abt, s.irq, s.und };
	const Arm946e::Bank bk[4] = { Arm946e::BANK_SVC, Arm946e::BANK_ABT, Arm946e::BANK_IRQ, Arm946e::BANK_UND };
	for (int k = 0; k < 4; k++) {
		cpu.set_bank(bk[k], 13, b2[k][0]);
		cpu.set_bank(bk[k], 14, b2[k][1]);
	}
	for (int i = 0; i < 5; i++) cpu.spsr[Arm946e::BANK_FIQ + i] = s.spsr[i];
	cpu.pipe[0] = s.pipe[0];
	cpu.pipe[1] = s.pipe[1];
	cpu.next_fetch = s.access & 1;
}

static void get_state(const Arm946e& cpu, State& s)
{
	for (int i = 0; i < 8; i++) s.R[i] = cpu.r[i];
	s.R[15] = cpu.r[15];
	for (int i = 8; i < 15; i++) s.R[i] = cpu.get_bank(Arm946e::BANK_USR, i);
	for (int i = 0; i < 7; i++) s.fiq[i] = cpu.get_bank(Arm946e::BANK_FIQ, 8 + i);
	uint32_t* b2[4] = { s.svc, s.abt, s.irq, s.und };
	const Arm946e::Bank bk[4] = { Arm946e::BANK_SVC, Arm946e::BANK_ABT, Arm946e::BANK_IRQ, Arm946e::BANK_UND };
	for (int k = 0; k < 4; k++) {
		b2[k][0] = cpu.get_bank(bk[k], 13);
		b2[k][1] = cpu.get_bank(bk[k], 14);
	}
	s.cpsr = cpu.cpsr;
	for (int i = 0; i < 5; i++) s.spsr[i] = cpu.spsr[Arm946e::BANK_FIQ + i];
	s.pipe[0] = cpu.pipe[0];
	s.pipe[1] = cpu.pipe[1];
	s.access = cpu.next_fetch;
}

static const uint32_t ACCESS_MASK = Arm946e::Seq | Arm946e::Code | Arm946e::Lock;

static void diff_state(const State& want, const State& got, std::string& out)
{
	char line[160];
	auto cmp = [&](const char* name, uint32_t w, uint32_t g) {
		if (w != g) { snprintf(line, sizeof line, "    %-8s want %08X got %08X\n", name, w, g); out += line; }
	};
	char nm[16];
	for (int i = 0; i < 16; i++) { snprintf(nm, sizeof nm, "R%d", i); cmp(nm, want.R[i], got.R[i]); }
	for (int i = 0; i < 7; i++)  { snprintf(nm, sizeof nm, "fiq.R%d", 8 + i); cmp(nm, want.fiq[i], got.fiq[i]); }
	const char* bn[4] = { "svc", "abt", "irq", "und" };
	const uint32_t* wb[4] = { want.svc, want.abt, want.irq, want.und };
	const uint32_t* gb[4] = { got.svc, got.abt, got.irq, got.und };
	for (int k = 0; k < 4; k++)
		for (int i = 0; i < 2; i++) { snprintf(nm, sizeof nm, "%s.R%d", bn[k], 13 + i); cmp(nm, wb[k][i], gb[k][i]); }
	cmp("CPSR", want.cpsr, got.cpsr);
	const char* sn[5] = { "SPSR_fiq", "SPSR_svc", "SPSR_abt", "SPSR_irq", "SPSR_und" };
	for (int i = 0; i < 5; i++) cmp(sn[i], want.spsr[i], got.spsr[i]);
	cmp("pipe0", want.pipe[0], got.pipe[0]);
	cmp("pipe1", want.pipe[1], got.pipe[1]);
	cmp("nextS", want.access & 1, got.access & 1);
}

static bool same_trans(const Trans& a, const Trans& b)
{
	if (a.kind != b.kind || a.size != b.size || a.addr != b.addr) return false;
	if ((a.access & ACCESS_MASK) != (b.access & ACCESS_MASK)) return false;
	if (a.kind != 1 && a.data != b.data) return false;   // reads return the expected data by construction
	return true;
}

static std::string trans_str(const Trans& t)
{
	static const char* kinds[3] = { "fetch", "read ", "write" };
	char s[128];
	snprintf(s, sizeof s, "%s %d %08X = %08X %s%s%s", t.kind < 3 ? kinds[t.kind] : "?", t.size, t.addr, t.data,
	         (t.access & 1) ? "S" : "N", (t.access & 2) ? " code" : "", (t.access & 8) ? " lock" : "");
	return s;
}

// Encodings the ARMv4 Architecture Reference Manual calls UNPREDICTABLE and
// whose SST results come from the generating emulator, not from hardware.
// Each class is listed in README.md. Returns a short reason, or nullptr.
static const char* excluded(const Test& t)
{
	uint32_t op = t.opcode;
	if (t.init.cpsr & 0x20) return nullptr;
	// LDM/STM with the S bit and write-back, where S selects the user bank
	// (an STM, or an LDM without r15): ARM ARM A4.1.21/A4.1.22.
	if ((op & 0x0E000000) == 0x08000000 && (op & (1u << 22)) && (op & (1u << 21))) {
		bool load = (op >> 20) & 1;
		if (!load || !(op & 0x8000)) return "LDM/STM user bank with write-back";
		// LDM ^ with r15 and write-back, base in the list.
		if (op & (1u << ((op >> 16) & 15))) return "LDM ^ with write-back, base in list";
	}
	return nullptr;
}

static uint32_t ror32(uint32_t v, uint32_t n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }

// First and last data reads the suite recorded (kind 1), or nullptr.
static const Trans* first_read(const Test& t)
{
	for (auto& e : t.trans) if (e.kind == 1) return &e;
	return nullptr;
}
static const Trans* last_read(const Test& t)
{
	const Trans* p = nullptr;
	for (auto& e : t.trans) if (e.kind == 1) p = &e;
	return p;
}

static bool flag_setting_multiply(const Test& t)
{
	uint32_t op = t.opcode;
	if (t.init.cpsr & 0x20) return (op & 0xFFC0) == 0x4340;                  // Thumb MUL
	if ((op >> 28) == 0xF) return false;
	if ((op & 0x0FC000F0) == 0x00000090) return (op >> 20) & 1;              // MUL/MLA
	if ((op & 0x0F8000F0) == 0x00800090) return (op >> 20) & 1;              // [SU]MULL/[SU]MLAL
	return false;
}

// Tests the suite records as an ARMv4T core does, where ARMv5TE (ARM ARM,
// ARM946E-S TRM, GBATEK) defines something else. Returns a short reason, or
// nullptr. Used only for tests that fail. Each class is listed in README.md.
static const char* v5_differs(const Test& t)
{
	uint32_t op = t.opcode;
	if (t.init.cpsr & 0x20) {
		op &= 0xFFFF;
		if ((op & 0xFF80) == 0x4780) return "Thumb BLX Rm";
		if ((op & 0xF800) == 0xE800) return "Thumb BLX suffix";
		if ((op & 0xFF00) == 0xBE00) return "Thumb BKPT";
		if ((op & 0xFF00) == 0xDE00) return "Thumb B<1110> is undefined";
		if ((op & 0xF600) == 0xB400 || (op & 0xF000) == 0xC000) {           // PUSH/POP, LDMIA/STMIA
			bool pushpop = (op & 0xF000) == 0xB000;
			uint32_t list = op & 0xFF;
			if (pushpop && (op & 0x100)) list |= 0x100;
			if (list == 0) return "empty register list";
			if (!pushpop && (list & (1u << ((op >> 8) & 7)))) return "LDM/STM base in list";
			if (pushpop && (op & 0x0900) == 0x0900) {                       // POP {..., pc}
				const Trans* e = last_read(t);
				if (e && !(e->data & 1)) return "POP pc interworks (even value: ARM)";
			}
		}
		// LDRH/LDSH from an odd address
		bool ldrh = (op & 0xF800) == 0x8800 || (op & 0xFA00) == 0x5A00;
		if (ldrh) {
			const Trans* e = first_read(t);
			if (e && (e->addr & 1)) return "LDRH/LDRSH odd address";
		}
		return nullptr;
	}

	if ((op >> 28) == 0xF) return "condition 1111 (v5 unconditional space)";
	uint32_t hi = (op >> 20) & 0xFF, lo = (op >> 4) & 0xF;
	if ((hi & 0xE0) == 0) {
		if ((hi & 0xF9) == 0x10 && ((lo & 9) == 8 || lo == 5)) return "v5TE DSP instruction";
		if (hi == 0x12 && (lo == 3 || lo == 7)) return "v5 BLX Rm / BKPT";
		if (hi == 0x16 && lo == 1) return "v5 CLZ";
		if ((lo & 9) == 9 && lo != 9) {
			bool load = (op >> 20) & 1;
			uint32_t sh = (op >> 5) & 3;
			if (!load && sh >= 2) return "v5TE LDRD/STRD";
			if (load && (sh == 1 || sh == 3)) {
				const Trans* e = first_read(t);
				if (e && (e->addr & 1)) return "LDRH/LDRSH odd address";
			}
		}
	}
	if ((op & 0x0C100000) == 0x04100000 && ((op >> 12) & 15) == 15 && !(op & (1u << 22))) {
		const Trans* e = first_read(t);   // LDR pc
		if (e && (ror32(e->data, (e->addr & 3) * 8) & 1)) return "LDR pc interworks";
	}
	if ((op & 0x0E000000) == 0x08000000) {
		uint32_t list = op & 0xFFFF;
		bool load = (op >> 20) & 1, wb = (op >> 21) & 1;
		if (list == 0) return "empty register list";
		if (wb && (list & (1u << ((op >> 16) & 15)))) return "LDM/STM base in list";
		// LDM pc interworks unless the S bit copies an SPSR (USR/SYS have none).
		uint32_t mode = t.init.cpsr & 0x1F;
		bool has_spsr = mode == 0x11 || mode == 0x12 || mode == 0x13 || mode == 0x17 || mode == 0x1B;
		if (load && (list & 0x8000) && !((op & (1u << 22)) && has_spsr)) {
			const Trans* e = last_read(t);
			if (e && (e->data & 1)) return "LDM pc interworks";
		}
	}
	if ((op & 0x0F000010) == 0x0E000010 && ((op >> 8) & 15) == 15) return "MCR/MRC p15";
	return nullptr;
}

// Returns true on pass; fills report on failure.
// l4: set CP15 control bit 15, which gives loads into PC the ARMv4 behaviour
// (no interworking); the "pc interworks" classes must then pass exactly.
static bool run_test(const Test& t, std::string& report, bool l4 = false)
{
	TestBus tb;
	tb.t = &t;
	tb.used.assign(t.trans.size(), false);
	Arm946e::Bus bus = { bus_read, bus_write, bus_idle, nullptr };
	// Low vectors, as on the ARM7TDMI the suite records.
	Arm946e cpu(bus, &tb, false);
	if (l4) cpu.cp15_write(1, 0, 0, cpu.cp15.control | Arm946e::CTRL_L4);
	set_state(cpu, t.init);
	cpu.step();

	State want = t.fin;
	if (flag_setting_multiply(t))   // v5: C unchanged
		want.cpsr = (want.cpsr & ~Arm946e::FLAG_C) | (t.init.cpsr & Arm946e::FLAG_C);

	State got;
	get_state(cpu, got);
	std::string d;
	diff_state(want, got, d);

	bool tr_ok = tb.seen.size() == t.trans.size();
	for (size_t i = 0; tr_ok && i < tb.seen.size(); i++) tr_ok = same_trans(t.trans[i], tb.seen[i]);

	if (d.empty() && tr_ok) return true;

	char head[160];
	snprintf(head, sizeof head, "  opcode %08X at %08X, CPSR %08X (%s)\n", t.opcode, t.base, t.init.cpsr,
	         (t.init.cpsr & 0x20) ? "Thumb" : "ARM");
	report = head;
	report += d;
	if (!tr_ok) {
		report += "    bus want:\n";
		for (auto& e : t.trans) report += "      " + trans_str(e) + "\n";
		report += "    bus got:\n";
		for (auto& e : tb.seen) report += "      " + trans_str(e) + "\n";
	}
	return false;
}

int main(int argc, char** argv)
{
	int verbose = 2;
	bool quiet = false, show_v5 = false;
	std::vector<fs::path> inputs;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-v") && i + 1 < argc) verbose = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-q")) quiet = true;
		else if (!strcmp(argv[i], "-d")) show_v5 = true;
		else inputs.push_back(argv[i]);
	}
	if (inputs.empty())
		inputs.push_back(fs::path(__FILE__).parent_path() / ".." / ".." / "arm7tdmi" / "tests" / "data" / "v1");

	std::vector<fs::path> files;
	for (auto& in : inputs) {
		if (fs::is_directory(in)) {
			for (auto& e : fs::directory_iterator(in))
				if (e.path().string().size() > 9 && e.path().string().substr(e.path().string().size() - 9) == ".json.bin")
					files.push_back(e.path());
		} else {
			files.push_back(in);
		}
	}
	std::sort(files.begin(), files.end());
	if (files.empty()) {
		printf("No test files. Run fetch_sst.ps1 (or fetch_sst.sh) first.\n");
		return 1;
	}

	uint64_t all_pass = 0, all_total = 0, all_skip = 0, all_v5 = 0;
	int files_ok = 0;
	std::vector<std::pair<std::string, uint64_t>> v5_classes;
	for (auto& path : files) {
		std::vector<Test> tests;
		if (!load_file(path, tests)) {
			printf("%-44s cannot read\n", path.filename().string().c_str());
			continue;
		}
		size_t pass = 0, skipped = 0, v5 = 0;
		int shown = 0, shown_v5 = 0;
		std::string out;
		for (auto& t : tests) {
			std::string rep;
			if (run_test(t, rep)) { pass++; continue; }
			if (excluded(t)) { skipped++; continue; }
			if (const char* why = v5_differs(t)) {
				if (strstr(why, "pc interworks")) {
					// Same test with ARMv4 load-to-PC behaviour: must match.
					std::string rep4;
					if (!run_test(t, rep4, true)) {
						if (!quiet && shown < verbose) { out += "  [with CTRL_L4]\n" + rep4; shown++; }
						continue;
					}
				}
				v5++;
				auto it = std::find_if(v5_classes.begin(), v5_classes.end(),
				                       [&](const std::pair<std::string, uint64_t>& p) { return p.first == why; });
				if (it == v5_classes.end()) v5_classes.push_back({ why, 1 });
				else it->second++;
				if (show_v5 && shown_v5 < verbose) { out += "  [v5: " + std::string(why) + "]\n" + rep; shown_v5++; }
				continue;
			}
			if (!quiet && shown < verbose) { out += rep; shown++; }
		}
		char skip[80] = "";
		if (skipped || v5) snprintf(skip, sizeof skip, "  (+%zu excluded, +%zu v5)", skipped, v5);
		bool ok = pass + skipped + v5 == tests.size();
		printf("%-44s %6zu / %6zu%s%s\n", path.filename().string().c_str(), pass, tests.size(), skip,
		       ok ? "" : "  FAIL");
		all_skip += skipped;
		all_v5 += v5;
		pass += skipped + v5;   // counts as passing the gate
		if (!out.empty()) printf("%s", out.c_str());
		all_pass += pass;
		all_total += tests.size();
		if (pass == tests.size()) files_ok++;
	}
	printf("\n%d / %zu files pass, %llu / %llu tests (%llu excluded as unpredictable, %llu where ARMv5 differs)\n",
	       files_ok, files.size(), (unsigned long long)all_pass, (unsigned long long)all_total,
	       (unsigned long long)all_skip, (unsigned long long)all_v5);
	for (auto& c : v5_classes) printf("  v5: %-44s %llu\n", c.first.c_str(), (unsigned long long)c.second);
	return files_ok == (int)files.size() ? 0 : 1;
}
