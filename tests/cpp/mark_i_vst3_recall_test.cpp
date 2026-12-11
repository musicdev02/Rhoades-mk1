#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace sdk = Steinberg;
namespace vst = Steinberg::Vst;
constexpr std::size_t parameter_count = 22;
constexpr vst::ParamID preset_id = 100;
constexpr std::size_t header_bytes = 12;
using Record = std::array<std::uint8_t, header_bytes + 8 * parameter_count>;
using DisplayState = std::array<double, parameter_count + 1>;

void require(bool condition, std::string_view detail) {
    if (!condition) { throw std::runtime_error(std::string(detail)); }
}

void put(Record& record, std::size_t offset, std::size_t bytes, std::uint64_t value) {
    for (std::size_t i = 0; i < bytes; ++i) {
        record[offset + i] = static_cast<std::uint8_t>(value >> (i * 8));
    }
}

void param(Record& record, std::size_t index, double value) {
    put(record, header_bytes + 8 * index, 8, std::bit_cast<std::uint64_t>(value));
}

Record settings() {
    Record record{};
    put(record, 0, 4, 0x524d4b31);
    put(record, 4, 4, 1);
    put(record, 8, 4, 7);
    for (std::size_t i = 0; i < parameter_count; ++i) { param(record, i, (i % 2 == 0 ? 0.25 : 0.75)); }
    param(record, 10, 1.0); // Cabinet normalized grid.
    param(record, 11, 0.0); // Vibrato switch.
    return record;
}

Record component_state(vst::IComponent& component) {
    sdk::MemoryStream stream;
    require(component.getState(&stream) == sdk::kResultOk, "read component state");
    Record result{};
    require(static_cast<std::size_t>(stream.getSize()) == result.size(), "unexpected RMK1 record size");
    std::memcpy(result.data(), stream.getData(), result.size());
    return result;
}

std::vector<std::uint8_t> component_bytes(vst::IComponent& component) {
    sdk::MemoryStream stream;
    require(component.getState(&stream) == sdk::kResultOk, "read component state");
    const auto* data = reinterpret_cast<const std::uint8_t*>(stream.getData());
    return {data, data + stream.getSize()};
}

DisplayState display_state(vst::IEditController& controller) {
    DisplayState values{};
    for (vst::ParamID i = 0; i < parameter_count; ++i) {
        values[i] = controller.getParamNormalized(i);
    }
    values.back() = controller.getParamNormalized(preset_id);
    return values;
}

void exercise(const char* path) {
    vst::HostApplication host;
    std::string error;
    const auto module = VST3::Hosting::Module::create(path, error);
    require(module != nullptr, "load Mark I bundle: " + error);
    auto& factory = module->getFactory();
    factory.setHostContext(&host);
    sdk::IPtr<vst::IEditController> controller;
    sdk::IPtr<vst::IComponent> component;
    for (const auto& info : factory.classInfos()) {
        if (info.category() == kVstAudioEffectClass) { component = factory.createInstance<vst::IComponent>(info.ID()); }
        else if (info.category() == kVstComponentControllerClass) {
            controller = factory.createInstance<vst::IEditController>(info.ID());
        }
    }
    require(component && controller, "get Mark I audio and controller interfaces");
    require(component->initialize(&host) == sdk::kResultOk &&
            controller->initialize(&host) == sdk::kResultOk, "initialize Mark I");
    const auto try_value = [&](vst::ParamID id, std::u16string_view input,
                               bool okay, double expected = 0.0) {
        vst::String128 text{};
        require(input.size() < 128, "oversized test input");
        for (std::size_t i = 0; i < input.size(); ++i) { text[i] = input[i]; }
        double value = -0.25;
        const auto status = controller->getParamValueByString(id, text, value);
        require(okay ? status == sdk::kResultOk && std::abs(value - expected) < 1e-10
                     : status != sdk::kResultOk && value == -0.25,
                "typed Mark I value was misinterpreted");
    };
    try_value(7, u"-6.0 dB", true, 0.25);
    try_value(13, u"  5.25 Hz ", true, 0.5);
    try_value(18, u"2.12", true, 0.5);
    try_value(21, u"2.40 s", true, 0.5);
    try_value(0, u"43%", true, 0.43);
    for (const auto text : {u"43% extra", u"43 Hz", u"0x2bp0", u"43\u0125", u"nan", u"43.1.2"}) {
        try_value(0, text, false);
    }
    try_value(13, u"5.25 dB", false);
    const auto before_audio = component_state(*component);
    const auto before_display = display_state(*controller);
    auto valid = settings();
    auto rejects = [&](Record record, std::size_t length) {
        sdk::MemoryStream processor_input(record.data(), static_cast<sdk::TSize>(length));
        sdk::MemoryStream controller_input(record.data(), static_cast<sdk::TSize>(length));
        require(component->setState(&processor_input) != sdk::kResultOk, "processor accepted incomplete or invalid state");
        require(controller->setComponentState(&controller_input) != sdk::kResultOk,
                "controller accepted incomplete or invalid state");
        require(component_state(*component) == before_audio, "failed recall changed the processor state");
        require(display_state(*controller) == before_display, "failed recall changed the controller controls");
    };
    for (std::size_t length = 0; length < valid.size(); ++length) { rejects(valid, length); }
    auto corrupt = valid;
    put(corrupt, 4, 4, 2);
    rejects(corrupt, corrupt.size());
    corrupt = valid;
    put(corrupt, 0, 4, 0);
    rejects(corrupt, corrupt.size());
    for (const double nonfinite : {std::numeric_limits<double>::quiet_NaN(),
                                   std::numeric_limits<double>::infinity()}) {
        corrupt = valid;
        param(corrupt, 21, nonfinite);
        rejects(corrupt, corrupt.size());
    }

    auto accepts = [&](Record record, Record expected) {
        sdk::MemoryStream processor_input(record.data(), static_cast<sdk::TSize>(record.size()));
        sdk::MemoryStream controller_input(record.data(), static_cast<sdk::TSize>(record.size()));
        require(component->setState(&processor_input) == sdk::kResultOk &&
                controller->setComponentState(&controller_input) == sdk::kResultOk, "valid v1 state must load");
        require(component_state(*component) == expected, "processor did not write canonical state");
    };
    accepts(valid, valid);
    require(controller->getParamNormalized(preset_id) == 7.0 / 20.0 &&
            controller->getParamNormalized(6) == 0.25, "preset/velocity not recalled");

    corrupt = valid;
    put(corrupt, 8, 4, 999);
    param(corrupt, 0, -1.0);
    param(corrupt, 10, 0.3);
    param(corrupt, 11, 0.7);
    auto canonical = valid;
    put(canonical, 8, 4, 20);
    param(canonical, 0, 0.0);
    param(canonical, 10, 0.5);
    param(canonical, 11, 1.0);
    accepts(corrupt, canonical);
    require(controller->getParamNormalized(preset_id) == 1.0 && controller->getParamNormalized(0) == 0.0 &&
            controller->getParamNormalized(10) == 0.5 && controller->getParamNormalized(11) == 1.0,
            "controller did not mirror processor normalization");

    // Version 2 appends master tune and bend range to an unchanged v1 body.
    constexpr vst::ParamID tune_id = 205, bend_id = 206;
    std::vector<std::uint8_t> settings_record(valid.begin(), valid.end());
    settings_record[4] = 2;
    const auto append = [](std::vector<std::uint8_t>& bytes, double value) {
        const auto raw = std::bit_cast<std::uint64_t>(value);
        for (int i = 0; i < 8; ++i) { bytes.push_back(static_cast<std::uint8_t>(raw >> (8 * i))); }
    };
    auto load = [&](const std::vector<std::uint8_t>& bytes, std::size_t length) {
        auto copy = bytes;
        sdk::MemoryStream processor_input(copy.data(), static_cast<sdk::TSize>(length));
        sdk::MemoryStream controller_input(copy.data(), static_cast<sdk::TSize>(length));
        const bool processor = component->setState(&processor_input) == sdk::kResultOk;
        const bool control = controller->setComponentState(&controller_input) == sdk::kResultOk;
        require(processor == control, "processor and controller disagree on a state record");
        return processor;
    };
    auto expected_v2 = settings_record;
    append(settings_record, 0.75);
    append(settings_record, 0.6); // Snaps to the 7-semitone step.
    append(expected_v2, 0.75);
    append(expected_v2, 7.0 / 12.0);
    for (std::size_t length = valid.size(); length < settings_record.size(); ++length) {
        require(!load(settings_record, length), "truncated v2 settings must be rejected");
    }
    require(load(settings_record, settings_record.size()), "valid v2 state must load");
    require(component_bytes(*component) == expected_v2, "v2 settings did not round-trip canonically");
    require(controller->getParamNormalized(tune_id) == 0.75 &&
            controller->getParamNormalized(bend_id) == 7.0 / 12.0, "controller did not recall settings");
    vst::String128 text{};
    require(controller->getParamStringByValue(tune_id, 0.75, text) == sdk::kResultOk &&
            std::u16string_view(reinterpret_cast<const char16_t*>(text)) == u"+50.0 cents",
            "tune text");
    try_value(tune_id, u"-25 cents", true, 0.375);
    try_value(bend_id, u"12 st", true, 1.0);
    try_value(bend_id, u"3 cents", false);
    auto bad = expected_v2;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    std::memcpy(bad.data() + valid.size(), &nan, sizeof(nan));
    require(!load(bad, bad.size()), "nonfinite v2 tune must be rejected");
    accepts(valid, valid); // Loading v1 restores default settings and the legacy record.
    require(controller->getParamNormalized(tune_id) == 0.5 &&
            std::abs(controller->getParamNormalized(bend_id) - 2.0 / 12.0) < 1e-15,
            "v1 recall restores default settings");

    require(controller->terminate() == sdk::kResultOk && component->terminate() == sdk::kResultOk,
            "terminate Mark I components");
    factory.setHostContext(nullptr);
}

} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 2, "expected path to the production Mark I VST3 bundle");
        exercise(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
