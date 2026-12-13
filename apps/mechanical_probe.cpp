// Offline diagnostic: how much of the top-octave attack brightness is the
// mechanical (keybed thump) mode? Varies only the Mechanical control.
// Build: cmake --build build --target rhodes_mechanical_probe
#include "rhodes/mark_i_engine.hpp"
#include "rhodes/mark_i_presets.hpp"

#include <array>
#include <cmath>
#include <cstdio>

namespace {
double brightness(rhodes::MarkIEngine& engine, int note, double velocity) {
    engine.reset();
    engine.note_on(note, velocity);
    std::array<double, 2048> samples{};
    double energy = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto frame = engine.process_sample();
        samples[i] = 0.5 * (frame.left + frame.right);
        energy += samples[i] * samples[i];
    }
    double slope = 0.0;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const double delta = samples[i] - samples[i - 1];
        slope += delta * delta;
    }
    const double level = std::sqrt(energy / samples.size());
    return std::sqrt(slope / (samples.size() - 1)) / (level + 1e-12);
}
} // namespace

int main() {
    rhodes::MarkIEngine engine;
    if (!engine.prepare(48000.0)) { return 1; }
    for (const int note : {96, 99, 100}) {
        for (const double velocity : {0.5, 0.75}) {
            std::printf("note %d vel %.2f:", note, velocity);
            for (const double mech : {0.0, 0.35, 1.0}) {
                auto params = rhodes::kMarkIPresets[0].params;
                params.cabinet = rhodes::CabinetMode::DirectDI;
                params.vibrato_on = false;
                params.chorus_mix = params.phaser_mix = params.reverb_mix = 0.0;
                params.damper_noise = mech;
                engine.set_params(params);
                std::printf("  mech %.2f -> %.3f", mech, brightness(engine, note, velocity));
            }
            std::printf("\n");
        }
    }
    return 0;
}
