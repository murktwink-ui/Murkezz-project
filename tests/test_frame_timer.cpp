// Switch of the optional frame phase timer: on, off, one phase entered and left, one report window.
#include "check.h"

#include "core/frame_timer.h"

using namespace sacred;
using sacred::test::check;

SACRED_TEST(frame_timer_switch) {
    check(!FrameTimer::enabled(), "Bildphasen-Messung ist aus");
    FrameTimer::enable(true);
    check(FrameTimer::enabled(), "Bildphasen-Messung lässt sich einschalten");
    {
        FramePhase phase(FrameTimer::Phase::Ground);
    }
    {
        FramePhase phase(FrameTimer::Phase::Skinning);
    }
    FrameTimer::frame();
    FrameTimer::enable(false);
    check(!FrameTimer::enabled(), "Bildphasen-Messung lässt sich ausschalten");
    FrameTimer::frame();
}
