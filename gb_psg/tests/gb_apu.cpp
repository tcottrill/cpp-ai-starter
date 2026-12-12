// Scratch proof build: GbApu mixing over shared/gb_psg (see gb_apu.h).
#include "gb_apu.h"

#include <algorithm>
#include <cmath>

GbApu::GbApu()
{
	audio_buffer.reserve(4096);
	set_sample_ratio(SAMPLE_RATE, CLOCK);
	reset();
}

void GbApu::reset()
{
	psg.model = cgb_hw ? GbPsg::Model::Cgb : GbPsg::Model::Dmg;
	psg.reset();
	sample_accum = 0.0;
	acc_l = acc_r = acc_t = 0.0;
	hpf_cap_l = hpf_cap_r = 0.0f;
	audio_buffer.clear();
}

void GbApu::set_sample_ratio(int samples, int clocks)
{
	if (samples <= 0 || clocks <= 0) return;
	const double next = (double)clocks / (double)samples;
	sample_accum = sample_accum * next / cycles_per_sample;
	cycles_per_sample = next;
	hpf_charge = (float)std::pow(0.999958, cycles_per_sample);
}

uint8_t GbApu::read_pcm(uint16_t addr)
{
	if (addr == 0xFF76) return (uint8_t)((psg.channel_output(2) << 4) | psg.channel_output(1));
	if (addr == 0xFF77) return (uint8_t)((psg.channel_output(4) << 4) | psg.channel_output(3));
	return 0xFF;
}

void GbApu::mix(float& left, float& right)
{
	left = right = 0.0f;
	const uint8_t nr51 = psg.nr51_value(), nr50 = psg.nr50_value();
	for (int c = 1; c <= 4; ++c) {
		if (!psg.dac_on(c)) continue;
		const float v = ((float)psg.channel_output(c) * 2.0f / 15.0f) - 1.0f;
		if (nr51 & (0x10 << (c - 1))) left  += v;
		if (nr51 & (0x01 << (c - 1))) right += v;
	}
	left  *= (float)(((nr50 >> 4) & 7) + 1) / 8.0f / 4.0f;
	right *= (float)((nr50 & 7) + 1) / 8.0f / 4.0f;
}

void GbApu::emit_sample(float left, float right)
{
	const bool any_dac = psg.dac_on(1) || psg.dac_on(2) || psg.dac_on(3) || psg.dac_on(4);
	float out_l = 0.0f, out_r = 0.0f;
	if (any_dac) {
		out_l = left - hpf_cap_l;
		hpf_cap_l = left - out_l * hpf_charge;
		out_r = right - hpf_cap_r;
		hpf_cap_r = right - out_r * hpf_charge;
	}
	auto clamp = [](float f) -> int16_t {
		f = std::min(1.0f, std::max(-1.0f, f));
		return (int16_t)(f * 32760.0f);
	};
	audio_buffer.push_back(clamp(out_l));
	audio_buffer.push_back(clamp(out_r));
}

void GbApu::step(int t_states)
{
	int remaining = t_states;
	while (remaining > 0) {
		int to_sample = (int)std::ceil(cycles_per_sample - sample_accum);
		if (to_sample < 1) to_sample = 1;
		const int chunk = std::min(std::min(remaining, 16), to_sample);
		remaining -= chunk;
		psg.step(chunk);
		float l, r;
		mix(l, r);
		acc_l += (double)l * chunk;
		acc_r += (double)r * chunk;
		acc_t += chunk;
		sample_accum += chunk;
		if (sample_accum >= cycles_per_sample) {
			sample_accum -= cycles_per_sample;
			emit_sample((float)(acc_l / acc_t), (float)(acc_r / acc_t));
			acc_l = acc_r = acc_t = 0.0;
		}
	}
}
