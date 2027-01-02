#include "game/zoom.h"

#include <algorithm>

namespace sacred::game {

double ZoomControl::clamp(double zoom, double fallback) {
    if (!std::isfinite(zoom)) return fallback;
    return (std::max)(kMin, (std::min)(kMax, zoom));
}

ZoomControl::ZoomControl(double base, ZoomSmoothing smoothing)
    : base_(clamp(base)), zoom_(base_), target_(base_), smooth_(smoothing == ZoomSmoothing::Smooth) {}

void ZoomControl::set_base(double base) {
    const bool at_base = std::fabs(target_ - base_) < 1e-4;
    base_ = clamp(base);
    if (at_base) zoom_ = target_ = base_;  // a new window size changes the base at once
}

void ZoomControl::reset() {
    target_ = base_;
    if (!smooth_) zoom_ = target_;
}

void ZoomControl::step(int notches) {
    if (notches == 0) return;
    const int n = (std::max)(-16, (std::min)(16, notches));
    target_ = clamp(target_ * std::pow(kPageFactor, n), target_);
    if (!smooth_) zoom_ = target_;
}

void ZoomControl::wheel(double notches) {
    if (notches == 0) return;
    const double n = (std::max)(-32.0, (std::min)(32.0, notches));
    target_ = clamp(target_ * std::pow(kWheelFactor, n), target_);
    if (!smooth_) zoom_ = target_;
}

void ZoomControl::set(double zoom) {
    zoom_ = target_ = clamp(zoom);
}

void ZoomControl::advance(double dt) {
    if (dt <= 0) return;
    if (!smooth_ || !settling()) {
        zoom_ = target_;
        return;
    }
    const double part = 1.0 - std::exp(-dt / kTau);
    zoom_ += (target_ - zoom_) * part;
    if (!settling()) zoom_ = target_;
}

}  // namespace sacred::game
