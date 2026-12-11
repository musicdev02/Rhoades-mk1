#pragma once

#include "rhodes/mark_i_params.hpp"
#include "rhodes/mark_i_user_config.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace rhodes::mark_i_ui {

// Global instrument settings kept by the standalone between sessions.
struct InstrumentSettings {
    double tune_cents = 0.0;
    int bend_semitones = kMarkIDefaultBendSemitones;

    friend bool operator==(const InstrumentSettings&, const InstrumentSettings&) = default;
};

inline constexpr std::string_view settings_version = "RhodesMarkI-Settings-1\n";

// A4 steps of 0.5 Hz cover the usual 432..446 Hz references exactly enough.
[[nodiscard]] inline double step_tune_cents(double cents, int half_hz_steps) noexcept {
    const double hz = std::clamp(std::round(mark_i_a4_hz(cents) * 2.0) / 2.0 + 0.5 * half_hz_steps,
                                 mark_i_a4_hz(-kMarkITuneRangeCents), mark_i_a4_hz(kMarkITuneRangeCents));
    return std::clamp(1200.0 * std::log2(hz / 440.0), -kMarkITuneRangeCents, kMarkITuneRangeCents);
}

[[nodiscard]] inline std::optional<InstrumentSettings> decode_settings(std::string_view bytes) noexcept {
    if (!bytes.starts_with(settings_version)) { return std::nullopt; }
    bytes.remove_prefix(settings_version.size());
    const auto read_line = [&bytes](auto& value) {
        const auto end = bytes.find('\n');
        if (end == std::string_view::npos || end == 0) { return false; }
        const auto parsed = std::from_chars(bytes.data(), bytes.data() + end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != bytes.data() + end) { return false; }
        bytes.remove_prefix(end + 1);
        return true;
    };
    InstrumentSettings settings;
    if (!read_line(settings.tune_cents) || !read_line(settings.bend_semitones) || !bytes.empty() ||
        !std::isfinite(settings.tune_cents) || std::abs(settings.tune_cents) > kMarkITuneRangeCents ||
        settings.bend_semitones < 0 || settings.bend_semitones > kMarkIMaxBendSemitones) {
        return std::nullopt;
    }
    return settings;
}

[[nodiscard]] inline std::string encode_settings(const InstrumentSettings& settings) {
    std::array<char, 32> value{};
    const auto encoded = std::to_chars(value.data(), value.data() + value.size(), settings.tune_cents,
        std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (encoded.ec != std::errc{}) { return {}; }
    std::string bytes(settings_version);
    bytes.append(value.data(), encoded.ptr);
    bytes += '\n';
    bytes += std::to_string(settings.bend_semitones);
    bytes += '\n';
    return bytes;
}

#if defined(__linux__)
inline std::filesystem::path settings_path() {
    const auto directory = user_config_directory();
    return directory.empty() ? directory : directory / "settings-v1";
}

inline bool save_settings(const std::filesystem::path& path, const InstrumentSettings& settings) {
    const auto bytes = encode_settings(settings);
    return !bytes.empty() && save_user_config(path, bytes);
}

// Missing or invalid files fall back to A440 and a two-semitone bend.
inline InstrumentSettings load_settings(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::array<char, 256> bytes{};
    input.read(bytes.data(), bytes.size());
    if (!input.eof() || input.bad()) { return {}; }
    return decode_settings({bytes.data(), static_cast<std::size_t>(input.gcount())})
        .value_or(InstrumentSettings{});
}
#endif

} // namespace rhodes::mark_i_ui
