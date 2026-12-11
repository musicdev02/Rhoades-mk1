#include "rhodes/mark_i_preset_search.hpp"

#include <iostream>

int main() {
    const auto all = rhodes::mark_i_ui::matching_presets(" \t");
    const auto exact = rhodes::mark_i_ui::matching_presets("tWiN\tDiRtY");
    const auto category = rhodes::mark_i_ui::matching_presets("ROCK / BLUES");
    const auto description = rhodes::mark_i_ui::matching_presets("springy ambience");
    if (all.size() != rhodes::kMarkIPresetCount || all.front() != 0 ||
        all.back() != rhodes::kMarkIPresetCount - 1 ||
        exact != std::vector<std::size_t>{7} || category != exact || description != exact ||
        !rhodes::mark_i_ui::matching_presets("unrecognized query 9931").empty()) {
        std::cerr << "Factory preset search lost ordering, identity, or keyword behavior\n";
        return 1;
    }
    const auto& styles = rhodes::mark_i_ui::preset_styles();
    if (styles.empty() || !styles.front().empty() || !std::is_sorted(styles.begin(), styles.end()) ||
        std::adjacent_find(styles.begin(), styles.end()) != styles.end() ||
        rhodes::mark_i_ui::matching_presets("", "Ballad") != std::vector<std::size_t>{3, 18} ||
        rhodes::mark_i_ui::matching_presets("warmth", "Soul / R&B") != std::vector<std::size_t>{9} ||
        !rhodes::mark_i_ui::matching_presets("dirty twin", "Ballad").empty()) {
        std::cerr << "Style filters lost exact categories or stopped composing with search\n";
        return 1;
    }
    namespace ui = rhodes::mark_i_ui;
    if (ui::browser_first_row(0, 15, 21) != 0 || ui::browser_first_row(0, 20, 21) != 5 ||
        ui::browser_first_row(5, 3, 21) != 3 || ui::browser_first_row(9, 9, 12) != 0 ||
        ui::browser_scroll(0, 3, 21) != 3 || ui::browser_scroll(4, 3, 21) != 5 ||
        ui::browser_scroll(2, -3, 21) != 0 || ui::browser_scroll(0, 3, 10) != 0 ||
        ui::browser_clamp_selection(0, 5, 21) != 5 || ui::browser_clamp_selection(20, 0, 21) != 15 ||
        ui::browser_clamp_selection(3, 0, 0) != 0) {
        std::cerr << "Preset browser scrolling lost the selection or left the list\n";
        return 1;
    }
    const auto classic = rhodes::mark_i_ui::preset_rig_summary(rhodes::kMarkIPresets[0].params);
    const auto dry = rhodes::mark_i_ui::preset_rig_summary(rhodes::kMarkIPresets[1].params);
    const auto mono = rhodes::mark_i_ui::preset_rig_summary(rhodes::kMarkIPresets[13].params);
    if (classic != "Suitcase cabinet  ·  Stereo vibrato  ·  Chorus  ·  Reverb" ||
        dry != "Direct DI  ·  Reverb" || mono.find("Mono tremolo") == std::string::npos) {
        std::cerr << "Preset preview does not reflect its cabinet and effect settings\n";
        return 1;
    }
}
