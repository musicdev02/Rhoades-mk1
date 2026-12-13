// Offline diagnostic: how much of the top-octave attack brightness is the
// mechanical (keybed thump) mode, and which partials cancel at the remaining
// velocity nulls? Read-only; it does not change the engine.
// Build: cmake --build build --target rhodes_mechanical_probe
#include "rhodes/mark_i_engine.hpp"
#include "rhodes/mark_i_presets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace {
constexpr std::size_t kFrames = 4096;

struct Capture {
    std::array<double, kFrames> samples{};
    double level = 0.0;
    double brightness = 0.0;
};

rhodes::MarkIParams dry_params() {
    auto params = rhodes::kMarkIPresets[0].params;
    params.cabinet = rhodes::CabinetMode::DirectDI;
    params.vibrato_on = false;
    params.chorus_mix = params.phaser_mix = params.reverb_mix = 0.0;
    return params;
}

Capture capture(rhodes::MarkIEngine& engine, int note, double velocity) {
    engine.reset();
    engine.note_on(note, velocity);
    Capture result;
    double energy = 0.0;
    for (std::size_t i = 0; i < kFrames; ++i) {
        const auto frame = engine.process_sample();
        result.samples[i] = 0.5 * (frame.left + frame.right);
        energy += result.samples[i] * result.samples[i];
    }
    double slope = 0.0;
    for (std::size_t i = 1; i < kFrames; ++i) {
        const double delta = result.samples[i] - result.samples[i - 1];
        slope += delta * delta;
    }
    result.level = std::sqrt(energy / kFrames);
    result.brightness = std::sqrt(slope / (kFrames - 1)) / (result.level + 1e-12);
    return result;
}

double goertzel(const Capture& signal, double hz, double rate = 48000.0) {
    const double coeff = 2.0 * std::cos(2.0 * std::numbers::pi * hz / rate);
    double s1 = 0.0, s2 = 0.0;
    for (const double value : signal.samples) {
        const double s0 = value + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2));
}
} // namespace

int main() {
    rhodes::MarkIEngine engine;
    if (!engine.prepare(48000.0)) { return 1; }
    for (const int note : {96, 99, 100}) {
        for (const double velocity : {0.5, 0.75}) {
            std::printf("note %d vel %.2f:", note, velocity);
            for (const double mech : {0.0, 0.35, 1.0}) {
                auto params = dry_params();
                params.damper_noise = mech;
                engine.set_params(params);
                std::printf("  mech %.2f -> %.3f", mech, capture(engine, note, velocity).brightness);
            }
            std::printf("\n");
        }
    }

    // Harmonic attribution at the remaining nulls.
    for (const int note : {96, 100}) {
        for (const double velocity : {0.5, 0.75}) {
            engine.set_params(dry_params());
            const auto signal = capture(engine, note, velocity);
            const double f0 = 440.0 * std::exp2((note - 69) / 12.0);
            const double fundamental = goertzel(signal, f0);
            std::printf("spectrum note %d vel %.2f level %6.1f dB bright %.3f:",
                        note, velocity, 20.0 * std::log10(signal.level + 1e-12), signal.brightness);
            for (int harmonic = 2; harmonic <= 6; ++harmonic) {
                std::printf(" h%d %6.1f", harmonic,
                            20.0 * std::log10(goertzel(signal, f0 * harmonic) / (fundamental + 1e-12) + 1e-12));
            }
            std::printf(" thump %6.1f\n",
                        20.0 * std::log10(goertzel(signal, 182.0) / (fundamental + 1e-12) + 1e-12));
        }
    }

    // Which voicing control moves the key-100 null?
    for (const double bell : {0.0, 0.5, 1.0}) {
        auto params = dry_params();
        params.bell = bell;
        engine.set_params(params);
        std::printf("key 100 vel 0.75 bell %.2f -> brightness %.3f\n", bell,
                    capture(engine, 100, 0.75).brightness);
    }
    for (const double hardness : {0.0, 0.5, 1.0}) {
        auto params = dry_params();
        params.hardness = hardness;
        engine.set_params(params);
        std::printf("key 100 vel 0.75 hardness %.2f -> brightness %.3f\n", hardness,
                    capture(engine, 100, 0.75).brightness);
    }
    for (const double bark : {0.0, 0.55, 1.0}) {
        auto params = dry_params();
        params.bark = bark;
        engine.set_params(params);
        std::printf("key 100 vel 0.75 bark %.2f -> brightness %.3f\n", bark,
                    capture(engine, 100, 0.75).brightness);
    }
    for (const double decay : {0.0, 0.55, 1.0}) {
        auto params = dry_params();
        params.decay = decay;
        engine.set_params(params);
        std::printf("key 100 vel 0.75 decay %.2f -> brightness %.3f\n", decay,
                    capture(engine, 100, 0.75).brightness);
    }
    return 0;
}
