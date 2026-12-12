// gb_psg: Game Boy sound channels. See gb_psg.h.

#include "gb_psg.h"

#include <cstring>

// Pulse duty patterns (1 = high).
static const uint8_t s_duty[4][8] = {
	{ 0, 0, 0, 0, 0, 0, 0, 1 },   // 12.5%
	{ 1, 0, 0, 0, 0, 0, 0, 1 },   // 25%
	{ 1, 0, 0, 0, 0, 1, 1, 1 },   // 50%
	{ 0, 1, 1, 1, 1, 1, 1, 0 }    // 75%
};

static const int s_noise_divisor[8] = { 8, 16, 32, 48, 64, 80, 96, 112 };

static inline int freq11(uint8_t reg3, uint8_t reg4) { return ((reg4 & 0x07) << 8) | reg3; }

// Enabling length (NRx4 bit 6) while the frame sequencer's next step will not
// clock length clocks it once at once; reaching 0 then disables the channel
// unless this same write triggers it.
template <class Ch>
static void extra_length_clock(Ch& ch, bool was_enabled, uint8_t v, bool skips)
{
	if (skips && !was_enabled && (v & 0x40) && ch.length > 0) {
		if (--ch.length == 0 && !(v & 0x80)) ch.enabled = false;
	}
}

void GbPsg::reset()
{
	ch1 = Pulse{};
	ch2 = Pulse{};
	ch3 = Wave{};
	ch4 = Noise{};
	nr50 = 0x77;
	nr51 = 0xF3;
	nr52 = 0xF1;
	fs_step = 0;
}

// ---------------------------------------------------------------------------
// Wave RAM layout
// ---------------------------------------------------------------------------

int GbPsg::wave_samples() const
{
	return (model == Model::Agb && (ch3.reg0 & 0x20)) ? 64 : 32;
}

int GbPsg::wave_byte(int pos) const
{
	if (model != Model::Agb) return pos >> 1;
	int bank = (ch3.reg0 >> 6) & 1;
	if ((ch3.reg0 & 0x20) && pos >= 32) bank ^= 1;
	return bank * 16 + ((pos & 31) >> 1);
}

int GbPsg::wave_cpu_index(int reg) const
{
	const int off = reg - 0x30;
	switch (model) {
	case Model::Agb:
		// The CPU sees the bank that NR30 does not select for playing.
		return (((ch3.reg0 >> 6) & 1) ^ 1) * 16 + off;
	case Model::Cgb:
		// The byte being played is reachable at any time, at any address.
		return ch3.enabled ? wave_byte(ch3.pos) : off;
	default:
		// Reachable only right after the channel read a sample; the access
		// then goes to the byte that was read.
		if (!ch3.enabled) return off;
		return ch3.since_read > WAVE_ACCESS_WINDOW ? -1 : wave_byte(ch3.pos);
	}
}

// ---------------------------------------------------------------------------
// Triggers
// ---------------------------------------------------------------------------

void GbPsg::trigger_ch1()
{
	if (dac_on(1)) ch1.enabled = true;
	if (ch1.length == 0) {
		ch1.length = 64;
		if ((ch1.reg4 & 0x40) && next_step_skips_length()) --ch1.length;
	}
	ch1.timer = (2048 - freq11(ch1.reg3, ch1.reg4)) * 4;
	ch1.volume = ch1.reg2 >> 4;
	const int env_p = ch1.reg2 & 0x07;
	ch1.env_timer = env_p ? env_p : 8;

	ch1.sweep_shadow = freq11(ch1.reg3, ch1.reg4);
	const int sp = (ch1.reg0 >> 4) & 0x07;
	const int ss = ch1.reg0 & 0x07;
	ch1.sweep_timer = sp ? sp : 8;
	ch1.sweep_enabled = (sp != 0) || (ss != 0);
	ch1.sweep_negate_used = false;
	if (ss != 0) {
		bool overflow = false;
		(void)sweep_calc(overflow);
		if (overflow) ch1.enabled = false;
	}
}

void GbPsg::trigger_ch2()
{
	if (dac_on(2)) ch2.enabled = true;
	if (ch2.length == 0) {
		ch2.length = 64;
		if ((ch2.reg4 & 0x40) && next_step_skips_length()) --ch2.length;
	}
	ch2.timer = (2048 - freq11(ch2.reg3, ch2.reg4)) * 4;
	ch2.volume = ch2.reg2 >> 4;
	const int env_p = ch2.reg2 & 0x07;
	ch2.env_timer = env_p ? env_p : 8;
}

void GbPsg::trigger_ch3()
{
	if (dac_on(3)) ch3.enabled = true;
	if (ch3.length == 0) {
		ch3.length = 256;
		if ((ch3.reg4 & 0x40) && next_step_skips_length()) --ch3.length;
	}
	ch3.timer = (2048 - freq11(ch3.reg3, ch3.reg4)) * 2 + WAVE_TRIGGER_DELAY;
	ch3.pos = 0;
	ch3.since_read = 1000;
}

void GbPsg::trigger_ch4()
{
	if (dac_on(4)) ch4.enabled = true;
	if (ch4.length == 0) {
		ch4.length = 64;
		if ((ch4.reg4 & 0x40) && next_step_skips_length()) --ch4.length;
	}
	ch4.timer = s_noise_divisor[ch4.reg3 & 0x07] << (ch4.reg3 >> 4);
	ch4.volume = ch4.reg2 >> 4;
	const int env_p = ch4.reg2 & 0x07;
	ch4.env_timer = env_p ? env_p : 8;
	ch4.lfsr = 0x7FFF;
}

int GbPsg::sweep_calc(bool& overflow)
{
	const int delta = ch1.sweep_shadow >> (ch1.reg0 & 0x07);
	const bool negate = (ch1.reg0 & 0x08) != 0;
	if (negate) ch1.sweep_negate_used = true;
	const int newf = negate ? ch1.sweep_shadow - delta : ch1.sweep_shadow + delta;
	overflow = newf > 2047;
	return newf;
}

// ---------------------------------------------------------------------------
// Frame sequencer
// ---------------------------------------------------------------------------

void GbPsg::frame_sequencer_tick()
{
	if (!powered()) return;
	if ((fs_step & 1) == 0) {            // length on steps 0, 2, 4, 6
		for (int c = 1; c <= 4; c++) length_tick(c);
	}
	if (fs_step == 2 || fs_step == 6) sweep_tick();
	if (fs_step == 7) {
		envelope_tick(1);
		envelope_tick(2);
		envelope_tick(4);
	}
	fs_step = (fs_step + 1) & 7;
}

void GbPsg::length_tick(int channel)
{
	auto tick = [](uint8_t reg4, int& length, bool& enabled) {
		if ((reg4 & 0x40) && length > 0 && --length == 0) enabled = false;
	};
	switch (channel) {
	case 1: tick(ch1.reg4, ch1.length, ch1.enabled); break;
	case 2: tick(ch2.reg4, ch2.length, ch2.enabled); break;
	case 3: tick(ch3.reg4, ch3.length, ch3.enabled); break;
	case 4: tick(ch4.reg4, ch4.length, ch4.enabled); break;
	}
}

void GbPsg::envelope_tick(int channel)
{
	auto tick = [](uint8_t reg2, int& env_timer, int& volume) {
		const int per = reg2 & 0x07;
		if (per == 0) return;
		if (--env_timer <= 0) {
			env_timer = per;
			const bool up = (reg2 & 0x08) != 0;
			if (up && volume < 15) ++volume;
			if (!up && volume > 0) --volume;
		}
	};
	if (channel == 1) tick(ch1.reg2, ch1.env_timer, ch1.volume);
	if (channel == 2) tick(ch2.reg2, ch2.env_timer, ch2.volume);
	if (channel == 4) tick(ch4.reg2, ch4.env_timer, ch4.volume);
}

void GbPsg::sweep_tick()
{
	if (!ch1.sweep_enabled) return;
	if (--ch1.sweep_timer > 0) return;

	const int sp = (ch1.reg0 >> 4) & 0x07;
	ch1.sweep_timer = sp ? sp : 8;
	if (sp == 0) return;

	bool overflow = false;
	const int newf = sweep_calc(overflow);
	if (overflow) { ch1.enabled = false; return; }
	if ((ch1.reg0 & 0x07) != 0) {
		ch1.sweep_shadow = newf;
		ch1.reg3 = (uint8_t)(newf & 0xFF);
		ch1.reg4 = (uint8_t)((ch1.reg4 & 0xF8) | ((newf >> 8) & 0x07));
		(void)sweep_calc(overflow);      // second overflow check
		if (overflow) ch1.enabled = false;
	}
}

// ---------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------

bool GbPsg::dac_on(int channel) const
{
	switch (channel) {
	case 1: return (ch1.reg2 & 0xF8) != 0;
	case 2: return (ch2.reg2 & 0xF8) != 0;
	case 3: return (ch3.reg0 & 0x80) != 0;
	case 4: return (ch4.reg2 & 0xF8) != 0;
	}
	return false;
}

int GbPsg::channel_output(int channel) const
{
	switch (channel) {
	case 1:
		if (!ch1.enabled) return 0;
		return s_duty[(ch1.reg1 >> 6) & 3][ch1.duty_pos] ? ch1.volume : 0;
	case 2:
		if (!ch2.enabled) return 0;
		return s_duty[(ch2.reg1 >> 6) & 3][ch2.duty_pos] ? ch2.volume : 0;
	case 3: {
		if (!ch3.enabled) return 0;
		const int sample = ch3.sample_buf;
		if (model == Model::Agb && (ch3.reg2 & 0x80)) return sample * 3 / 4;   // forced 75%
		switch ((ch3.reg2 >> 5) & 3) {   // 0 mute, 1 100%, 2 50%, 3 25%
		case 0:  return 0;
		case 1:  return sample;
		case 2:  return sample >> 1;
		default: return sample >> 2;
		}
	}
	case 4:
		if (!ch4.enabled) return 0;
		return ((~ch4.lfsr) & 1) ? ch4.volume : 0;
	}
	return 0;
}

// ---------------------------------------------------------------------------
// Timers
// ---------------------------------------------------------------------------

void GbPsg::step(int clocks)
{
	if (clocks <= 0 || !powered()) return;

	ch1.timer -= clocks;
	while (ch1.timer <= 0) {
		ch1.timer += (2048 - freq11(ch1.reg3, ch1.reg4)) * 4;
		ch1.duty_pos = (ch1.duty_pos + 1) & 7;
	}
	ch2.timer -= clocks;
	while (ch2.timer <= 0) {
		ch2.timer += (2048 - freq11(ch2.reg3, ch2.reg4)) * 4;
		ch2.duty_pos = (ch2.duty_pos + 1) & 7;
	}
	ch3.timer -= clocks;
	ch3.since_read += clocks;
	while (ch3.timer <= 0) {
		ch3.since_read = -ch3.timer;
		ch3.timer += (2048 - freq11(ch3.reg3, ch3.reg4)) * 2;
		ch3.pos = (ch3.pos + 1) % wave_samples();
		const uint8_t b = ch3.ram[wave_byte(ch3.pos)];
		ch3.sample_buf = (ch3.pos & 1) ? (b & 0x0F) : (b >> 4);
	}
	const int period = s_noise_divisor[ch4.reg3 & 0x07] << (ch4.reg3 >> 4);
	ch4.timer -= clocks;
	while (ch4.timer <= 0) {
		ch4.timer += period;
		const int x = (ch4.lfsr ^ (ch4.lfsr >> 1)) & 1;
		ch4.lfsr = (uint16_t)((ch4.lfsr >> 1) | (x << 14));
		if (ch4.reg3 & 0x08) ch4.lfsr = (uint16_t)((ch4.lfsr & ~0x40) | (x << 6));
	}
}

// ---------------------------------------------------------------------------
// Registers
// ---------------------------------------------------------------------------

uint8_t GbPsg::read(int reg) const
{
	if (reg >= 0x30 && reg <= 0x3F) {
		const int idx = wave_cpu_index(reg);
		return idx < 0 ? 0xFF : ch3.ram[idx];
	}
	const uint8_t status = (uint8_t)((ch1.enabled ? 1 : 0) | (ch2.enabled ? 2 : 0) |
	                                 (ch3.enabled ? 4 : 0) | (ch4.enabled ? 8 : 0));
	if (model == Model::Agb) {
		// GBATEK: write-only bits and unused bits read 0.
		switch (reg) {
		case 0x10: return ch1.reg0 & 0x7F;
		case 0x11: return ch1.reg1 & 0xC0;
		case 0x12: return ch1.reg2;
		case 0x14: return ch1.reg4 & 0x40;
		case 0x16: return ch2.reg1 & 0xC0;
		case 0x17: return ch2.reg2;
		case 0x19: return ch2.reg4 & 0x40;
		case 0x1A: return ch3.reg0 & 0xE0;
		case 0x1C: return ch3.reg2 & 0xE0;
		case 0x1E: return ch3.reg4 & 0x40;
		case 0x21: return ch4.reg2;
		case 0x22: return ch4.reg3;
		case 0x23: return ch4.reg4 & 0x40;
		case 0x24: return nr50;
		case 0x25: return nr51;
		case 0x26: return (uint8_t)((nr52 & 0x80) | status);
		default:   return 0;
		}
	}
	switch (reg) {
	case 0x10: return (uint8_t)(ch1.reg0 | 0x80);
	case 0x11: return (uint8_t)(ch1.reg1 | 0x3F);
	case 0x12: return ch1.reg2;
	case 0x14: return (uint8_t)(ch1.reg4 | 0xBF);
	case 0x16: return (uint8_t)(ch2.reg1 | 0x3F);
	case 0x17: return ch2.reg2;
	case 0x19: return (uint8_t)(ch2.reg4 | 0xBF);
	case 0x1A: return (uint8_t)(ch3.reg0 | 0x7F);
	case 0x1C: return (uint8_t)(ch3.reg2 | 0x9F);
	case 0x1E: return (uint8_t)(ch3.reg4 | 0xBF);
	case 0x21: return ch4.reg2;
	case 0x22: return ch4.reg3;
	case 0x23: return (uint8_t)(ch4.reg4 | 0xBF);
	case 0x24: return nr50;
	case 0x25: return nr51;
	case 0x26: return (uint8_t)((nr52 & 0x80) | 0x70 | status);
	default:   return 0xFF;
	}
}

void GbPsg::power_off()
{
	// Zero everything except wave RAM; the DMG also keeps the length counters.
	const int l1 = ch1.length, l2 = ch2.length, l3 = ch3.length, l4 = ch4.length;
	uint8_t wave_save[32];
	std::memcpy(wave_save, ch3.ram, sizeof wave_save);
	ch1 = Pulse{};
	ch2 = Pulse{};
	ch3 = Wave{};
	ch4 = Noise{};
	nr50 = nr51 = 0;
	if (!cgb_rules()) {
		ch1.length = l1; ch2.length = l2; ch3.length = l3; ch4.length = l4;
	}
	std::memcpy(ch3.ram, wave_save, sizeof wave_save);
}

void GbPsg::write(int reg, uint8_t v)
{
	if (reg == 0x26) {
		const bool was_on = powered();
		const bool on = (v & 0x80) != 0;
		nr52 = (uint8_t)((v & 0x80) | (nr52 & 0x7F));
		if (was_on && !on) power_off();
		else if (!was_on && on) fs_step = 0;   // the next tick is step 0
		return;
	}

	if (reg >= 0x30 && reg <= 0x3F) {   // wave RAM: writable even while off
		const int idx = wave_cpu_index(reg);
		if (idx >= 0) ch3.ram[idx] = v;
		return;
	}

	// Powered off: writes are ignored, except that the DMG still takes the
	// length counters (not the duty bits).
	if (!powered()) {
		if (cgb_rules()) return;
		switch (reg) {
		case 0x11: ch1.length = 64  - (v & 0x3F); break;
		case 0x16: ch2.length = 64  - (v & 0x3F); break;
		case 0x1B: ch3.length = 256 - v;          break;
		case 0x20: ch4.length = 64  - (v & 0x3F); break;
		}
		return;
	}

	switch (reg) {
	case 0x10:
		// Leaving negate mode after a negate calculation disables channel 1.
		if (ch1.sweep_negate_used && (ch1.reg0 & 0x08) && !(v & 0x08)) ch1.enabled = false;
		ch1.reg0 = v;
		break;
	case 0x11: ch1.reg1 = v; ch1.length = 64 - (v & 0x3F); break;
	case 0x12: ch1.reg2 = v; if ((v & 0xF8) == 0) ch1.enabled = false; break;
	case 0x13: ch1.reg3 = v; break;
	case 0x14:
		extra_length_clock(ch1, (ch1.reg4 & 0x40) != 0, v, next_step_skips_length());
		ch1.reg4 = v;
		if (v & 0x80) trigger_ch1();
		break;

	case 0x16: ch2.reg1 = v; ch2.length = 64 - (v & 0x3F); break;
	case 0x17: ch2.reg2 = v; if ((v & 0xF8) == 0) ch2.enabled = false; break;
	case 0x18: ch2.reg3 = v; break;
	case 0x19:
		extra_length_clock(ch2, (ch2.reg4 & 0x40) != 0, v, next_step_skips_length());
		ch2.reg4 = v;
		if (v & 0x80) trigger_ch2();
		break;

	case 0x1A: ch3.reg0 = v; if (!(v & 0x80)) ch3.enabled = false; break;
	case 0x1B: ch3.reg1 = v; ch3.length = 256 - v; break;
	case 0x1C: ch3.reg2 = v; break;
	case 0x1D: ch3.reg3 = v; break;
	case 0x1E:
		if ((v & 0x80) && ch3.enabled && model == Model::Dmg) corrupt_wave_ram_on_retrigger();
		extra_length_clock(ch3, (ch3.reg4 & 0x40) != 0, v, next_step_skips_length());
		ch3.reg4 = v;
		if (v & 0x80) trigger_ch3();
		break;

	case 0x20: ch4.reg1 = v; ch4.length = 64 - (v & 0x3F); break;
	case 0x21: ch4.reg2 = v; if ((v & 0xF8) == 0) ch4.enabled = false; break;
	case 0x22: ch4.reg3 = v; break;
	case 0x23:
		extra_length_clock(ch4, (ch4.reg4 & 0x40) != 0, v, next_step_skips_length());
		ch4.reg4 = v;
		if (v & 0x80) trigger_ch4();
		break;

	case 0x24: nr50 = v; break;
	case 0x25: nr51 = v; break;
	}
}

void GbPsg::corrupt_wave_ram_on_retrigger()
{
	// DMG: retriggering just as the channel reads a byte overwrites the start
	// of wave RAM with that byte (first 4) or its aligned 4-byte block.
	if (ch3.timer > WAVE_RETRIGGER_TIMER) return;
	const int idx = ((ch3.pos + 1) & 31) >> 1;
	if (idx < 4) {
		ch3.ram[0] = ch3.ram[idx];
	} else {
		for (int i = 0; i < 4; ++i) ch3.ram[i] = ch3.ram[(idx & ~3) + i];
	}
}
