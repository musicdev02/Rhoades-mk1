#pragma once

#include "mark_i_ids.hpp"
#include "rhodes/mark_i_engine.hpp"
#include "rhodes/mark_i_presets.hpp"
#include "rhodes/note_tracker.hpp"
#include "pluginterfaces/vst/ivstevents.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace rhodes::mark_i_vst3 {

class MarkIProcessor final : public Steinberg::Vst::AudioEffect {
public:
    MarkIProcessor();
    static Steinberg::FUnknown* createInstance(void* context);

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate() override;
    Steinberg::tresult PLUGIN_API setBusArrangements(
        Steinberg::Vst::SpeakerArrangement* inputs, Steinberg::int32 numIns,
        Steinberg::Vst::SpeakerArrangement* outputs, Steinberg::int32 numOuts) override;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) override;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& setup) override;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) override;
    Steinberg::uint32 PLUGIN_API getTailSamples() override;
    Steinberg::uint32 PLUGIN_API getLatencySamples() override;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;

private:
    struct AuditionCmd {
        std::int32_t note = 0;
        float velocity = 0.0F; // <= 0 means note_off
    };

    void apply_param(Steinberg::Vst::ParamID id, double value) noexcept;
    void apply_preset(std::size_t index) noexcept;
    void drain_audition_queue() noexcept;
    void dispatch_host_note(const Steinberg::Vst::Event& event) noexcept;
    void reset_note_ownership() noexcept;
    void discard_audition_queue() noexcept;

    MarkIEngine engine_{};
    NoteTracker host_notes_{};
    std::array<bool, kMarkIKeyCount> audition_held_{};
    MarkIParams params_{kMarkIPresets[0].params};
    std::uint32_t current_preset_ = 0;
    double tune_ = 0.5;
    double bend_range_ = kMarkIDefaultBendNormalized;
    bool active_ = false;
    double host_sustain_ = 0.0;
    bool audition_sustain_ = false;

    // Lock-free SPSC ring buffer for UI keyboard audition messages
    static constexpr std::size_t kAuditionQueueSize = 128;
    std::array<AuditionCmd, kAuditionQueueSize> audition_ring_{};
    std::atomic<std::size_t> audition_write_{0};
    std::atomic<std::size_t> audition_read_{0};
    static_assert(std::atomic<bool>::is_always_lock_free);
    std::atomic<bool> audition_overflow_{false};
    std::atomic<bool> requested_audition_sustain_{false};
};

} // namespace rhodes::mark_i_vst3
