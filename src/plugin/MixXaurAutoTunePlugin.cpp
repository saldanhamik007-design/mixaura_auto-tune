#include "DistrhoPlugin.hpp"
#include "DistrhoPluginInfo.h"

#include "PresetBank.hpp"
#include "dsp/PitchCorrector.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

START_NAMESPACE_DISTRHO

namespace {

static_assert(std::atomic<float>::is_always_lock_free,
              "The audio-thread parameter bridge requires lock-free float atomics");

constexpr std::array<const char*, 12> keyNames{{
    "C", "C-sharp", "D", "D-sharp", "E", "F",
    "F-sharp", "G", "G-sharp", "A", "A-sharp", "B"
}};
constexpr std::array<const char*, 3> scaleNames{{"Chromatic", "Major", "Minor"}};
constexpr std::array<const char*, 3> correctionModeNames{{"Natural", "Modern", "Hard Tune"}};
constexpr std::array<const char*, 4> voiceRangeNames{{"Auto", "Low", "Mid", "High"}};
constexpr std::array<const char*, mixaura::presetParameterMaximum + 1> presetNames{{
    "Natural Vocal", "Soft Correction", "Gentle Tuning", "Warm Vocal",
    "Modern Pop", "Radio Vocal", "Studio Vocal", "Clean Pitch",
    "Hard Tune", "Fast Tuning", "Robotic Effect", "Electronic Vocal",
    "Male Low", "Male High", "Female Low", "Female High", "Vocal Lead", "Backing Vocal",
    "Custom", "User 1", "User 2", "User 3", "User 4"
}};
constexpr std::array<const char*, kStateCount> userPresetStateKeys{{
    "user_preset_1", "user_preset_2", "user_preset_3", "user_preset_4"
}};
constexpr std::array<const char*, kStateCount> userPresetStateLabels{{
    "User Preset 1", "User Preset 2", "User Preset 3", "User Preset 4"
}};
constexpr std::size_t userPresetParameterCount = 12;

bool isOutputParameter(const uint32_t index) noexcept
{
    return index == kParameterPitchMeter || index == kParameterCentsMeter ||
           index == kParameterConfidenceMeter ||
           (index >= kParameterFrequencyMeter && index <= kParameterAutoKeyConfidence);
}

float clampParameter(const uint32_t index, const float value) noexcept
{
    if (!std::isfinite(value))
        return 0.0f;
    switch (index) {
    case kParameterCorrection:
    case kParameterHumanize:
    case kParameterVibratoPreserve:
        return std::clamp(value, 0.0f, 100.0f);
    case kParameterRetune:
        return std::clamp(value, 5.0f, 200.0f);
    case kParameterKey:
        return std::clamp(std::round(value), 0.0f, 11.0f);
    case kParameterScale:
        return std::clamp(std::round(value), 0.0f, 2.0f);
    case kParameterBypass:
    case kParameterFormantPreserve:
        return value >= 0.5f ? 1.0f : 0.0f;
    case kParameterCorrectionMode:
        return std::clamp(std::round(value), 0.0f, 2.0f);
    case kParameterFlexTune:
        return std::clamp(value, 0.0f, 50.0f);
    case kParameterReferenceTuning:
        return std::clamp(value, 420.0f, 460.0f);
    case kParameterVoiceRange:
        return std::clamp(std::round(value), 0.0f, 3.0f);
    case kParameterPreset:
        return std::clamp(std::round(value), 0.0f,
                          static_cast<float>(mixaura::presetParameterMaximum));
    default:
        return value;
    }
}

} // namespace

class MixXaurAutoTunePlugin final : public Plugin
{
public:
    MixXaurAutoTunePlugin()
        : Plugin(kParameterCount, 0, kStateCount)
    {
        const auto& natural = mixaura::factoryPresets[0];
        parameterValues_[kParameterCorrection].store(natural.correction * 100.0f);
        parameterValues_[kParameterRetune].store(natural.retuneMilliseconds);
        parameterValues_[kParameterKey].store(0.0f);
        parameterValues_[kParameterScale].store(0.0f);
        parameterValues_[kParameterBypass].store(0.0f);
        parameterValues_[kParameterPitchMeter].store(0.0f);
        parameterValues_[kParameterCentsMeter].store(0.0f);
        parameterValues_[kParameterConfidenceMeter].store(0.0f);
        parameterValues_[kParameterHumanize].store(natural.humanize * 100.0f);
        parameterValues_[kParameterVibratoPreserve].store(natural.vibratoPreserve * 100.0f);
        parameterValues_[kParameterCorrectionMode].store(
            static_cast<float>(natural.mode));
        parameterValues_[kParameterFlexTune].store(natural.flexTuneCents);
        parameterValues_[kParameterFormantPreserve].store(natural.formantPreserve ? 1.0f : 0.0f);
        parameterValues_[kParameterReferenceTuning].store(440.0f);
        parameterValues_[kParameterVoiceRange].store(
            static_cast<float>(natural.voiceRange));
        parameterValues_[kParameterPreset].store(0.0f);
        for (std::size_t index = kParameterFrequencyMeter; index < kParameterCount; ++index)
            parameterValues_[index].store(0.0f);
        for (auto& preset : userPresets_)
            for (auto& value : preset)
                value.store(0.0f);
        for (auto& valid : userPresetValid_)
            valid.store(false);
    }

protected:
    const char* getLabel() const override
    {
#ifdef MIXXAUR_MONO_BUILD
        return "mix_xaur_autotune_mono";
#else
        return "mix_xaur_autotune";
#endif
    }

    const char* getDescription() const override
    {
        return "Real-time monophonic vocal pitch correction with note-aware tuning.";
    }

    const char* getMaker() const override
    {
        return "Mix Xaur";
    }

    const char* getHomePage() const override
    {
        return "";
    }

    const char* getLicense() const override
    {
        return "Copyright Mix Xaur";
    }

    uint32_t getVersion() const override
    {
        return d_version(0, 2, 0);
    }

    void initAudioPort(bool input, uint32_t index, AudioPort& port) override
    {
#if DISTRHO_PLUGIN_NUM_INPUTS == 1
        port.groupId = kPortGroupMono;
#else
        port.groupId = kPortGroupStereo;
#endif
        Plugin::initAudioPort(input, index, port);
    }

    void initParameter(uint32_t index, Parameter& parameter) override
    {
        switch (index) {
        case kParameterCorrection:
            parameter.hints = kParameterIsAutomatable;
            parameter.name = "Correction Amount";
            parameter.symbol = "correction";
            parameter.unit = "%";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 100.0f;
            parameter.ranges.def = 78.0f;
            break;
        case kParameterRetune:
            parameter.hints = kParameterIsAutomatable | kParameterIsLogarithmic;
            parameter.name = "Retune Speed";
            parameter.symbol = "retune_speed";
            parameter.unit = "ms";
            parameter.ranges.min = 5.0f;
            parameter.ranges.max = 200.0f;
            parameter.ranges.def = 68.0f;
            break;
        case kParameterKey:
            parameter.hints = kParameterIsAutomatable | kParameterIsInteger;
            parameter.name = "Key";
            parameter.symbol = "key";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 11.0f;
            parameter.ranges.def = 0.0f;
            setEnumeration(parameter, keyNames.data(), keyNames.size());
            break;
        case kParameterScale:
            parameter.hints = kParameterIsAutomatable | kParameterIsInteger;
            parameter.name = "Scale";
            parameter.symbol = "scale";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 2.0f;
            parameter.ranges.def = 0.0f;
            setEnumeration(parameter, scaleNames.data(), scaleNames.size());
            break;
        case kParameterBypass:
            parameter.hints = kParameterIsAutomatable | kParameterIsBoolean;
            parameter.name = "Bypass";
            parameter.symbol = "bypass";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 1.0f;
            parameter.ranges.def = 0.0f;
            break;
        case kParameterPitchMeter:
            parameter.hints = kParameterIsOutput;
            parameter.name = "Detected Note";
            parameter.symbol = "detected_note";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 127.0f;
            parameter.ranges.def = 0.0f;
            break;
        case kParameterCentsMeter:
            parameter.hints = kParameterIsOutput;
            parameter.name = "Pitch Deviation";
            parameter.symbol = "pitch_deviation";
            parameter.unit = "cents";
            parameter.ranges.min = -100.0f;
            parameter.ranges.max = 100.0f;
            parameter.ranges.def = 0.0f;
            break;
        case kParameterConfidenceMeter:
            parameter.hints = kParameterIsOutput;
            parameter.name = "Pitch Confidence";
            parameter.symbol = "pitch_confidence";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 1.0f;
            parameter.ranges.def = 0.0f;
            break;
        case kParameterHumanize:
            parameter.hints = kParameterIsAutomatable;
            parameter.name = "Humanize";
            parameter.symbol = "humanize";
            parameter.unit = "%";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 100.0f;
            parameter.ranges.def = naturalDefaultHumanize();
            break;
        case kParameterVibratoPreserve:
            parameter.hints = kParameterIsAutomatable;
            parameter.name = "Vibrato Preserve";
            parameter.symbol = "vibrato_preserve";
            parameter.unit = "%";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 100.0f;
            parameter.ranges.def = naturalDefaultVibrato();
            break;
        case kParameterCorrectionMode:
            parameter.hints = kParameterIsAutomatable | kParameterIsInteger;
            parameter.name = "Correction Mode";
            parameter.symbol = "correction_mode";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 2.0f;
            parameter.ranges.def = 0.0f;
            setEnumeration(parameter, correctionModeNames.data(), correctionModeNames.size());
            break;
        case kParameterFlexTune:
            parameter.hints = kParameterIsAutomatable;
            parameter.name = "Flex Tune";
            parameter.symbol = "flex_tune";
            parameter.unit = "cents";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 50.0f;
            parameter.ranges.def = 10.0f;
            break;
        case kParameterFormantPreserve:
            parameter.hints = kParameterIsAutomatable | kParameterIsBoolean;
            parameter.name = "Formant Preserve";
            parameter.symbol = "formant_preserve";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 1.0f;
            parameter.ranges.def = 1.0f;
            break;
        case kParameterReferenceTuning:
            parameter.hints = kParameterIsAutomatable;
            parameter.name = "Reference Tuning";
            parameter.symbol = "reference_tuning";
            parameter.unit = "Hz";
            parameter.ranges.min = 420.0f;
            parameter.ranges.max = 460.0f;
            parameter.ranges.def = 440.0f;
            break;
        case kParameterVoiceRange:
            parameter.hints = kParameterIsAutomatable | kParameterIsInteger;
            parameter.name = "Voice Range";
            parameter.symbol = "voice_range";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 3.0f;
            parameter.ranges.def = 0.0f;
            setEnumeration(parameter, voiceRangeNames.data(), voiceRangeNames.size());
            break;
        case kParameterPreset:
            parameter.hints = kParameterIsInteger;
            parameter.name = "Preset";
            parameter.symbol = "preset";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = static_cast<float>(mixaura::presetParameterMaximum);
            parameter.ranges.def = 0.0f;
            setEnumeration(parameter, presetNames.data(), presetNames.size());
            break;
        case kParameterFrequencyMeter:
            setOutputParameter(parameter, "Detected Frequency", "detected_frequency",
                               "Hz", 0.0f, 1200.0f);
            break;
        case kParameterTargetNoteMeter:
            setOutputParameter(parameter, "Target Note", "target_note",
                               "", 0.0f, 127.0f);
            break;
        case kParameterTargetFrequencyMeter:
            setOutputParameter(parameter, "Target Frequency", "target_frequency",
                               "Hz", 0.0f, 1200.0f);
            break;
        case kParameterAutoKeyKey:
            setOutputParameter(parameter, "Auto-Key Suggested Key", "autokey_key",
                               "", 0.0f, 11.0f);
            break;
        case kParameterAutoKeyScale:
            setOutputParameter(parameter, "Auto-Key Suggested Scale", "autokey_scale",
                               "", 0.0f, 2.0f);
            break;
        case kParameterAutoKeyConfidence:
            setOutputParameter(parameter, "Auto-Key Confidence", "autokey_confidence",
                               "", 0.0f, 1.0f);
            break;
        }
    }

    void initState(uint32_t index, State& state) override
    {
        if (index >= kStateCount)
            return;
        state.hints = kStateIsHostReadable | kStateIsHostWritable;
        state.key = userPresetStateKeys[index];
        state.label = userPresetStateLabels[index];
        state.defaultValue = "";
    }

    String getState(const char* key) const override
    {
        const int slot = userPresetSlot(key);
        if (slot < 0 || !userPresetValid_[static_cast<std::size_t>(slot)].load(
                            std::memory_order_relaxed))
            return String("");

        char serialized[256]{};
        const auto& values = userPresets_[static_cast<std::size_t>(slot)];
        std::snprintf(serialized, sizeof(serialized),
                      "%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g",
                      values[0].load(std::memory_order_relaxed),
                      values[1].load(std::memory_order_relaxed),
                      values[2].load(std::memory_order_relaxed),
                      values[3].load(std::memory_order_relaxed),
                      values[4].load(std::memory_order_relaxed),
                      values[5].load(std::memory_order_relaxed),
                      values[6].load(std::memory_order_relaxed),
                      values[7].load(std::memory_order_relaxed),
                      values[8].load(std::memory_order_relaxed),
                      values[9].load(std::memory_order_relaxed),
                      values[10].load(std::memory_order_relaxed),
                      values[11].load(std::memory_order_relaxed));
        return String(serialized);
    }

    void setState(const char* key, const char* value) override
    {
        const int slot = userPresetSlot(key);
        if (slot < 0 || value == nullptr || value[0] == '\0') {
            if (slot >= 0)
                userPresetValid_[static_cast<std::size_t>(slot)].store(
                    false, std::memory_order_relaxed);
            return;
        }

        std::array<float, userPresetParameterCount> parsed{};
        int consumed = 0;
        const int count = std::sscanf(
            value,
            "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f%n",
            &parsed[0], &parsed[1], &parsed[2], &parsed[3], &parsed[4], &parsed[5],
            &parsed[6], &parsed[7], &parsed[8], &parsed[9], &parsed[10], &parsed[11],
            &consumed);
        if (count != static_cast<int>(parsed.size()) || value[consumed] != '\0')
            return;
        for (const float item : parsed) {
            if (!std::isfinite(item))
                return;
        }
        static constexpr std::array<uint32_t, userPresetParameterCount> presetParameterIndices{{
            kParameterCorrection, kParameterRetune, kParameterKey, kParameterScale,
            kParameterBypass, kParameterHumanize, kParameterVibratoPreserve,
            kParameterCorrectionMode, kParameterFlexTune, kParameterFormantPreserve,
            kParameterReferenceTuning, kParameterVoiceRange
        }};
        for (std::size_t i = 0; i < parsed.size(); ++i)
            parsed[i] = clampParameter(presetParameterIndices[i], parsed[i]);

        auto& destination = userPresets_[static_cast<std::size_t>(slot)];
        for (std::size_t i = 0; i < parsed.size(); ++i)
            destination[i].store(parsed[i], std::memory_order_relaxed);
        userPresetValid_[static_cast<std::size_t>(slot)].store(true,
                                                               std::memory_order_relaxed);
    }

    float getParameterValue(uint32_t index) const override
    {
        return index < kParameterCount ? parameterValues_[index].load(std::memory_order_relaxed)
                                       : 0.0f;
    }

    void setParameterValue(uint32_t index, float value) override
    {
        if (index >= kParameterCount || isOutputParameter(index))
            return;
        value = clampParameter(index, value);
        parameterValues_[index].store(value, std::memory_order_relaxed);

        if (index == kParameterPreset) {
            const int preset = static_cast<int>(std::lround(value));
            const int slot = preset - mixaura::firstUserPresetIndex;
            if (slot >= 0 && slot < mixaura::userPresetCount)
                applyUserPreset(static_cast<std::size_t>(slot));
            return;
        }

        if (index != kParameterKey && index != kParameterScale)
            parameterValues_[kParameterPreset].store(
                static_cast<float>(mixaura::customPresetIndex), std::memory_order_relaxed);
    }

    void activate() override
    {
        prepared_ = corrector_.prepare(getSampleRate());
        if (prepared_)
            setLatency(corrector_.latencyFrames());
        meterFrameCount_ = 0;
    }

    void run(const float** inputs, float** outputs, uint32_t frames) override
    {
        if (!prepared_) {
            copyDry(inputs, outputs, frames);
            return;
        }

        const int scaleValue = std::clamp(
            static_cast<int>(std::lround(parameterValues_[kParameterScale].load(
                std::memory_order_relaxed))), 0, 2);
        const int modeValue = std::clamp(
            static_cast<int>(std::lround(parameterValues_[kParameterCorrectionMode].load(
                std::memory_order_relaxed))), 0, 2);
        const int voiceRangeValue = std::clamp(
            static_cast<int>(std::lround(parameterValues_[kParameterVoiceRange].load(
                std::memory_order_relaxed))), 0, 3);
        const mixaura::TuningParameters parameters{
            parameterValues_[kParameterCorrection].load(std::memory_order_relaxed) / 100.0f,
            parameterValues_[kParameterRetune].load(std::memory_order_relaxed),
            static_cast<int>(std::lround(
                parameterValues_[kParameterKey].load(std::memory_order_relaxed))),
            static_cast<mixaura::Scale>(scaleValue),
            parameterValues_[kParameterBypass].load(std::memory_order_relaxed) >= 0.5f,
            parameterValues_[kParameterHumanize].load(std::memory_order_relaxed) / 100.0f,
            parameterValues_[kParameterVibratoPreserve].load(std::memory_order_relaxed) / 100.0f,
            parameterValues_[kParameterFlexTune].load(std::memory_order_relaxed),
            parameterValues_[kParameterReferenceTuning].load(std::memory_order_relaxed),
            parameterValues_[kParameterFormantPreserve].load(std::memory_order_relaxed) >= 0.5f,
            static_cast<mixaura::CorrectionMode>(modeValue),
            static_cast<mixaura::VoiceRange>(voiceRangeValue)
        };

        const float* inputChannels[DISTRHO_PLUGIN_NUM_INPUTS]{};
        for (uint32_t channel = 0; channel < DISTRHO_PLUGIN_NUM_INPUTS; ++channel)
            inputChannels[channel] = inputs != nullptr ? inputs[channel] : nullptr;
        corrector_.processBlock(inputChannels, outputs, frames,
                                DISTRHO_PLUGIN_NUM_INPUTS, parameters);

        meterFrameCount_ += frames;
        if (meterFrameCount_ >= 512) {
            meterFrameCount_ %= 512;
            updateMeters(corrector_.readout());
        }
    }

private:
    static constexpr float naturalDefaultHumanize() noexcept
    {
        return 62.0f;
    }
    static constexpr float naturalDefaultVibrato() noexcept
    {
        return 78.0f;
    }

    static void setOutputParameter(Parameter& parameter, const char* name,
                                   const char* symbol, const char* unit,
                                   const float minimum, const float maximum)
    {
        parameter.hints = kParameterIsOutput;
        parameter.name = name;
        parameter.symbol = symbol;
        parameter.unit = unit;
        parameter.ranges.min = minimum;
        parameter.ranges.max = maximum;
        parameter.ranges.def = minimum;
    }

    static void setEnumeration(Parameter& parameter,
                               const char* const* names,
                               const std::size_t count)
    {
        parameter.enumValues.count = static_cast<uint32_t>(count);
        parameter.enumValues.restrictedMode = true;
        auto* const values = new ParameterEnumerationValue[count];
        parameter.enumValues.values = values;
        for (std::size_t i = 0; i < count; ++i) {
            values[i].label = names[i];
            values[i].value = static_cast<int>(i);
        }
    }

    static int userPresetSlot(const char* key) noexcept
    {
        if (key == nullptr)
            return -1;
        for (std::size_t i = 0; i < userPresetStateKeys.size(); ++i) {
            if (std::strcmp(key, userPresetStateKeys[i]) == 0)
                return static_cast<int>(i);
        }
        return -1;
    }

    void applyUserPreset(const std::size_t slot) noexcept
    {
        if (slot >= userPresets_.size() ||
            !userPresetValid_[slot].load(std::memory_order_relaxed))
            return;
        const auto& values = userPresets_[slot];
        parameterValues_[kParameterCorrection].store(values[0], std::memory_order_relaxed);
        parameterValues_[kParameterRetune].store(values[1], std::memory_order_relaxed);
        parameterValues_[kParameterKey].store(values[2], std::memory_order_relaxed);
        parameterValues_[kParameterScale].store(values[3], std::memory_order_relaxed);
        parameterValues_[kParameterBypass].store(values[4], std::memory_order_relaxed);
        parameterValues_[kParameterHumanize].store(values[5], std::memory_order_relaxed);
        parameterValues_[kParameterVibratoPreserve].store(values[6], std::memory_order_relaxed);
        parameterValues_[kParameterCorrectionMode].store(values[7], std::memory_order_relaxed);
        parameterValues_[kParameterFlexTune].store(values[8], std::memory_order_relaxed);
        parameterValues_[kParameterFormantPreserve].store(values[9], std::memory_order_relaxed);
        parameterValues_[kParameterReferenceTuning].store(values[10], std::memory_order_relaxed);
        parameterValues_[kParameterVoiceRange].store(values[11], std::memory_order_relaxed);
    }

    void updateMeters(const mixaura::PitchReadout& readout) noexcept
    {
        parameterValues_[kParameterPitchMeter].store(
            readout.note >= 0 ? static_cast<float>(readout.note) : 0.0f,
            std::memory_order_relaxed);
        parameterValues_[kParameterCentsMeter].store(
            readout.note >= 0 ? readout.centsFromTarget : 0.0f,
            std::memory_order_relaxed);
        parameterValues_[kParameterConfidenceMeter].store(
            readout.confidence, std::memory_order_relaxed);
        parameterValues_[kParameterFrequencyMeter].store(
            readout.frequencyHz, std::memory_order_relaxed);
        parameterValues_[kParameterTargetNoteMeter].store(
            readout.targetNote >= 0 ? static_cast<float>(readout.targetNote) : 0.0f,
            std::memory_order_relaxed);
        parameterValues_[kParameterTargetFrequencyMeter].store(
            readout.targetFrequencyHz, std::memory_order_relaxed);
        parameterValues_[kParameterAutoKeyKey].store(
            readout.suggestedKey >= 0 ? static_cast<float>(readout.suggestedKey) : 0.0f,
            std::memory_order_relaxed);
        parameterValues_[kParameterAutoKeyScale].store(
            static_cast<float>(readout.suggestedScale), std::memory_order_relaxed);
        parameterValues_[kParameterAutoKeyConfidence].store(
            readout.keyConfidence, std::memory_order_relaxed);
    }

    static void copyDry(const float** inputs, float** outputs, const uint32_t frames) noexcept
    {
        if (inputs == nullptr || outputs == nullptr)
            return;
        for (uint32_t channel = 0; channel < DISTRHO_PLUGIN_NUM_OUTPUTS; ++channel) {
            if (inputs[channel] == nullptr || outputs[channel] == nullptr)
                continue;
            if (inputs[channel] != outputs[channel])
                std::memcpy(outputs[channel], inputs[channel], sizeof(float) * frames);
        }
    }

    std::array<std::atomic<float>, kParameterCount> parameterValues_{};
    std::array<std::array<std::atomic<float>, userPresetParameterCount>,
               mixaura::userPresetCount> userPresets_{};
    std::array<std::atomic<bool>, mixaura::userPresetCount> userPresetValid_{};
    mixaura::PitchCorrector corrector_{};
    uint32_t meterFrameCount_ = 0;
    bool prepared_ = false;
};

Plugin* createPlugin()
{
    return new MixXaurAutoTunePlugin();
}

END_NAMESPACE_DISTRHO
