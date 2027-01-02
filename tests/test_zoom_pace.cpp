// Smooth camera zoom and frame pacing without a window or game data.
#include <cmath>

#include "check.h"
#include "core/frame_pacer.h"
#include "game/zoom.h"
#include "platform/clock.h"
#include "ui/settings.h"

using namespace sacred;
using sacred::test::check;

SACRED_TEST(zoom_steps_and_bounds) {
    game::ZoomControl z(1.0, game::ZoomSmoothing::Stepwise);
    check(z.zoom() == 1.0 && z.target() == 1.0, "start scale");
    z.wheel(1);
    check(std::fabs(z.zoom() - game::ZoomControl::kWheelFactor) < 1e-9, "wheel step without smoothing is immediate");
    z.step(1);
    check(std::fabs(z.zoom() - game::ZoomControl::kWheelFactor * game::ZoomControl::kPageFactor) < 1e-9,
          "PageUp step");
    z.wheel(100);
    check(z.zoom() == game::ZoomControl::kMax, "upper bound");
    z.step(-100);
    check(z.zoom() == game::ZoomControl::kMin, "lower bound");
    z.reset();
    check(z.zoom() == 1.0, "Home returns to base");
    z.set(100.0);
    check(z.zoom() == game::ZoomControl::kMax, "script zoom is clamped");
}

SACRED_TEST(zoom_smooth_approach) {
    game::ZoomControl z(1.0, game::ZoomSmoothing::Smooth);
    z.wheel(2);
    const double target = z.target();
    check(target > 1.0 && z.zoom() == 1.0, "wheel sets the target without jumping");
    z.advance(0);
    check(z.zoom() == 1.0, "no elapsed time, no movement");
    double prev = z.zoom();
    bool monotonic = true;
    for (int i = 0; i < 6; ++i) {
        z.advance(1.0 / 60.0);
        monotonic = monotonic && z.zoom() > prev && z.zoom() < target;
        prev = z.zoom();
    }
    check(monotonic, "approach is monotonic and stays below the target");
    check(z.settling() && z.zoom() > 1.05, "glides during the first tenth of a second");
    for (int i = 0; i < 120; ++i) z.advance(1.0 / 60.0);
    check(!z.settling() && z.zoom() == target, "converges to the target");
    z.set(1.5);
    check(z.zoom() == 1.5 && z.target() == 1.5, "script step jumps immediately");
}

SACRED_TEST(zoom_base_tracks_resolution) {
    game::ZoomControl z(1.0, game::ZoomSmoothing::Smooth);
    z.set_base(2.0);
    check(z.zoom() == 2.0 && z.target() == 2.0, "follows default_zoom when the player did not zoom");
    z.wheel(2);
    const double target = z.target();
    z.set_base(1.0);
    check(z.target() == target, "keeps a manually chosen zoom");
    z.reset();
    check(z.target() == 1.0, "Home uses the new base");
}

SACRED_TEST(zoom_reset_syncs_target_and_current) {
    // The script step and a fresh session must leave no hidden distance between the target and the shown scale.
    game::ZoomControl z(1.0, game::ZoomSmoothing::Smooth);
    z.wheel(6);
    z.advance(1.0 / 60.0);
    check(z.settling(), "gliding before the script step");
    z.set(2.0);
    check(z.zoom() == 2.0 && z.target() == 2.0, "the script step syncs both");
    z.wheel(6);
    z.advance(1.0 / 60.0);
    z.set_smooth(false);  // switching smooth_zoom off in the F10 menu
    z.advance(1.0 / 60.0);
    check(z.zoom() == z.target(), "switching off the smoothing catches up at once");
    z.reset();
    check(z.zoom() == z.target() && z.zoom() == 1.0, "Home while stepwise is at the base right away");
    const game::ZoomControl fresh(2.0, game::ZoomSmoothing::Smooth);  // as after loading a save
    check(fresh.zoom() == 2.0 && fresh.target() == 2.0, "a new session starts without a pending glide");
    // A frozen or minimized window brings one long frame, never a jump past the target.
    game::ZoomControl f(1.0, game::ZoomSmoothing::Smooth);
    f.wheel(6);
    const double wanted = f.target();
    f.advance(10.0);
    check(f.zoom() == wanted, "a stall of ten seconds settles the glide");
    f.wheel(-40);
    f.advance(10.0);
    check(f.zoom() == game::ZoomControl::kMin, "and stays inside the bounds");
}

SACRED_TEST(frame_wait_plan) {
    const FrameWait past = frame_wait(2.0, 1.0);
    check(past.sleep_ms == 0 && !past.spin, "late frame does not wait");
    const FrameWait close_wait = frame_wait(1.0, 1.001);
    check(close_wait.sleep_ms == 0 && close_wait.spin, "last millisecond spins");
    const FrameWait long_wait = frame_wait(1.0, 1.0166667);
    check(long_wait.sleep_ms > 10 && long_wait.spin, "longer wait sleeps most of the frame");
}

SACRED_TEST(frame_pacer_timing) {
    FramePacer pacer;
    const bool vsync_on = true;
    const bool vsync_off = false;
    check(!pacer.wants_fine_timers(), "nothing asked for before the first frame");
    check(!pacer.wait(60, vsync_on), "VSync leaves pacing to the display");
    check(!pacer.wants_fine_timers(), "VSync does not ask for the fine timers");
    check(!pacer.wait(0, vsync_off), "limit 0 is unlimited");
    check(!pacer.wants_fine_timers(), "an unlimited frame rate does not hold the timer resolution");
    const double before = now_seconds();
    check(pacer.wait(120, vsync_off), "cap without VSync waits");
    const double elapsed = now_seconds() - before;
    check(elapsed >= 0.003 && elapsed < 0.1, "wait is close to one 120 Hz frame");
    check(pacer.wants_fine_timers(), "the cap asks for the fine timers while it runs");
    check(!pacer.wait(0, vsync_off), "switching the cap off stops the wait");
    check(!pacer.wants_fine_timers(), "and lets go of the timer resolution again");
    pacer.wait(60, vsync_off);
    pacer.wait(60, vsync_on);  // the same pair the player walks through with the VSync tick
    check(!pacer.wants_fine_timers(), "VSync on releases what VSync off asked for");
}

SACRED_TEST(zoom_and_pace_settings) {
    const UiSettings d;
    check(d.fps_limit == 60 && d.smooth_zoom, "defaults");
    const UiSettings s = parse_settings("fps_limit = 120\nsmooth_zoom = 0\n", d);
    check(s.fps_limit == 120 && !s.smooth_zoom, "parse");
    check(parse_settings(format_settings(s), d) == s, "round-trip");
    check(parse_settings("fps_limit = 241\n", d).fps_limit == 60 &&
              parse_settings("fps_limit = -1\n", d).fps_limit == 60,
          "out of range keeps the old value");
}
