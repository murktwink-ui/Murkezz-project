#include "core/frame_pacer.h"

#include "platform/os.h"  // <windows.h> first: mmsystem.h of the SDK v7.1A needs FAR and NEAR from it
#ifdef _WIN32
#include <mmsystem.h>
#endif

#include <algorithm>
#include <cmath>

#include "platform/clock.h"

namespace sacred {
namespace {

// Sleep leaves a small margin and spin out the rest: Sleep is not exact even with a 1 ms timer.
constexpr double kSpinLead = 0.0015;
constexpr double kMaxLimit = 240.0;
// Sleep cannot be interrupted: a long one would overshoot on a busy machine, so the wait goes in pieces and stops
// as soon as the spin below can take over.
constexpr uint32_t kSleepChunk = 50;

void fine_timers(bool on) {
#ifdef _WIN32
    if (on)
        timeBeginPeriod(1);  // winmm.dll, present on Windows XP
    else
        timeEndPeriod(1);
#else
    (void)on;
#endif
}

}  // namespace

FrameWait frame_wait(double now, double due) {
    const double left = due - now;
    if (left <= kSpinLead) return {0, left > 0};
    return {uint32_t((left - kSpinLead) * 1000.0), true};
}

FramePacer::FramePacer() : next_(now_seconds()) {}

FramePacer::~FramePacer() {
    hold_fine_timers(false);
}

void FramePacer::hold_fine_timers(bool on) {
    if (fine_ == on) return;  // winmm counts every request: the begin and the end have to pair up
    fine_timers(on);
    fine_ = on;
}

void FramePacer::request_fine_timers() {
    hold_fine_timers(true);
}

bool FramePacer::wait(int limit, bool vsync) {
    const double now = now_seconds();
    if (vsync || limit <= 0) {
        hold_fine_timers(false);  // no cap in use: do not hold the system-wide tick for nothing
        next_ = now;
        return false;
    }
    request_fine_timers();
    const double frame = 1.0 / (std::min)(double(limit), kMaxLimit);
    const double due = next_ + frame;
    // After a stall do not chase lost frames, start a fresh cadence instead.
    if (now > due + frame) {
        next_ = now;
        return false;
    }
    bool waited = false;
    for (FrameWait plan = frame_wait(now, due); plan.sleep_ms > 0; plan = frame_wait(now_seconds(), due)) {
        sleep_ms((std::min)(plan.sleep_ms, kSleepChunk));
        waited = true;
    }
    while (now_seconds() < due) {
        waited = true;  // the last milliseconds: read the clock, do not hand the thread back to Windows
    }
    next_ = due;
    return waited;
}

}  // namespace sacred
