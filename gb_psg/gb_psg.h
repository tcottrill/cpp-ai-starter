// gb_psg: the Game Boy's four sound channels (pulse with sweep, pulse, wave,
// noise) with their registers, frame sequencer and master switch, for the
// Game Boy, Game Boy Color and Game Boy Advance.
//
// Channel layer only. The module keeps no clock and makes no samples: the
// host advances it with step() in 4.194304 MHz clocks (GB single speed; the
// GBA's 16.78 MHz / 4), clocks the 512 Hz frame sequencer with
// frame_sequencer_tick() (GB: DIV-APU edge; GBA: every 32768 CPU cycles), and
// mixes channel_output() (digital levels 0-15) itself: NR50/NR51 and the DACs
// on the GB, SOUNDCNT_L/H and SOUNDBIAS on the GBA.
//
// Registers are addressed by their Game Boy number: 0x10-0x26 for NR10-NR52
// and 0x30-0x3F for wave RAM (the low byte of FF10-FF3F). The GBA host maps
// its 0x04000060-0x0400009F bytes to these.
//
// Model differences:
//   Dmg  wave RAM reachable while ch3 plays only as it reads a byte; retrigger
//        corrupts wave RAM; length counters survive power-off and can be
//        written while off.
//   Cgb  wave RAM byte being played always reachable; power-off clears length.
//   Agb  as Cgb, plus two 16-byte wave banks (NR30 bit 5 = 64-sample mode,
//        bit 6 = bank played; the CPU sees the other bank), NR32 bit 7 = 75%
//        volume, and GBA read-back masks (unused bits read 0).
//
// From the Sharp_LR35902 Game Boy core's gb_apu.cpp (same author), with GBA
// parts from GBATEK. MIT licence (see ..\LICENSE).

#ifndef GB_PSG_H
#define GB_PSG_H

#include <cstdint>

class GbPsg
{
public:
	enum class Model { Dmg, Cgb, Agb };

	static constexpr int CLOCK = 4194304;

	explicit GbPsg(Model m = Model::Dmg) : model(m) { reset(); }

	Model model;

	// Power-on state: NR50 0x77, NR51 0xF3, NR52 0xF1 (as after the GB boot ROM).
	void reset();

	// Advance the channel timers by `clocks` 4.194304 MHz clocks.
	void step(int clocks);

	// One 512 Hz frame sequencer step (ignored while powered off).
	void frame_sequencer_tick();

	// NR10-NR52 (0x10-0x26) and wave RAM (0x30-0x3F).
	uint8_t read(int reg) const;
	void    write(int reg, uint8_t v);

	// Channel 1-4: current digital output 0-15 (0 when the channel is off).
	int  channel_output(int channel) const;
	// Channel 1-4: its DAC is on (NRx2 bits 3-7, or NR30 bit 7).
	bool dac_on(int channel) const;
	bool powered() const { return (nr52 & 0x80) != 0; }
	uint8_t nr50_value() const { return nr50; }
	uint8_t nr51_value() const { return nr51; }

private:
	struct Pulse {
		uint8_t reg0 = 0, reg1 = 0, reg2 = 0, reg3 = 0, reg4 = 0;
		int  timer = 0, duty_pos = 0, length = 0, volume = 0, env_timer = 0;
		bool enabled = false;
		int  sweep_timer = 0, sweep_shadow = 0;
		bool sweep_enabled = false, sweep_negate_used = false;
	};
	struct Wave {
		uint8_t reg0 = 0, reg1 = 0, reg2 = 0, reg3 = 0, reg4 = 0;
		uint8_t ram[32] = {};      // GB uses bytes 0-15; the GBA's two banks
		int     timer = 0, pos = 0, length = 0;
		uint8_t sample_buf = 0;
		bool    enabled = false;
		int     since_read = 1000; // clocks since the last sample read
	};
	struct Noise {
		uint8_t reg1 = 0, reg2 = 0, reg3 = 0, reg4 = 0;
		int      timer = 0, length = 0, volume = 0, env_timer = 0;
		uint16_t lfsr = 0x7FFF;
		bool     enabled = false;
	};

	Pulse ch1, ch2;
	Wave  ch3;
	Noise ch4;
	uint8_t nr50 = 0, nr51 = 0, nr52 = 0;
	int     fs_step = 0;

	static constexpr int WAVE_ACCESS_WINDOW   = 1;
	static constexpr int WAVE_RETRIGGER_TIMER = 2;
	static constexpr int WAVE_TRIGGER_DELAY   = 6;

	bool next_step_skips_length() const { return (fs_step & 1) != 0; }
	bool cgb_rules() const { return model != Model::Dmg; }
	int  wave_samples() const;           // 32, or 64 in the GBA's two-bank mode
	int  wave_byte(int pos) const;       // ram[] index of sample `pos`
	int  wave_cpu_index(int reg) const;  // ram[] index a CPU access reaches, or -1

	void trigger_ch1();
	void trigger_ch2();
	void trigger_ch3();
	void trigger_ch4();
	int  sweep_calc(bool& overflow);
	void length_tick(int channel);
	void envelope_tick(int channel);
	void sweep_tick();
	void corrupt_wave_ram_on_retrigger();
	void power_off();
};

#endif
