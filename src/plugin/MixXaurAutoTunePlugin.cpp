#include "DistrhoPlugin.hpp"
#include "DistrhoPluginInfo.h"

#include "dsp/PitchCorrector.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

START_NAMESPACE_DISTRHO

namespace {

constexpr std::array<const char*, 12> keyNames{{
    "C", "C-sharp", "D", "D-sharp", "E", "F",
    "F-sharp", "G", "G-sharp", "A", "A-sharp", "B"
}};

constexpr std::array<const char*, 3> scaleNames{{"Chromatic", "Major", "Minor"}};

} // namespace

class MixXaurAutoTunePlugin final : public Plugin
{
public:
    MixXaurAutoTunePlugin()
        : Plugin(kParameterCount, 0, 0)
    {
        parameterValues_[kParameterCorrection].store(1.0f);
        parameterValues_[kParameterRetune].store(35.0f);
        parameterValues_[kParameterKey].store(0.0f);
        parameterValues_[kParameterScale].store(0.0f);
        parameterValues_[kParameterBypass].store(0.0f);
        parameterValues_[kParameterPitchMeter].store(0.0f);
        parameterValues_[kParameterCentsMeter].store(0.0f);
        parameterValues_[kParameterConfidenceMeter].store(0.0f);
        parameterValues_[kParameterHumanize].store(0.0f);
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
        return "Real-time monophonic vocal pitch correction with scale targeting.";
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
        return d_version(0, 1, 0);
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
            parameter.name = "Correction";
            parameter.symbol = "correction";
            parameter.unit = "%";
            parameter.ranges.min = 0.0f;
            parameter.ranges.max = 100.0f;
            parameter.ranges.def = 100.0f;
            break;
        case kParameterRetune:
            parameter.hints = kParameterIsAutomatable | kParameterIsLogarithmic;
            parameter.name = "Retune Speed";
            parameter.symbol = "retune_speed";
            parameter.unit = "ms";
            parameter.ranges.min = 5.0f;
            parameter.ranges.max = 200.0f;
            parameter.ranges.def = 35.0f;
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
            parameter.name = "Target Note";
            parameter.symbol = "target_note";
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
            parameter.ranges.def = 0.0f;
            break;
        }
    }

    float getParameterValue(uint32_t index) const override
    {
        return index < kParameterCount ? parameterValues_[index].load(std::memory_order_relaxed)
                                       : 0.0f;
    }

    void setParameterValue(uint32_t index, float value) override
    {
        if (index >= kParameterCount ||
            (index >= kParameterPitchMeter && index <= kParameterConfidenceMeter))
            return;

        parameterValues_[index].store(value, std::memory_order_relaxed);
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

        const auto scaleValue = static_cast<int>(
            std::clamp(std::lround(parameterValues_[kParameterScale].load(std::memory_order_relaxed)),
                       0l, 2l));
        const mixaura::TuningParameters parameters{
            parameterValues_[kParameterCorrection].load(std::memory_order_relaxed) / 100.0f,
            parameterValues_[kParameterRetune].load(std::memory_order_relaxed),
            static_cast<int>(std::lround(
                parameterValues_[kParameterKey].load(std::memory_order_relaxed))),
            static_cast<mixaura::Scale>(scaleValue),
            parameterValues_[kParameterBypass].load(std::memory_order_relaxed) >= 0.5f,
            parameterValues_[kParameterHumanize].load(std::memory_order_relaxed) / 100.0f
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

    void updateMeters(const mixaura::PitchReadout& readout) noexcept
    {
        const float note =
            readout.targetNote >= 0 ? static_cast<float>(readout.targetNote) : 0.0f;
        const float cents = readout.note >= 0 ? readout.centsFromTarget : 0.0f;
        const float confidence = readout.confidence;

        parameterValues_[kParameterPitchMeter].store(note, std::memory_order_relaxed);
        parameterValues_[kParameterCentsMeter].store(cents, std::memory_order_relaxed);
        parameterValues_[kParameterConfidenceMeter].store(confidence, std::memory_order_relaxed);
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
    mixaura::PitchCorrector corrector_{};
    uint32_t meterFrameCount_ = 0;
    bool prepared_ = false;
};

Plugin* createPlugin()
{
    return new MixXaurAutoTunePlugin();
}

END_NAMESPACE_DISTRHO
