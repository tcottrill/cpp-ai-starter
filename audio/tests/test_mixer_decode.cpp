// OGG and MP3 loading in the REAL mixer (stb_vorbis and minimp3), no audio
// hardware. Decodes the files named on the command line and checks that:
//   - the loader recognizes each format and returns 16-bit PCM;
//   - the whole file is decoded: the last tenth of the buffer holds sound
//     (a stereo OGG used to stop at the halfway point);
//   - a WAV still loads, and garbage is refused.
// Usage: test_mixer_decode <file.ogg> <file.mp3>
#include "mixer.h"
#include "audio_backend.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)

extern unsigned char error_wav[10008];

// mixer.cpp needs a backend factory to link; this test never starts the mixer.
std::unique_ptr<IAudioBackend> create_audio_backend() { return nullptr; }

namespace {
std::vector<unsigned char> read_file(const char* path)
{
	std::ifstream in(path, std::ios::binary);
	return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
}

void check_decoded(const char* path, const char* kind)
{
	std::vector<unsigned char> bytes = read_file(path);
	if (bytes.empty()) { std::fprintf(stderr, "cannot read %s\n", path); std::exit(1); }

	SAMPLE sample;
	CHECK(WavLoadFileInternal(bytes.data(), static_cast<int>(bytes.size()), &sample) == 1);
	CHECK(sample.fx.format_tag == AAE_WAVE_FORMAT_PCM);
	CHECK(sample.fx.bits == 16);
	CHECK(sample.fx.channels == 1 || sample.fx.channels == 2);
	CHECK(sample.fx.rate >= 8000 && sample.fx.rate <= 192000);
	CHECK(sample.fx.block_align == sample.fx.channels * 2);
	CHECK(sample.sampleCount > 0);
	CHECK(sample.dataSize == sample.sampleCount * sizeof(int16_t));
	CHECK(sample.buffer == sample.data16.get());

	// Sound must reach the end of the buffer. Trailing digital silence of more
	// than a tenth of the file would mean the decode stopped early.
	const uint32_t tail = sample.sampleCount - sample.sampleCount / 10;
	bool tailHasSound = false;
	for (uint32_t i = tail; i < sample.sampleCount; ++i)
		if (sample.data16[i] != 0) { tailHasSound = true; break; }
	CHECK(tailHasSound);

	std::printf("%s ok: %u ch, %u Hz, %.2f s  (%s)\n", kind, sample.fx.channels, sample.fx.rate,
	            double(sample.sampleCount) / sample.fx.channels / sample.fx.rate, path);
}
}

int main(int argc, char** argv)
{
	if (argc != 3) {
		std::fprintf(stderr, "usage: test_mixer_decode <file.ogg> <file.mp3>\n");
		return 2;
	}
	check_decoded(argv[1], "OGG");
	check_decoded(argv[2], "MP3");

	SAMPLE wav;
	CHECK(WavLoadFileInternal(error_wav, sizeof(error_wav), &wav) == 1);

	unsigned char junk[64] = { 'n', 'o', 't', ' ', 'a', 'u', 'd', 'i', 'o' };
	SAMPLE none;
	CHECK(WavLoadFileInternal(junk, sizeof(junk), &none) == 0);

	std::printf("PASS\n");
	return 0;
}
