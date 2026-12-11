#pragma once

#include "rhodes/mark_i_params.hpp"

#include <array>
#include <cstddef>

namespace rhodes {

struct MarkIPreset {
    const char* name;
    const char* category;
    const char* description;
    MarkIParams params;
};

inline constexpr std::size_t kMarkIPresetCount = 21;

inline constexpr std::array<MarkIPreset, kMarkIPresetCount> kMarkIPresets{{
    {
        "1973 Mark I Suitcase",
        "Classic",
        "Warm iconic Suitcase 73 with lush stereo auto-pan vibrato and gentle preamp warmth.",
        {0.75, 0.55, 0.50, 0.50, 0.35, 0.56, 0.50, 0.56, 0.54, 0.24,
         CabinetMode::Suitcase4x12, true, 0.48, 0.40, 1.00, 0.14, 0.28, 0.00, 0.35, 0.55, 0.24, 0.48}
    },
    {
        "Classic Stage 73 DI",
        "Classic",
        "Direct passive harp output with natural tine bell, woody bark, and studio clarity.",
        {0.78, 0.52, 0.54, 0.52, 0.38, 0.54, 0.50, 0.50, 0.52, 0.10,
         CabinetMode::DirectDI, false, 0.00, 0.40, 1.00, 0.00, 0.25, 0.00, 0.35, 0.50, 0.12, 0.38}
    },
    {
        "Warm Neo-Soul Bark",
        "Soul / R&B",
        "Deep rounded bass and expressive forte pickup bark for modern neo-soul chords.",
        {0.66, 0.78, 0.42, 0.58, 0.40, 0.60, 0.42, 0.64, 0.46, 0.36,
         CabinetMode::Suitcase4x12, true, 0.32, 0.32, 1.00, 0.24, 0.22, 0.00, 0.35, 0.50, 0.26, 0.54}
    },
    {
        "Crystalline Bell Ballad",
        "Ballad",
        "Silky tine bell shimmer with wide BBD chorus and lush studio plate reverb.",
        {0.81, 0.36, 0.78, 0.62, 0.22, 0.70, 0.56, 0.52, 0.64, 0.12,
         CabinetMode::DirectDI, true, 0.26, 0.26, 1.00, 0.36, 0.26, 0.00, 0.30, 0.50, 0.38, 0.66}
    },
    {
        "70s Funk Phaser",
        "Funk",
        "Punchy Twin amp bite driven into a classic 4-stage optical phaser.",
        {0.66, 0.72, 0.58, 0.65, 0.32, 0.48, 0.45, 0.54, 0.58, 0.40,
         CabinetMode::TwinTubeAmp, false, 0.00, 0.40, 1.00, 0.00, 0.30, 0.62, 0.34, 0.68, 0.18, 0.38}
    },
    {
        "Herbie Suitcase Pan",
        "Jazz",
        "Wide, hypnotic Suitcase stereo autopan with rich midrange bark and dynamic response.",
        {0.75, 0.68, 0.52, 0.56, 0.36, 0.58, 0.48, 0.58, 0.54, 0.30,
         CabinetMode::Suitcase4x12, true, 0.72, 0.46, 1.00, 0.08, 0.25, 0.00, 0.35, 0.55, 0.22, 0.46}
    },
    {
        "Dyno-My-Piano 80s",
        "Pop / 80s",
        "Glassy, bright modified studio Rhodes with accentuated chime and stereo BBD chorus.",
        {0.77, 0.40, 0.90, 0.76, 0.20, 0.64, 0.55, 0.52, 0.72, 0.14,
         CabinetMode::DirectDI, false, 0.00, 0.40, 1.00, 0.52, 0.34, 0.00, 0.35, 0.50, 0.32, 0.58}
    },
    {
        "Dirty Twin Amp",
        "Rock / Blues",
        "Overdriven Twin tube amplifier saturation with raw bark and springy ambience.",
        {0.92, 0.86, 0.50, 0.70, 0.45, 0.50, 0.38, 0.56, 0.60, 0.72,
         CabinetMode::TwinTubeAmp, true, 0.34, 0.48, 0.20, 0.00, 0.30, 0.00, 0.35, 0.50, 0.28, 0.44}
    },
    {
        "Soft Felt Intimate",
        "Intimate",
        "Mellow soft neoprene hammer tips, gentle fundamental bloom, audible mechanical feel.",
        {0.63, 0.30, 0.26, 0.20, 0.55, 0.60, 0.62, 0.60, 0.38, 0.16,
         CabinetMode::Suitcase4x12, false, 0.00, 0.30, 1.00, 0.10, 0.20, 0.00, 0.30, 0.45, 0.24, 0.48}
    },
    {
        "Gospel Warmth",
        "Soul / R&B",
        "Full-bodied Suitcase warmth with velvet chorus and rich sustained chord resonance.",
        {0.65, 0.60, 0.56, 0.52, 0.30, 0.68, 0.46, 0.62, 0.54, 0.26,
         CabinetMode::Suitcase4x12, true, 0.28, 0.24, 1.00, 0.34, 0.24, 0.00, 0.30, 0.50, 0.32, 0.60}
    },
    {
        "Lo-Fi Dusty Suitcase",
        "Lo-Fi",
        "Dark, gritty, worn vintage Suitcase with mono tremolo and prominent keybed thump.",
        {0.74, 0.65, 0.24, 0.32, 0.72, 0.44, 0.44, 0.62, 0.28, 0.56,
         CabinetMode::Suitcase4x12, true, 0.50, 0.34, 0.00, 0.22, 0.42, 0.14, 0.18, 0.45, 0.30, 0.52}
    },
    {
        "Jazz Fusion Lead",
        "Jazz",
        "Focused, cutting bark and fast attack that slices cleanly through a dense band mix.",
        {0.87, 0.80, 0.64, 0.72, 0.28, 0.46, 0.42, 0.46, 0.64, 0.44,
         CabinetMode::TwinTubeAmp, false, 0.00, 0.42, 1.00, 0.12, 0.32, 0.20, 0.42, 0.55, 0.16, 0.34}
    },
    {
        "R&B Slow Jam",
        "Soul / R&B",
        "Dreamy slow stereo vibrato, silky low-velocity bloom, and warm studio reverb.",
        {0.71, 0.48, 0.60, 0.44, 0.28, 0.66, 0.54, 0.60, 0.52, 0.20,
         CabinetMode::Suitcase4x12, true, 0.56, 0.22, 1.00, 0.28, 0.20, 0.00, 0.30, 0.50, 0.36, 0.64}
    },
    {
        "Vintage Mono Tremolo",
        "Classic",
        "Classic amp-style mono optical tremolo into Twin tube cabinet with woody bark.",
        {1.00, 0.62, 0.48, 0.54, 0.38, 0.52, 0.50, 0.52, 0.56, 0.34,
         CabinetMode::TwinTubeAmp, true, 0.60, 0.46, 0.00, 0.00, 0.30, 0.00, 0.35, 0.50, 0.24, 0.45}
    },
    {
        "Psychedelic Swirl",
        "FX / Ambient",
        "Deep resonant optical phaser, lush BBD chorus, and expansive studio reverb.",
        {0.51, 0.58, 0.62, 0.52, 0.25, 0.68, 0.50, 0.54, 0.56, 0.28,
         CabinetMode::Suitcase4x12, true, 0.36, 0.28, 1.00, 0.42, 0.30, 0.72, 0.22, 0.78, 0.48, 0.76}
    },
    {
        "Studio Clean Mastering",
        "Classic",
        "Wide-dynamic direct Stage 73 with balanced bell/bark and transparent room sheen.",
        {0.77, 0.48, 0.56, 0.50, 0.26, 0.58, 0.52, 0.50, 0.52, 0.05,
         CabinetMode::DirectDI, false, 0.00, 0.40, 1.00, 0.00, 0.25, 0.00, 0.35, 0.50, 0.16, 0.44}
    },
    {
        "Late-Night Trio",
        "Jazz",
        "Rounded Suitcase tone with a slow, shallow pan and a short room for brushes and upright bass.",
        {0.64, 0.45, 0.42, 0.45, 0.30, 0.62, 0.50, 0.58, 0.46, 0.12,
         CabinetMode::Suitcase4x12, true, 0.22, 0.30, 1.00, 0.00, 0.25, 0.00, 0.35, 0.50, 0.20, 0.50}
    },
    {
        "Crate-Digger Keys",
        "Lo-Fi",
        "Dark sampled-record character: rolled-off top, heavy key noise, saturated preamp and mono tremolo.",
        {0.70, 0.62, 0.30, 0.38, 0.60, 0.50, 0.46, 0.62, 0.32, 0.42,
         CabinetMode::Suitcase4x12, true, 0.30, 0.36, 0.00, 0.12, 0.40, 0.00, 0.35, 0.50, 0.18, 0.40}
    },
    {
        "Open Stage Ballad",
        "Ballad",
        "Clear DI Stage with lifted tine shimmer, long sustain, light chorus and a spacious plate.",
        {0.76, 0.40, 0.66, 0.58, 0.25, 0.72, 0.55, 0.52, 0.60, 0.06,
         CabinetMode::DirectDI, false, 0.00, 0.40, 1.00, 0.20, 0.24, 0.00, 0.35, 0.50, 0.34, 0.70}
    },
    {
        "Overdriven Fusion Stack",
        "Jazz",
        "Hard hammers into a hot Twin preamp with slow phasing for biting, sustained lead lines.",
        {0.84, 0.84, 0.56, 0.74, 0.30, 0.48, 0.40, 0.50, 0.62, 0.62,
         CabinetMode::TwinTubeAmp, false, 0.00, 0.40, 1.00, 0.10, 0.30, 0.28, 0.30, 0.50, 0.16, 0.36}
    },
    {
        "Dream Pop Shimmer",
        "FX / Ambient",
        "Glassy DI bells through slow stereo pan, deep chorus, gentle phasing and a long hall-like tail.",
        {0.80, 0.34, 0.74, 0.56, 0.18, 0.76, 0.55, 0.50, 0.62, 0.08,
         CabinetMode::DirectDI, true, 0.34, 0.20, 1.00, 0.46, 0.22, 0.18, 0.16, 0.40, 0.56, 0.90}
    },
}};

} // namespace rhodes
