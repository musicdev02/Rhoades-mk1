#include "mark_i_processor.hpp"
#include "mark_i_state.hpp"

#include "base/source/fstreamer.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace rhodes::mark_i_vst3 {

using namespace Steinberg;
using namespace Steinberg::Vst;

MarkIProcessor::MarkIProcessor() {
    setControllerClass(kMarkIControllerUID);
    engine_.set_params(params_);
}

FUnknown* MarkIProcessor::createInstance(void*) {
    return static_cast<IAudioProcessor*>(new MarkIProcessor());
}

tresult PLUGIN_API MarkIProcessor::initialize(FUnknown* context) {
    const tresult res = AudioEffect::initialize(context);
    if (res != kResultOk) { return res; }
    addEventInput(STR16("Event In"), 1);
    addAudioOutput(STR16("Stereo Out"), SpeakerArr::kStereo);
    return kResultOk;
}

tresult PLUGIN_API MarkIProcessor::terminate() {
    return AudioEffect::terminate();
}

tresult PLUGIN_API MarkIProcessor::setBusArrangements(
    SpeakerArrangement* inputs, int32 numIns,
    SpeakerArrangement* outputs, int32 numOuts) {
    if (numIns != 0 || numOuts != 1 || outputs == nullptr) {
        return kResultFalse;
    }
    if (outputs[0] == SpeakerArr::kStereo || outputs[0] == SpeakerArr::kMono) {
        return AudioEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
    }
    return kResultFalse;
}

tresult PLUGIN_API MarkIProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    if (symbolicSampleSize == kSample32 || symbolicSampleSize == kSample64) {
        return kResultTrue;
    }
    return kResultFalse;
}

tresult PLUGIN_API MarkIProcessor::setupProcessing(ProcessSetup& setup) {
    const double sr = std::clamp(setup.sampleRate, 32000.0, 192000.0);
    if (!engine_.prepare(sr)) { return kResultFalse; }
    reset_note_ownership();
    discard_audition_queue();
    host_sustain_ = 0.0;
    audition_sustain_ = false;
    engine_.set_params(params_);
    return AudioEffect::setupProcessing(setup);
}

tresult PLUGIN_API MarkIProcessor::setActive(TBool state) {
    active_ = (state != 0);
    if (!active_) {
        reset_note_ownership();
        discard_audition_queue();
        engine_.reset();
        host_sustain_ = 0.0;
        audition_sustain_ = false;
        engine_.set_params(params_);
    }
    return AudioEffect::setActive(state);
}

uint32 PLUGIN_API MarkIProcessor::getTailSamples() {
    return static_cast<uint32>(engine_.sample_rate_hz() * 6.0);
}

uint32 PLUGIN_API MarkIProcessor::getLatencySamples() {
    return 0;
}

void MarkIProcessor::apply_preset(std::size_t index) noexcept {
    const std::size_t clamped = std::min(index, kMarkIPresetCount - 1);
    current_preset_ = static_cast<std::uint32_t>(clamped);
    params_ = kMarkIPresets[clamped].params;
    engine_.set_params(params_);
}

void MarkIProcessor::apply_param(ParamID id, double value) noexcept {
    if (!std::isfinite(value)) { return; }
    const double v = std::clamp(value, 0.0, 1.0);
    if (id < static_cast<ParamID>(kMarkIParamCount)) {
        params_.set_normalized(static_cast<MarkIParamId>(id), v);
        engine_.set_params(params_);
        return;
    }
    switch (id) {
        case kParamPreset: {
            const auto idx = static_cast<std::size_t>(
                std::lround(v * static_cast<double>(kMarkIPresetCount - 1)));
            apply_preset(idx);
            break;
        }
        case kParamSustain:
            host_sustain_ = v;
            engine_.set_sustain(audition_sustain_ ? 1.0 : v);
            break;
        case kParamModWheel:
            engine_.set_mod_wheel(v);
            break;
        case kParamExpression:
            engine_.set_expression(v);
            break;
        case kParamPitchBend:
            engine_.set_pitch_bend(v * 2.0 - 1.0);
            break;
        case kParamTune:
            tune_ = v;
            engine_.set_master_tune(mark_i_tune_cents(v));
            break;
        case kParamBendRange:
            bend_range_ = mark_i_bend_normalized(mark_i_bend_semitones(v));
            engine_.set_pitch_bend_range(mark_i_bend_semitones(v));
            break;
        case kParamAllNotesOff:
            // MIDI CC123 carries data byte zero. Each mapped point is a
            // command, not a switch transition.
            reset_note_ownership();
            engine_.all_notes_off();
            break;
        default:
            break;
    }
}

void MarkIProcessor::reset_note_ownership() noexcept {
    host_notes_.reset();
    audition_held_.fill(false);
    audition_overflow_.store(false, std::memory_order_relaxed);
}

void MarkIProcessor::discard_audition_queue() noexcept {
    audition_read_.store(audition_write_.load(std::memory_order_acquire), std::memory_order_release);
}

void MarkIProcessor::dispatch_host_note(const Event& event) noexcept {
    static_assert(NoteTracker::lowest_pitch == kMarkIMinMidi);
    static_assert(NoteTracker::highest_pitch == kMarkIMaxMidi);
    if (event.busIndex != 0) { return; }

    MidiNote note{};
    if (event.type == Event::kNoteOnEvent) {
        note = {true, event.noteOn.channel, event.noteOn.pitch, event.noteOn.noteId,
                static_cast<double>(event.noteOn.velocity)};
    } else if (event.type == Event::kNoteOffEvent) {
        note = {false, event.noteOff.channel, event.noteOff.pitch, event.noteOff.noteId, 0.0};
    } else { return; }

    const auto change = host_notes_.apply(note).change;
    if (!change) { return; }
    const int pitch = kMarkIMinMidi + static_cast<int>(change->key);
    if (change->type == EventType::note_on) {
        engine_.note_on(pitch, change->value);
    } else if (!audition_held_[change->key]) {
        engine_.note_off(pitch);
    }
}

void MarkIProcessor::drain_audition_queue() noexcept {
    const bool requested = requested_audition_sustain_.load(std::memory_order_acquire);
    if (requested != audition_sustain_) {
        audition_sustain_ = requested;
        engine_.set_sustain(requested ? 1.0 : host_sustain_);
    }
    if (audition_overflow_.exchange(false, std::memory_order_acq_rel)) {
        // A dropped command could be a release. Discard the incomplete
        // gesture and unwind only editor ownership, never host MIDI.
        discard_audition_queue();
        for (std::size_t key = 0; key < audition_held_.size(); ++key) {
            if (!audition_held_[key]) { continue; }
            audition_held_[key] = false;
            if (host_notes_.held_count(key) == 0) {
                engine_.note_off(kMarkIMinMidi + static_cast<int>(key));
            }
        }
        return;
    }
    std::size_t r = audition_read_.load(std::memory_order_relaxed);
    const std::size_t w = audition_write_.load(std::memory_order_acquire);
    while (r != w) {
        const auto cmd = audition_ring_[r];
        const auto key = static_cast<std::size_t>(cmd.note - kMarkIMinMidi);
        if (cmd.velocity > 0.0F) {
            audition_held_[key] = true;
            engine_.note_on(cmd.note, static_cast<double>(cmd.velocity));
        } else if (audition_held_[key]) {
            audition_held_[key] = false;
            if (host_notes_.held_count(key) == 0) { engine_.note_off(cmd.note); }
        }
        r = (r + 1) & (kAuditionQueueSize - 1);
    }
    audition_read_.store(r, std::memory_order_release);
}

tresult PLUGIN_API MarkIProcessor::notify(IMessage* message) {
    if (message == nullptr) { return kInvalidArgument; }
    const char* id = message->getMessageID();
    if (id != nullptr && std::strcmp(id, "AuditionSustain") == 0) {
        auto* attrs = message->getAttributes();
        int64 enabled = 0;
        if (!attrs || attrs->getInt("enabled", enabled) != kResultOk ||
            (enabled != 0 && enabled != 1)) { return kInvalidArgument; }
        requested_audition_sustain_.store(enabled != 0, std::memory_order_release);
        return kResultOk;
    }
    if (id != nullptr && std::strcmp(id, "AuditionNote") == 0) {
        if (auto* attrs = message->getAttributes()) {
            int64 note = 60;
            double vel = 0.0;
            if (attrs->getInt("note", note) == kResultOk &&
                attrs->getFloat("velocity", vel) == kResultOk &&
                note >= kMarkIMinMidi && note <= kMarkIMaxMidi &&
                std::isfinite(vel) && vel >= 0.0 && vel <= 1.0) {
                const std::size_t w = audition_write_.load(std::memory_order_relaxed);
                const std::size_t next_w = (w + 1) & (kAuditionQueueSize - 1);
                if (next_w != audition_read_.load(std::memory_order_acquire)) {
                    audition_ring_[w] = {static_cast<std::int32_t>(note), static_cast<float>(vel)};
                    audition_write_.store(next_w, std::memory_order_release);
                } else {
                    audition_overflow_.store(true, std::memory_order_release);
                }
            }
        }
        return kResultOk;
    }
    return AudioEffect::notify(message);
}

tresult PLUGIN_API MarkIProcessor::process(ProcessData& data) {
    // One bounded cursor per available parameter. VST3 queues are ordered by
    // sample offset, so a point can be scheduled without copying host data.
    // Preset, five MIDI controls, tune and bend range follow the 22 sound params.
    constexpr auto max_queues = static_cast<int32>(kMarkIParamCount + 8);
    constexpr int32 end_of_queue = std::numeric_limits<int32>::max();
    struct Cursor {
        IParamValueQueue* queue;
        ParamID id;
        int32 count;
        int32 index = 0;
        int32 offset = end_of_queue;
        ParamValue value = 0.0;
    };
    std::array<Cursor, max_queues> cursors{};
    std::size_t cursor_count = 0;
    std::size_t preset_cursors = 0;
    if (data.inputParameterChanges != nullptr) {
        const auto count = std::min(max_queues, data.inputParameterChanges->getParameterCount());
        for (int32 i = 0; i < count; ++i) {
            auto* queue = data.inputParameterChanges->getParameterData(i);
            if (queue == nullptr) { continue; }
            const auto points = queue->getPointCount();
            if (points <= 0) { continue; }
            const auto id = queue->getParameterId();
            std::size_t position = cursor_count;
            // At a shared offset a preset supplies the base and the other
            // parameters override it, regardless of the host's queue order.
            if (id == kParamPreset) {
                while (position > preset_cursors) {
                    cursors[position] = cursors[position - 1];
                    --position;
                }
                ++preset_cursors;
            }
            cursors[position] = {queue, id, points};
            ++cursor_count;
        }
    }

    auto* out_bus = data.numOutputs > 0 ? data.outputs : nullptr;
    const auto num_channels = out_bus != nullptr ? out_bus->numChannels : 0;
    const bool is_64 = data.symbolicSampleSize == kSample64;
    const auto usable = [num_channels](auto buffers) {
        return buffers != nullptr && buffers[0] != nullptr &&
               (num_channels == 1 || buffers[1] != nullptr);
    };
    if (data.numSamples <= 0 || num_channels <= 0 ||
        !(is_64 ? usable(out_bus->channelBuffers64) : usable(out_bus->channelBuffers32))) {
        // Parameter-only flush keeps the last point per control.
        for (std::size_t i = 0; i < cursor_count; ++i) {
            auto& cursor = cursors[i];
            if (cursor.queue->getPoint(cursor.count - 1, cursor.offset, cursor.value) == kResultTrue) {
                apply_param(cursor.id, cursor.value);
            }
        }
        drain_audition_queue();
        return kResultOk;
    }

    const auto read_next = [&](Cursor& cursor) {
        if (cursor.index >= cursor.count ||
            cursor.queue->getPoint(cursor.index++, cursor.offset, cursor.value) != kResultTrue ||
            cursor.offset < 0 || cursor.offset > data.numSamples) {
            cursor.offset = end_of_queue;
        }
    };
    int32 next_parameter = end_of_queue;
    for (std::size_t i = 0; i < cursor_count; ++i) {
        read_next(cursors[i]);
        next_parameter = std::min(next_parameter, cursors[i].offset);
    }
    const auto apply_until = [&](int32 offset) {
        if (next_parameter == end_of_queue || next_parameter > offset) { return; }
        next_parameter = end_of_queue;
        for (std::size_t i = 0; i < cursor_count; ++i) {
            auto& cursor = cursors[i];
            while (cursor.offset != end_of_queue && cursor.offset <= offset) {
                apply_param(cursor.id, cursor.value);
                read_next(cursor);
            }
            next_parameter = std::min(next_parameter, cursor.offset);
        }
    };
    apply_until(0);
    drain_audition_queue();

    // Parameter changes precede MIDI events at the same sample offset.
    IEventList* events = data.inputEvents;
    const int32 event_count = events != nullptr ? events->getEventCount() : 0;
    int32 event_idx = 0;
    Event next_event{};
    bool has_event = (event_idx < event_count && events->getEvent(event_idx, next_event) == kResultOk);

    for (int32 s = 0; s < data.numSamples; ++s) {
        apply_until(s);
        while (has_event && next_event.sampleOffset <= s) {
            dispatch_host_note(next_event);
            ++event_idx;
            has_event = (event_idx < event_count &&
                         events->getEvent(event_idx, next_event) == kResultOk);
        }

        const auto frame = engine_.process_sample();
        if (is_64) {
            if (num_channels == 1) {
                out_bus->channelBuffers64[0][s] = 0.5 * (frame.left + frame.right);
            } else {
                out_bus->channelBuffers64[0][s] = frame.left;
                out_bus->channelBuffers64[1][s] = frame.right;
            }
        } else {
            if (num_channels == 1) {
                out_bus->channelBuffers32[0][s] = static_cast<float>(0.5 * (frame.left + frame.right));
            } else {
                out_bus->channelBuffers32[0][s] = static_cast<float>(frame.left);
                out_bus->channelBuffers32[1][s] = static_cast<float>(frame.right);
            }
        }
    }

    apply_until(data.numSamples);

    // Dispatch any trailing events at/beyond block end
    while (has_event) {
        dispatch_host_note(next_event);
        ++event_idx;
        has_event = (event_idx < event_count &&
                     events->getEvent(event_idx, next_event) == kResultOk);
    }

    out_bus->silenceFlags = 0;
    return kResultOk;
}

tresult PLUGIN_API MarkIProcessor::setState(IBStream* state) {
    if (state == nullptr) { return kInvalidArgument; }
    const auto loaded = read_mark_i_state(*state);
    if (!loaded) { return kResultFalse; }
    current_preset_ = loaded->preset;
    params_ = loaded->params;
    engine_.set_params(params_);
    tune_ = loaded->tune;
    bend_range_ = loaded->bend_range;
    engine_.set_master_tune(mark_i_tune_cents(tune_));
    engine_.set_pitch_bend_range(mark_i_bend_semitones(bend_range_));
    return kResultOk;
}

tresult PLUGIN_API MarkIProcessor::getState(IBStream* state) {
    if (state == nullptr) { return kInvalidArgument; }
    IBStreamer streamer(state, kLittleEndian);
    const bool legacy = mark_i_settings_are_default(tune_, bend_range_);
    if (!streamer.writeInt32u(kStateMagic) ||
        !streamer.writeInt32u(legacy ? kStateVersion : kStateVersionSettings) ||
        !streamer.writeInt32u(current_preset_)) {
        return kResultFalse;
    }
    for (std::size_t i = 0; i < kMarkIParamCount; ++i) {
        if (!streamer.writeDouble(params_.get_normalized(static_cast<MarkIParamId>(i)))) {
            return kResultFalse;
        }
    }
    if (!legacy && (!streamer.writeDouble(tune_) || !streamer.writeDouble(bend_range_))) {
        return kResultFalse;
    }
    return kResultOk;
}

} // namespace rhodes::mark_i_vst3
