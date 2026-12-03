#pragma once

#define DISTRHO_PLUGIN_BRAND "Mix Aura"
#define DISTRHO_PLUGIN_BRAND_ID MxAu
#define DISTRHO_PLUGIN_HAS_UI 1
#define DISTRHO_PLUGIN_IS_RT_SAFE 1
#define DISTRHO_PLUGIN_WANT_LATENCY 1
#define DISTRHO_PLUGIN_WANT_STATE 1
#define DISTRHO_PLUGIN_WANT_FULL_STATE 1
#define DISTRHO_PLUGIN_WANT_PARAMETER_VALUE_CHANGE_REQUEST 1
#define DISTRHO_UI_USE_NANOVG 1
#define DISTRHO_UI_DEFAULT_WIDTH 1440
#define DISTRHO_UI_DEFAULT_HEIGHT 900
#define DISTRHO_UI_USER_RESIZABLE 1

#ifdef MIXXAUR_MONO_BUILD
#define DISTRHO_PLUGIN_NAME "Mix Aura AutoTune (Mono)"
#define DISTRHO_PLUGIN_URI "urn:mixxaur:autotune:mono"
#define DISTRHO_PLUGIN_CLAP_ID "audio.mixxaur.autotune.mono"
#define DISTRHO_PLUGIN_UNIQUE_ID MXAM
#define DISTRHO_PLUGIN_VST3_CATEGORIES "Fx|Pitch Shift|Mono"
#define DISTRHO_PLUGIN_CLAP_FEATURES "audio-effect", "pitch-correction", "mono"
#define DISTRHO_PLUGIN_NUM_INPUTS 1
#define DISTRHO_PLUGIN_NUM_OUTPUTS 1
#else
#define DISTRHO_PLUGIN_NAME "Mix Aura AutoTune"
#define DISTRHO_PLUGIN_URI "urn:mixxaur:autotune"
#define DISTRHO_PLUGIN_CLAP_ID "audio.mixxaur.autotune"
#define DISTRHO_PLUGIN_UNIQUE_ID MXAT
#define DISTRHO_PLUGIN_VST3_CATEGORIES "Fx|Pitch Shift|Stereo"
#define DISTRHO_PLUGIN_CLAP_FEATURES "audio-effect", "pitch-correction", "stereo"
#define DISTRHO_PLUGIN_NUM_INPUTS 2
#define DISTRHO_PLUGIN_NUM_OUTPUTS 2
#endif

enum MixXaurParameters {
    kParameterCorrection = 0,
    kParameterRetune,
    kParameterKey,
    kParameterScale,
    kParameterBypass,
    kParameterPitchMeter,
    kParameterCentsMeter,
    kParameterConfidenceMeter,
    kParameterHumanize,
    kParameterVibratoPreserve,
    kParameterCorrectionMode,
    kParameterFlexTune,
    kParameterFormantPreserve,
    kParameterReferenceTuning,
    kParameterVoiceRange,
    kParameterPreset,
    kParameterFrequencyMeter,
    kParameterTargetNoteMeter,
    kParameterTargetFrequencyMeter,
    kParameterAutoKeyKey,
    kParameterAutoKeyScale,
    kParameterAutoKeyConfidence,
    kParameterCount
};

enum MixXaurStates {
    kStateUserPreset1 = 0,
    kStateUserPreset2,
    kStateUserPreset3,
    kStateUserPreset4,
    kStateCount
};
