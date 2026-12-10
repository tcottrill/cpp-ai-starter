// test_voice_mixer.cpp - pins VoiceMixer, the software voice path of the Linux
// backend (voice_mixer.h/.cpp). Build and run with build_voice_mixer.bat.
//
// What it guards:
//   * The soundbar path (docs/audio-soundbar-widening.md) is unchanged: mono
//     voices at unity pitch, with and without the HDMI widener, produce the
//     SAME samples as the pre-2026-12-06 mixer (a copy of it lives below).
//   * Unity step plays the source bit for bit.
//   * Stereo pan matrix gains at pan 0/128/255 (SetPan's equal-power law).
//   * Folding a 6-channel device matrix onto the stereo bus.
//   * Pitched loops wrap seamlessly; one-shots and exit-loop drain to
//     buffersQueued == 0.
//   * Cubic interpolation beats the old nearest-neighbor on a pitched sine.
#include "../voice_mixer.cpp"
#include "microtest.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../windows_audio_output.h"
#endif
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

static const uint32_t kRate = 48000;
static const double   kPi   = 3.14159265358979323846;

// ---------------------------------------------------------------------------
// The mixer as it was before the cubic/matrix change (nearest neighbor, no
// matrix), kept verbatim in behavior as the reference for "unchanged".
// ---------------------------------------------------------------------------
struct OldMixer {
	MonoStereoWidth width;
	uint32_t outCh = 2, outRate = kRate;
	float master = 1.0f;
	void configure(bool widen) { width.configure(widen && outCh == 2, outRate); }

	void mix(std::vector<SoftVoice*>& voices, int16_t* out, uint32_t frames)
	{
		const size_t samples = (size_t)frames * outCh;
		std::vector<int32_t> acc(samples, 0), mono(frames, 0);
		const bool widen = width.enabled();
		for (SoftVoice* v : voices) {
			if (!v->playing || v->data.empty()) continue;
			const uint32_t bps = v->bitsPerSample / 8;
			const size_t total = v->data.size() / ((size_t)bps * v->channels);
			const double step = ((double)v->sampleRate / (double)outRate) * (double)v->freqRatio;
			for (uint32_t f = 0; f < frames; ++f) {
				size_t idx = (size_t)v->position;
				if (idx >= total) {
					if (v->looping && !v->exitLoopReq) { v->position = 0.0; idx = 0; }
					else {
						v->playing = false; v->exitLoopReq = false; v->position = 0.0;
						if (v->buffersQueued) --v->buffersQueued;
						break;
					}
				}
				for (uint32_t c = 0; c < outCh; ++c) {
					const uint32_t src = (v->channels == 1) ? 0u : std::min(c, v->channels - 1);
					int32_t sample;
					const size_t si = idx * v->channels + src;
					if (v->bitsPerSample == 16) sample = reinterpret_cast<const int16_t*>(v->data.data())[si];
					else sample = ((int32_t)v->data[si] - 128) << 8;
					const int32_t contribution = (int32_t)(sample * v->gain);
					acc[(size_t)f * outCh + c] += contribution;
					if (widen && v->channels == 1 && c == 0) mono[f] += contribution;
				}
				v->position += step;
			}
		}
		if (widen) {
			for (uint32_t f = 0; f < frames; ++f) {
				int dl, dr;
				width.process(mono[f], dl, dr);
				acc[2 * f] += dl; acc[2 * f + 1] += dr;
			}
		}
		for (size_t i = 0; i < samples; ++i) {
			const int32_t s = (int32_t)(acc[i] * master);
			out[i] = (int16_t)std::clamp(s, -32768, 32767);
		}
	}
};

// ---------------------------------------------------------------------------
static void fill16(SoftVoice* v, const std::vector<int16_t>& pcm, uint32_t ch)
{
	v->channels = ch;
	v->sampleRate = kRate;
	v->bitsPerSample = 16;
	v->data.resize(pcm.size() * 2);
	std::memcpy(v->data.data(), pcm.data(), v->data.size());
	v->position = 0.0;
	v->buffersQueued = 1;
	v->playing = true;
}

static std::vector<int16_t> noise(size_t n, uint32_t seed)
{
	std::vector<int16_t> out(n);
	for (auto& s : out) { seed = seed * 1664525u + 1013904223u; s = (int16_t)(seed >> 16); }
	return out;
}

// The matrix SetPan (mixer.cpp) builds, destination-major.
static std::vector<float> setpan_matrix(uint32_t src, uint32_t dst, int pan)
{
	std::vector<float> m(src * dst, 0.0f);
	if (src == 1) { m[0] = 1.0f; if (dst >= 2) m[1] = 1.0f; }
	else {
		const float angle = (std::clamp(pan, 0, 255) / 255.0f) * ((float)kPi / 2.0f);
		m[src * 0 + 0] = std::cos(angle);
		m[src * 1 + 1] = std::sin(angle);
	}
	return m;
}

// ---------------------------------------------------------------------------
static void test_soundbar_path_matches_old_mixer_bit_for_bit()
{
	for (int widen = 0; widen <= 1; ++widen) {
		VoiceMixer mx;
		mx.Configure(2, kRate, widen != 0);
		mx.SetMasterVolume(0.64f);
		OldMixer old;
		old.configure(widen != 0);
		old.master = 0.64f;

		// Two mono voices (one looping, one with the SetPan mono matrix), one
		// stereo voice without a matrix, and an 8-bit mono voice.
		SoftVoice* a = mx.Create(); SoftVoice* b = mx.Create();
		SoftVoice* c = mx.Create(); SoftVoice* d = mx.Create();
		SoftVoice oa, ob, oc, od;
		const auto na = noise(3000, 1), nb = noise(1777, 2), nc = noise(2 * 2500, 3);
		fill16(a, na, 1); fill16(&oa, na, 1); a->looping = oa.looping = true;
		fill16(b, nb, 1); fill16(&ob, nb, 1);
		fill16(c, nc, 2); fill16(&oc, nc, 2);
		a->gain = oa.gain = 0.5f; b->gain = ob.gain = 0.8f; c->gain = oc.gain = 0.3f;
		{
			std::vector<uint8_t> u8(900);
			for (size_t i = 0; i < u8.size(); ++i) u8[i] = (uint8_t)(i * 37);
			for (SoftVoice* v : { d, &od }) {
				v->channels = 1; v->sampleRate = kRate; v->bitsPerSample = 8;
				v->data = u8; v->buffersQueued = 1; v->playing = true; v->gain = 0.9f;
			}
		}
		const auto pm = setpan_matrix(1, 2, 128);
		{ auto g = mx.LockVoices(); CHECK(VoiceMixer::SetStereoMatrix(*b, 1, 2, pm.data(), nullptr, 0)); }

		std::vector<SoftVoice*> olds{ &oa, &ob, &oc, &od };
		bool same = true;
		for (int block = 0; block < 20; ++block) {
			const uint32_t frames = 333 + block * 17;   // odd sizes, cross every end
			std::vector<int16_t> n1(frames * 2), o1(frames * 2);
			mx.MixInto(n1.data(), frames);
			old.mix(olds, o1.data(), frames);
			if (n1 != o1) same = false;
		}
		CHECK(same);
		CHECK_EQ(b->buffersQueued, 0u);
		CHECK_EQ(ob.buffersQueued, 0u);
	}
}

static void test_unity_step_is_bit_exact()
{
	VoiceMixer mx;
	mx.Configure(2, kRate);
	mx.SetMasterVolume(1.0f);
	SoftVoice* v = mx.Create();
	const auto pcm = noise(1000, 7);
	fill16(v, pcm, 1);
	std::vector<int16_t> out(1000 * 2);
	mx.MixInto(out.data(), 1000);
	bool exact = true;
	for (size_t i = 0; i < pcm.size(); ++i)
		if (out[2 * i] != pcm[i] || out[2 * i + 1] != pcm[i]) exact = false;
	CHECK(exact);
}

static void test_stereo_pan_gains()
{
	const int pans[3] = { 0, 128, 255 };
	for (int p : pans) {
		VoiceMixer mx;
		mx.Configure(2, kRate);
		mx.SetMasterVolume(1.0f);
		SoftVoice* v = mx.Create();
		fill16(v, std::vector<int16_t>(2 * 64, 10000), 2);
		const auto m = setpan_matrix(2, 2, p);
		{ auto g = mx.LockVoices(); CHECK(VoiceMixer::SetStereoMatrix(*v, 2, 2, m.data(), nullptr, 0)); }
		std::vector<int16_t> out(32 * 2);
		mx.MixInto(out.data(), 32);
		const float angle = (p / 255.0f) * ((float)kPi / 2.0f);
		CHECK_EQ(out[20], (int16_t)(int32_t)(10000.0f * std::cos(angle)));
		CHECK_EQ(out[21], (int16_t)(int32_t)(10000.0f * std::sin(angle)));
	}
	// Pan 0 is hard left, 255 hard right, 128 about -3 dB each side.
}

static void test_six_channel_matrix_fold()
{
	// 5.1 in ALSA's default interleave: FL FR RL RR FC LFE.
	const uint32_t bits[6] = { 0x1, 0x2, 0x10, 0x20, 0x4, 0x8 };
	SoftVoice v;
	v.channels = 2;
	// Destination-major: row D = device channel, columns = source L, R.
	const float m[12] = {
		0.9f, 0.0f,    // FL  <- L
		0.0f, 0.8f,    // FR  <- R
		0.5f, 0.0f,    // RL  <- L
		0.0f, 0.4f,    // RR  <- R
		0.2f, 0.2f,    // FC  <- both
		1.0f, 1.0f,    // LFE (dropped)
	};
	CHECK(VoiceMixer::SetStereoMatrix(v, 2, 6, m, bits, 6));
	const float k = 0.70710678f;
	auto approxEqual = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
	CHECK(approxEqual(v.outGain[0][0], 0.9f + 0.5f * k + 0.2f * k));   // L <- src L
	CHECK(approxEqual(v.outGain[0][1], 0.2f * k));                     // L <- src R (via center)
	CHECK(approxEqual(v.outGain[1][0], 0.2f * k));                     // R <- src L (via center)
	CHECK(approxEqual(v.outGain[1][1], 0.8f + 0.4f * k + 0.2f * k));   // R <- src R
	CHECK(v.hasMatrix);

	// Wrong source channel count: refused, voice untouched.
	SoftVoice w;
	w.channels = 1;
	CHECK(!VoiceMixer::SetStereoMatrix(w, 2, 6, m, bits, 6));
	CHECK(!w.hasMatrix);
}

static void test_float_mix_preserves_headroom()
{
	VoiceMixer mixer;
	mixer.Configure(2, kRate);
	mixer.SetMasterVolume(0.5f);
	fill16(mixer.Create(), { 30000, -30000 }, 2);
	fill16(mixer.Create(), { 28000, -28000 }, 2);
	float out[2]{};
	CHECK_EQ(mixer.MixIntoFloat(out, 1), 0.5f);
	CHECK_EQ(out[0], 58000.0f / 32768.0f);
	CHECK_EQ(out[1], -58000.0f / 32768.0f);
}

static void test_native_surround_voice_matrix()
{
	for (const uint32_t channels : { 6u, 8u }) {
		VoiceMixer mixer;
		mixer.Configure(channels, kRate);
		mixer.SetMasterVolume(1.0f);
		SoftVoice* voice = mixer.Create();
		fill16(voice, { 8000, -4000 }, 2);
		voice->looping = true;
		std::vector<int16_t> out(channels);
		mixer.MixInto(out.data(), 1);
		CHECK_EQ(out[0], 8000);
		CHECK_EQ(out[1], -4000);
		for (uint32_t d = 2; d < channels; ++d) CHECK_EQ(out[d], 0);

		// Isolate each speaker in turn, including LFE, rear and side rows.
		for (uint32_t d = 0; d < channels; ++d) {
			std::vector<float> gains(2 * channels);
			gains[2 * d] = 0.25f;
			gains[2 * d + 1] = 0.75f;
			{
				const auto guard = mixer.LockVoices();
				CHECK(VoiceMixer::SetOutputMatrix(*voice, 2, channels, gains.data()));
			}
			mixer.MixInto(out.data(), 1);
			for (uint32_t output = 0; output < channels; ++output)
				CHECK_EQ(out[output], output == d ? -1000 : 0);
		}
	}
}

static void test_pitched_loop_wraps_seamlessly()
{
	// One full sine period as a loop, played at half speed: the output must
	// stay on the sine across the loop point (wrapped neighbors), not kink.
	const int N = 64;
	std::vector<int16_t> pcm(N);
	for (int i = 0; i < N; ++i) pcm[i] = (int16_t)std::lround(16000.0 * std::sin(2 * kPi * i / N));
	VoiceMixer mx;
	mx.Configure(2, kRate);
	mx.SetMasterVolume(1.0f);
	SoftVoice* v = mx.Create();
	fill16(v, pcm, 1);
	v->looping = true;
	v->freqRatio = 0.5f;
	const uint32_t frames = N * 2 * 3;   // three loop passes
	std::vector<int16_t> out(frames * 2);
	mx.MixInto(out.data(), frames);
	double worst = 0.0;
	for (uint32_t f = 0; f < frames; ++f) {
		const double ideal = 16000.0 * std::sin(2 * kPi * (f * 0.5) / N);
		worst = std::max(worst, std::fabs(out[2 * f] - ideal));
	}
	CHECK(worst < 40.0);   // cubic on a 64-point sine: ~0.2% worst case
	CHECK(v->playing);
	CHECK_EQ(v->buffersQueued, 1u);
}

static void test_one_shot_and_exit_loop_drain()
{
	VoiceMixer mx;
	mx.Configure(2, kRate);
	mx.SetMasterVolume(1.0f);

	SoftVoice* s = mx.Create();
	fill16(s, std::vector<int16_t>(100, 5000), 1);
	std::vector<int16_t> out(256 * 2);
	mx.MixInto(out.data(), 256);
	CHECK(!s->playing);
	CHECK_EQ(s->buffersQueued, 0u);
	CHECK_EQ(out[2 * 99], 5000);
	CHECK_EQ(out[2 * 100], 0);   // nothing after the end

	SoftVoice* l = mx.Create();
	fill16(l, std::vector<int16_t>(100, 3000), 1);
	l->looping = true;
	mx.MixInto(out.data(), 150);          // into the second pass
	CHECK(l->playing);
	CHECK_EQ(l->buffersQueued, 1u);
	{ auto g = mx.LockVoices(); l->exitLoopReq = true; }
	mx.MixInto(out.data(), 256);          // finishes the pass, then stops
	CHECK(!l->playing);
	CHECK_EQ(l->buffersQueued, 0u);
	CHECK_EQ(out[2 * 49], 3000);          // the rest of the current pass played
	CHECK_EQ(out[2 * 50], 0);
}

static void test_cubic_beats_nearest_on_pitched_sine()
{
	// 1 kHz sine at 48 kHz played at ratio 0.73: compare both resamplers
	// against the ideal. The old nearest-neighbor error is the aliasing grit.
	const int N = 4800;
	std::vector<int16_t> pcm(N);
	for (int i = 0; i < N; ++i) pcm[i] = (int16_t)std::lround(12000.0 * std::sin(2 * kPi * 1000.0 * i / kRate));
	VoiceMixer mx; mx.Configure(2, kRate); mx.SetMasterVolume(1.0f);
	SoftVoice* v = mx.Create(); fill16(v, pcm, 1); v->freqRatio = 0.73f;
	OldMixer old; old.configure(false);
	SoftVoice ov; fill16(&ov, pcm, 1); ov.freqRatio = 0.73f;
	std::vector<SoftVoice*> olds{ &ov };
	const uint32_t frames = 4000;
	std::vector<int16_t> a(frames * 2), b(frames * 2);
	mx.MixInto(a.data(), frames);
	old.mix(olds, b.data(), frames);
	double eNew = 0, eOld = 0;
	for (uint32_t f = 4; f < frames; ++f) {
		const double ideal = 12000.0 * std::sin(2 * kPi * 1000.0 * (f * (double)0.73f) / kRate);
		eNew += (a[2 * f] - ideal) * (a[2 * f] - ideal);
		eOld += (b[2 * f] - ideal) * (b[2 * f] - ideal);
	}
	CHECK(eNew * 100.0 < eOld);   // at least 20 dB less error
}

#ifdef _WIN32
static void test_windows_output_modes()
{
	using namespace win_audio;
	for (const auto form : { DigitalAudioDisplayDevice, SPDIF }) {
		const EndpointInfo device{ "", form };
		CHECK(ResolveOutput(device, 0, -1, 0).mode == OutputMode::Soundbar);
		CHECK(ResolveOutput(device, 6, 0, 2).mode == OutputMode::Native);
		CHECK(ResolveOutput(device, 2, 0, 3).mode == OutputMode::Stereo);
	}
	CHECK(ResolveOutput({ "", Speakers }, 0, -1, 0).mode == OutputMode::Native);
	CHECK(ResolveOutput({ "", Speakers }, 0, 1, 1).mode == OutputMode::Soundbar);
	CHECK(ResolveOutput({ "", Headphones }, 0, -1, 0).headphones);
}

static void test_windows_surround_output()
{
	// Both common 5.1 masks plus 7.1. Seed a direct center and rear send to
	// catch a surround fill that overwrites positioned samples.
	for (const DWORD mask : { 0x3Fu, 0x60Fu, 0x63Fu }) {
		const unsigned channels = mask == 0x63F ? 8 : 6;
		win_audio::SurroundUpmix upmix;
		CHECK(upmix.Configure(mask, channels, kRate));
		const unsigned delay = kRate * 12 / 1000 + 1;
		std::vector<float> audio((delay + 1) * channels);
		audio[0] = 0.5f;
		audio[2] = 0.125f;
		audio[4] = 0.25f;
		upmix.Apply(audio.data(), 1);
		upmix.Apply(audio.data() + channels, delay);
		CHECK(audio[0] == 0.5f && audio[1] == 0.0f);
		CHECK(audio[2] == 0.375f);
		CHECK(audio[3] > 0.0f && audio[3] < 0.25f);
		CHECK(audio[4] == 0.25f && audio[5] == 0.0f);
		const float* delayed = audio.data() + delay * channels;
		for (unsigned d = 4; d < channels; d += 2)
			CHECK(delayed[d] == 0.375f && delayed[d + 1] == -0.125f);

		win_audio::StereoCaptureFold fold;
		fold.Configure(mask, channels);
		int16_t stereo[2];
		for (unsigned d = 0; d < channels; ++d) {
			float frame[8]{};
			frame[d] = 0.25f;
			fold.Apply(frame, stereo, 1);
			CHECK((stereo[0] > 0) == (d == 0 || d == 2 || d == 4 || d == 6));
			CHECK((stereo[1] > 0) == (d == 1 || d == 2 || d == 5 || d == 7));
		}
	}
}
#endif

static void run_all()
{
#ifdef _WIN32
	test_windows_output_modes();
	test_windows_surround_output();
#endif
	test_soundbar_path_matches_old_mixer_bit_for_bit();
	test_unity_step_is_bit_exact();
	test_stereo_pan_gains();
	test_six_channel_matrix_fold();
	test_float_mix_preserves_headroom();
	test_native_surround_voice_matrix();
	test_pitched_loop_wraps_seamlessly();
	test_one_shot_and_exit_loop_drain();
	test_cubic_beats_nearest_on_pitched_sine();
}

TEST_MAIN()
