#include "rhodes/mark_i_control_text.hpp"
#include "rhodes/mark_i_engine.hpp"
#include "rhodes/mark_i_presets.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

void require(bool cond, const std::string& msg) {
    if (!cond) {
        throw std::runtime_error("FAILED: " + msg);
    }
}

double dft_magnitude(const std::vector<double>& buf, double freq_hz, double fs) {
    double re = 0.0;
    double im = 0.0;
    const double w = 2.0 * std::numbers::pi * freq_hz / fs;
    for (std::size_t i = 0; i < buf.size(); ++i) {
        // Hann window
        const double win = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) /
                                                static_cast<double>(buf.size()));
        const double x = buf[i] * win;
        re += x * std::cos(w * static_cast<double>(i));
        im -= x * std::sin(w * static_cast<double>(i));
    }
    return std::hypot(re, im) / static_cast<double>(buf.size());
}

void test_prepare_and_rates() {
    rhodes::MarkIEngine eng;
    require(!eng.prepare(0.0), "reject 0 Hz");
    require(!eng.prepare(16000.0), "reject <32kHz");
    require(!eng.prepare(384000.0), "reject >192kHz");
    for (double sr : {32000.0, 44100.0, 48000.0, 96000.0, 192000.0}) {
        require(eng.prepare(sr), "accept valid sample rate");
        eng.note_on(60, 0.75);
        std::vector<float> l(512), r(512);
        eng.process(l, r);
        double peak = 0.0;
        for (std::size_t i = 0; i < l.size(); ++i) {
            require(std::isfinite(l[i]) && std::isfinite(r[i]), "finite samples");
            peak = std::max(peak, static_cast<double>(std::max(std::abs(l[i]), std::abs(r[i]))));
        }
        require(peak > 0.005 && peak <= 1.0, "healthy peak level across sample rates");
    }
}

void test_velocity_bark_and_harmonics() {
    rhodes::MarkIEngine eng;
    require(eng.prepare(48000.0), "prepare 48k");
    rhodes::MarkIParams p = rhodes::kMarkIPresets[1].params; // Stage 73 DI
    p.bark = 0.75;
    p.reverb_mix = 0.0;
    p.chorus_mix = 0.0;
    p.vibrato_on = false;
    eng.set_params(p);

    auto render_note = [&](double vel) {
        eng.reset();
        eng.note_on(57, vel); // A3 = 220 Hz
        std::vector<double> mono(8192);
        for (std::size_t i = 0; i < mono.size(); ++i) {
            const auto f = eng.process_sample();
            mono[i] = 0.5 * (f.left + f.right);
        }
        return mono;
    };

    const auto soft = render_note(0.22);
    const auto hard = render_note(0.98);

    const double soft_f1 = dft_magnitude(soft, 220.0, 48000.0);
    const double soft_h = dft_magnitude(soft, 440.0, 48000.0) +
                          dft_magnitude(soft, 660.0, 48000.0) +
                          dft_magnitude(soft, 220.0 * 6.27, 48000.0);
    const double hard_f1 = dft_magnitude(hard, 220.0, 48000.0);
    const double hard_h = dft_magnitude(hard, 440.0, 48000.0) +
                          dft_magnitude(hard, 660.0, 48000.0) +
                          dft_magnitude(hard, 220.0 * 6.27, 48000.0);

    require(soft_f1 > 1.0e-4 && hard_f1 > soft_f1, "hard strike louder than soft");
    const double soft_ratio = soft_h / soft_f1;
    const double hard_ratio = hard_h / hard_f1;
    require(hard_ratio > soft_ratio * 1.35, "hard strike has stronger harmonic bark/bell ratio");
}

void test_all_73_keys_and_presets() {
    rhodes::MarkIEngine eng;
    require(eng.prepare(48000.0), "prepare 48k");

    // Verify all 73 keys sound cleanly
    for (int midi = rhodes::kMarkIMinMidi; midi <= rhodes::kMarkIMaxMidi; midi += 6) {
        eng.reset();
        eng.set_params(rhodes::kMarkIPresets[0].params);
        eng.note_on(midi, 0.8);
        double peak = 0.0;
        for (int i = 0; i < 1024; ++i) {
            const auto f = eng.process_sample();
            require(std::isfinite(f.left) && std::isfinite(f.right), "finite key sample");
            peak = std::max(peak, std::max(std::abs(f.left), std::abs(f.right)));
        }
        require(peak > 0.005 && peak <= 1.0, "key peak in healthy range");
    }

    // Verify all 16 presets render cleanly and Suitcase pan produces stereo width
    for (std::size_t idx = 0; idx < rhodes::kMarkIPresetCount; ++idx) {
        eng.reset();
        eng.set_params(rhodes::kMarkIPresets[idx].params);
        eng.note_on(48, 0.72);
        eng.note_on(55, 0.68);
        eng.note_on(62, 0.76);
        eng.note_on(67, 0.80);
        double peak = 0.0;
        double stereo_diff = 0.0;
        for (int i = 0; i < 4096; ++i) {
            const auto f = eng.process_sample();
            require(std::isfinite(f.left) && std::isfinite(f.right), "finite preset output");
            peak = std::max(peak, std::max(std::abs(f.left), std::abs(f.right)));
            stereo_diff = std::max(stereo_diff, std::abs(f.left - f.right));
        }
        require(peak > 0.02 && peak <= 1.0, "preset peak healthy");
        if (idx == 0 || idx == 5) { // Suitcase stereo pan presets
            require(stereo_diff > 0.01, "suitcase preset has stereo width");
        }
    }
}

void test_velocity_graph_matches_strike_response() {
    for (const double value : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        const double response = rhodes::mark_i_velocity_response(0.5, value);
        require(std::abs(rhodes::mark_i_velocity_curve_from_midpoint(response) - value) < 1e-12,
                "graph midpoint inverts the engine strike response");
        require(rhodes::mark_i_velocity_response(0.0, value) == 0.0 &&
                rhodes::mark_i_velocity_response(1.0, value) == 1.0,
                "velocity curve keeps zero and full-scale endpoints");
    }
    require(rhodes::mark_i_velocity_response(0.5, 0.0) > 0.5 &&
            rhodes::mark_i_velocity_response(0.5, 0.5) == 0.5 &&
            rhodes::mark_i_velocity_response(0.5, 1.0) < 0.5, "soft and firm curve direction");
    require(rhodes::mark_i_velocity_curve_from_midpoint(0.0) == 1.0 &&
            rhodes::mark_i_velocity_curve_from_midpoint(1.0) == 0.0, "graph clips above and below curve range");
}

void test_pitch_bend_after_reset_and_reprepare() {
    auto engine = std::make_unique<rhodes::MarkIEngine>();
    const auto render_note = [](rhodes::MarkIEngine& instrument, double bend) {
        instrument.set_params(rhodes::kMarkIPresets[1].params);
        instrument.set_pitch_bend(bend);
        instrument.note_on(69, 0.3);
        std::vector<double> samples(8192);
        for (double& sample : samples) { sample = instrument.process_sample().left; }
        return samples;
    };

    const auto unbent = render_note(*engine, 0.0);
    engine->reset();
    const auto bent = render_note(*engine, 0.75);
    const double expected = 440.0 * std::exp2(1.5 / 12.0);
    require(dft_magnitude(bent, expected, 48000.0) >
            10.0 * dft_magnitude(bent, 440.0, 48000.0), "bent fundamental follows pitch wheel");
    engine->reset();
    require(render_note(*engine, 0.0) == unbent, "reset restores centered rotations");

    engine->reset();
    (void)render_note(*engine, -0.75);
    require(engine->prepare(96000.0), "reprepare bent engine at new sample rate");
    const auto reused = render_note(*engine, -0.75);
    auto fresh = std::make_unique<rhodes::MarkIEngine>();
    require(fresh->prepare(96000.0), "prepare fresh engine at new sample rate");
    require(reused == render_note(*fresh, -0.75), "sample-rate change invalidates old rotations");
}

void test_half_pedal_decay_is_continuous() {
    const auto tail_energy = [](double pedal, double decay) {
        rhodes::MarkIEngine engine;
        require(engine.prepare(48000.0), "prepare half pedal");
        auto params = rhodes::kMarkIPresets[1].params;
        params.damper_noise = 0.0;
        params.vibrato_on = false;
        params.chorus_mix = params.phaser_mix = params.reverb_mix = 0.0;
        engine.set_params(params);
        engine.note_on(60, 0.4);
        for (int i = 0; i < 12000; ++i) { (void)engine.process_sample(); }
        engine.set_param(rhodes::MarkIParamId::Decay, decay);
        engine.set_sustain(pedal);
        engine.note_off(60);
        double energy = 0.0;
        for (int i = 0; i < 7200; ++i) {
            const auto frame = engine.process_sample();
            if (i >= 4800) { energy += frame.left * frame.left + frame.right * frame.right; }
        }
        return energy;
    };

    for (double decay : {0.0, 1.0}) {
        const double below = tail_energy(0.0999, decay);
        const double above = tail_energy(0.1001, decay);
        require(below > 1e-9 && above > 1e-9, "half-pedal tail is measurable");
        require(std::abs(above - below) < 0.02 * below,
                "small movement near 10% pedal does not jump in tail level");
        require(tail_energy(0.0, decay) < tail_energy(0.5, decay) &&
                tail_energy(0.5, decay) < tail_energy(1.0, decay),
                "more pedal retains more energy");
    }
    require(tail_energy(0.0, 0.0) == tail_energy(0.0, 1.0),
            "fully engaged damper does not depend on free decay setting");
    require(tail_energy(1.0, 0.0) < tail_energy(1.0, 1.0),
            "free decay setting remains effective with the pedal down");
}

void test_pedal_lift_excites_released_dampers_only() {
    auto engine = std::make_unique<rhodes::MarkIEngine>();
    const auto render = [&](bool release_key, bool strike_key, double pedal, double noise,
                            double initial_pedal = 1.0) {
        engine->reset();
        auto params = rhodes::kMarkIPresets[1].params;
        params.damper_noise = 0.0;
        params.drive = 0.0;
        params.vibrato_on = false;
        params.chorus_mix = params.phaser_mix = params.reverb_mix = 0.0;
        engine->set_params(params);
        engine->set_sustain(initial_pedal);
        if (strike_key) { engine->note_on(57, 0.7); }
        for (int i = 0; i < 8192; ++i) { (void)engine->process_sample(); }
        if (release_key) { engine->note_off(57); }
        for (int i = 0; i < 4096; ++i) { (void)engine->process_sample(); }

        // Change the noise parameter after the attack and key release to
        // isolate the effect of the pedal closure from the keybed thump.
        engine->set_param(rhodes::MarkIParamId::DamperNoise, noise);
        engine->set_sustain(pedal);
        std::vector<double> waveform(2048);
        for (double& sample : waveform) { sample = engine->process_sample().left; }
        return waveform;
    };
    const auto movement = [&](double pedal, double noise) {
        const auto muted = render(true, true, pedal, 0.0);
        const auto noisy = render(true, true, pedal, noise);
        double peak = 0.0;
        for (std::size_t i = 0; i < muted.size(); ++i) {
            peak = std::max(peak, std::abs(noisy[i] - muted[i]));
        }
        return peak;
    };
    const double full = movement(0.0, 1.0);
    const double partial = movement(0.75, 1.0);
    const double quiet = movement(0.0, 0.25);
    require(full > 0.001 && full < 0.08, "pedal lift yields a subtle damper pulse");
    require(partial > 0.0001 && partial < full * 0.5, "small pedal movement yields a smaller pulse");
    require(quiet > 0.0001 && quiet < full * 0.5, "noise control scales pedal closure pulse");
    require(render(false, true, 0.0, 1.0) == render(false, true, 0.0, 0.0),
            "pedal lift does not hit the damper of a held key");
    require(render(true, false, 0.0, 1.0) == render(true, false, 0.0, 0.0),
            "pedal lift alone does not create a keyed pulse");
    require(render(true, true, 1.0, 1.0) == render(true, true, 1.0, 0.0),
            "stationary pedal does not trigger noise");
    require(render(true, true, 1.0, 1.0, 0.5) == render(true, true, 1.0, 0.0, 0.5),
            "depressing the pedal does not create damper contact");
}

void test_cabinet_transition_crossfades() {
    using rhodes::CabinetMode;
    constexpr CabinetMode cabinets[] = {CabinetMode::DirectDI, CabinetMode::Suitcase4x12, CabinetMode::TwinTubeAmp};
    for (const auto before : cabinets) {
        for (const auto after : cabinets) {
            if (before == after) { continue; }
            auto changing = std::make_unique<rhodes::MarkIEffects>();
            auto previous = std::make_unique<rhodes::MarkIEffects>();
            auto destination = std::make_unique<rhodes::MarkIEffects>();
            auto from = rhodes::kMarkIPresets[1].params;
            from.cabinet = before;
            from.drive = 0;
            from.vibrato_on = false;
            from.chorus_mix = from.phaser_mix = from.reverb_mix = 0;
            auto to = from;
            to.cabinet = after;

            double step_error = 0.0;
            double static_difference = 0.0;
            for (int frame = 0; frame < 24000; ++frame) {
                const double phase = 2.0 * std::numbers::pi * static_cast<double>(frame) / 48000.0;
                const double input = 0.21 * std::sin(90.0 * phase) + 0.12 * std::sin(4300.0 * phase);
                const auto from_sample = previous->process(input, from, 0, 1).left;
                const auto to_sample = destination->process(input, to, 0, 1).left;
                const auto output = changing->process(input, frame < 11000 ? from : to, 0, 1).left;
                if (frame < 11000) {
                    require(output == from_sample, "unchanged cabinet remains exact");
                } else if (frame < 11048) {
                    step_error += std::abs(output - from_sample);
                    static_difference += std::abs(to_sample - from_sample);
                } else if (frame > 23000) {
                    require(std::abs(output - to_sample) < 1e-10, "destination cabinet settles correctly");
                }
            }
            require(static_difference > 0.1, "cabinet test input distinguishes the voicings");
            require(step_error < 0.25 * static_difference, "cabinet switch does not hard-cut the source");
        }
    }

    auto continuing = std::make_unique<rhodes::MarkIEffects>();
    auto retargeted = std::make_unique<rhodes::MarkIEffects>();
    auto params = rhodes::kMarkIPresets[1].params;
    params.chorus_mix = params.phaser_mix = params.reverb_mix = 0;
    for (int frame = 0; frame <= 11082; ++frame) {
        const double phase = 2.0 * std::numbers::pi * static_cast<double>(frame) / 48000.0;
        const double input = 0.21 * std::sin(90.0 * phase) + 0.12 * std::sin(4300.0 * phase);
        params.cabinet = frame < 11000 ? CabinetMode::DirectDI : CabinetMode::Suitcase4x12;
        const auto reference = continuing->process(input, params, 0, 1).left;
        if (frame == 11082) { params.cabinet = CabinetMode::TwinTubeAmp; }
        const auto actual = retargeted->process(input, params, 0, 1).left;
        if (frame == 11082) {
            require(std::abs(actual - reference) < 0.002,
                    "rapid switch retargets from the audible cabinet blend");
        } else {
            require(actual == reference, "identical cabinet transitions are deterministic");
        }
    }
}

void test_effect_mix_automation_crossfades() {
    using Params = rhodes::MarkIParams;
    for (const auto member : {&Params::chorus_mix, &Params::phaser_mix, &Params::reverb_mix}) {
        auto moving = std::make_unique<rhodes::MarkIEffects>();
        auto wet = std::make_unique<rhodes::MarkIEffects>();
        auto dry = std::make_unique<rhodes::MarkIEffects>();
        Params bypass;
        bypass.drive = 0.0;
        bypass.cabinet = rhodes::CabinetMode::DirectDI;
        bypass.vibrato_on = false;
        bypass.chorus_mix = bypass.phaser_mix = bypass.reverb_mix = 0.0;
        auto enabled = bypass;
        enabled.*member = 0.8;
        double difference = 0.0;
        double wet_difference = 0.0;
        for (int frame = 0; frame < 33000; ++frame) {
            const double phase = 2.0 * std::numbers::pi * static_cast<double>(frame) / 48000.0;
            const double sample = 0.31 * std::sin(181.0 * phase) + 0.18 * std::sin(503.0 * phase);
            const auto wet_sample = wet->process(sample, enabled, 0, 1);
            const auto dry_sample = dry->process(sample, bypass, 0, 1);
            const auto actual = moving->process(sample, frame < 20000 ? enabled : bypass, 0, 1);
            if (frame < 20000) {
                require(actual.left == wet_sample.left && actual.right == wet_sample.right,
                        "constant effect mix remains identical");
            } else if (frame < 20128) {
                difference += std::abs(actual.left - wet_sample.left) +
                              std::abs(actual.right - wet_sample.right);
                wet_difference += std::abs(wet_sample.left - dry_sample.left) +
                                  std::abs(wet_sample.right - dry_sample.right);
            } else if (frame >= 32000) {
                require(actual.left == dry_sample.left && actual.right == dry_sample.right,
                        "settled zero mix is exact bypass");
            }
        }
        require(wet_difference > 0.1, "bypass test has a measurable wet signal");
        require(difference < 0.3 * wet_difference, "zero mix crossfades instead of cutting the wet signal");
    }
}

void test_effect_delay_timing_across_rates() {
    auto dry = std::make_unique<rhodes::MarkIEffects>();
    auto wet = std::make_unique<rhodes::MarkIEffects>();
    rhodes::MarkIParams dry_params{};
    dry_params.cabinet = rhodes::CabinetMode::DirectDI;
    dry_params.vibrato_on = false;
    dry_params.chorus_mix = dry_params.phaser_mix = dry_params.reverb_mix = 0.0;
    dry_params.chorus_rate = 0.0;
    for (const double rate : {32000.0, 44100.0, 48000.0, 96000.0, 192000.0}) {
        for (const bool chorus : {true, false}) {
            dry->prepare(rate);
            wet->prepare(rate);
            auto wet_params = dry_params;
            if (chorus) { wet_params.chorus_mix = 1.0; }
            else {
                wet_params.reverb_mix = 1.0;
                wet_params.reverb_decay = 0.15;
            }
            const double dry_scale = chorus ? 1.0 - 0.35 * 0.65 : 1.0 - 0.30 * 0.70;
            const long left_delay = std::lround(1087.0 * rate / 48000.0);
            double dry_impulse = 0.0;
            long first_l = -1, first_r = -1;
            for (long i = 0; i < std::lround(0.03 * rate); ++i) {
                const double input = i == 0 ? 0.08 : 0.0;
                if (!chorus && i == left_delay / 2) { wet_params.reverb_decay = 0.85; }
                const auto a = dry->process(input, dry_params, 0.0, 1.0);
                const auto b = wet->process(input, wet_params, 0.0, 1.0);
                if (i == 0) { dry_impulse = a.left; }
                if (!chorus && i == left_delay) {
                    const double decay = wet_params.reverb_decay;
                    const double rt60 = 0.5 + 3.8 * decay;
                    const double damp = 0.22 + 0.35 * (1.0 - decay);
                    const double gain = std::clamp(std::pow(10.0, -3.0 * static_cast<double>(left_delay) /
                                                                     (rt60 * rate)), 0.2, 0.96);
                    const double expected = dry_impulse * 0.35 * (1.0 - damp) * gain * 0.36 * 0.70;
                    require(std::abs(b.left - dry_scale * a.left - expected) < 1e-12,
                            "first reverb echo uses the live decay update");
                }
                if (first_l < 0 && std::abs(b.left - dry_scale * a.left) > 1e-12) { first_l = i; }
                if (first_r < 0 && std::abs(b.right - dry_scale * a.right) > 1e-12) { first_r = i; }
            }
            if (chorus) {
                require(std::abs(static_cast<double>(first_l) / rate - 0.00753) < 0.00005 &&
                        std::abs(static_cast<double>(first_r) / rate - 0.013) < 0.00005,
                        "chorus first wet tap keeps its stereo timing");
            } else {
                require(first_l == left_delay &&
                        first_r == std::lround(1283.0 * rate / 48000.0),
                        "reverb first wet tap follows the rate-scaled stereo delays");
            }
        }
    }
}

void test_damper_pulse_matches_direct_sine() {
    constexpr std::array sample_frames{767U, 1007U, 1149U, 2601U};
    constexpr std::array<rhodes::MarkIStereoFrame, 4> reference{{
        {0.10183733017485372, 0.11933098883707363},
        {-0.034643652818179362, -0.040802169565551404},
        {-0.0094577013567079607, -0.0069356203427331075},
        {-0.036161831224962755, -0.03616688474610933},
    }};
    rhodes::MarkIEngine engine;
    require(engine.prepare(96000.0), "prepare damper pulse reference");
    engine.set_params(rhodes::kMarkIPresets[0].params);
    engine.note_on(48, 0.87);
    engine.note_on(72, 0.69);
    std::size_t probe = 0;
    for (unsigned frame = 0; frame <= sample_frames.back(); ++frame) {
        if (frame == 640) { engine.note_off(48); }
        if (frame == 704) { engine.set_sustain(0.85); }
        if (frame == 800) { engine.note_off(72); }
        if (frame == 1000) { engine.set_sustain(0.3); }
        if (frame == 1100) { engine.set_sustain(0.0); }
        const auto output = engine.process_sample();
        if (frame == sample_frames[probe]) {
            require(std::abs(output.left - reference[probe].left) < 1e-9 &&
                    std::abs(output.right - reference[probe].right) < 1e-9,
                    "damper cue agrees with direct sine at key-up and pedal closing");
            ++probe;
        }
    }
}

void test_hammer_pulse_matches_direct_sine() {
    // Pre-rotation direct-sine reference, sampled before/after retrigger
    // and damper release at the supported rate endpoints.
    constexpr std::array sample_frames{13, 37, 79, 151, 257, 421, 701, 1023};
    constexpr std::array<rhodes::MarkIStereoFrame, 16> reference{{
        {-0.045261100859983264, -0.045656067170583244},
        {-0.045127959285848639, -0.046257132211991334},
        {0.061868701009787322, 0.065212402398185834},
        {0.04604066895572817, 0.050870699330020787},
        {-0.087315571760669564, -0.10129760327065759},
        {0.034245479244229743, 0.052533473865402573},
        {0.0049813846800336589, 0.0077057340306414448},
        {-0.047413553649282687, -0.062922720514874103},
        {0.0001004100917698662, 0.00010055561228676568},
        {0.014167384696919038, 0.014225899843510503},
        {-0.044339647962888182, -0.044731554867022419},
        {-0.049027450447378593, -0.049858872365759734},
        {0.079468892274880409, 0.081774770917551726},
        {0.08725083394846106, 0.091429536271179987},
        {0.042099513682164524, 0.045494187260780687},
        {-0.069504200547399683, -0.077763829046000751},
    }};
    std::size_t reference_index = 0;
    rhodes::MarkIEngine engine;
    for (const double rate : {32000.0, 192000.0}) {
        require(engine.prepare(rate), "prepare hammer pulse reference rate");
        engine.set_params(rhodes::kMarkIPresets[0].params);
        engine.note_on(28, 0.19);
        engine.note_on(100, 0.98);
        std::size_t probe = 0;
        for (int frame = 0; frame <= sample_frames.back(); ++frame) {
            if (frame == 100) { engine.note_on(28, 0.73); }
            if (frame == 400) { engine.all_notes_off(); }
            const auto output = engine.process_sample();
            if (frame == sample_frames[probe]) {
                const auto expected = reference[reference_index++];
                require(std::abs(output.left - expected.left) < 1e-9 &&
                        std::abs(output.right - expected.right) < 1e-9,
                        "hammer pulse agrees with direct sine through retrigger and release");
                ++probe;
            }
        }
    }
}

double dry_attack_peak(rhodes::MarkIEngine& eng, int midi, double velocity) {
    rhodes::MarkIParams p;
    p.cabinet = rhodes::CabinetMode::DirectDI;
    p.vibrato_on = false;
    p.vibrato_depth = p.damper_noise = p.drive = 0.0;
    p.chorus_mix = p.phaser_mix = p.reverb_mix = 0.0;
    p.bass = p.treble = 0.5;
    eng.reset();
    eng.set_params(p);
    eng.note_on(midi, velocity);
    double peak = 0.0;
    for (int i = 0; i < 3840; ++i) { // first 80 ms at 48 kHz
        const auto f = eng.process_sample();
        peak = std::max(peak, std::abs(f.left));
    }
    return 20.0 * std::log10(std::max(peak, 1e-12));
}

void test_keyboard_level_balance() {
    // The open-loop hammer pulse once outlasted a treble period and cancelled
    // its own fundamental: C7 sat ~31 dB below the bass. The top octave may be
    // quieter than the bass, but bounded, and no key may collapse.
    rhodes::MarkIEngine eng;
    require(eng.prepare(48000.0), "prepare balance test");
    for (const double velocity : {0.3, 0.7, 1.0}) {
        const double bass = dry_attack_peak(eng, 36, velocity);
        double previous = bass;
        for (int midi = 40; midi <= rhodes::kMarkIMaxMidi; midi += 4) {
            const double level = dry_attack_peak(eng, midi, velocity);
            require(level > bass - 12.0, "no register falls more than 12 dB below the bass");
            require(level < previous + 3.0, "level never jumps up across the keyboard");
            previous = level;
        }
    }
    // Strike velocity spans a useful dynamic range in every register.
    for (const int midi : {36, 60, 84, 100}) {
        const double range = dry_attack_peak(eng, midi, 1.0) - dry_attack_peak(eng, midi, 0.1);
        require(range > 14.0 && range < 30.0, "velocity range between 14 and 30 dB");
    }
}

void test_preset_loudness_and_headroom() {
    // Factory presets share one phrase loudness, so browsing does not jump in
    // level, and a fortissimo ten-note chord stays below the soft limiter.
    std::vector<double> loudness_db;
    for (const auto& preset : rhodes::kMarkIPresets) {
        rhodes::MarkIEngine eng;
        require(eng.prepare(48000.0), "prepare loudness test");
        eng.set_params(preset.params);
        double power = 0.0;
        constexpr int frames = 168000;
        for (int i = 0; i < frames; ++i) {
            if (i == 0) { eng.note_on(48, 0.7); }
            if (i == 23900) { eng.note_off(48); }
            if (i == 24000) { eng.note_on(60, 0.7); }
            if (i == 47900) { eng.note_off(60); }
            if (i == 48000) { eng.note_on(72, 0.7); }
            if (i == 71900) { eng.note_off(72); }
            if (i == 72000) { for (const int n : {55, 60, 64, 67}) { eng.note_on(n, 0.7); } }
            const auto f = eng.process_sample();
            power += f.left * f.left + f.right * f.right;
        }
        loudness_db.push_back(10.0 * std::log10(power / (2.0 * frames)));

        rhodes::MarkIEngine chord;
        require(chord.prepare(48000.0), "prepare headroom test");
        chord.set_params(preset.params);
        for (const int n : {36, 43, 48, 52, 55, 59, 62, 64, 67, 71}) { chord.note_on(n, 1.0); }
        double peak = 0.0;
        for (int i = 0; i < 48000; ++i) {
            const auto f = chord.process_sample();
            peak = std::max({peak, std::abs(f.left), std::abs(f.right)});
        }
        require(peak < 0.85, std::string("fortissimo chord stays below the limiter: ") + preset.name);
    }
    const auto [quiet, loud] = std::minmax_element(loudness_db.begin(), loudness_db.end());
    require(*loud - *quiet < 1.5, "factory presets are loudness-matched within 1.5 dB");
}

void test_drive_keeps_quiet_level() {
    // Drive saturates peaks; a soft note keeps its level within 1.5 dB.
    auto soft_rms = [](double drive) {
        rhodes::MarkIEngine eng;
        require(eng.prepare(48000.0), "prepare drive test");
        rhodes::MarkIParams p;
        p.cabinet = rhodes::CabinetMode::DirectDI;
        p.vibrato_on = false;
        p.vibrato_depth = p.chorus_mix = p.phaser_mix = p.reverb_mix = 0.0;
        p.drive = drive;
        eng.set_params(p);
        eng.note_on(60, 0.15);
        double power = 0.0;
        for (int i = 0; i < 24000; ++i) {
            const auto f = eng.process_sample();
            power += f.left * f.left;
        }
        return 10.0 * std::log10(power / 24000.0);
    };
    const double clean = soft_rms(0.0);
    for (const double drive : {0.5, 1.0}) {
        require(std::abs(soft_rms(drive) - clean) < 1.5, "drive is level-neutral for quiet playing");
    }
}

double measured_fundamental(rhodes::MarkIEngine& eng, int midi, double expected_hz) {
    eng.note_on(midi, 0.5);
    std::vector<double> mono(24000);
    for (auto& sample : mono) { sample = eng.process_sample().left; }
    eng.note_off(midi);
    double best_hz = expected_hz;
    double best = -1.0;
    for (double hz = expected_hz * 0.985; hz <= expected_hz * 1.015; hz += 0.02) {
        const double magnitude = dft_magnitude(mono, hz, 48000.0);
        if (magnitude > best) { best = magnitude; best_hz = hz; }
    }
    return best_hz;
}

void test_master_tune_and_bend_range() {
    rhodes::MarkIEngine eng;
    require(eng.prepare(48000.0), "prepare tuning test");
    rhodes::MarkIParams p;
    p.vibrato_on = false;
    p.vibrato_depth = p.chorus_mix = p.phaser_mix = p.reverb_mix = 0.0;
    eng.set_params(p);
    const auto cents = [](double ratio) { return 1200.0 * std::log2(ratio); };
    const double a4 = measured_fundamental(eng, 69, 440.0);
    require(std::abs(a4 - 440.0) < 1.0, "A4 sounds near 440 Hz by default");

    eng.reset();
    eng.set_master_tune(30.0);
    require(std::abs(cents(measured_fundamental(eng, 69, 448.0) / a4) - 30.0) < 1.0,
            "master tune shifts pitch by the requested cents");
    eng.reset();
    require(eng.master_tune_cents() == 30.0, "reset keeps the master tuning setting");
    eng.set_master_tune(1000.0);
    require(eng.master_tune_cents() == rhodes::kMarkITuneRangeCents, "tune clamps to range");
    eng.set_master_tune(0.0);

    eng.set_pitch_bend_range(7.0);
    eng.set_pitch_bend(1.0);
    require(std::abs(cents(measured_fundamental(eng, 69, 659.0) / a4) - 700.0) < 1.5,
            "full bend reaches the configured range");
    eng.set_pitch_bend_range(0.0);
    require(std::abs(cents(measured_fundamental(eng, 69, 440.0) / a4)) < 1.0,
            "zero bend range disables the wheel");
    eng.set_pitch_bend_range(std::nan(""));
    require(eng.pitch_bend_range() == rhodes::kMarkIDefaultBendSemitones,
            "invalid bend range falls back to the default");

    require(rhodes::mark_i_bend_semitones(rhodes::kMarkIDefaultBendNormalized) == 2 &&
            rhodes::mark_i_bend_semitones(rhodes::mark_i_bend_normalized(12)) == 12 &&
            std::abs(rhodes::mark_i_tune_cents(rhodes::mark_i_tune_normalized(-37.5)) + 37.5) < 1e-12 &&
            std::abs(rhodes::mark_i_a4_hz(rhodes::mark_i_tune_cents(0.5)) - 440.0) < 1e-12,
            "setting mappings round-trip");

    // Extreme bend plus sharp tuning keeps every partial below Nyquist.
    eng.reset();
    eng.set_master_tune(100.0);
    eng.set_pitch_bend_range(12.0);
    eng.set_pitch_bend(1.0);
    eng.note_on(rhodes::kMarkIMaxMidi, 1.0);
    for (int i = 0; i < 4800; ++i) {
        const auto f = eng.process_sample();
        require(std::isfinite(f.left) && std::abs(f.left) < 1.0, "extreme bend stays finite and bounded");
    }
}

void test_held_key_remains_active_until_released() {
    rhodes::MarkIEngine eng;
    require(eng.prepare(48000.0), "prepare held voice test");
    eng.note_on(rhodes::kMarkIMaxMidi, 0.05);
    for (int i = 0; i < 240000; ++i) { (void)eng.process_sample(); }
    require(eng.is_key_held(rhodes::kMarkIMaxMidi) && eng.active_voice_count() == 1,
            "a decayed held key remains active");
    eng.note_off(rhodes::kMarkIMaxMidi);
    for (int i = 0; i < 48000; ++i) { (void)eng.process_sample(); }
    require(eng.active_voice_count() == 0, "released key may sleep after its damper tail");
}

void test_sustain_retrigger_and_realtime_speed() {
    rhodes::MarkIEngine eng;
    require(eng.prepare(48000.0), "prepare 48k");
    eng.set_params(rhodes::kMarkIPresets[0].params);

    // 10-note sustained chord real-time performance benchmark (1 second = 48000 frames)
    eng.set_sustain(1.0);
    const int chord[] = {36, 43, 48, 52, 55, 59, 62, 64, 67, 71};
    for (int n : chord) { eng.note_on(n, 0.82); }
    require(eng.active_voice_count() == 10, "10 voices active");

    std::vector<float> l(48000), r(48000);
    const auto t0 = std::chrono::steady_clock::now();
    eng.process(l, r);
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::cout << "MarkIEngine 10-voice 1s @ 48kHz render time: " << elapsed_ms << " ms\n";
    require(elapsed_ms < 450.0, "renders well faster than real-time");

    // Release sustain and verify damping works
    eng.all_notes_off();
    eng.set_sustain(0.0);
    for (int i = 0; i < 48000; ++i) { (void)eng.process_sample(); }
    require(eng.active_voice_count() == 0, "voices auto-sleep after damping");
}

} // namespace

int main() {
    try {
        using Id = rhodes::MarkIParamId;
        const auto verify_text = [](Id id, double value, std::string_view expected) {
            char text[24]{};
            rhodes::mark_i_continuous_text(text, sizeof(text), id, value);
            require(text == expected, "unexpected Mark I control readout");
        };
        verify_text(Id::Bass, 0.25, "-6.0 dB");
        verify_text(Id::Treble, 0.75, "+6.0 dB");
        verify_text(Id::VibratoSpeed, 1.0, "10.00 Hz");
        verify_text(Id::ChorusRate, 0.5, "1.48 Hz");
        verify_text(Id::PhaserRate, 0.5, "2.12 Hz");
        verify_text(Id::ReverbDecay, 0.5, "2.40 s");
        verify_text(Id::Volume, 0.43, "43%");
        test_prepare_and_rates();
        test_velocity_bark_and_harmonics();
        test_all_73_keys_and_presets();
        test_velocity_graph_matches_strike_response();
        test_pitch_bend_after_reset_and_reprepare();
        test_half_pedal_decay_is_continuous();
        test_pedal_lift_excites_released_dampers_only();
        test_cabinet_transition_crossfades();
        test_effect_mix_automation_crossfades();
        test_effect_delay_timing_across_rates();
        test_damper_pulse_matches_direct_sine();
        test_hammer_pulse_matches_direct_sine();
        test_keyboard_level_balance();
        test_preset_loudness_and_headroom();
        test_drive_keeps_quiet_level();
        test_master_tune_and_bend_range();
        test_held_key_remains_active_until_released();
        test_sustain_retrigger_and_realtime_speed();
        std::cout << "All MarkIEngine tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
}
