#pragma once

#include "mark_i_ids.hpp"
#include "rhodes/mark_i_presets.hpp"

#include "base/source/fstreamer.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace rhodes::mark_i_vst3 {

struct MarkIState {
    Steinberg::uint32 preset = 0;
    MarkIParams params{};
    double tune = 0.5;
    double bend_range = kMarkIDefaultBendNormalized;
};

[[nodiscard]] inline bool mark_i_settings_are_default(double tune, double bend_range) noexcept {
    return tune == 0.5 && bend_range == kMarkIDefaultBendNormalized;
}

// Decode a complete v1 record before exposing either the preset or any
// parameter. Retain v1's finite value clipping and step normalization.
[[nodiscard]] inline std::optional<MarkIState> read_mark_i_state(Steinberg::IBStream& stream) {
    Steinberg::IBStreamer reader(&stream, kLittleEndian);
    Steinberg::uint32 magic{}, version{}, preset{};
    if (!reader.readInt32u(magic) || !reader.readInt32u(version) ||
        magic != kStateMagic ||
        (version != kStateVersion && version != kStateVersionSettings) ||
        !reader.readInt32u(preset)) {
        return std::nullopt;
    }
    MarkIState state;
    state.preset = std::min(preset, static_cast<Steinberg::uint32>(kMarkIPresetCount - 1));
    for (std::size_t i = 0; i < kMarkIParamCount; ++i) {
        double value{};
        if (!reader.readDouble(value) || !std::isfinite(value)) { return std::nullopt; }
        state.params.set_normalized(static_cast<MarkIParamId>(i), value);
    }
    if (version == kStateVersionSettings) {
        double tune{}, bend{};
        if (!reader.readDouble(tune) || !reader.readDouble(bend) ||
            !std::isfinite(tune) || !std::isfinite(bend)) {
            return std::nullopt;
        }
        state.tune = std::clamp(tune, 0.0, 1.0);
        state.bend_range = mark_i_bend_normalized(mark_i_bend_semitones(bend));
    }
    return state;
}

} // namespace rhodes::mark_i_vst3
