#include "rhodes/mark_i_engine.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rhodes {
namespace {

inline constexpr double kTwoPi = 2.0 * std::numbers::pi;
// Synthetic voicing constant: upper bound of hammer contact, in fundamental
// periods (about half a period of a tine loaded by a similar hammer mass).
inline constexpr double kContactPeriods = 0.7;

[[nodiscard]] inline double flush_denormal(double v) noexcept {
    return std::abs(v) < 1.0e-22 ? 0.0 : v;
}

// Deterministic subtle per-key vintage hand-voicing variation in [-1, 1]
[[nodiscard]] inline double key_hash(std::size_t key, std::uint32_t salt) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(key * 2654435761U) ^ (salt * 2246822519U);
    h ^= (h >> 13);
    h *= 3266489917U;
    h ^= (h >> 16);
    return (static_cast<double>(h & 0xFFFFU) / 32767.5) - 1.0;
}

// 5 authentic Mark I neoprene hammer-tip zones (0 = softest bass 30A .. 4 = hardest treble 90A/wood)
[[nodiscard]] inline double hammer_zone_hardness(std::size_t key) noexcept {
    if (key <= 12) { return 0.18; } // E1..E2 (30A neoprene)
    if (key <= 25) { return 0.36; } // F2..F3 (45A)
    if (key <= 38) { return 0.56; } // F#3..F#4 (60A)
    if (key <= 51) { return 0.76; } // G4..G5 (75A)
    return 0.94;                    // G#5..E7 (90A / wood core)
}

} // namespace

void MarkIEngine::PickupRlc::configure(double fc, double q, double fs) noexcept {
    const double w0 = kTwoPi * std::clamp(fc, 200.0, 0.44 * fs) / fs;
    const double alpha = std::sin(w0) / (2.0 * q);
    const double cosw = std::cos(w0);
    const double a0 = 1.0 + alpha;
    b0 = ((1.0 - cosw) * 0.5) / a0;
    b1 = (1.0 - cosw) / a0;
    b2 = b0;
    a1 = (-2.0 * cosw) / a0;
    a2 = (1.0 - alpha) / a0;
}

double MarkIEngine::PickupRlc::process(double x) noexcept {
    const double y = b0 * x + z1;
    z1 = flush_denormal(b1 * x - a1 * y + z2);
    z2 = flush_denormal(b2 * x - a2 * y);
    return y;
}

MarkIEngine::MarkIEngine() noexcept {
    (void)prepare(48000.0);
}

bool MarkIEngine::prepare(double sample_rate_hz) noexcept {
    if (!std::isfinite(sample_rate_hz) || sample_rate_hz < 32000.0 || sample_rate_hz > 192000.0) {
        return false;
    }
    sample_rate_hz_ = sample_rate_hz;
    internal_rate_hz_ = sample_rate_hz * 2.0; // 2x oversampling for nonlinear pickup
    effects_.prepare(sample_rate_hz_);
    // Classic 73-pickup harp RLC resonance (~2.85 kHz gentle resonant peak)
    pickup_rlc_.configure(2850.0, 1.12, sample_rate_hz_);
    configure_keys();
    reset();
    return true;
}

void MarkIEngine::configure_keys() noexcept {
    for (std::size_t k = 0; k < kMarkIKeyCount; ++k) {
        auto& v = keys_[k];
        const double midi = static_cast<double>(kMarkIMinMidi + static_cast<int>(k));
        const double reg = static_cast<double>(k) / static_cast<double>(kMarkIKeyCount - 1); // 0..1

        // Subtle electric-piano Railsback stretch + ±0.5 cent organic vintage tuning variance
        const double stretch_cents = 1.6 * (reg - 0.45) * (reg - 0.45) * (reg < 0.45 ? -1.0 : 1.0);
        const double organic_cents = 0.55 * key_hash(k, 1U);
        const double freq = 440.0 * std::exp2((midi - 69.0 + (stretch_cents + organic_cents) / 100.0) / 12.0);
        v.fundamental_hz = freq;
        v.rotation_bend_ratio = 1.0;
        v.cached_decay = v.cached_free_blend = v.cached_bell = v.cached_bark = -1.0;
        const double release_step = kTwoPi * (92.0 + 48.0 * reg) / internal_rate_hz_;
        v.release_step_sine = std::sin(release_step);
        v.release_step_cosine = std::cos(release_step);
        v.zone_hardness = hammer_zone_hardness(k);
        v.pickup_offset_bias = 0.08 * key_hash(k, 2U);

        // Mode frequency ratios:
        //   0: Fundamental (1.0)
        //   1: Tonebar sympathetic 2nd harmonic (~2.0018, subtle organic beating)
        //   2: Clamped-free tine bell overtone (~6.27 in bass/mid, smoothly tapering in upper treble)
        //   3: Secondary flexural partial (~2.96..3.45)
        //   4: High crystalline attack partial (~11.8, fast decay)
        //   5: Keybed/hammer mechanical thump (~145..185 Hz)
        const double bell_ratio = 6.27 - 1.95 * reg * reg + 0.03 * key_hash(k, 3U);
        const double sec_ratio = 2.98 + 0.42 * reg + 0.02 * key_hash(k, 4U);
        const double hi_ratio = 11.80 - 3.60 * reg;

        const std::array<double, kMarkIModesPerKey> mode_freqs{{
            freq,
            freq * (2.0015 + 0.0012 * key_hash(k, 5U)),
            freq * bell_ratio,
            freq * sec_ratio,
            freq * hi_ratio,
            142.0 + 42.0 * reg
        }};

        // Register-dependent free decay times (in seconds, T60-like -> tau = time / 6.9)
        // Bass E1 sustains ~11s, Middle C4 ~5.5s, Top E7 ~1.5s
        const double fund_tau = 2.20 * std::pow(0.16, reg) * (1.0 + 0.05 * key_hash(k, 6U));
        const std::array<double, kMarkIModesPerKey> free_taus{{
            fund_tau,
            fund_tau * 0.62,
            0.22 * std::pow(0.32, reg),   // Bell rings ~220ms in bass, ~70ms in treble
            0.48 * std::pow(0.28, reg),   // Secondary overtone
            0.055 * std::pow(0.45, reg),  // Fast crystalline transient
            0.026                         // Hammer/keybed thump (~26ms)
        }};

        // Felt damper release decay times (faster in treble, slightly softer in deep bass)
        const double damp_base = 0.058 * std::pow(0.28, reg);
        const std::array<double, kMarkIModesPerKey> damped_taus{{
            damp_base,
            damp_base * 0.72,
            damp_base * 0.45,
            damp_base * 0.55,
            0.015,
            0.018
        }};

        const std::array<double, kMarkIModesPerKey> pickup_weights{{
            1.00,
            0.24 * (1.0 - 0.35 * reg),
            0.34 * (0.75 + 0.50 * reg),
            0.16,
            0.14 * (1.0 - 0.30 * reg),
            0.22
        }};

        const double max_safe_freq = 0.43 * internal_rate_hz_;
        for (std::size_t m = 0; m < kMarkIModesPerKey; ++m) {
            v.modes.re[m] = 0.0;
            v.modes.im[m] = 0.0;
            v.modes.enabled[m] = (mode_freqs[m] > 18.0 && mode_freqs[m] < max_safe_freq);
            const double f = v.modes.enabled[m] ? mode_freqs[m] : 100.0;
            v.modes.omega[m] = kTwoPi * f;
            const double w = v.modes.omega[m] / internal_rate_hz_;
            v.modes.cos_w[m] = std::cos(w);
            v.modes.sin_w[m] = std::sin(w);
            v.modes.decay_free[m] = std::exp(-1.0 / (std::max(0.008, free_taus[m]) * internal_rate_hz_));
            v.modes.decay_damped[m] = std::exp(-1.0 / (std::max(0.004, damped_taus[m]) * internal_rate_hz_));
            v.modes.pickup_weight[m] = pickup_weights[m];

        }
    }
}

void MarkIEngine::reset() noexcept {
    sustain_amount_ = 0.0;
    pitch_bend_ = 0.0;
    update_pitch_bend_ratios();
    mod_wheel_ = 0.0;
    expression_ = 1.0;
    prev_pickup_substep_ = 0.0;
    pickup_rlc_.reset();
    effects_.reset();
    for (auto& v : keys_) {
        v.held = false;
        v.active = false;
        v.strike_phase = 0.0;
        v.strike_inc = 0.0;
        v.strike_amp = 0.0;
        v.release_thump_env = 0.0;
        v.modes.re.fill(0.0);
        v.modes.im.fill(0.0);
    }
}

void MarkIEngine::note_on(int midi_note, double velocity) noexcept {
    if (midi_note < kMarkIMinMidi || midi_note > kMarkIMaxMidi) { return; }
    if (!std::isfinite(velocity) || velocity <= 0.0) {
        note_off(midi_note);
        return;
    }
    const double raw_vel = std::clamp(velocity, 0.001, 1.0);
    // Apply user velocity curve (0 = soft/easy bark, 0.5 = natural, 1 = stiff)
    const double vel = mark_i_velocity_response(raw_vel, params_.velocity_curve);

    const auto k = static_cast<std::size_t>(midi_note - kMarkIMinMidi);
    auto& v = keys_[k];
    v.held = true;
    v.active = true;

    const double reg = static_cast<double>(k) / static_cast<double>(kMarkIKeyCount - 1);
    const double eff_hardness = std::clamp(
        0.55 * v.zone_hardness + 0.45 * params_.hardness, 0.05, 1.0);

    // Finite-duration contact. The tip material sets the time for a slow
    // tine; a short treble tine swings away from the hammer after roughly
    // half a period of the hammer-loaded tine. An open-loop pulse longer than
    // that keeps pushing through the return swing and cancels its own
    // fundamental (the old pulse sat near the Hann-pulse null at C7). Cap
    // it smoothly at kContactPeriods fundamental periods.
    const double material_ms = (2.9 - 1.75 * eff_hardness) * (1.25 - 0.65 * vel);
    const double tine_limit_ms = 1000.0 * kContactPeriods / v.fundamental_hz;
    const double ratio = material_ms / tine_limit_ms;
    const double contact_ms = material_ms / std::sqrt(1.0 + ratio * ratio);
    const double contact_samples = std::max(8.0, contact_ms * 0.001 * internal_rate_hz_);
    v.strike_phase = 0.0;
    v.strike_inc = std::numbers::pi / contact_samples;
    v.strike_sine = 0.0;
    v.strike_cosine = 1.0;
    v.strike_step_sine = std::sin(v.strike_inc);
    v.strike_step_cosine = std::cos(v.strike_inc);
    // A small floor keeps the softest strike audible; ppp to fff spans ~24 dB
    // in strike amplitude before the pickup nonlinearity adds bark.
    v.strike_amp = (0.06 + 0.94 * vel) * (1.12 - 0.28 * reg);

    // Velocity- and hardness-dependent modal excitation weights:
    // Soft strikes favor the warm fundamental; hard strikes wake up bell & overtones!
    const double bright = std::pow(vel, 1.45) * (0.45 + 0.95 * eff_hardness);
    const double bell_scale = 0.15 + 1.55 * params_.bell;
    v.strike_weights[0] = 1.00;                                         // Fundamental
    v.strike_weights[1] = 0.28 + 0.42 * vel;                            // Tonebar 2nd
    v.strike_weights[2] = (0.10 + 0.88 * bright) * bell_scale;          // Tine Bell!
    v.strike_weights[3] = 0.08 + 0.52 * bright;                         // Flexural overtone
    v.strike_weights[4] = (0.04 + 0.65 * vel * vel * eff_hardness) * bell_scale; // Crystalline ping
    v.strike_weights[5] = (0.12 + 0.48 * vel) * (0.25 + 1.15 * params_.damper_noise); // Keybed thump
}

void MarkIEngine::note_off(int midi_note) noexcept {
    if (midi_note < kMarkIMinMidi || midi_note > kMarkIMaxMidi) { return; }
    const auto k = static_cast<std::size_t>(midi_note - kMarkIMinMidi);
    auto& v = keys_[k];
    if (!v.held) { return; }
    v.held = false;

    // Subtle mechanical felt damper release thump when sustain pedal is up
    if (sustain_amount_ < 0.5 && params_.damper_noise > 1.0e-3 && v.active) {
        const double live_amp = std::hypot(v.modes.re[0], v.modes.im[0]);
        const double thump = (0.012 + 0.065 * std::min(1.0, live_amp * 2.5)) * params_.damper_noise;
        v.release_thump_env = std::max(v.release_thump_env, thump);
        v.release_thump_sine = 0.0;
        v.release_thump_cosine = 1.0;
    }
}

void MarkIEngine::set_sustain(double amount_0_to_1) noexcept {
    const double previous = sustain_amount_;
    sustain_amount_ = std::isfinite(amount_0_to_1) ? std::clamp(amount_0_to_1, 0.0, 1.0) : 0.0;
    const double closing = previous - sustain_amount_;
    if (closing <= 0.0 || params_.damper_noise <= 1.0e-3) { return; }

    // Lifting the pedal brings felt back toward only the released tines.
    // This is a synthetic contact cue, scaled by closing travel and motion.
    for (auto& voice : keys_) {
        if (!voice.active || voice.held) { continue; }
        const double motion = std::hypot(voice.modes.re[0], voice.modes.im[0]);
        const double pulse = 0.055 * std::min(1.0, motion * 4.0) * closing * params_.damper_noise;
        if (pulse <= 1.0e-5) { continue; }
        if (voice.release_thump_env <= 1.0e-5) {
            voice.release_thump_sine = 0.0;
            voice.release_thump_cosine = 1.0;
        }
        voice.release_thump_env = std::max(voice.release_thump_env, pulse);
    }
}

void MarkIEngine::set_pitch_bend(double bipolar_minus1_to_1) noexcept {
    pitch_bend_ = std::isfinite(bipolar_minus1_to_1) ? std::clamp(bipolar_minus1_to_1, -1.0, 1.0) : 0.0;
    update_pitch_bend_ratios();
}

void MarkIEngine::set_master_tune(double cents) noexcept {
    tune_cents_ = std::isfinite(cents)
        ? std::clamp(cents, -kMarkITuneRangeCents, kMarkITuneRangeCents) : 0.0;
    update_pitch_bend_ratios();
}

void MarkIEngine::set_pitch_bend_range(double semitones) noexcept {
    bend_range_semitones_ = std::isfinite(semitones)
        ? std::clamp(semitones, 0.0, static_cast<double>(kMarkIMaxBendSemitones))
        : static_cast<double>(kMarkIDefaultBendSemitones);
    update_pitch_bend_ratios();
}

void MarkIEngine::update_pitch_bend_ratios() noexcept {
    // Master tuning and the wheel share one ratio, so voices update their
    // rotation coefficients only when either actually changes.
    bend_ratio_ = std::exp2((pitch_bend_ * bend_range_semitones_ + tune_cents_ / 100.0) / 12.0);
}

void MarkIEngine::set_mod_wheel(double amount_0_to_1) noexcept {
    mod_wheel_ = std::isfinite(amount_0_to_1) ? std::clamp(amount_0_to_1, 0.0, 1.0) : 0.0;
}

void MarkIEngine::set_expression(double amount_0_to_1) noexcept {
    expression_ = std::isfinite(amount_0_to_1) ? std::clamp(amount_0_to_1, 0.0, 1.0) : 1.0;
}

void MarkIEngine::all_notes_off() noexcept {
    for (auto& v : keys_) { v.held = false; }
}

bool MarkIEngine::is_key_held(int midi_note) const noexcept {
    if (midi_note < kMarkIMinMidi || midi_note > kMarkIMaxMidi) { return false; }
    return keys_[static_cast<std::size_t>(midi_note - kMarkIMinMidi)].held;
}

std::size_t MarkIEngine::active_voice_count() const noexcept {
    std::size_t count = 0;
    for (const auto& v : keys_) {
        if (v.active) { ++count; }
    }
    return count;
}

void MarkIEngine::refresh_voice_coefficients(KeyVoice& v, double free_blend) noexcept {
    // Only live control changes require new coefficients. Keep the original
    // evaluation order so arbitrary automation produces the same samples.
    if (bend_ratio_ != v.rotation_bend_ratio) {
        for (std::size_t m = 0; m < kMarkIModesPerKey - 1; ++m) {
            if (!v.modes.enabled[m]) { continue; }
            // A wide bend plus sharp tuning can lift the top crystalline
            // partial past the internal Nyquist; hold it just below instead.
            const double w = std::min((v.modes.omega[m] * bend_ratio_) / internal_rate_hz_,
                                      0.9 * std::numbers::pi);
            v.modes.cos_w[m] = std::cos(w);
            v.modes.sin_w[m] = std::sin(w);
        }
        v.rotation_bend_ratio = bend_ratio_;
    }
    if (v.cached_decay != params_.decay || v.cached_free_blend != free_blend) {
        const double decay_stretch = 0.45 + 1.35 * params_.decay;
        for (std::size_t m = 0; m < kMarkIModesPerKey; ++m) {
            const double free_decay = m <= 1
                ? 1.0 - (1.0 - v.modes.decay_free[m]) / decay_stretch
                : v.modes.decay_free[m];
            v.modes.decay_gain[m] = v.modes.decay_damped[m] + free_blend * (free_decay - v.modes.decay_damped[m]);
        }
        v.cached_decay = params_.decay;
        v.cached_free_blend = free_blend;
    }
    if (v.cached_bell != params_.bell) {
        for (std::size_t m = 0; m < kMarkIModesPerKey; ++m) {
            v.modes.scaled_pickup_weight[m] = v.modes.pickup_weight[m];
            if (m == 2 || m == 4) { v.modes.scaled_pickup_weight[m] *= (0.40 + 1.20 * params_.bell); }
        }
        v.cached_bell = params_.bell;
    }
    if (v.cached_bark != params_.bark) {
        v.pickup_center = 0.58 + 0.18 * params_.bark + v.pickup_offset_bias;
        const double gap_squared = 0.92 - 0.36 * params_.bark;
        const double denom0 = gap_squared + v.pickup_center * v.pickup_center;
        v.pickup_normalization = (denom0 * denom0) / (std::abs(v.pickup_center) + 0.15);
        v.cached_bark = params_.bark;
    }
}

double MarkIEngine::evaluate_pickup_substep(KeyVoice& v, double bark_drive, double gap_squared) noexcept {
    // Finite-duration raised-cosine hammer force pulse.
    double hammer_force = 0.0;
    if (v.strike_phase < std::numbers::pi && v.strike_inc > 0.0) {
        const double s = v.strike_sine;
        hammer_force = v.strike_amp * s * s * v.strike_inc * 0.42;
        // Advance the pulse by one exact-sized angular step. Retain phase
        // accumulation for the original pulse cutoff at pi.
        v.strike_sine = s * v.strike_step_cosine + v.strike_cosine * v.strike_step_sine;
        v.strike_cosine = v.strike_cosine * v.strike_step_cosine - s * v.strike_step_sine;
        v.strike_phase += v.strike_inc;
    }

    double disp = 0.0;
    double vel = 0.0;
    double energy_sq = 0.0;
    if (hammer_force > 0.0) {
        for (std::size_t m = 0; m < kMarkIModesPerKey; ++m) {
            if (v.modes.enabled[m]) { v.modes.im[m] += hammer_force * v.strike_weights[m]; }
        }
    }
    // Rotate contiguous lanes. Disabled modes stay zero, receive no
    // hammer input, and are excluded from the ordered pickup reduction.
    for (std::size_t m = 0; m < kMarkIModesPerKey; ++m) {
        const double re = v.modes.re[m], im = v.modes.im[m];
        const double r = v.modes.decay_gain[m], c = v.modes.cos_w[m], si = v.modes.sin_w[m];
        v.modes.re[m] = flush_denormal(r * (c * re - si * im));
        v.modes.im[m] = flush_denormal(r * (si * re + c * im));
    }
    for (std::size_t m = 0; m < kMarkIModesPerKey; ++m) {
        if (!v.modes.enabled[m]) { continue; }
        const double next_re = v.modes.re[m], next_im = v.modes.im[m];
        const double w_pick = v.modes.scaled_pickup_weight[m];
        disp += w_pick * next_re;
        const double norm_vel = next_im * (m == 0 ? 1.0 : (m == 1 ? 1.15 : 0.85));
        vel += w_pick * norm_vel;
        energy_sq += next_re * next_re + next_im * next_im;
    }

    // 3. Asymmetric Lorentzian Magnetic Pickup (iconic Rhodes "bark"!)
    // Flux linkage: Phi(x) = 1 / (d^2 + (x - x_off)^2)
    // Induced voltage: V ~ (x - x_off) * v / (d^2 + (x - x_off)^2)^2
    // Closer pickup gap d and stronger excursion -> rich odd + even harmonic bark!
    const double x = disp * bark_drive;
    const double dx = x - v.pickup_center;
    const double denom = gap_squared + dx * dx;
    const double inv_denom = 1.0 / denom;
    const double pickup_v = -(dx * vel * (inv_denom * inv_denom)) * v.pickup_normalization * 0.24;

    // 4. Mechanical felt damper release thump
    double thump_v = 0.0;
    if (v.release_thump_env > 1.0e-5) {
        const double s = v.release_thump_sine;
        thump_v = v.release_thump_env * s;
        v.release_thump_sine = s * v.release_step_cosine + v.release_thump_cosine * v.release_step_sine;
        v.release_thump_cosine = v.release_thump_cosine * v.release_step_cosine - s * v.release_step_sine;
        v.release_thump_env *= 0.9965;
    }

    // Voice auto-sleep when truly silent and no active hammer/damper pulse
    if (!v.held && energy_sq < 1.0e-11 && v.strike_phase >= std::numbers::pi &&
        v.release_thump_env <= 1.0e-5) {
        v.active = false;
        v.modes.re.fill(0.0);
        v.modes.im.fill(0.0);
    }

    return pickup_v + thump_v;
}

MarkIStereoFrame MarkIEngine::process_sample() noexcept {
    const double bark_drive = 0.55 + 2.35 * params_.bark;
    const double gap_squared = 0.92 - 0.36 * params_.bark;

    // 2x oversampled harp summation with gentle half-band averaging
    double sub0 = 0.0;
    double sub1 = 0.0;
    for (auto& v : keys_) {
        if (!v.active) { continue; }
        refresh_voice_coefficients(v, v.held ? 1.0 : sustain_amount_);
        sub0 += evaluate_pickup_substep(v, bark_drive, gap_squared);
        if (v.active) {
            sub1 += evaluate_pickup_substep(v, bark_drive, gap_squared);
        }
    }

    // 3-tap half-band anti-aliasing decimation filter: 0.25*prev + 0.5*sub0 + 0.25*sub1
    const double decimated = 0.25 * prev_pickup_substep_ + 0.50 * sub0 + 0.25 * sub1;
    prev_pickup_substep_ = sub1;

    // Pickup coil + 73-harp RLC resonant filter
    const double harp_out = pickup_rlc_.process(decimated);

    // Vintage preamp, tone stack, cabinet, stereo vibrato, BBD chorus, phaser, reverb, limiter
    return effects_.process(harp_out, params_, mod_wheel_, expression_);
}

void MarkIEngine::process(std::span<float> out_left, std::span<float> out_right) noexcept {
    const std::size_t n = std::min(out_left.size(), out_right.size());
    for (std::size_t i = 0; i < n; ++i) {
        const auto frame = process_sample();
        out_left[i] = static_cast<float>(frame.left);
        out_right[i] = static_cast<float>(frame.right);
    }
}

void MarkIEngine::process_double(std::span<double> out_left, std::span<double> out_right) noexcept {
    const std::size_t n = std::min(out_left.size(), out_right.size());
    for (std::size_t i = 0; i < n; ++i) {
        const auto frame = process_sample();
        out_left[i] = frame.left;
        out_right[i] = frame.right;
    }
}

} // namespace rhodes
