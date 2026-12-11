#include "plugins/vst3/mark_i/mark_i_processor.hpp"

#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace rhodes::mark_i_vst3;

constexpr int32 frames = 512;
constexpr int32 mute_at = 140;
constexpr int32 release_at = 192;
constexpr int32 restore_at = 384;
constexpr int32 preset_at = 320;
constexpr int32 restrike_at = 400;
constexpr int32 all_notes_off_at = 440;

void require(bool condition, const char* message) {
    if (!condition) { throw std::runtime_error(message); }
}

template <class Sample>
struct Render {
    std::array<Sample, frames> left{}, right{};
    bool operator==(const Render&) const = default;
};

template <class Sample>
Render<Sample> render(bool split, bool preset_first) {
    MarkIProcessor processor;
    require(processor.initialize(nullptr) == kResultOk, "initialize processor");
    constexpr auto sample_size = std::is_same_v<Sample, double> ? kSample64 : kSample32;
    ProcessSetup setup{kRealtime, sample_size, frames, 48000.0};
    require(processor.setupProcessing(setup) == kResultOk, "configure processor");
    require(processor.setActive(true) == kResultOk, "activate processor");
    ParameterChanges pending{3};
    const auto queue_initial = [&](ParamID id, double value) {
        int32 index = 0;
        auto* queue = pending.addParameterData(id, index);
        require(queue && queue->addPoint(0, value, index) == kResultOk, "queue zero-frame flush");
    };
    constexpr auto volume = static_cast<ParamID>(rhodes::MarkIParamId::Volume);
    if (preset_first) { queue_initial(kParamPreset, 0.0); }
    queue_initial(volume, 0.31);
    queue_initial(kParamExpression, 0.7);
    if (!preset_first) { queue_initial(kParamPreset, 0.0); }
    ProcessData flush{};
    flush.symbolicSampleSize = sample_size;
    flush.inputParameterChanges = &pending;
    require(processor.process(flush) == kResultOk, "apply zero-frame flush");
    Render<Sample> result;
    auto block = [&](int32 begin, int32 end) {
        const auto includes = [&](int32 frame) { return begin <= frame && frame < end; };
        ParameterChanges changes{5};
        auto param = [&](ParamID id, int32 frame, double value) {
            if (!includes(frame)) { return; }
            int32 index = 0;
            auto* queue = changes.addParameterData(id, index);
            require(queue && queue->addPoint(frame - begin, value, index) == kResultOk,
                    "add automation point");
        };
        if (preset_first) { param(kParamPreset, preset_at, 2.0 / 20.0); }
        param(volume, preset_at, 0.43);
        if (!preset_first) { param(kParamPreset, preset_at, 2.0 / 20.0); }
        param(kParamExpression, mute_at, 0.0);
        param(kParamExpression, restore_at, 1.0);
        param(kParamSustain, release_at, 0.25);
        param(kParamSustain, restore_at, 0.0);
        param(kParamAllNotesOff, all_notes_off_at, 0.0);
        EventList events{3};
        if (includes(0)) {
            Event event{};
            event.type = Event::kNoteOnEvent;
            event.noteOn.pitch = 60;
            event.noteOn.velocity = 0.8F;
            require(events.addEvent(event) == kResultOk, "add note-on");
        }
        if (includes(release_at)) {
            Event event{};
            event.type = Event::kNoteOffEvent;
            event.sampleOffset = release_at - begin;
            event.noteOff.pitch = 60;
            require(events.addEvent(event) == kResultOk, "add note-off");
        }
        if (includes(restrike_at)) {
            Event event{};
            event.type = Event::kNoteOnEvent;
            event.sampleOffset = restrike_at - begin;
            event.noteOn.pitch = 48;
            event.noteOn.velocity = 0.8F;
            require(events.addEvent(event) == kResultOk, "add note-on before All Notes Off");
        }
        std::array<Sample*, 2> channels{result.left.data() + begin, result.right.data() + begin};
        AudioBusBuffers output{};
        output.numChannels = 2;
        if constexpr (std::is_same_v<Sample, double>) { output.channelBuffers64 = channels.data(); }
        else { output.channelBuffers32 = channels.data(); }
        ProcessData data{};
        data.processMode = kRealtime;
        data.symbolicSampleSize = sample_size;
        data.numSamples = end - begin;
        data.numOutputs = 1;
        data.outputs = &output;
        data.inputEvents = &events;
        data.inputParameterChanges = &changes;
        require(processor.process(data) == kResultOk, "render Mark I block");
    };
    if (split) {
        block(0, mute_at);
        block(mute_at, release_at);
        block(release_at, preset_at);
        block(preset_at, restore_at);
        block(restore_at, all_notes_off_at);
        block(all_notes_off_at, frames);
    } else { block(0, frames); }
    require(processor.setActive(false) == kResultOk, "deactivate processor");
    require(processor.terminate() == kResultOk, "terminate processor");
    return result;
}

template <class Sample>
Render<Sample> render_engine() {
    rhodes::MarkIEngine engine;
    require(engine.prepare(48000.0), "prepare independent engine timeline");
    engine.set_params(rhodes::kMarkIPresets[0].params);
    engine.set_param(rhodes::MarkIParamId::Volume, 0.31);
    engine.set_expression(0.7);
    Render<Sample> result;
    for (std::size_t frame = 0; frame < result.left.size(); ++frame) {
        if (frame == 0) { engine.note_on(60, static_cast<double>(0.8F)); }
        if (frame == mute_at) { engine.set_expression(0.0); }
        if (frame == release_at) {
            engine.set_sustain(0.25);
            engine.note_off(60);
        }
        if (frame == preset_at) {
            engine.set_params(rhodes::kMarkIPresets[2].params);
            engine.set_param(rhodes::MarkIParamId::Volume, 0.43);
        }
        if (frame == restore_at) {
            engine.set_expression(1.0);
            engine.set_sustain(0.0);
        }
        if (frame == restrike_at) { engine.note_on(48, static_cast<double>(0.8F)); }
        if (frame == all_notes_off_at) { engine.all_notes_off(); }
        const auto sample = engine.process_sample();
        result.left[frame] = static_cast<Sample>(sample.left);
        result.right[frame] = static_cast<Sample>(sample.right);
    }
    return result;
}

template <class Sample>
void check_timing() {
    const auto joined = render<Sample>(false, false);
    const auto split = render<Sample>(true, true);
    require(joined == split, "Mark I automation depends on host block boundaries");
    require(joined == render<Sample>(false, true) && split == render<Sample>(true, false),
            "same-sample overrides depend on preset queue order");
    require(joined == render_engine<Sample>(), "VST3 points do not arrive at their stated frames");
}

struct TimedNote {
    int32 frame;
    int16 pitch;
    int16 channel;
    int32 id;
    float velocity;
};

constexpr std::array<TimedNote, 11> overlap{{
    {0, 60, 0, 41, .66F}, {32, 60, 0, 52, .8F}, {72, 60, 1, 52, .73F},
    {104, 60, 0, 41, 0}, {132, 60, 0, 65, 0}, {168, 60, 0, 52, 0},
    {208, 60, 1, 52, 0},
    {248, 65, 0, -1, .68F}, {280, 65, 0, -1, .67F},
    {312, 65, 0, -1, 0}, {360, 65, 0, -1, 0},
}};

void send_audition(MarkIProcessor& processor, int note, double velocity) {
    HostMessage message;
    message.setMessageID("AuditionNote");
    auto* attributes = message.getAttributes();
    require(attributes && attributes->setInt("note", note) == kResultOk &&
            attributes->setFloat("velocity", velocity) == kResultOk &&
            processor.notify(&message) == kResultOk, "queue editor audition note");
}

void send_editor_pedal(MarkIProcessor& processor, bool enabled) {
    HostMessage message;
    message.setMessageID("AuditionSustain");
    auto* attributes = message.getAttributes();
    require(attributes && attributes->setInt("enabled", enabled ? 1 : 0) == kResultOk &&
            processor.notify(&message) == kResultOk, "set editor sustain");
}

Render<double> render_overlap(bool overflow = false, bool pedal = false, bool editor_pedal = false) {
    MarkIProcessor processor;
    ProcessSetup setup{kRealtime, kSample64, frames, 48000.0};
    require(processor.initialize(nullptr) == kResultOk && processor.setupProcessing(setup) == kResultOk &&
            processor.setActive(true) == kResultOk, "start owned-note processing");
    Render<double> result;
    auto block = [&](int32 begin, int32 end) {
        EventList events{static_cast<int32>(overlap.size())};
        for (const auto& note : overlap) {
            if (note.frame < begin || note.frame >= end) { continue; }
            Event event{};
            event.sampleOffset = note.frame - begin;
            event.type = note.velocity > 0.0F ? Event::kNoteOnEvent : Event::kNoteOffEvent;
            if (event.type == Event::kNoteOnEvent) {
                event.noteOn.pitch = note.pitch;
                event.noteOn.channel = note.channel;
                event.noteOn.noteId = note.id;
                event.noteOn.velocity = note.velocity;
            } else {
                event.noteOff.pitch = note.pitch;
                event.noteOff.channel = note.channel;
                event.noteOff.noteId = note.id;
            }
            require(events.addEvent(event) == kResultOk, "add owned-note event");
        }
        std::array<double*, 2> channels{result.left.data() + begin, result.right.data() + begin};
        AudioBusBuffers output{};
        output.numChannels = 2;
        output.channelBuffers64 = channels.data();
        ProcessData data{};
        data.processMode = kRealtime;
        data.symbolicSampleSize = kSample64;
        data.numSamples = end - begin;
        data.numOutputs = 1;
        data.outputs = &output;
        data.inputEvents = &events;
        ParameterChanges pedal_points;
        if (pedal && (begin == 0 || begin == 390)) {
            int32 index = 0;
            auto* queue = pedal_points.addParameterData(kParamSustain, index);
            require(queue && queue->addPoint(0, begin == 0 ? 1.0 : 0.0, index) == kResultOk,
                    "queue host sustain");
            data.inputParameterChanges = &pedal_points;
        }
        require(processor.process(data) == kResultOk, "render owned-note block");
    };
    const auto release_editor = [&](int pitch) {
        if (overflow) {
            for (int n = 0; n < 256; ++n) { send_audition(processor, 70, .9); }
        }
        send_audition(processor, pitch, 0.0);
    };
    if (editor_pedal) { send_editor_pedal(processor, true); }
    send_audition(processor, 60, .5);
    block(0, 92);
    release_editor(60);
    block(92, 300);
    if (editor_pedal) { send_editor_pedal(processor, false); }
    send_audition(processor, 65, .51F);
    block(300, 390);
    release_editor(65);
    block(390, frames);
    require(processor.setActive(false) == kResultOk && processor.terminate() == kResultOk,
            "stop owned-note processing");
    return result;
}

void check_note_ownership() {
    rhodes::MarkIEngine engine;
    require(engine.prepare(48000.0), "prepare owned-note timeline");
    engine.set_params(rhodes::kMarkIPresets[0].params);
    Render<double> expected;
    for (std::size_t frame = 0; frame < expected.left.size(); ++frame) {
        if (frame == 0) { engine.note_on(60, .5); }
        if (frame == 300) { engine.note_on(65, static_cast<double>(.51F)); }
        for (const auto& note : overlap) {
            if (frame != static_cast<std::size_t>(note.frame)) { continue; }
            if (note.velocity > 0.0F) { engine.note_on(note.pitch, note.velocity); }
        }
        // MIDI channel 1 is the final holder of note 60. The on-screen
        // keyboard is the final holder of note 65 after both MIDI releases.
        if (frame == 208) { engine.note_off(60); }
        if (frame == 390) { engine.note_off(65); }
        const auto sample = engine.process_sample();
        expected.left[frame] = sample.left;
        expected.right[frame] = sample.right;
    }
    require(render_overlap() == expected, "an older release damped a key still held by a different owner");
    require(render_overlap(true) == expected,
            "audition overflow changed host ownership, left a held key, or played discarded strikes");
    const auto host_pedal = render_overlap(false, true);
    require(host_pedal != expected, "host sustain did not affect the rendered audio");
    require(render_overlap(false, true, true) == host_pedal,
            "releasing the editor latch cancelled host sustain");
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--ownership") {
            check_note_ownership();
            return 0;
        }
        check_timing<float>();
        check_timing<double>();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
