#pragma once
// Smooth zoom of the world camera. Wheel notches change a target scale; the shown scale follows exponentially
// by frame time, so a turn of the wheel glides instead of stepping.
#include <cmath>

namespace sacred::game {

// How the shown scale follows the target: gliding exponentially, or jumping at once.
enum class ZoomSmoothing { Smooth, Stepwise };

class ZoomControl {
public:
    static constexpr double kMin = 0.25;
    static constexpr double kMax = 4.0;
    static constexpr double kPageFactor = 1.25;
    static constexpr double kWheelFactor = 1.1;
    static constexpr double kTau = 0.11;  // seconds to close 63% of a step

    explicit ZoomControl(double base = 1.0, ZoomSmoothing smoothing = ZoomSmoothing::Smooth);

    void set_base(double base);  // default scale for the current window height
    void set_smooth(bool on) { smooth_ = on; }
    void reset();                // return to the base scale
    void step(int notches);      // PageUp/PageDown, kPageFactor per notch
    void wheel(double notches);  // mouse wheel, kWheelFactor per notch
    void set(double zoom);       // script or test step, immediate
    void advance(double dt);     // approach the target by elapsed seconds

    double zoom() const { return zoom_; }
    double target() const { return target_; }
    bool settling() const { return std::fabs(target_ - zoom_) > 1e-4; }

private:
    static double clamp(double zoom, double fallback = 1.0);

    double base_ = 1.0;
    double zoom_ = 1.0;
    double target_ = 1.0;
    bool smooth_ = true;
};

}  // namespace sacred::game
