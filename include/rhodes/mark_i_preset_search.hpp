#pragma once

#include "rhodes/mark_i_presets.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace rhodes::mark_i_ui {

// Describe the preset's actual signal-chain settings without applying it.
inline std::string preset_rig_summary(const MarkIParams& params) {
    std::string result;
    switch (params.cabinet) {
        case CabinetMode::DirectDI: result = "Direct DI"; break;
        case CabinetMode::Suitcase4x12: result = "Suitcase cabinet"; break;
        case CabinetMode::TwinTubeAmp: result = "Twin tube amp"; break;
        default: result = "Unknown cabinet"; break;
    }
    if (params.vibrato_on && params.vibrato_depth > 1e-5) {
        result += params.vibrato_stereo > 1e-5 ? "  ·  Stereo vibrato" : "  ·  Mono tremolo";
    }
    if (params.chorus_mix > kMarkIEffectMixBypassThreshold) { result += "  ·  Chorus"; }
    if (params.phaser_mix > kMarkIEffectMixBypassThreshold) { result += "  ·  Phaser"; }
    if (params.reverb_mix > kMarkIEffectMixBypassThreshold) { result += "  ·  Reverb"; }
    return result;
}

// The browser list shows this many rows; longer lists scroll.
inline constexpr std::size_t kBrowserVisibleRows = 16;

// First visible row that keeps `selected` on screen, moving the window as little as possible.
inline std::size_t browser_first_row(std::size_t first, std::size_t selected, std::size_t count) {
    const auto last_first = count > kBrowserVisibleRows ? count - kBrowserVisibleRows : 0;
    if (selected < first) { first = selected; }
    else if (selected >= first + kBrowserVisibleRows) { first = selected + 1 - kBrowserVisibleRows; }
    return std::min(first, last_first);
}

// Scroll the window by `rows` (negative = up), clamped to the list.
inline std::size_t browser_scroll(std::size_t first, int rows, std::size_t count) {
    const auto last_first = count > kBrowserVisibleRows ? count - kBrowserVisibleRows : 0;
    if (rows < 0) { return first > static_cast<std::size_t>(-rows) ? first - static_cast<std::size_t>(-rows) : 0; }
    return std::min(first + static_cast<std::size_t>(rows), last_first);
}

// Keep the selection inside the visible window after a scroll.
inline std::size_t browser_clamp_selection(std::size_t selected, std::size_t first, std::size_t count) {
    if (count == 0) { return 0; }
    return std::clamp(selected, first, std::min(first + kBrowserVisibleRows, count) - 1);
}

inline std::string lowercase_ascii(std::string_view text) {
    std::string result(text);
    for (auto& c : result) {
        if (c >= 'A' && c <= 'Z') { c = static_cast<char>(c + ('a' - 'A')); }
    }
    return result;
}

inline const std::vector<std::string_view>& preset_styles() {
    static const auto styles = [] {
        std::vector<std::string_view> result{std::string_view{}};
        for (const auto& preset : kMarkIPresets) {
            const std::string_view style = preset.category;
            if (std::find(result.begin(), result.end(), style) == result.end()) {
                result.push_back(style);
            }
        }
        std::sort(result.begin(), result.end());
        return result;
    }();
    return styles;
}

inline const char* style_label(std::size_t index) {
    const auto& styles = preset_styles();
    return index == 0 || index >= styles.size() ? "All styles" : styles[index].data();
}

inline std::vector<std::size_t> matching_presets(std::string_view query, std::string_view style = {}) {
    std::vector<std::string> terms;
    constexpr std::string_view whitespace = " \t\r\n";
    while (true) {
        const auto first = query.find_first_not_of(whitespace);
        if (first == std::string_view::npos) { break; }
        query.remove_prefix(first);
        const auto end = query.find_first_of(whitespace);
        terms.push_back(lowercase_ascii(query.substr(0, end)));
        if (end == std::string_view::npos) { break; }
        query.remove_prefix(end);
    }
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < kMarkIPresetCount; ++i) {
        const auto& preset = kMarkIPresets[i];
        if (!style.empty() && style != preset.category) { continue; }
        const auto haystack = lowercase_ascii(std::string(preset.name) + "\n" +
                                              preset.category + "\n" + preset.description);
        if (std::all_of(terms.begin(), terms.end(), [&](const std::string& term) {
            return haystack.find(term) != std::string::npos;
        })) { result.push_back(i); }
    }
    return result;
}

} // namespace rhodes::mark_i_ui
