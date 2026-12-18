// Scratch proof build: GbApu with the same public interface as
// the Game Boy emulator's gameboy/gb_apu.h, its channels from gb_psg.
#ifndef _GB_APU_H_
#define _GB_APU_H_
#pragma once

#include <cstdint>
#include <vector>
#include "gb_psg.h"

class GbApu
{
public:
	GbApu();

	static constexpr int CLOCK       = 4194304;
	static constexpr int SAMPLE_RATE = 48000;

	void reset();
	void set_sample_ratio(int samples, int clocks);
	std::vector<int16_t> audio_buffer;
	void step(int t_states);
	void div_apu_tick() { psg.frame_sequencer_tick(); }
	uint8_t read(uint16_t addr) { return psg.read(addr & 0xFF); }
	bool cgb_hw = false;
	uint8_t read_pcm(uint16_t addr);
	void    write(uint16_t addr, uint8_t v) { psg.write(addr & 0xFF, v); }

private:
	GbPsg  psg;
	double cycles_per_sample = (double)CLOCK / SAMPLE_RATE;
	double sample_accum = 0.0;
	double acc_l = 0.0, acc_r = 0.0, acc_t = 0.0;
	float  hpf_charge = 0.996f;
	float  hpf_cap_l = 0.0f, hpf_cap_r = 0.0f;

	void mix(float& left, float& right);
	void emit_sample(float left, float right);
};

#endif
