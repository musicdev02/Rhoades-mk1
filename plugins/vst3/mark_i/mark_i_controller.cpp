#include "rhodes/mark_i_control_text.hpp"
#include "mark_i_controller.hpp"
#include "mark_i_editor.hpp"
#include "mark_i_state.hpp"
#include "rhodes/mark_i_presets.hpp"

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <cstring>

namespace rhodes::mark_i_vst3 {

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {
void ascii_to_string128(const char* src, String128 dst) {
    UString(dst, 128).fromAscii(src);
}
} // namespace

FUnknown* MarkIController::createInstance(void*) {
    return static_cast<IEditController*>(new MarkIController());
}

tresult PLUGIN_API MarkIController::initialize(FUnknown* context) {
    const tresult res = EditControllerEx1::initialize(context);
    if (res != kResultOk) { return res; }

    // Register all 22 Mark I synthesis & FX parameters
    const auto& default_params = kMarkIPresets[0].params;
    for (std::size_t i = 0; i < kMarkIParamCount; ++i) {
        const auto& info = kMarkIParamTable[i];
        String128 title{};
        String128 unit_str{};
        ascii_to_string128(info.name, title);
        ascii_to_string128(info.unit, unit_str);
        const double def = default_params.get_normalized(info.id);
        parameters.addParameter(
            title, unit_str, static_cast<int32>(info.step_count), def,
            ParameterInfo::kCanAutomate, static_cast<ParamID>(i));
    }

    // Preset selector parameter
    {
        String128 title{};
        String128 unit_str{};
        ascii_to_string128("Preset", title);
        ascii_to_string128("", unit_str);
        parameters.addParameter(
            title, unit_str, static_cast<int32>(kMarkIPresetCount - 1), 0.0,
            ParameterInfo::kCanAutomate | ParameterInfo::kIsList, kParamPreset);
    }

    // MIDI expression hidden parameters
    auto add_midi_param = [&](ParamID id, const char* name, double def, int32 steps) {
        String128 title{};
        String128 unit_str{};
        ascii_to_string128(name, title);
        ascii_to_string128("", unit_str);
        parameters.addParameter(title, unit_str, steps, def, ParameterInfo::kCanAutomate, id);
    };
    add_midi_param(kParamSustain, "Sustain Pedal", 0.0, 0);
    add_midi_param(kParamModWheel, "Mod Wheel", 0.0, 0);
    add_midi_param(kParamExpression, "Expression", 1.0, 0);
    add_midi_param(kParamPitchBend, "Pitch Bend", 0.5, 0);
    add_midi_param(kParamAllNotesOff, "All Notes Off", 0.0, 1);
    add_midi_param(kParamTune, "Master Tune", 0.5, 0);
    add_midi_param(kParamBendRange, "Pitch Bend Range", kMarkIDefaultBendNormalized,
                   kMarkIMaxBendSemitones);

    return kResultOk;
}

tresult PLUGIN_API MarkIController::terminate() {
    return EditControllerEx1::terminate();
}

tresult PLUGIN_API MarkIController::setComponentState(IBStream* state) {
    if (state == nullptr) { return kInvalidArgument; }
    const auto loaded = read_mark_i_state(*state);
    if (!loaded) { return kResultFalse; }
    remembered_effect_mix_.fill(0.0);

    setParamNormalized(kParamPreset,
        static_cast<double>(loaded->preset) / static_cast<double>(kMarkIPresetCount - 1));
    for (std::size_t i = 0; i < kMarkIParamCount; ++i) {
        setParamNormalized(static_cast<ParamID>(i),
                            loaded->params.get_normalized(static_cast<MarkIParamId>(i)));
    }
    setParamNormalized(kParamTune, loaded->tune);
    setParamNormalized(kParamBendRange, loaded->bend_range);
    return kResultOk;
}

IPlugView* PLUGIN_API MarkIController::createView(FIDString name) {
    if (name != nullptr && std::strcmp(name, ViewType::kEditor) == 0) {
#if defined(RHODES_HAS_PHOTO_EDITOR)
        return create_mark_i_editor(this);
#else
        return nullptr;
#endif
    }
    return nullptr;
}

tresult PLUGIN_API MarkIController::getParamStringByValue(
    ParamID id, ParamValue valueNormalized, String128 string) {
    const double v = std::clamp(valueNormalized, 0.0, 1.0);
    char buf[64]{};

    if (id == kParamPreset) {
        const auto idx = static_cast<std::size_t>(
            std::lround(v * static_cast<double>(kMarkIPresetCount - 1)));
        ascii_to_string128(kMarkIPresets[std::min(idx, kMarkIPresetCount - 1)].name, string);
        return kResultOk;
    }
    if (id == kParamTune) {
        const double cents = mark_i_tune_cents(v);
        std::snprintf(buf, sizeof(buf), "%+.1f cents", cents == 0.0 ? 0.0 : cents);
        ascii_to_string128(buf, string);
        return kResultOk;
    }
    if (id == kParamBendRange) {
        std::snprintf(buf, sizeof(buf), "%d st", mark_i_bend_semitones(v));
        ascii_to_string128(buf, string);
        return kResultOk;
    }
    if (id < static_cast<ParamID>(kMarkIParamCount)) {
        switch (static_cast<MarkIParamId>(id)) {
            case MarkIParamId::Cabinet: {
                const int idx = std::clamp(static_cast<int>(std::lround(v * 2.0)), 0, 2);
                const char* names[3] = {"Direct DI", "Suitcase 4x12", "Twin Tube Amp"};
                std::snprintf(buf, sizeof(buf), "%s", names[idx]);
                break;
            }
            case MarkIParamId::VibratoOn:
                std::snprintf(buf, sizeof(buf), "%s", v >= 0.5 ? "On" : "Off");
                break;
            default:
                mark_i_continuous_text(buf, sizeof(buf), static_cast<MarkIParamId>(id), v);
                break;
        }
        ascii_to_string128(buf, string);
        return kResultOk;
    }
    return EditControllerEx1::getParamStringByValue(id, valueNormalized, string);
}


tresult PLUGIN_API MarkIController::getParamValueByString(
    ParamID id, TChar* string, ParamValue& valueNormalized) {
    if (string == nullptr) { return kInvalidArgument; }
    char ascii[128]{};
    std::size_t length = 0;
    while (length < sizeof(ascii) && string[length] != 0) {
        if (static_cast<unsigned>(string[length]) > 0x7f) { return kResultFalse; }
        ascii[length] = static_cast<char>(string[length]);
        ++length;
    }
    if (length == sizeof(ascii)) { return kResultFalse; }
    std::string_view sv(ascii);

    if (id == kParamPreset) {
        for (std::size_t i = 0; i < kMarkIPresetCount; ++i) {
            if (sv == kMarkIPresets[i].name) {
                valueNormalized = static_cast<double>(i) / static_cast<double>(kMarkIPresetCount - 1);
                return kResultOk;
            }
        }
        return kResultFalse;
    }
    if (id == kParamAllNotesOff || id == static_cast<ParamID>(MarkIParamId::VibratoOn)) {
        if (sv == "On" || sv == "on" || sv == "1") { valueNormalized = 1.0; return kResultOk; }
        if (sv == "Off" || sv == "off" || sv == "0") { valueNormalized = 0.0; return kResultOk; }
        return kResultFalse;
    }
    if (id == static_cast<ParamID>(MarkIParamId::Cabinet)) {
        if (sv == "Direct DI" || sv == "DI") { valueNormalized = 0.0; return kResultOk; }
        if (sv == "Suitcase 4x12" || sv == "Suitcase") { valueNormalized = 0.5; return kResultOk; }
        if (sv == "Twin Tube Amp" || sv == "Twin") { valueNormalized = 1.0; return kResultOk; }
        return kResultFalse;
    }
    if (id == kParamTune || id == kParamBendRange) {
        char* end = nullptr;
        const double num = std::strtod(ascii, &end);
        if (end == ascii || !std::isfinite(num) ||
            std::string_view(ascii, static_cast<std::size_t>(end - ascii)).find_first_of("xXpP") !=
                std::string_view::npos) {
            return kResultFalse;
        }
        auto suffix = std::string_view(end);
        const auto first = suffix.find_first_not_of(" \t");
        suffix = first == std::string_view::npos ? std::string_view{} : suffix.substr(first);
        if (id == kParamTune) {
            if (!suffix.empty() && suffix != "cents" && suffix != "ct") { return kResultFalse; }
            valueNormalized = mark_i_tune_normalized(num);
        } else {
            if (!suffix.empty() && suffix != "st") { return kResultFalse; }
            valueNormalized = mark_i_bend_normalized(static_cast<int>(std::lround(
                std::clamp(num, 0.0, static_cast<double>(kMarkIMaxBendSemitones)))));
        }
        return kResultOk;
    }
    if (id < static_cast<ParamID>(kMarkIParamCount)) {
        char* end = nullptr;
        const double num = std::strtod(ascii, &end);
        if (end == ascii || !std::isfinite(num) ||
            std::string_view(ascii, static_cast<std::size_t>(end - ascii)).find_first_of("xXpP") !=
                std::string_view::npos) {
            return kResultFalse;
        }
        auto suffix = std::string_view(end);
        constexpr std::string_view whitespace = " \t\r\n";
        const auto first = suffix.find_first_not_of(whitespace);
        if (first != std::string_view::npos) {
            suffix = suffix.substr(first, suffix.find_last_not_of(whitespace) - first + 1);
            if (suffix != kMarkIParamTable[id].unit) { return kResultFalse; }
        }
        valueNormalized = mark_i_control_scale(static_cast<MarkIParamId>(id)).normalized(num);
        return kResultOk;
    }
    return EditControllerEx1::getParamValueByString(id, string, valueNormalized);
}

tresult PLUGIN_API MarkIController::getMidiControllerAssignment(
    int32 busIndex, int16 /*channel*/, CtrlNumber midiControllerNumber, ParamID& id) {
    if (busIndex != 0) { return kResultFalse; }
    switch (midiControllerNumber) {
        case ControllerNumbers::kCtrlSustainOnOff:
            id = kParamSustain;
            return kResultTrue;
        case ControllerNumbers::kCtrlModWheel:
            id = kParamModWheel;
            return kResultTrue;
        case ControllerNumbers::kCtrlExpression:
            id = kParamExpression;
            return kResultTrue;
        case ControllerNumbers::kPitchBend:
            id = kParamPitchBend;
            return kResultTrue;
        case ControllerNumbers::kCtrlAllNotesOff:
            id = kParamAllNotesOff;
            return kResultTrue;
        default:
            return kResultFalse;
    }
}

void MarkIController::send_audition_note(int midi_note, double velocity) {
    const IPtr<MarkIController> keep_alive{this};
    if (auto* msg = allocateMessage()) {
        msg->setMessageID("AuditionNote");
        if (auto* attrs = msg->getAttributes()) {
            attrs->setInt("note", static_cast<int64>(midi_note));
            attrs->setFloat("velocity", velocity);
        }
        sendMessage(msg);
        msg->release();
    }
}

bool MarkIController::send_audition_sustain(bool enabled) {
    const IPtr<MarkIController> keep_alive{this};
    const auto message = owned(allocateMessage());
    if (!message) { return false; }
    message->setMessageID("AuditionSustain");
    auto* attrs = message->getAttributes();
    return attrs && attrs->setInt("enabled", enabled ? 1 : 0) == kResultOk &&
           sendMessage(message) == kResultOk;
}

void MarkIController::select_preset(std::size_t preset_index) {
    const std::size_t idx = std::min(preset_index, kMarkIPresetCount - 1);
    (void)recall_user_sound(idx, kMarkIPresets[idx].params);
}

bool MarkIController::recall_user_sound(std::size_t factory_base, const MarkIParams& params) {
    if (factory_base >= kMarkIPresetCount) { return false; }
    const IPtr<MarkIController> keep_alive{this};
    struct Edit { ParamID id; double previous; double target; };
    std::array<Edit, kMarkIParamCount + 1> edits{};
    edits[0] = {kParamPreset, getParamNormalized(kParamPreset),
                static_cast<double>(factory_base) / static_cast<double>(kMarkIPresetCount - 1)};
    for (std::size_t i = 0; i < kMarkIParamCount; ++i) {
        const auto id = static_cast<ParamID>(i);
        edits[i + 1] = {id, getParamNormalized(id), params.get_normalized(static_cast<MarkIParamId>(i))};
    }

    const bool grouped = startGroupEdit() == kResultOk;
    std::size_t opened = 0;
    while (opened < edits.size() && beginEdit(edits[opened].id) == kResultOk) { ++opened; }
    std::size_t accepted = 0;
    if (opened == edits.size()) {
        for (const auto& edit : edits) {
            if (setParamNormalized(edit.id, edit.target) != kResultOk ||
                performEdit(edit.id, edit.target) != kResultOk) { break; }
            ++accepted;
        }
        if (accepted != edits.size()) {
            for (const auto& edit : edits) { (void)setParamNormalized(edit.id, edit.previous); }
            if (accepted > 0) {
                // Loading a factory base can reset every control. Restore all
                // previous values if the host accepts compensation.
                for (const auto& edit : edits) { (void)performEdit(edit.id, edit.previous); }
            }
        }
    }
    for (std::size_t i = 0; i < opened; ++i) { (void)endEdit(edits[i].id); }
    if (grouped) { (void)finishGroupEdit(); }
    if (accepted != edits.size()) { return false; }

    remembered_effect_mix_.fill(0.0);
    remembered_mix_preset_ = factory_base;
    return true;
}

void MarkIController::toggle_effect_mix(MarkIParamId id) {
    const auto control = std::find(effect_mix_controls.begin(), effect_mix_controls.end(), id);
    if (control == effect_mix_controls.end()) { return; }
    const auto index = static_cast<std::size_t>(control - effect_mix_controls.begin());
    const auto preset = static_cast<std::size_t>(std::lround(
        MarkIParams::clamp01(getParamNormalized(kParamPreset)) * static_cast<double>(kMarkIPresetCount - 1)));
    if (preset != remembered_mix_preset_) {
        remembered_effect_mix_.fill(0.0);
        remembered_mix_preset_ = preset;
    }

    const auto parameter = static_cast<ParamID>(id);
    const double current = getParamNormalized(parameter);
    const bool active = mark_i_effect_active(current);
    const auto preset_mix = kMarkIPresets[preset].params.get_normalized(id);
    const double proposed = mark_i_toggle_effect_mix(index, current, remembered_effect_mix_[index], preset_mix);

    const IPtr<MarkIController> keep_alive{this};
    if (beginEdit(parameter) != kResultOk) { return; }
    if (setParamNormalized(parameter, proposed) == kResultOk) {
        if (performEdit(parameter, proposed) == kResultOk) {
            if (active && remembered_mix_preset_ == preset) { remembered_effect_mix_[index] = current; }
        } else if (getParamNormalized(parameter) == proposed) {
            (void)setParamNormalized(parameter, current);
        }
    }
    (void)endEdit(parameter);
}

} // namespace rhodes::mark_i_vst3
