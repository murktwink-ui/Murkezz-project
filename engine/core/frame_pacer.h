#pragma once
// Frame pacing with a high-resolution clock: caps the frame rate when vertical sync is off so a fast machine
// renders at a steady cadence instead of hundreds of uneven frames per second.
#include <cstdint>

namespace sacred {

// Pure wait plan from the current time and the due time of the next frame.
struct FrameWait {
    uint32_t sleep_ms = 0;
    bool spin = false;
};
FrameWait frame_wait(double now, double due);

class FramePacer {
public:
    FramePacer();
    ~FramePacer();
    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;

    // 1 ms timer resolution on Windows (the default tick is about 15.6 ms, which would coarsen short sleeps).
    void request_fine_timers();

    // Waits out the rest of a frame at limit frames per second. VSync or limit <= 0 disables the wait and lets go of
    // the timer resolution again, which Windows counts per request and system-wide before Windows 10 1809.
    // Returns true when it waited.
    bool wait(int limit, bool vsync);

    // Whether the fine timer resolution is asked for right now. Tracked on every platform, so a test can see it.
    bool wants_fine_timers() const { return fine_; }

private:
    void hold_fine_timers(bool on);

    double next_ = 0;  // wall clock of the next frame, seconds
    bool fine_ = false;
};

}  // namespace sacred
