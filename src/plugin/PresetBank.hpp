#pragma once

#include "dsp/PitchCorrector.hpp"

#include <array>

namespace mixaura {

struct PresetDefinition {
    const char* name;
    const char* category;
    float correction;
    float retuneMilliseconds;
    float humanize;
    float vibratoPreserve;
    float flexTuneCents;
    CorrectionMode mode;
    bool formantPreserve;
    VoiceRange voiceRange;
};

inline constexpr std::array<PresetDefinition, 18> factoryPresets{{
    {"Natural Vocal", "NATURAL", 0.78f, 68.0f, 0.62f, 0.78f, 10.0f,
     CorrectionMode::natural, true, VoiceRange::autoDetect},
    {"Soft Correction", "NATURAL", 0.62f, 88.0f, 0.78f, 0.90f, 18.0f,
     CorrectionMode::natural, true, VoiceRange::autoDetect},
    {"Gentle Tuning", "NATURAL", 0.72f, 78.0f, 0.70f, 0.84f, 14.0f,
     CorrectionMode::natural, true, VoiceRange::autoDetect},
    {"Warm Vocal", "NATURAL", 0.70f, 82.0f, 0.72f, 0.88f, 12.0f,
     CorrectionMode::natural, true, VoiceRange::autoDetect},

    {"Modern Pop", "MODERN", 0.90f, 30.0f, 0.35f, 0.62f, 5.0f,
     CorrectionMode::modern, true, VoiceRange::autoDetect},
    {"Radio Vocal", "MODERN", 0.94f, 24.0f, 0.30f, 0.55f, 4.0f,
     CorrectionMode::modern, true, VoiceRange::autoDetect},
    {"Studio Vocal", "MODERN", 0.88f, 34.0f, 0.45f, 0.72f, 7.0f,
     CorrectionMode::modern, true, VoiceRange::autoDetect},
    {"Clean Pitch", "MODERN", 0.95f, 20.0f, 0.24f, 0.48f, 3.0f,
     CorrectionMode::modern, true, VoiceRange::autoDetect},

    {"Hard Tune", "AGGRESSIVE", 1.00f, 5.0f, 0.00f, 0.00f, 0.0f,
     CorrectionMode::hardTune, true, VoiceRange::autoDetect},
    {"Fast Tuning", "AGGRESSIVE", 0.98f, 7.0f, 0.00f, 0.08f, 0.0f,
     CorrectionMode::hardTune, true, VoiceRange::autoDetect},
    {"Robotic Effect", "AGGRESSIVE", 1.00f, 5.0f, 0.00f, 0.00f, 0.0f,
     CorrectionMode::hardTune, false, VoiceRange::autoDetect},
    {"Electronic Vocal", "AGGRESSIVE", 0.98f, 8.0f, 0.05f, 0.12f, 0.0f,
     CorrectionMode::hardTune, true, VoiceRange::autoDetect},

    {"Male Low", "VOICE", 0.80f, 58.0f, 0.52f, 0.68f, 8.0f,
     CorrectionMode::natural, true, VoiceRange::low},
    {"Male High", "VOICE", 0.84f, 48.0f, 0.46f, 0.62f, 6.0f,
     CorrectionMode::modern, true, VoiceRange::mid},
    {"Female Low", "VOICE", 0.80f, 52.0f, 0.52f, 0.72f, 8.0f,
     CorrectionMode::natural, true, VoiceRange::mid},
    {"Female High", "VOICE", 0.84f, 42.0f, 0.48f, 0.64f, 6.0f,
     CorrectionMode::modern, true, VoiceRange::high},
    {"Vocal Lead", "VOICE", 0.88f, 32.0f, 0.38f, 0.68f, 5.0f,
     CorrectionMode::modern, true, VoiceRange::autoDetect},
    {"Backing Vocal", "VOICE", 0.70f, 72.0f, 0.62f, 0.84f, 12.0f,
     CorrectionMode::natural, true, VoiceRange::autoDetect}
}};

inline constexpr int customPresetIndex = static_cast<int>(factoryPresets.size());
inline constexpr int firstUserPresetIndex = customPresetIndex + 1;
inline constexpr int userPresetCount = 4;
inline constexpr int presetParameterMaximum =
    firstUserPresetIndex + userPresetCount - 1;

} // namespace mixaura
