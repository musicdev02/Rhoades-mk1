#pragma once

#include "rhodes/mark_i_params.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace rhodes {

struct MarkIStereoFrame {
    double left = 0.0;
    double right = 0.0;
};

// Zero-allocation, real-time safe vintage Rhodes signal chain:
//   Preamp/Drive (asymmetric JFET/tube) -> Bass/Treble Tone Stack ->
//   Cabinet Voicing (DI / Suitcase 4x12 / Twin Amp) ->
//   Suitcase Optical Stereo Vibrato -> Analog BBD Stereo Chorus ->
//   4-Stage Optical Phaser -> 8-Line Householder FDN Reverb ->
//   Master Volume + Transparent Soft Limiter.
class MarkIEffects {
public:
    MarkIEffects() noexcept { prepare(48000.0); }

    void prepare(double sample_rate_hz) noexcept {
        sample_rate_ = std::clamp(sample_rate_hz, 32000.0, 192000.0);
        inv_sr_ = 1.0 / sample_rate_;
        smooth_alpha_ = 1.0 - std::exp(-1.0 / (0.012 * sample_rate_));
        cabinet_fade_frames_ = static_cast<unsigned>(std::lround(0.012 * sample_rate_));

        // Tone stack split frequencies
        bass_g_ = tpt_g(185.0);
        treble_g_ = tpt_g(2600.0);
        dc_coeff_ = 1.0 - (2.0 * std::numbers::pi * 16.0 * inv_sr_);

        // Configure cabinet biquads
        configure_cabinets();

        // Configure FDN reverb delay lengths scaled to sample rate (clamped to fixed storage)
        constexpr std::array<int, 8> base_delays_48k{1087, 1283, 1481, 1667, 1877, 2089, 2311, 2557};
        const double rate_scale = sample_rate_ / 48000.0;
        for (std::size_t i = 0; i < 8; ++i) {
            const int scaled = static_cast<int>(std::lround(base_delays_48k[i] * rate_scale));
            fdn_lengths_[i] = static_cast<std::size_t>(
                std::clamp(scaled, 64, static_cast<int>(kMaxFdnDelay - 1)));
        }

        fdn_decay_cached_ = false;

        // BBD chorus tone LPF (~6.2 kHz)
        chorus_lpf_a_ = 1.0 - std::exp(-2.0 * std::numbers::pi * 6200.0 * inv_sr_);

        reset();
    }

    void reset() noexcept {
        dc_x_ = 0.0;
        dc_y_ = 0.0;
        bass_s_ = 0.0;
        treble_s_ = 0.0;
        for (auto& b : cab_suitcase_) { b.reset(); }
        for (auto& b : cab_twin_) { b.reset(); }
        vib_phase_ = 0.0;
        chorus_phase_ = 0.0;
        chorus_write_ = 0;
        chorus_buf_l_.fill(0.0);
        chorus_buf_r_.fill(0.0);
        chorus_lp_l_ = 0.0;
        chorus_lp_r_ = 0.0;
        phaser_phase_ = 0.0;
        phaser_ap_l_.fill(0.0);
        phaser_ap_r_.fill(0.0);
        phaser_fb_l_ = 0.0;
        phaser_fb_r_ = 0.0;
        for (auto& line : fdn_lines_) { line.fill(0.0); }
        fdn_pos_.fill(0);
        fdn_lp_.fill(0.0);
        sm_initialized_ = false;
        cabinet_initialized_ = false;
        cabinet_fade_remaining_ = 0;
    }

    [[nodiscard]] MarkIStereoFrame process(double mono_in, const MarkIParams& p,
                                           double mod_wheel_depth,
                                           double expression_gain) noexcept {
        if (!std::isfinite(mono_in)) { mono_in = 0.0; }

        // Smooth key continuous parameters to prevent zipper noise
        const double target_bass = std::pow(10.0, (mark_i_control_scale(MarkIParamId::Bass).plain(p.bass)) / 20.0);
        const double target_treble = std::pow(10.0, (mark_i_control_scale(MarkIParamId::Treble).plain(p.treble)) / 20.0);
        const double target_drive = p.drive;
        const double target_vib_depth = p.vibrato_on
            ? std::clamp(p.vibrato_depth + 0.45 * mod_wheel_depth, 0.0, 1.0)
            : (0.45 * mod_wheel_depth);
        const double target_vol = p.volume * expression_gain;

        if (!sm_initialized_) {
            sm_bass_ = target_bass;
            sm_treble_ = target_treble;
            sm_drive_ = target_drive;
            sm_vib_depth_ = target_vib_depth;
            sm_vol_ = target_vol;
            sm_chorus_mix_ = p.chorus_mix;
            sm_phaser_mix_ = p.phaser_mix;
            sm_reverb_mix_ = p.reverb_mix;
            sm_initialized_ = true;
        } else {
            sm_bass_ += smooth_alpha_ * (target_bass - sm_bass_);
            sm_treble_ += smooth_alpha_ * (target_treble - sm_treble_);
            sm_drive_ += smooth_alpha_ * (target_drive - sm_drive_);
            sm_vib_depth_ += smooth_alpha_ * (target_vib_depth - sm_vib_depth_);
            sm_vol_ += smooth_alpha_ * (target_vol - sm_vol_);
            sm_chorus_mix_ = smooth_mix(sm_chorus_mix_, p.chorus_mix);
            sm_phaser_mix_ = smooth_mix(sm_phaser_mix_, p.phaser_mix);
            sm_reverb_mix_ = smooth_mix(sm_reverb_mix_, p.reverb_mix);
        }

        // 1. Preamp / Asymmetric JFET-Tube Saturation
        double x = mono_in;
        if (sm_drive_ > 1.0e-4) {
            // Divide by the small-signal slope so Drive adds saturation and
            // peak compression without raising the quiet-passage level.
            const double pre_gain = 1.0 + sm_drive_ * 5.5;
            const double bias = 0.14 * sm_drive_;
            const double bias_out = std::tanh(bias);
            const double slope = pre_gain * (1.0 - bias_out * bias_out);
            x = (std::tanh(x * pre_gain + bias) - bias_out) / slope;
        }
        // Gentle DC blocker
        const double dc_out = x - dc_x_ + dc_coeff_ * dc_y_;
        dc_x_ = x;
        dc_y_ = flush_denormal(dc_out);
        x = dc_y_;

        // 2. Passive/Active Bass & Treble Tone Stack (TPT ZDF shelves)
        {
            const double low = bass_g_ * x + (1.0 - bass_g_) * bass_s_;
            bass_s_ = flush_denormal(2.0 * bass_g_ * x + (1.0 - 2.0 * bass_g_) * bass_s_);
            x = x + (sm_bass_ - 1.0) * low;
        }
        {
            const double low = treble_g_ * x + (1.0 - treble_g_) * treble_s_;
            treble_s_ = flush_denormal(2.0 * treble_g_ * x + (1.0 - 2.0 * treble_g_) * treble_s_);
            x = x + (sm_treble_ - 1.0) * (x - low);
        }

        // 3. Cabinet / Speaker Voicing
        x = process_cabinet(x, p.cabinet);

        // 4. Suitcase Optical Stereo Vibrato (Auto-Pan Tremolo)
        double left = x;
        double right = x;
        const double vib_hz = mark_i_control_scale(MarkIParamId::VibratoSpeed).plain(p.vibrato_speed);
        // Softly rounded optical LDR wave (between sine and smooth trapezoid)
        const double raw_sin = std::sin(2.0 * std::numbers::pi * vib_phase_);
        const double optical_wave = std::tanh(1.35 * raw_sin) / std::tanh(1.35);
        vib_phase_ += vib_hz * inv_sr_;
        if (vib_phase_ >= 1.0) { vib_phase_ -= 1.0; }

        if (sm_vib_depth_ > 1.0e-5) {
            const double d = sm_vib_depth_ * 0.85;
            const double stereo = p.vibrato_stereo;
            const double mod_l = 1.0 - 0.5 * d * (1.0 + optical_wave);
            const double mod_r_pan = 1.0 - 0.5 * d * (1.0 - optical_wave);
            const double mod_r = mod_l + stereo * (mod_r_pan - mod_l);
            // Slight makeup gain so engaging vibrato doesn't drop perceived loudness
            const double makeup = 1.0 / (1.0 - 0.28 * d);
            left *= mod_l * makeup;
            right *= mod_r * makeup;
        }

        // 5. Analog BBD Stereo Chorus
        chorus_buf_l_[chorus_write_] = left;
        chorus_buf_r_[chorus_write_] = right;
        const double ch_hz = mark_i_control_scale(MarkIParamId::ChorusRate).plain(p.chorus_rate);
        chorus_phase_ += ch_hz * inv_sr_;
        if (chorus_phase_ >= 1.0) { chorus_phase_ -= 1.0; }

        if (sm_chorus_mix_ > kMarkIEffectMixBypassThreshold) {
            const double lfo_l = std::sin(2.0 * std::numbers::pi * chorus_phase_);
            const double lfo_r = std::cos(2.0 * std::numbers::pi * chorus_phase_);
            const double delay_ms_l = 7.5 + 3.8 * lfo_l;
            const double delay_ms_r = 9.2 + 3.8 * lfo_r;
            const double wet_l = read_delay_linear(chorus_buf_l_, delay_ms_l * 0.001 * sample_rate_);
            const double wet_r = read_delay_linear(chorus_buf_r_, delay_ms_r * 0.001 * sample_rate_);
            chorus_lp_l_ = flush_denormal(chorus_lp_l_ + chorus_lpf_a_ * (wet_l - chorus_lp_l_));
            chorus_lp_r_ = flush_denormal(chorus_lp_r_ + chorus_lpf_a_ * (wet_r - chorus_lp_r_));
            const double mix = sm_chorus_mix_ * 0.65;
            left = left * (1.0 - 0.35 * mix) + chorus_lp_l_ * mix;
            right = right * (1.0 - 0.35 * mix) + chorus_lp_r_ * mix;
        }
        chorus_write_ = (chorus_write_ + 1) & (kChorusBufferSize - 1);

        // 6. Vintage 4-Stage Optical Phaser
        const double ph_hz = mark_i_control_scale(MarkIParamId::PhaserRate).plain(p.phaser_rate);
        phaser_phase_ += ph_hz * inv_sr_;
        if (phaser_phase_ >= 1.0) { phaser_phase_ -= 1.0; }

        if (sm_phaser_mix_ > kMarkIEffectMixBypassThreshold) {
            const double lfo_l = 0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * phaser_phase_);
            const double lfo_r = 0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * (phaser_phase_ + 0.25));
            const double fc_l = 240.0 * std::pow(14.0, lfo_l);
            const double fc_r = 240.0 * std::pow(14.0, lfo_r);
            const double a_l = allpass_coeff(fc_l);
            const double a_r = allpass_coeff(fc_r);
            const double fb = p.phaser_feedback * 0.72;

            double yl = left + fb * phaser_fb_l_;
            double yr = right + fb * phaser_fb_r_;
            for (std::size_t s = 0; s < 4; ++s) {
                const double next_l = a_l * yl + phaser_ap_l_[s];
                phaser_ap_l_[s] = flush_denormal(yl - a_l * next_l);
                yl = next_l;

                const double next_r = a_r * yr + phaser_ap_r_[s];
                phaser_ap_r_[s] = flush_denormal(yr - a_r * next_r);
                yr = next_r;
            }
            phaser_fb_l_ = std::tanh(yl);
            phaser_fb_r_ = std::tanh(yr);
            const double mix = sm_phaser_mix_ * 0.55;
            left = left * (1.0 - mix) + yl * mix;
            right = right * (1.0 - mix) + yr * mix;
        }

        // 7. Studio 8-Line Householder FDN Stereo Reverb
        if (sm_reverb_mix_ > kMarkIEffectMixBypassThreshold) {
            if (!fdn_decay_cached_ || fdn_decay_ != p.reverb_decay) {
                const double rt60 = mark_i_control_scale(MarkIParamId::ReverbDecay).plain(p.reverb_decay);
                fdn_damping_ = 0.22 + 0.35 * (1.0 - p.reverb_decay);
                for (std::size_t i = 0; i < fdn_gains_.size(); ++i) {
                    const double g = std::pow(10.0, -3.0 * static_cast<double>(fdn_lengths_[i]) /
                                                   (rt60 * sample_rate_));
                    fdn_gains_[i] = std::clamp(g, 0.2, 0.96);
                }
                fdn_decay_ = p.reverb_decay;
                fdn_decay_cached_ = true;
            }
            const double damp = fdn_damping_;
            std::array<double, 8> outs{};
            double sum = 0.0;
            for (std::size_t i = 0; i < 8; ++i) {
                const double delayed = fdn_lines_[i][fdn_pos_[i]];
                fdn_lp_[i] = flush_denormal(delayed * (1.0 - damp) + fdn_lp_[i] * damp);
                outs[i] = fdn_lp_[i] * fdn_gains_[i];
                sum += outs[i];
            }
            const double householder = 0.25 * sum; // 2/N for N=8
            const double in_l = left * 0.35;
            const double in_r = right * 0.35;
            for (std::size_t i = 0; i < 8; ++i) {
                const double feed = (i & 1U) == 0 ? in_l : in_r;
                fdn_lines_[i][fdn_pos_[i]] = flush_denormal(feed + outs[i] - householder);
                if (++fdn_pos_[i] >= fdn_lengths_[i]) { fdn_pos_[i] = 0; }
            }
            const double rev_l = 0.36 * (outs[0] + outs[2] - outs[4] + outs[6]);
            const double rev_r = 0.36 * (outs[1] - outs[3] + outs[5] + outs[7]);
            const double mix = sm_reverb_mix_ * 0.70;
            left = left * (1.0 - 0.30 * mix) + rev_l * mix;
            right = right * (1.0 - 0.30 * mix) + rev_r * mix;
        }

        // 8. Master Volume + Transparent Soft Limiter
        // Factory presets are loudness-matched to a common phrase level
        // that leaves headroom for dense fortissimo chords.
        const double master = sm_vol_ * 1.25;
        left = soft_limit(left * master);
        right = soft_limit(right * master);
        return {left, right};
    }

    [[nodiscard]] double vibrato_led_level() const noexcept {
        return 0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * vib_phase_);
    }

private:
    [[nodiscard]] double smooth_mix(double current, double target) const noexcept {
        // Keep the preset's initial mix exact and avoid cutting the wet
        // signal at the host point. Snap only once the residual is tiny.
        const double difference = target - current;
        return std::abs(difference) < 1e-9 ? target : current + smooth_alpha_ * difference;
    }

    static constexpr std::size_t kChorusBufferSize = 8192; // Power of 2, >42ms even at 192kHz
    static constexpr std::size_t kMaxFdnDelay = 12288;     // Covers 2557 * 4 at 192kHz

    struct Biquad {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;

        void reset() noexcept { z1 = 0.0; z2 = 0.0; }
        [[nodiscard]] double process(double x) noexcept {
            const double y = b0 * x + z1;
            z1 = flush_denormal(b1 * x - a1 * y + z2);
            z2 = flush_denormal(b2 * x - a2 * y);
            return y;
        }
        void set_peaking(double fc, double q, double gain_db, double fs) noexcept {
            const double a = std::pow(10.0, gain_db / 40.0);
            const double w0 = 2.0 * std::numbers::pi * std::clamp(fc, 20.0, 0.45 * fs) / fs;
            const double alpha = std::sin(w0) / (2.0 * q);
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha / a;
            b0 = (1.0 + alpha * a) / a0;
            b1 = (-2.0 * cosw) / a0;
            b2 = (1.0 - alpha * a) / a0;
            a1 = (-2.0 * cosw) / a0;
            a2 = (1.0 - alpha / a) / a0;
        }
        void set_lowpass(double fc, double q, double fs) noexcept {
            const double w0 = 2.0 * std::numbers::pi * std::clamp(fc, 20.0, 0.45 * fs) / fs;
            const double alpha = std::sin(w0) / (2.0 * q);
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            b0 = ((1.0 - cosw) * 0.5) / a0;
            b1 = (1.0 - cosw) / a0;
            b2 = b0;
            a1 = (-2.0 * cosw) / a0;
            a2 = (1.0 - alpha) / a0;
        }
        void set_highpass(double fc, double q, double fs) noexcept {
            const double w0 = 2.0 * std::numbers::pi * std::clamp(fc, 20.0, 0.45 * fs) / fs;
            const double alpha = std::sin(w0) / (2.0 * q);
            const double cosw = std::cos(w0);
            const double a0 = 1.0 + alpha;
            b0 = ((1.0 + cosw) * 0.5) / a0;
            b1 = -(1.0 + cosw) / a0;
            b2 = b0;
            a1 = (-2.0 * cosw) / a0;
            a2 = (1.0 - alpha) / a0;
        }
    };

    [[nodiscard]] static double flush_denormal(double v) noexcept {
        return std::abs(v) < 1.0e-24 ? 0.0 : v;
    }

    [[nodiscard]] static double soft_limit(double x) noexcept {
        const double ax = std::abs(x);
        if (ax <= 0.85) { return x; }
        const double excess = ax - 0.85;
        const double limited = 0.85 + 0.14 * std::tanh(excess / 0.14);
        return x >= 0.0 ? limited : -limited;
    }

    [[nodiscard]] double tpt_g(double fc) const noexcept {
        const double g = std::tan(std::numbers::pi * std::clamp(fc, 20.0, 0.42 * sample_rate_) * inv_sr_);
        return g / (1.0 + g);
    }

    [[nodiscard]] double allpass_coeff(double fc) const noexcept {
        const double t = std::tan(std::numbers::pi * std::clamp(fc, 40.0, 0.42 * sample_rate_) * inv_sr_);
        return (1.0 - t) / (1.0 + t);
    }

    [[nodiscard]] double read_delay_linear(
        const std::array<double, kChorusBufferSize>& buf, double delay_samples) const noexcept {
        const double clamped = std::clamp(delay_samples, 1.0, static_cast<double>(kChorusBufferSize - 2));
        const auto d_int = static_cast<std::size_t>(clamped);
        const double frac = clamped - static_cast<double>(d_int);
        const std::size_t idx0 = (chorus_write_ - d_int) & (kChorusBufferSize - 1);
        const std::size_t idx1 = (idx0 - 1) & (kChorusBufferSize - 1);
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    [[nodiscard]] static unsigned cabinet_index(CabinetMode mode) noexcept {
        if (mode == CabinetMode::Suitcase4x12) { return 1; }
        if (mode == CabinetMode::TwinTubeAmp) { return 2; }
        return 0;
    }

    [[nodiscard]] double process_cabinet(double dry, CabinetMode mode) noexcept {
        const unsigned requested = cabinet_index(mode);
        const auto filter = [&](auto& bank) {
            double sample = dry;
            for (auto& stage : bank) { sample = stage.process(sample); }
            return sample;
        };
        if (!cabinet_initialized_) {
            cabinet_initialized_ = true;
            cabinet_target_ = requested;
            cabinet_weights_.fill(0.0);
            cabinet_weights_[requested] = 1.0;
        } else if (requested != cabinet_target_) {
            // Retarget from the currently audible blend, not the old endpoint.
            cabinet_fade_from_ = cabinet_weights_;
            cabinet_target_ = requested;
            cabinet_fade_remaining_ = cabinet_fade_frames_;
        }

        if (cabinet_fade_remaining_ != 0) {
            const double t = 1.0 - static_cast<double>(--cabinet_fade_remaining_) / cabinet_fade_frames_;
            for (std::size_t i = 0; i < cabinet_weights_.size(); ++i) {
                cabinet_weights_[i] = (1.0 - t) * cabinet_fade_from_[i] +
                                      (i == cabinet_target_ ? t : 0.0);
            }
            if (cabinet_fade_remaining_ == 0) {
                if (cabinet_target_ != 1) { for (auto& stage : cab_suitcase_) { stage.reset(); } }
                if (cabinet_target_ != 2) { for (auto& stage : cab_twin_) { stage.reset(); } }
            }
        }

        // The settled path processes just the selected chain and is bit-for-bit
        // the same as a fixed cabinet selected before the first sample.
        if (cabinet_fade_remaining_ == 0) {
            if (cabinet_target_ == 1) { return filter(cab_suitcase_); }
            if (cabinet_target_ == 2) { return filter(cab_twin_); }
            return dry;
        }

        double mixed = cabinet_weights_[0] * dry;
        if (cabinet_weights_[1] > 0.0) { mixed += cabinet_weights_[1] * filter(cab_suitcase_); }
        if (cabinet_weights_[2] > 0.0) { mixed += cabinet_weights_[2] * filter(cab_twin_); }
        return mixed;
    }

    void configure_cabinets() noexcept {
        // Suitcase 4x12 Cabinet: warm low-mid resonance, gentle speaker scoop & top rolloff
        cab_suitcase_[0].set_highpass(48.0, 0.72, sample_rate_);
        cab_suitcase_[1].set_peaking(125.0, 1.1, 2.8, sample_rate_);
        cab_suitcase_[2].set_peaking(1650.0, 1.2, 1.6, sample_rate_);
        cab_suitcase_[3].set_lowpass(5400.0, 0.75, sample_rate_);

        // Twin Tube Amp: tighter bass, glassy upper-mid sparkle, open-back 2x12 rolloff
        cab_twin_[0].set_highpass(68.0, 0.80, sample_rate_);
        cab_twin_[1].set_peaking(420.0, 0.9, -2.2, sample_rate_);
        cab_twin_[2].set_peaking(2650.0, 1.3, 3.2, sample_rate_);
        cab_twin_[3].set_lowpass(6600.0, 0.82, sample_rate_);
    }

    double sample_rate_ = 48000.0;
    double inv_sr_ = 1.0 / 48000.0;
    double smooth_alpha_ = 0.002;
    double bass_g_ = 0.0;
    double treble_g_ = 0.0;
    double dc_coeff_ = 0.998;
    double dc_x_ = 0.0;
    double dc_y_ = 0.0;
    double bass_s_ = 0.0;
    double treble_s_ = 0.0;

    std::array<Biquad, 4> cab_suitcase_{};
    std::array<Biquad, 4> cab_twin_{};
    std::array<double, 3> cabinet_weights_{};
    std::array<double, 3> cabinet_fade_from_{};
    unsigned cabinet_target_ = 0;
    unsigned cabinet_fade_frames_ = 576;
    unsigned cabinet_fade_remaining_ = 0;
    bool cabinet_initialized_ = false;

    double vib_phase_ = 0.0;
    double chorus_phase_ = 0.0;
    std::size_t chorus_write_ = 0;
    std::array<double, kChorusBufferSize> chorus_buf_l_{};
    std::array<double, kChorusBufferSize> chorus_buf_r_{};
    double chorus_lpf_a_ = 0.5;
    double chorus_lp_l_ = 0.0;
    double chorus_lp_r_ = 0.0;

    double phaser_phase_ = 0.0;
    std::array<double, 4> phaser_ap_l_{};
    std::array<double, 4> phaser_ap_r_{};
    double phaser_fb_l_ = 0.0;
    double phaser_fb_r_ = 0.0;

    std::array<std::array<double, kMaxFdnDelay>, 8> fdn_lines_{};
    std::array<std::size_t, 8> fdn_lengths_{};
    std::array<std::size_t, 8> fdn_pos_{};
    std::array<double, 8> fdn_lp_{};
    std::array<double, 8> fdn_gains_{};
    double fdn_decay_ = 0.0;
    double fdn_damping_ = 0.0;
    bool fdn_decay_cached_ = false;

    bool sm_initialized_ = false;
    double sm_bass_ = 1.0;
    double sm_treble_ = 1.0;
    double sm_drive_ = 0.25;
    double sm_vib_depth_ = 0.45;
    double sm_vol_ = 0.78;
    double sm_chorus_mix_ = 0.0;
    double sm_phaser_mix_ = 0.0;
    double sm_reverb_mix_ = 0.0;
};

} // namespace rhodes
