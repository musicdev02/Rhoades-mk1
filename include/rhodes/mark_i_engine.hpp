#pragma once

#include "rhodes/mark_i_effects.hpp"
#include "rhodes/mark_i_params.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rhodes {

inline constexpr std::size_t kMarkIKeyCount = 73;
inline constexpr int kMarkIMinMidi = 28; // E1
inline constexpr int kMarkIMaxMidi = 100; // E7
inline constexpr std::size_t kMarkIModesPerKey = 6;

// Studio-grade, sample-free, zero-allocation physical model of a 73-key
// Fender Rhodes Mark I (E1-E7) with:
//   - 5 neoprene hammer-tip construction zones
//   - 6 coupled tine/tonebar/mechanical modes per key
//   - Finite-duration velocity-dependent Hertzian hammer excitation
//   - 2x oversampled asymmetric magnetic pickup ("bark") + RLC coil resonance
//   - Continuous felt damper & key-off mechanical thump
//   - Full vintage Suitcase/Stage preamp, optical stereo vibrato, BBD chorus,
//     4-stage optical phaser, 8-line FDN reverb, and cabinet voicing.
class MarkIEngine {
public:
    MarkIEngine() noexcept;

    [[nodiscard]] bool prepare(double sample_rate_hz) noexcept;
    void reset() noexcept;

    void set_params(const MarkIParams& params) noexcept { params_ = params; }
    [[nodiscard]] const MarkIParams& params() const noexcept { return params_; }
    void set_param(MarkIParamId id, double normalized) noexcept {
        params_.set_normalized(id, normalized);
    }

    // MIDI note 28..100 (E1..E7), velocity 0..1 (0 = note_off).
    void note_on(int midi_note, double velocity) noexcept;
    void note_off(int midi_note) noexcept;
    void set_sustain(double amount_0_to_1) noexcept;
    void set_pitch_bend(double bipolar_minus1_to_1) noexcept;
    // Global settings that survive reset(): master tuning offset in cents
    // (A4 = 440 Hz at 0, clamped to +/-100) and pitch-bend range in semitones.
    void set_master_tune(double cents) noexcept;
    void set_pitch_bend_range(double semitones) noexcept;
    [[nodiscard]] double master_tune_cents() const noexcept { return tune_cents_; }
    [[nodiscard]] double pitch_bend_range() const noexcept { return bend_range_semitones_; }
    void set_mod_wheel(double amount_0_to_1) noexcept;
    void set_expression(double amount_0_to_1) noexcept;
    void all_notes_off() noexcept;

    // Render stereo frames (zero-allocation, real-time safe).
    void process(std::span<float> out_left, std::span<float> out_right) noexcept;
    void process_double(std::span<double> out_left, std::span<double> out_right) noexcept;
    [[nodiscard]] MarkIStereoFrame process_sample() noexcept;

    [[nodiscard]] double sample_rate_hz() const noexcept { return sample_rate_hz_; }
    [[nodiscard]] bool is_key_held(int midi_note) const noexcept;
    [[nodiscard]] std::size_t active_voice_count() const noexcept;
    [[nodiscard]] double vibrato_led_level() const noexcept {
        return effects_.vibrato_led_level();
    }

private:
    // Contiguous fields let the compiler rotate independent modes in
    // parallel. The pickup sum still reduces them in mode order.
    struct ModeBank {
        std::array<double, kMarkIModesPerKey> re{};
        std::array<double, kMarkIModesPerKey> im{};
        std::array<double, kMarkIModesPerKey> cos_w{};
        std::array<double, kMarkIModesPerKey> sin_w{};
        std::array<double, kMarkIModesPerKey> omega{};
        std::array<double, kMarkIModesPerKey> decay_free{};
        std::array<double, kMarkIModesPerKey> decay_damped{};
        std::array<double, kMarkIModesPerKey> pickup_weight{};
        std::array<double, kMarkIModesPerKey> decay_gain{};
        std::array<double, kMarkIModesPerKey> scaled_pickup_weight{};
        std::array<bool, kMarkIModesPerKey> enabled{};
    };

    struct KeyVoice {
        ModeBank modes{};
        double fundamental_hz = 440.0;
        double rotation_bend_ratio = 1.0;
        double pickup_offset_bias = 0.0;
        double cached_decay = -1.0;
        double cached_free_blend = -1.0;
        double cached_bell = -1.0;
        double cached_bark = -1.0;
        double pickup_center = 0.0;
        double pickup_normalization = 0.0;
        double zone_hardness = 0.5;
        double strike_phase = 0.0;
        double strike_inc = 0.0;
        double strike_sine = 0.0;
        double strike_cosine = 1.0;
        double strike_step_sine = 0.0;
        double strike_step_cosine = 1.0;
        double strike_amp = 0.0;
        std::array<double, kMarkIModesPerKey> strike_weights{};
        double release_thump_env = 0.0;
        double release_thump_sine = 0.0;
        double release_thump_cosine = 1.0;
        double release_step_sine = 0.0;
        double release_step_cosine = 1.0;
        bool held = false;
        bool active = false;
    };

    struct PickupRlc {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
        void reset() noexcept { z1 = 0.0; z2 = 0.0; }
        void configure(double fc, double q, double fs) noexcept;
        [[nodiscard]] double process(double x) noexcept;
    };

    void configure_keys() noexcept;
    void update_pitch_bend_ratios() noexcept;
    void refresh_voice_coefficients(KeyVoice& voice, double free_blend) noexcept;
    [[nodiscard]] double evaluate_pickup_substep(KeyVoice& voice, double bark_drive,
                                                 double gap_squared) noexcept;

    std::array<KeyVoice, kMarkIKeyCount> keys_{};
    PickupRlc pickup_rlc_{};
    MarkIEffects effects_{};
    MarkIParams params_{};

    double sample_rate_hz_ = 48000.0;
    double internal_rate_hz_ = 96000.0; // 2x oversampled pickup nonlinearity
    double sustain_amount_ = 0.0;
    double pitch_bend_ = 0.0;
    double bend_ratio_ = 1.0;
    double tune_cents_ = 0.0;
    double bend_range_semitones_ = static_cast<double>(kMarkIDefaultBendSemitones);
    double mod_wheel_ = 0.0;
    double expression_ = 1.0;
    double prev_pickup_substep_ = 0.0;
};

} // namespace rhodes
