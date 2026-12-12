// Hand-written checks of the GBA (Agb) model parts of gb_psg, which the Game
// Boy test ROMs cannot reach: two wave banks, 64-sample mode, forced 75%
// volume and the GBA read-back masks. The GB parts are checked by the Game
// Boy sound test ROMs through gb_apu.cpp here (see README.md).

#include "gb_psg.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); g_fail++; } } while (0)

int main()
{
	GbPsg p(GbPsg::Model::Agb);
	p.reset();

	// NR30 bank 0 selected for playing: the CPU writes bank 1.
	p.write(0x1A, 0x00);
	for (int i = 0; i < 16; i++) p.write(0x30 + i, 0x11);        // bank 1
	p.write(0x1A, 0x40);                                          // play bank 1
	for (int i = 0; i < 16; i++) p.write(0x30 + i, 0x22);        // bank 0
	CHECK(p.read(0x30) == 0x22);
	p.write(0x1A, 0x00);
	CHECK(p.read(0x30) == 0x11);

	// Play bank 1 (all 1s) at full volume: output 1.
	p.write(0x1A, 0xC0);           // DAC on, bank 1, 32 samples
	p.write(0x1C, 0x20);           // 100%
	p.write(0x1D, 0x00);
	p.write(0x1E, 0x87);           // trigger, freq 0x700
	p.step(4096);
	CHECK(p.channel_output(3) == 1);
	// While bank 1 plays, the CPU still sees bank 0.
	CHECK(p.read(0x35) == 0x22);

	// Forced 75%: 8 -> 6.
	p.write(0x1A, 0x00);
	for (int i = 0; i < 16; i++) p.write(0x30 + i, 0x88);        // bank 1
	p.write(0x1A, 0xC0);
	p.write(0x1C, 0x80);           // force 75%, volume code 0
	p.write(0x1E, 0x87);
	p.step(4096);
	CHECK(p.channel_output(3) == 6);

	// 64-sample mode plays bank 1 then bank 0.
	p.write(0x1A, 0x00);
	for (int i = 0; i < 16; i++) p.write(0x30 + i, 0x33);        // bank 1 = 3
	p.write(0x1A, 0x40);
	for (int i = 0; i < 16; i++) p.write(0x30 + i, 0x55);        // bank 0 = 5
	p.write(0x1A, 0xE0);           // DAC on, bank 1 first, 64 samples
	p.write(0x1C, 0x20);
	p.write(0x1D, 0x00);
	p.write(0x1E, 0x87);           // period (2048-0x700)*2 = 512 clocks
	bool saw3 = false, saw5 = false;
	for (int i = 0; i < 80; i++) {
		p.step(512);
		if (p.channel_output(3) == 3) saw3 = true;
		if (p.channel_output(3) == 5) saw5 = true;
	}
	CHECK(saw3 && saw5);

	// Read-back masks: write-only and unused bits read 0.
	p.write(0x11, 0xFF);
	CHECK(p.read(0x11) == 0xC0);
	CHECK(p.read(0x13) == 0x00);
	p.write(0x14, 0x47);
	CHECK(p.read(0x14) == 0x40);
	CHECK(p.read(0x1A) == 0xE0);
	CHECK((p.read(0x26) & 0x70) == 0);

	// Power-off clears the length counters (CGB/AGB rule) and NR50.
	p.write(0x26, 0x00);
	CHECK(p.read(0x24) == 0x00);
	p.write(0x24, 0x77);           // ignored while off
	CHECK(p.read(0x24) == 0x00);

	std::printf(g_fail ? "%d check(s) failed\n" : "gb_psg_tests: all passed\n", g_fail);
	return g_fail ? 1 : 0;
}
