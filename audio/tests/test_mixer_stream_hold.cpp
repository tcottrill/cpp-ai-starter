// Stream read past the end of its one-frame buffer, in the REAL mixer, driven
// through an in-memory output device (no audio hardware).
//
// A stream buffer is floor(rate / fps) samples. When rate % fps != 0 the mixer
// mixes one extra sample on some frames (N / N+1) so its output adds up to the
// device rate. On those frames the read runs one sample past the buffer. It
// must hold the last sample, not wrap to sample 0 of the same frame (a stale
// sample: an audible tick 20-40 times a second at 44100/40, 48000/41,
// 48000/57).
//
// Each case pushes one continuous ramp, split into frames, and checks that the
// output only ever steps by +1 (the ramp) or 0 (a held sample), that every
// frame starts on its own first sample, and that there is exactly one held
// sample per N+1 frame.
#include "mixer.h"
#include "audio_backend.h"
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)
namespace {
std::mutex mutex;
std::condition_variable changed;
std::vector<std::vector<int16_t>> history; // left channel of every submission
unsigned submissions=0;
class MemoryBackend final: public IAudioBackend {
    std::array<uint8_t,16384> pcm{};
    float volume=1;
public:
    bool Init(int rate,int fps) override { m_rate=rate; m_fps=fps; m_frames_per_update=rate/fps; return true; }
    void Shutdown() override {}
    uint8_t* GetNextBuffer() override { return pcm.data(); }
    void FlushStream() override {}
    bool Submit(uint8_t* data,uint32_t bytes) override {
        std::lock_guard<std::mutex> lock(mutex);
        const int16_t* s=reinterpret_cast<int16_t*>(data);
        std::vector<int16_t> left(bytes/4);
        for(size_t i=0;i<left.size();++i) left[i]=s[i*2];
        history.push_back(std::move(left));
        ++submissions; changed.notify_one(); return true;
    }
    void SetMasterVolume(float x) override { volume=x; }
    float GetMasterVolume() const override { return volume; }
    uint32_t OutputChannelCount() const override { return 2; }
    uint32_t OutputChannelMask() const override { return 3; }
    VoiceHandle* VoiceCreate(const WaveFormat&) override { return nullptr; }
    void VoiceDestroy(VoiceHandle*) override {}
    bool VoiceSubmit(VoiceHandle*,const uint8_t*,uint32_t,bool) override { return false; }
    bool VoiceStart(VoiceHandle*) override { return false; }
    void VoiceStop(VoiceHandle*) override {}
    void VoiceFlush(VoiceHandle*) override {}
    void VoiceExitLoop(VoiceHandle*) override {}
    void VoiceSetVolume(VoiceHandle*,float) override {}
    void VoiceSetFrequencyRatio(VoiceHandle*,float) override {}
    uint32_t VoiceBuffersQueued(VoiceHandle*) override { return 0; }
    uint32_t VoiceInputChannels(VoiceHandle*) override { return 1; }
    bool VoiceSetOutputMatrix(VoiceHandle*,uint32_t,uint32_t,const float*) override { return false; }
};
void wait_for(unsigned target) {
    std::unique_lock<std::mutex> lock(mutex);
    CHECK(changed.wait_for(lock,std::chrono::seconds(2),[&]{return submissions>=target;}));
}

// One second of a unity-rate stream at `rate` / `fps`.
void run_case(int rate,int fps) {
    { std::lock_guard<std::mutex> lock(mutex); history.clear(); submissions=0; }
    CHECK(mixer_init(rate,fps)); CHECK(mixer_get_output_rate()==rate);
    stream_start(1,1,16,fps,false);

    const int len=rate/fps;
    const int ramp_top=20000;
    std::vector<int16_t> frame(len);
    std::vector<int16_t> firsts;
    int counter=1;                       // never 0: silence would hide a dropped frame
    for(int f=0;f<fps;++f) {
        for(int j=0;j<len;++j) { frame[j]=(int16_t)counter; if(++counter>ramp_top) counter=1; }
        firsts.push_back(frame[0]);
        stream_update(1,frame.data());
        mixer_update();
        wait_for((unsigned)f+1);
    }

    std::lock_guard<std::mutex> lock(mutex);
    CHECK((int)history.size()==fps);
    int total=0, held=0, long_frames=0;
    for(int f=0;f<fps;++f) {
        const auto& out=history[f];
        CHECK((int)out.size()==len || (int)out.size()==len+1);
        if((int)out.size()==len+1) ++long_frames;
        CHECK(out[0]==firsts[f]);        // every frame starts on its own first sample
        for(size_t i=1;i<out.size();++i) {
            const int d=out[i]-out[i-1];
            if(d==0) ++held;
            else CHECK(d==1 || d==1-ramp_top);   // the ramp, or its wrap
        }
        total+=(int)out.size();
    }
    CHECK(total==rate);                  // one second of output, no drift
    CHECK(long_frames==rate%fps);
    CHECK(held==long_frames);            // one held sample per N+1 frame, nothing else
    std::printf("  %d Hz / %d fps: %d samples a frame, %d long frames, %d held samples\n",
        rate,fps,len,long_frames,held);

    stream_stop(1,1); mixer_end();
}
}
std::unique_ptr<IAudioBackend> create_audio_backend() { return std::make_unique<MemoryBackend>(); }
int main() {
    run_case(48000,60);   // divides: no long frames
    run_case(48000,40);   // divides
    run_case(44100,40);   // Battlezone at 44100: every other frame is long
    run_case(48000,41);
    run_case(48000,57);   // Moon Patrol
    run_case(44100,57);
    run_case(44100,38);   // Cinematronics
    std::puts("Mixer stream hold tests passed");
}
