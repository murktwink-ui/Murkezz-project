#pragma once
// Optional timer for the phases of one frame (one log_line every two seconds, only when switched on).
// Off: one single branch on entering and leaving a phase, no clock, no memory, no output.
// Switched on and off with -frame-timer or F12 (app/game_shell.cpp).
#include <cstddef>
#include <cstdint>

namespace sacred {

class FrameTimer {
public:
    enum class Phase : uint8_t { Collect, Ground, Shadows, Skinning, Actors, Effects, Present, Count };

    static bool enabled() { return enabled_; }
    static void enable(bool on);
    static const char* name(Phase p);
    // Once per frame after all phases have ended: prints the averages of the last two seconds.
    static void frame();

private:
    static bool enabled_;
};

// RAII guard for one phase. Nested phases are accounted exclusively: the time of a child is taken from its parent,
// so the sum over all phases is the time of the frame and no work is counted twice.
class FramePhase {
public:
    explicit FramePhase(FrameTimer::Phase phase) {
        if (FrameTimer::enabled()) enter(phase);
    }
    ~FramePhase() {
        if (active_) leave();
    }
    FramePhase(const FramePhase&) = delete;
    FramePhase& operator=(const FramePhase&) = delete;

private:
    void enter(FrameTimer::Phase phase);
    void leave();

    bool active_ = false;
};

}  // namespace sacred
