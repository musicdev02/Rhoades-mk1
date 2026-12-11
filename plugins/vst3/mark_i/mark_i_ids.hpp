#pragma once

#include "rhodes/mark_i_params.hpp"
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"

#include <cstdint>

namespace rhodes::mark_i_vst3 {

// Unique VST3 class UIDs for the flagship Fender Rhodes Mark I instrument.
inline const Steinberg::FUID kMarkIProcessorUID{0x52484D31, 0x734B4559, 0x9A2B4C8D, 0x1973F001};
inline const Steinberg::FUID kMarkIControllerUID{0x52484D31, 0x734B4559, 0x9A2B4C8D, 0x1973C001};

inline constexpr const char* kMarkIPluginName = "Rhodes Mark I";
inline constexpr const char* kMarkIControllerName = "Rhodes Mark I Controller";
inline constexpr const char* kMarkIPluginVersion = "1.0.0";

// Parameter IDs 0..21 map directly to rhodes::MarkIParamId.
inline constexpr Steinberg::Vst::ParamID kParamPreset = 100;
inline constexpr Steinberg::Vst::ParamID kParamSustain = 200;
inline constexpr Steinberg::Vst::ParamID kParamModWheel = 201;
inline constexpr Steinberg::Vst::ParamID kParamExpression = 202;
inline constexpr Steinberg::Vst::ParamID kParamPitchBend = 203;
inline constexpr Steinberg::Vst::ParamID kParamAllNotesOff = 204;
// Global instrument settings, outside presets: master tune (+/-100 cents,
// 0.5 = A440) and pitch-bend range (0..12 semitones in 12 steps).
inline constexpr Steinberg::Vst::ParamID kParamTune = 205;
inline constexpr Steinberg::Vst::ParamID kParamBendRange = 206;

inline constexpr std::uint32_t kStateMagic = 0x524D4B31U; // "RMK1"
// Version 1 holds the preset and 22 parameters. Version 2 appends the
// normalized tune and bend range; it is written only when either differs
// from its default, so default sessions still load in older builds.
inline constexpr std::uint32_t kStateVersion = 1U;
inline constexpr std::uint32_t kStateVersionSettings = 2U;

} // namespace rhodes::mark_i_vst3
