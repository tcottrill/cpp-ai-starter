// Stream frame queue in the REAL mixer, driven through an in-memory output
// device (no audio hardware). Checks the per-frame contract between
// stream_update and mixer_update:
//   - a catch-up burst (several stream_update + mixer_update pairs before the
//     audio thread wakes) mixes every frame once, in order - not the newest
//     frame repeated;
//   - several stream_update calls per mixer_update (uncapped mode services
//     audio at ~60 Hz) play the newest frame and drop the rest, no backlog;
//   - with no new frame the channel keeps its current buffer.
// Shared with another program's mixer_stream_tests; keep the two in step.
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
std::vector<int16_t> history; // first left sample of every submission
unsigned submissions=0;
class MemoryBackend final: public IAudioBackend {
    std::array<uint8_t,4096> pcm{};
    float volume=1;
public:
    bool Init(int,int fps) override { m_rate=48000; m_fps=fps; m_frames_per_update=48000/fps; return true; }
    void Shutdown() override {}
    uint8_t* GetNextBuffer() override { return pcm.data(); }
    void FlushStream() override {}
    bool Submit(uint8_t* data,uint32_t bytes) override {
        std::lock_guard<std::mutex> lock(mutex);
        if(bytes) history.push_back(reinterpret_cast<int16_t*>(data)[0]);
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
// Wait until `count` submissions beyond `before` have arrived; return the history.
std::vector<int16_t> wait_for(unsigned before, unsigned count) {
    std::unique_lock<std::mutex> lock(mutex);
    CHECK(changed.wait_for(lock,std::chrono::seconds(2),[&]{return submissions>=before+count;}));
    return history;
}
unsigned start() { std::lock_guard<std::mutex> lock(mutex); history.clear(); return submissions; }
void push(int16_t level) { std::vector<int16_t> frame(735,level); stream_update(1,frame.data()); }
}
std::unique_ptr<IAudioBackend> create_audio_backend() { return std::make_unique<MemoryBackend>(); }
int main() {
    CHECK(mixer_init(44100,60)); CHECK(mixer_get_output_rate()==48000);
    stream_start(1,1,16,60,false); stream_set_native_rate(1,44100);

    auto before=start();
    push(1000); mixer_update();
    auto h=wait_for(before,1); CHECK(h.size()==1 && h[0]==1000);

    // Catch-up burst: each frame plays once, in order.
    before=start();
    for(int16_t level:{100,200,300}) { push(level); mixer_update(); }
    h=wait_for(before,3);
    CHECK(h.size()==3 && h[0]==100 && h[1]==200 && h[2]==300);

    // Several frames per mixer_update: newest plays, the rest are dropped.
    before=start();
    for(int16_t level=400;level<=800;level+=100) push(level);
    mixer_update();
    wait_for(before,1);
    mixer_update();   // no new frame: the channel keeps its current buffer
    h=wait_for(before,2);
    CHECK(h.size()==2 && h[0]==800 && h[1]==800);

    stream_stop(1,1); mixer_end();
    std::puts("Mixer stream queue tests passed");
}
