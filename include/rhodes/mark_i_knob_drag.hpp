#pragma once

#include "rhodes/mark_i_params.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace rhodes::mark_i_ui {

// Knob sweep shared by both editors: 270 degrees, 0 at seven o'clock.
// Returns screen radians (y down) for drawing with cos/sin.
[[nodiscard]] inline double knob_angle(double normalized) noexcept {
    return (-225.0 + 270.0 * std::clamp(normalized, 0.0, 1.0)) * (std::numbers::pi / 180.0);
}

// Cut/boost controls draw their value arc from the centre detent.
[[nodiscard]] constexpr bool knob_bipolar(MarkIParamId id) noexcept {
    return id == MarkIParamId::Bass || id == MarkIParamId::Treble;
}

// Arc endpoints for a value, as normalized knob positions.
[[nodiscard]] inline std::pair<double, double> knob_value_arc(MarkIParamId id, double value) noexcept {
    const double v = std::clamp(value, 0.0, 1.0);
    if (!knob_bipolar(id)) { return {0.0, v}; }
    return {std::min(0.5, v), std::max(0.5, v)};
}

[[nodiscard]] inline double knob_scroll(double current, double delta, bool fine) noexcept {
    if (!std::isfinite(delta)) { return current; }
    return std::clamp(current + delta * (fine ? 0.002 : 0.02), 0.0, 1.0);
}

class KnobDrag {
public:
    void begin(double y, double value, bool fine) noexcept {
        origin_y_ = last_y_ = y;
        origin_value_ = last_value_ = value;
        fine_ = fine;
    }

    [[nodiscard]] double move(double y, bool fine) noexcept {
        if (fine != fine_) {
            // Re-anchor at the last reported position and value, not the
            // original press, so the modifier never rescales past motion.
            origin_y_ = last_y_;
            origin_value_ = last_value_;
            fine_ = fine;
        }
        last_y_ = y;
        const double delta = (origin_y_ - y) / (fine_ ? 700.0 : 140.0);
        last_value_ = std::clamp(origin_value_ + delta, 0.0, 1.0);
        return last_value_;
    }

private:
    double origin_y_ = 0.0;
    double origin_value_ = 0.0;
    double last_y_ = 0.0;
    double last_value_ = 0.0;
    bool fine_ = false;
};

} // namespace rhodes::mark_i_ui
