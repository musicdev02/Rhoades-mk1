#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace rhodes {

enum class CabinetMode : int {
    DirectDI = 0,
    Suitcase4x12 = 1,
    TwinTubeAmp = 2,
};

enum class MarkIParamId : std::uint32_t {
    Volume = 0,
    Bark = 1,
    Bell = 2,
    Hardness = 3,
    DamperNoise = 4,
    Decay = 5,
    VelocityCurve = 6,
    Bass = 7,
    Treble = 8,
    Drive = 9,
    Cabinet = 10,
    VibratoOn = 11,
    VibratoDepth = 12,
    VibratoSpeed = 13,
    VibratoStereo = 14,
    ChorusMix = 15,
    ChorusRate = 16,
    PhaserMix = 17,
    PhaserRate = 18,
    PhaserFeedback = 19,
    ReverbMix = 20,
    ReverbDecay = 21,
    Count = 22
};

inline constexpr double kMarkIEffectMixBypassThreshold = 1e-4;

inline constexpr std::size_t kMarkIParamCount = static_cast<std::size_t>(MarkIParamId::Count);

struct MarkIParamInfo {
    MarkIParamId id;
    const char* name;
    const char* short_name;
    const char* unit;
    double default_value;
    int step_count; // 0 = continuous, 1 = toggle, >1 = discrete steps
};

inline constexpr std::array<MarkIParamInfo, kMarkIParamCount> kMarkIParamTable{{
    {MarkIParamId::Volume,         "Volume",          "Vol",    "%",   0.78, 0},
    {MarkIParamId::Bark,           "Pickup Bark",     "Bark",   "%",   0.55, 0},
    {MarkIParamId::Bell,           "Tine Bell",       "Bell",   "%",   0.50, 0},
    {MarkIParamId::Hardness,       "Hammer Hardness", "Hammer", "%",   0.50, 0},
    {MarkIParamId::DamperNoise,    "Mechanical",      "Mech",   "%",   0.35, 0},
    {MarkIParamId::Decay,          "Sustain Decay",   "Decay",  "%",   0.55, 0},
    {MarkIParamId::VelocityCurve,  "Velocity Curve",  "Vel",    "%",   0.50, 0},
    {MarkIParamId::Bass,           "Bass",            "Bass",   "dB",  0.55, 0},
    {MarkIParamId::Treble,         "Treble",          "Treble", "dB",  0.54, 0},
    {MarkIParamId::Drive,          "Preamp Drive",    "Drive",  "%",   0.25, 0},
    {MarkIParamId::Cabinet,        "Cabinet",         "Cab",    "",    0.50, 2},
    {MarkIParamId::VibratoOn,      "Vibrato",         "Vib",    "",    1.00, 1},
    {MarkIParamId::VibratoDepth,   "Vibrato Depth",   "Depth",  "%",   0.45, 0},
    {MarkIParamId::VibratoSpeed,   "Vibrato Speed",   "Speed",  "Hz",  0.42, 0},
    {MarkIParamId::VibratoStereo,  "Vibrato Stereo",  "Width",  "%",   1.00, 0},
    {MarkIParamId::ChorusMix,      "BBD Chorus",      "Chorus", "%",   0.18, 0},
    {MarkIParamId::ChorusRate,     "Chorus Rate",     "ChRate", "Hz",  0.30, 0},
    {MarkIParamId::PhaserMix,      "Optical Phaser",  "Phaser", "%",   0.00, 0},
    {MarkIParamId::PhaserRate,     "Phaser Rate",     "PhRate", "Hz",  0.35, 0},
    {MarkIParamId::PhaserFeedback, "Phaser Feedback", "PhFbk",  "%",   0.55, 0},
    {MarkIParamId::ReverbMix,      "Studio Reverb",   "Reverb", "%",   0.24, 0},
    {MarkIParamId::ReverbDecay,    "Reverb Decay",    "RvTime", "s",   0.50, 0},
}};

// Continuous display units. Normalized automation and saved state stay
// in 0..1. The DSP and both editors share these physical ranges.
struct MarkIControlScale {
    double offset;
    double span;

    [[nodiscard]] constexpr double plain(double normalized) const noexcept {
        return offset + span * normalized;
    }
    [[nodiscard]] constexpr double normalized(double value) const noexcept {
        return std::clamp((value - offset) / span, 0.0, 1.0);
    }
};

[[nodiscard]] constexpr MarkIControlScale mark_i_control_scale(MarkIParamId id) noexcept {
    switch (id) {
        case MarkIParamId::Bass:
        case MarkIParamId::Treble:       return {-12.0, 24.0};
        case MarkIParamId::VibratoSpeed: return {0.5, 9.5};
        case MarkIParamId::ChorusRate:   return {0.18, 2.6};
        case MarkIParamId::PhaserRate:   return {0.12, 4.0};
        case MarkIParamId::ReverbDecay:  return {0.5, 3.8};
        default:                        return {0.0, 100.0};
    }
}

// The graph and audio engine share the normalized strike response. The engine
// handles note-off and clamps positive MIDI velocity before calling this.
[[nodiscard]] inline double mark_i_velocity_response(double velocity, double curve) noexcept {
    return std::pow(velocity, std::pow(2.0, (curve - 0.5) * 1.4));
}

// Inverse at MIDI velocity 0.5, used by the velocity graph's midpoint handle.
[[nodiscard]] inline double mark_i_velocity_curve_from_midpoint(double response) noexcept {
    if (!std::isfinite(response)) { return 0.5; }
    const double bounded = std::clamp(response, mark_i_velocity_response(0.5, 1.0),
                                      mark_i_velocity_response(0.5, 0.0));
    return std::clamp(0.5 + std::log2(-std::log2(bounded)) / 1.4, 0.0, 1.0);
}

// Global instrument settings. They live outside presets and user sounds, so
// loading a sound never retunes the instrument or changes the bend range.
inline constexpr double kMarkITuneRangeCents = 100.0;
inline constexpr int kMarkIMaxBendSemitones = 12;
inline constexpr int kMarkIDefaultBendSemitones = 2;
inline constexpr double kMarkIDefaultBendNormalized =
    static_cast<double>(kMarkIDefaultBendSemitones) / kMarkIMaxBendSemitones;

[[nodiscard]] inline double mark_i_tune_cents(double normalized) noexcept {
    const double n = std::isfinite(normalized) ? std::clamp(normalized, 0.0, 1.0) : 0.5;
    return (2.0 * n - 1.0) * kMarkITuneRangeCents;
}

[[nodiscard]] inline double mark_i_tune_normalized(double cents) noexcept {
    if (!std::isfinite(cents)) { return 0.5; }
    return std::clamp(0.5 + cents / (2.0 * kMarkITuneRangeCents), 0.0, 1.0);
}

// Concert pitch of A4 for a master tuning offset.
[[nodiscard]] inline double mark_i_a4_hz(double cents) noexcept {
    return 440.0 * std::exp2(cents / 1200.0);
}

[[nodiscard]] inline int mark_i_bend_semitones(double normalized) noexcept {
    const double n = std::isfinite(normalized) ? std::clamp(normalized, 0.0, 1.0)
                                               : kMarkIDefaultBendNormalized;
    return static_cast<int>(std::lround(n * kMarkIMaxBendSemitones));
}

[[nodiscard]] inline double mark_i_bend_normalized(int semitones) noexcept {
    return static_cast<double>(std::clamp(semitones, 0, kMarkIMaxBendSemitones)) /
           kMarkIMaxBendSemitones;
}

struct MarkIParams {
    double volume = 0.78;
    double bark = 0.55;
    double bell = 0.50;
    double hardness = 0.50;
    double damper_noise = 0.35;
    double decay = 0.55;
    double velocity_curve = 0.50;
    double bass = 0.55;
    double treble = 0.54;
    double drive = 0.25;
    CabinetMode cabinet = CabinetMode::Suitcase4x12;
    bool vibrato_on = true;
    double vibrato_depth = 0.45;
    double vibrato_speed = 0.42;
    double vibrato_stereo = 1.00;
    double chorus_mix = 0.18;
    double chorus_rate = 0.30;
    double phaser_mix = 0.00;
    double phaser_rate = 0.35;
    double phaser_feedback = 0.55;
    double reverb_mix = 0.24;
    double reverb_decay = 0.50;

    [[nodiscard]] static double clamp01(double v) noexcept {
        if (!std::isfinite(v)) { return 0.0; }
        return std::clamp(v, 0.0, 1.0);
    }

    [[nodiscard]] double get_normalized(MarkIParamId id) const noexcept {
        switch (id) {
            case MarkIParamId::Volume:         return clamp01(volume);
            case MarkIParamId::Bark:           return clamp01(bark);
            case MarkIParamId::Bell:           return clamp01(bell);
            case MarkIParamId::Hardness:       return clamp01(hardness);
            case MarkIParamId::DamperNoise:    return clamp01(damper_noise);
            case MarkIParamId::Decay:          return clamp01(decay);
            case MarkIParamId::VelocityCurve:  return clamp01(velocity_curve);
            case MarkIParamId::Bass:           return clamp01(bass);
            case MarkIParamId::Treble:         return clamp01(treble);
            case MarkIParamId::Drive:          return clamp01(drive);
            case MarkIParamId::Cabinet:        return static_cast<double>(static_cast<int>(cabinet)) * 0.5;
            case MarkIParamId::VibratoOn:      return vibrato_on ? 1.0 : 0.0;
            case MarkIParamId::VibratoDepth:   return clamp01(vibrato_depth);
            case MarkIParamId::VibratoSpeed:   return clamp01(vibrato_speed);
            case MarkIParamId::VibratoStereo:  return clamp01(vibrato_stereo);
            case MarkIParamId::ChorusMix:      return clamp01(chorus_mix);
            case MarkIParamId::ChorusRate:     return clamp01(chorus_rate);
            case MarkIParamId::PhaserMix:      return clamp01(phaser_mix);
            case MarkIParamId::PhaserRate:     return clamp01(phaser_rate);
            case MarkIParamId::PhaserFeedback: return clamp01(phaser_feedback);
            case MarkIParamId::ReverbMix:      return clamp01(reverb_mix);
            case MarkIParamId::ReverbDecay:    return clamp01(reverb_decay);
            case MarkIParamId::Count:          return 0.0;
        }
        return 0.0;
    }

    void set_normalized(MarkIParamId id, double value) noexcept {
        const double v = clamp01(value);
        switch (id) {
            case MarkIParamId::Volume:         volume = v; break;
            case MarkIParamId::Bark:           bark = v; break;
            case MarkIParamId::Bell:           bell = v; break;
            case MarkIParamId::Hardness:       hardness = v; break;
            case MarkIParamId::DamperNoise:    damper_noise = v; break;
            case MarkIParamId::Decay:          decay = v; break;
            case MarkIParamId::VelocityCurve:  velocity_curve = v; break;
            case MarkIParamId::Bass:           bass = v; break;
            case MarkIParamId::Treble:         treble = v; break;
            case MarkIParamId::Drive:          drive = v; break;
            case MarkIParamId::Cabinet: {
                const int idx = std::clamp(static_cast<int>(std::lround(v * 2.0)), 0, 2);
                cabinet = static_cast<CabinetMode>(idx);
                break;
            }
            case MarkIParamId::VibratoOn:      vibrato_on = v >= 0.5; break;
            case MarkIParamId::VibratoDepth:   vibrato_depth = v; break;
            case MarkIParamId::VibratoSpeed:   vibrato_speed = v; break;
            case MarkIParamId::VibratoStereo:  vibrato_stereo = v; break;
            case MarkIParamId::ChorusMix:      chorus_mix = v; break;
            case MarkIParamId::ChorusRate:     chorus_rate = v; break;
            case MarkIParamId::PhaserMix:      phaser_mix = v; break;
            case MarkIParamId::PhaserRate:     phaser_rate = v; break;
            case MarkIParamId::PhaserFeedback: phaser_feedback = v; break;
            case MarkIParamId::ReverbMix:      reverb_mix = v; break;
            case MarkIParamId::ReverbDecay:    reverb_decay = v; break;
            case MarkIParamId::Count:          break;
        }
    }
};

} // namespace rhodes
