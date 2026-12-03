#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mixaura {

enum class Scale : int {
    chromatic = 0,
    major = 1,
    minor = 2
};

enum class CorrectionMode : int {
    natural = 0,
    modern = 1,
    hardTune = 2
};

enum class VoiceRange : int {
    autoDetect = 0,
    low = 1,
    mid = 2,
    high = 3
};

struct TuningParameters {
    float correction = 1.0f;
    float retuneMilliseconds = 35.0f;
    int key = 0;
    Scale scale = Scale::chromatic;
    bool bypass = false;
    float humanize = 0.0f;
    float vibratoPreserve = 0.0f;
    float flexTuneCents = 0.0f;
    float referenceHz = 440.0f;
    bool formantPreserve = true;
    CorrectionMode mode = CorrectionMode::natural;
    VoiceRange voiceRange = VoiceRange::autoDetect;
};

struct PitchReadout {
    float frequencyHz = 0.0f;
    float targetFrequencyHz = 0.0f;
    float confidence = 0.0f;
    float correctionMix = 0.0f;
    float centsFromTarget = 0.0f;
    int note = -1;
    int targetNote = -1;
    int suggestedKey = -1;
    Scale suggestedScale = Scale::major;
    float keyConfidence = 0.0f;
};

class PitchCorrector {
public:
    static constexpr std::size_t analysisSize = 768;

    bool prepare(double sampleRate);
    void reset() noexcept;
    void processBlock(const float* const* inputs,
                      float* const* outputs,
                      std::uint32_t frames,
                      std::uint32_t channels,
                      const TuningParameters& parameters) noexcept;

    std::uint32_t latencyFrames() const noexcept { return latencyFrames_; }
    PitchReadout readout() const noexcept { return readout_; }

    static double midiToFrequency(double midi, double referenceHz = 440.0) noexcept;
    static double frequencyToMidi(double frequency, double referenceHz = 440.0) noexcept;
    static int nearestScaleNote(double midi, int key, Scale scale) noexcept;

private:
    void analyze(float referenceHz, VoiceRange voiceRange) noexcept;
    void updateKeySuggestion() noexcept;
    void scheduleGrain(std::int64_t sourceCenter,
                       double sourceFrequency,
                       double targetFrequency,
                       bool preserveFormants,
                       std::int64_t outputCenter) noexcept;
    float inputAt(std::int64_t frame, std::uint32_t channel) const noexcept;
    float monoAt(std::int64_t frame) const noexcept;
    std::size_t ringIndex(std::int64_t frame) const noexcept;
    void processSample(float left,
                       float right,
                       float& outputLeft,
                       float& outputRight,
                       const TuningParameters& parameters,
                       float retuneCoefficient) noexcept;

    double sampleRate_ = 0.0;
    std::uint32_t decimation_ = 1;
    std::uint32_t latencyFrames_ = 0;
    std::size_t ringMask_ = 0;
    std::int64_t frameIndex_ = 0;

    std::vector<std::array<float, 2>> inputHistory_;
    std::vector<std::array<float, 2>> overlapAudio_;
    std::vector<float> overlapWeight_;
    std::vector<float> targetMidiHistory_;
    std::vector<float> sourceFrequencyHistory_;
    std::vector<float> confidenceHistory_;
    std::vector<float> wetHistory_;

    std::array<float, analysisSize> analysisWindow_{};
    std::array<float, analysisSize / 2> difference_{};
    std::uint32_t analysisWrite_ = 0;
    std::uint32_t analysisSamples_ = 0;
    std::uint32_t analysisHopCounter_ = 0;
    std::uint32_t decimationCounter_ = 0;
    float decimationSum_ = 0.0f;
    float detectedFrequency_ = 0.0f;
    float detectedMidi_ = 0.0f;
    float detectedConfidence_ = 0.0f;
    float detectedReferenceHz_ = 440.0f;
    float wetCoefficient_ = 0.0f;
    float vibratoCoefficient_ = 0.0f;
    float sustainCenterCoefficient_ = 0.0f;
    float sustainRiseCoefficient_ = 0.0f;
    float vibratoAmount_ = 0.0f;
    bool analysisUpdated_ = false;
    float targetMidi_ = 69.0f;
    float smoothedMidi_ = 69.0f;
    float wetAmount_ = 0.0f;
    int selectedNote_ = -1;
    std::uint32_t unvoicedFrames_ = 0;
    float humanizeRecovery_ = 0.0f;
    float humanizeRecoveryCoefficient_ = 0.0f;
    float sustainProgress_ = 0.0f;
    float pitchCenterMidi_ = 69.0f;
    float pitchCenterCoefficient_ = 0.0f;
    float sustainCenterMidi_ = 69.0f;
    std::array<float, 12> pitchClassHistogram_{};
    float keyEvidence_ = 0.0f;
    int suggestedKey_ = -1;
    Scale suggestedScale_ = Scale::major;
    float keyConfidence_ = 0.0f;
    double synthesisPhase_ = 0.0;
    PitchReadout readout_{};
};

} // namespace mixaura
