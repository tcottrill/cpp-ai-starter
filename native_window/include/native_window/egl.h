#pragma once
#include "window.h"
namespace nw {
// depthBits/stencilBits/samples are minimum framebuffer requests; 0 = don't care.
// Depth in {0,16,24,32}, stencil in {0,8}, samples in {0,2,4,8,16}.
struct GlRequirements { int major = 3, minor = 3; bool coreProfile = true;
                        int depthBits = 0, stencilBits = 0, samples = 0; };
bool validGlRequirements(const GlRequirements&);
bool validSwapInterval(int interval); // 0 or 1
class EglBinding {
public:
    // Window/context outlive this binding. Owner thread only. Failures clean up.
    static std::unique_ptr<EglBinding> create(Window*, const GlRequirements&, Error&);
    ~EglBinding();
    EglBinding(const EglBinding&) = delete;
    EglBinding& operator=(const EglBinding&) = delete;
    bool makeCurrent(Error&);
    bool present(Error&); // resizes from observed framebuffer before swap
    // Applies to the current context's surface; create() leaves it at 1. Needs
    // the context current. 0 or 1, otherwise Invalid.
    bool setSwapInterval(int interval, Error&);
    void* getProcAddress(const char*) const;
private:
    struct Impl; std::unique_ptr<Impl> impl_;
    explicit EglBinding(std::unique_ptr<Impl>);
};
}
