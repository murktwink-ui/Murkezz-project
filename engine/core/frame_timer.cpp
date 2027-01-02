#include "core/frame_timer.h"

#include <chrono>
#include <cstdio>

#include "core/log.h"

namespace sacred {
namespace {

constexpr int kMaxDepth = 8;
constexpr double kReportMs = 2000.0;

double milliseconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

double total_ms[size_t(FrameTimer::Phase::Count)] = {};
double start_ms[kMaxDepth] = {};
FrameTimer::Phase active[kMaxDepth] = {};
int depth = 0;
double window_start = 0;
int frames = 0;

void close_top(double now) {
    if (depth > 0) total_ms[size_t(active[depth - 1])] += now - start_ms[depth - 1];
}

void reset(double now) {
    for (double& v : total_ms) v = 0;
    frames = 0;
    window_start = now;
}

}  // namespace

bool FrameTimer::enabled_ = false;

void FrameTimer::enable(bool on) {
    const double now = milliseconds();
    enabled_ = on;
    depth = 0;
    reset(now);
}

const char* FrameTimer::name(Phase p) {
    switch (p) {
        case Phase::Collect:
            return "sammeln";
        case Phase::Ground:
            return "boden";
        case Phase::Shadows:
            return "schatten";
        case Phase::Skinning:
            return "skin";
        case Phase::Actors:
            return "figuren";
        case Phase::Effects:
            return "effekte";
        case Phase::Present:
            return "ausgabe";
        case Phase::Count:
            break;
    }
    return "";
}

void FrameTimer::frame() {
    if (!enabled_) return;
    const double now = milliseconds();
    ++frames;
    if (frames < 2 || now - window_start < kReportMs) return;
    char line[512];
    int n = std::snprintf(line, sizeof(line), "Bildphasen (ms/Bild, %d Bilder):", frames);
    for (int i = 0; i < int(Phase::Count); ++i)
        n +=
            std::snprintf(line + n, sizeof(line) - size_t(n), " %s %.2f", name(Phase(i)), total_ms[size_t(i)] / frames);
    log_line("%s", line);
    reset(now);
}

void FramePhase::enter(FrameTimer::Phase phase) {
    const double now = milliseconds();
    if (depth >= kMaxDepth) return;
    close_top(now);
    active[depth] = phase;
    start_ms[depth] = now;
    ++depth;
    active_ = true;
}

void FramePhase::leave() {
    const double now = milliseconds();
    if (depth <= 0) return;
    --depth;
    total_ms[size_t(active[depth])] += now - start_ms[depth];
    if (depth > 0) start_ms[depth - 1] = now;
}

}  // namespace sacred
