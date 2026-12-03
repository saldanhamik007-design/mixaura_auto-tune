#include "dsp/PitchCorrector.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mixaura {
namespace {

constexpr float minimumFrequency = 70.0f;
constexpr float maximumFrequency = 1200.0f;
constexpr float minimumConfidence = 0.78f;
constexpr double twoPi = 6.28318530717958647692;

std::size_t nextPowerOfTwo(std::size_t value) noexcept
{
    std::size_t result = 1;
    while (result < value)
        result <<= 1;
    return result;
}

} // namespace

bool PitchCorrector::prepare(const double sampleRate)
{
    if (!std::isfinite(sampleRate) || sampleRate < 8000.0 || sampleRate > 384000.0)
        return false;

    sampleRate_ = sampleRate;
    humanizeRecoveryCoefficient_ =
        static_cast<float>(1.0 - std::exp(-1.0 / (0.18 * sampleRate_)));
    decimation_ = std::max(1u, static_cast<std::uint32_t>(std::ceil(sampleRate / 24000.0)));
    latencyFrames_ = static_cast<std::uint32_t>(std::ceil(sampleRate * 0.06));
    const std::size_t requestedSize = static_cast<std::size_t>(std::ceil(sampleRate * 0.12));
    const std::size_t ringSize = nextPowerOfTwo(std::max<std::size_t>(requestedSize, 16384));

    inputHistory_.assign(ringSize, {0.0f, 0.0f});
    overlapAudio_.assign(ringSize, {0.0f, 0.0f});
    overlapWeight_.assign(ringSize, 0.0f);
    targetMidiHistory_.assign(ringSize, 69.0f);
    sourceFrequencyHistory_.assign(ringSize, 0.0f);
    confidenceHistory_.assign(ringSize, 0.0f);
    wetHistory_.assign(ringSize, 0.0f);
    ringMask_ = ringSize - 1;
    reset();
    return true;
}

void PitchCorrector::reset() noexcept
{
    std::fill(inputHistory_.begin(), inputHistory_.end(), std::array<float, 2>{0.0f, 0.0f});
    std::fill(overlapAudio_.begin(), overlapAudio_.end(), std::array<float, 2>{0.0f, 0.0f});
    std::fill(overlapWeight_.begin(), overlapWeight_.end(), 0.0f);
    std::fill(targetMidiHistory_.begin(), targetMidiHistory_.end(), 69.0f);
    std::fill(sourceFrequencyHistory_.begin(), sourceFrequencyHistory_.end(), 0.0f);
    std::fill(confidenceHistory_.begin(), confidenceHistory_.end(), 0.0f);
    std::fill(wetHistory_.begin(), wetHistory_.end(), 0.0f);

    frameIndex_ = 0;
    analysisWrite_ = 0;
    analysisSamples_ = 0;
    analysisHopCounter_ = 0;
    decimationCounter_ = 0;
    decimationSum_ = 0.0f;
    detectedFrequency_ = 0.0f;
    detectedConfidence_ = 0.0f;
    targetMidi_ = 69.0f;
    smoothedMidi_ = 69.0f;
    wetAmount_ = 0.0f;
    selectedNote_ = -1;
    unvoicedFrames_ = 0;
    humanizeRecovery_ = 0.0f;
    synthesisPhase_ = 0.0;
    readout_ = {};
}

double PitchCorrector::midiToFrequency(const double midi) noexcept
{
    return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

double PitchCorrector::frequencyToMidi(const double frequency) noexcept
{
    if (!(frequency > 0.0) || !std::isfinite(frequency))
        return 0.0;
    return 69.0 + 12.0 * std::log2(frequency / 440.0);
}

int PitchCorrector::nearestScaleNote(const double midi, const int key, const Scale scale) noexcept
{
    static constexpr std::array<int, 7> majorNotes{{0, 2, 4, 5, 7, 9, 11}};
    static constexpr std::array<int, 7> minorNotes{{0, 2, 3, 5, 7, 8, 10}};
    const int safeKey = ((key % 12) + 12) % 12;

    if (scale == Scale::chromatic)
        return static_cast<int>(std::floor(midi + 0.5));

    const auto& degrees = scale == Scale::major ? majorNotes : minorNotes;
    const int octave = static_cast<int>(std::floor(midi / 12.0));
    int nearest = 0;
    double bestDistance = std::numeric_limits<double>::infinity();

    for (int octaveOffset = -1; octaveOffset <= 1; ++octaveOffset) {
        for (const int degree : degrees) {
            const int candidate = (octave + octaveOffset) * 12 + safeKey + degree;
            const double distance = std::abs(midi - candidate);
            if (distance < bestDistance || (distance == bestDistance && candidate < nearest)) {
                nearest = candidate;
                bestDistance = distance;
            }
        }
    }

    return nearest;
}

std::size_t PitchCorrector::ringIndex(const std::int64_t frame) const noexcept
{
    return static_cast<std::size_t>(frame) & ringMask_;
}

float PitchCorrector::inputAt(const std::int64_t frame, const std::uint32_t channel) const noexcept
{
    if (frame < 0 || inputHistory_.empty())
        return 0.0f;
    return inputHistory_[ringIndex(frame)][channel];
}

float PitchCorrector::monoAt(const std::int64_t frame) const noexcept
{
    return 0.5f * (inputAt(frame, 0) + inputAt(frame, 1));
}

void PitchCorrector::analyze() noexcept
{
    if (analysisSamples_ < analysisSize)
        return;

    std::array<float, analysisSize> ordered{};
    float mean = 0.0f;
    for (std::size_t i = 0; i < analysisSize; ++i) {
        const std::uint32_t index =
            (analysisWrite_ + static_cast<std::uint32_t>(i)) % static_cast<std::uint32_t>(analysisSize);
        ordered[i] = analysisWindow_[index];
        mean += ordered[i];
    }
    mean /= static_cast<float>(analysisSize);
    for (float& sample : ordered)
        sample -= mean;

    const double analysisRate = sampleRate_ / decimation_;
    const int minLag = std::max(2, static_cast<int>(analysisRate / maximumFrequency));
    const int maxLag = std::min(static_cast<int>(analysisSize / 2) - 1,
                                static_cast<int>(std::ceil(analysisRate / minimumFrequency)) + 1);

    float cumulativeDifference = 0.0f;
    float bestValue = 1.0f;
    int bestLag = 0;
    std::array<float, analysisSize / 2> normalized{};

    for (int lag = 1; lag <= maxLag; ++lag) {
        float difference = 0.0f;
        const std::size_t limit = analysisSize - static_cast<std::size_t>(lag);
        for (std::size_t i = 0; i < limit; ++i) {
            const float delta = ordered[i] - ordered[i + static_cast<std::size_t>(lag)];
            difference += delta * delta;
        }
        difference_[static_cast<std::size_t>(lag)] = difference;
        cumulativeDifference += difference;
        normalized[static_cast<std::size_t>(lag)] =
            cumulativeDifference > 1.0e-12f
                ? difference * static_cast<float>(lag) / cumulativeDifference
                : 1.0f;
    }

    for (int lag = minLag; lag <= maxLag; ++lag) {
        const float value = normalized[static_cast<std::size_t>(lag)];
        if (value < 0.15f) {
            while (lag < maxLag && normalized[static_cast<std::size_t>(lag + 1)] < value)
                ++lag;
            bestLag = lag;
            bestValue = normalized[static_cast<std::size_t>(lag)];
            break;
        }
        if (value < bestValue) {
            bestValue = value;
            bestLag = lag;
        }
    }

    detectedFrequency_ = 0.0f;
    detectedConfidence_ = 0.0f;
    if (bestLag >= minLag && bestLag <= maxLag && bestValue < 0.35f) {
        double refinedLag = bestLag;
        if (bestLag > 1 && bestLag < maxLag) {
            const double left = normalized[static_cast<std::size_t>(bestLag - 1)];
            const double center = normalized[static_cast<std::size_t>(bestLag)];
            const double right = normalized[static_cast<std::size_t>(bestLag + 1)];
            const double denominator = left - 2.0 * center + right;
            if (std::abs(denominator) > 1.0e-12)
                refinedLag += 0.5 * (left - right) / denominator;
        }
        refinedLag = std::clamp(refinedLag, analysisRate / maximumFrequency,
                                analysisRate / minimumFrequency);
        const double frequency = analysisRate / refinedLag;
        if (frequency >= minimumFrequency && frequency <= maximumFrequency) {
            detectedFrequency_ = static_cast<float>(frequency);
            detectedConfidence_ = std::clamp(1.0f - bestValue, 0.0f, 1.0f);
        }
    }
}

void PitchCorrector::scheduleGrain(const std::int64_t sourceCenter,
                                   const double sourceFrequency,
                                   const std::int64_t outputCenter) noexcept
{
    if (sourceFrequency < minimumFrequency || sourceFrequency > maximumFrequency)
        return;

    const double period = sampleRate_ / sourceFrequency;
    const int halfWidth = std::clamp(static_cast<int>(std::ceil(period * 1.5)), 16,
                                     static_cast<int>(latencyFrames_ / 2));
    const int searchRadius = std::max(1, static_cast<int>(period * 0.25));
    std::int64_t peak = sourceCenter;
    float peakValue = -std::numeric_limits<float>::infinity();
    for (int offset = -searchRadius; offset <= searchRadius; ++offset) {
        const float sample = monoAt(sourceCenter + offset);
        if (sample > peakValue) {
            peakValue = sample;
            peak = sourceCenter + offset;
        }
    }

    for (int offset = -halfWidth; offset <= halfWidth; ++offset) {
        const double phase = static_cast<double>(offset) / halfWidth;
        const float window = static_cast<float>(0.5 + 0.5 * std::cos(phase * 3.14159265358979323846));
        const std::size_t index = ringIndex(outputCenter + offset);
        overlapAudio_[index][0] += inputAt(peak + offset, 0) * window;
        overlapAudio_[index][1] += inputAt(peak + offset, 1) * window;
        overlapWeight_[index] += window;
    }
}

void PitchCorrector::processSample(const float left,
                                   const float right,
                                   float& outputLeft,
                                   float& outputRight,
                                   const TuningParameters& parameters) noexcept
{
    const std::int64_t currentFrame = frameIndex_;
    const std::size_t currentIndex = ringIndex(currentFrame);
    inputHistory_[currentIndex] = {left, right};

    decimationSum_ += 0.5f * (left + right);
    if (++decimationCounter_ >= decimation_) {
        analysisWindow_[analysisWrite_] = decimationSum_ / static_cast<float>(decimation_);
        analysisWrite_ = (analysisWrite_ + 1) % static_cast<std::uint32_t>(analysisSize);
        analysisSamples_ = std::min<std::uint32_t>(analysisSamples_ + 1, analysisSize);
        decimationCounter_ = 0;
        decimationSum_ = 0.0f;

        if (++analysisHopCounter_ >= 128) {
            analysisHopCounter_ = 0;
            analyze();
        }
    }

    const float correction = std::clamp(parameters.correction, 0.0f, 1.0f);
    if (detectedConfidence_ >= minimumConfidence && detectedFrequency_ > 0.0f) {
        const double detectedMidi = frequencyToMidi(detectedFrequency_);
        const int candidateNote = nearestScaleNote(detectedMidi, parameters.key, parameters.scale);
        if (selectedNote_ < 0) {
            selectedNote_ = candidateNote;
            humanizeRecovery_ = 0.0f;
        } else if (candidateNote != selectedNote_) {
            const double candidateDistance = std::abs(detectedMidi - candidateNote);
            const double selectedDistance = std::abs(detectedMidi - selectedNote_);
            if (candidateDistance + 0.12 < selectedDistance) {
                selectedNote_ = candidateNote;
                humanizeRecovery_ = 0.0f;
            } else {
                humanizeRecovery_ +=
                    (1.0f - humanizeRecovery_) * humanizeRecoveryCoefficient_;
            }
        } else {
            humanizeRecovery_ +=
                (1.0f - humanizeRecovery_) * humanizeRecoveryCoefficient_;
        }
        unvoicedFrames_ = 0;

        const float humanize = std::clamp(parameters.humanize, 0.0f, 1.0f);
        const float effectiveCorrection =
            correction * (1.0f - humanize * (1.0f - humanizeRecovery_));
        targetMidi_ = static_cast<float>(
            detectedMidi + (selectedNote_ - detectedMidi) * effectiveCorrection);
    } else {
        unvoicedFrames_ = std::min(
            unvoicedFrames_ + 1, static_cast<std::uint32_t>(sampleRate_));
        if (unvoicedFrames_ >= static_cast<std::uint32_t>(sampleRate_ * 0.12)) {
            selectedNote_ = -1;
            humanizeRecovery_ = 0.0f;
        }
    }

    const float retuneMs = std::clamp(parameters.retuneMilliseconds, 5.0f, 200.0f);
    const float retuneCoefficient =
        static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * retuneMs * sampleRate_)));
    smoothedMidi_ += (targetMidi_ - smoothedMidi_) * retuneCoefficient;
    const float wantedWet = parameters.bypass || correction == 0.0f ||
                                    detectedConfidence_ < minimumConfidence
                                ? 0.0f
                                : detectedConfidence_;
    const float wetCoefficient = static_cast<float>(1.0 - std::exp(-1.0 / (0.012 * sampleRate_)));
    wetAmount_ += (wantedWet - wetAmount_) * wetCoefficient;

    targetMidiHistory_[currentIndex] = smoothedMidi_;
    sourceFrequencyHistory_[currentIndex] = detectedFrequency_;
    confidenceHistory_[currentIndex] = detectedConfidence_;
    wetHistory_[currentIndex] = wetAmount_;

    const std::int64_t analysisAge =
        static_cast<std::int64_t>(analysisSize / 2) * decimation_;
    const int estimatedHalfWidth =
        detectedFrequency_ >= minimumFrequency && detectedFrequency_ <= maximumFrequency
            ? std::clamp(static_cast<int>(
                             std::ceil(sampleRate_ / detectedFrequency_ * 1.5)),
                         16, static_cast<int>(latencyFrames_ / 2))
            : 16;
    const std::int64_t sourceLookAhead =
        std::max(analysisAge, static_cast<std::int64_t>(estimatedHalfWidth));
    const std::int64_t sourceFrame = currentFrame - sourceLookAhead;
    const std::int64_t parameterFrame = sourceFrame + analysisAge;
    if (parameterFrame >= 0 && sourceFrame >= 0) {
        const std::size_t parameterIndex = ringIndex(parameterFrame);
        const float sourceFrequency = sourceFrequencyHistory_[parameterIndex];
        const float wet = wetHistory_[parameterIndex];
        const float targetFrequency =
            static_cast<float>(midiToFrequency(targetMidiHistory_[parameterIndex]));

        if (sourceFrequency >= minimumFrequency && wet > 0.01f) {
            synthesisPhase_ += std::clamp(targetFrequency, minimumFrequency, maximumFrequency) /
                               static_cast<float>(sampleRate_);
            if (synthesisPhase_ >= 1.0) {
                synthesisPhase_ -= std::floor(synthesisPhase_);
                scheduleGrain(sourceFrame, sourceFrequency, sourceFrame);
            }
        } else {
            synthesisPhase_ = 0.0;
        }
    }

    const std::int64_t playbackFrame = currentFrame - latencyFrames_;
    float correctedLeft = inputAt(playbackFrame, 0);
    float correctedRight = inputAt(playbackFrame, 1);
    if (playbackFrame >= 0) {
        const std::size_t playbackIndex = ringIndex(currentFrame - latencyFrames_);
        const float weight = overlapWeight_[playbackIndex];
        if (weight > 1.0e-6f) {
            correctedLeft = overlapAudio_[playbackIndex][0] / weight;
            correctedRight = overlapAudio_[playbackIndex][1] / weight;
        }
        overlapAudio_[playbackIndex] = {0.0f, 0.0f};
        overlapWeight_[playbackIndex] = 0.0f;
    } else {
        correctedLeft = 0.0f;
        correctedRight = 0.0f;
    }

    const std::int64_t outputParameterFrame = currentFrame - latencyFrames_ + analysisAge;
    const float blend = outputParameterFrame >= 0
                            ? wetHistory_[ringIndex(outputParameterFrame)]
                            : 0.0f;
    outputLeft = left;
    outputRight = right;
    if (playbackFrame >= 0) {
        outputLeft = inputAt(playbackFrame, 0) * (1.0f - blend) + correctedLeft * blend;
        outputRight = inputAt(playbackFrame, 1) * (1.0f - blend) + correctedRight * blend;
    } else {
        outputLeft = outputRight = 0.0f;
    }

    readout_.frequencyHz = detectedFrequency_;
    readout_.targetFrequencyHz = static_cast<float>(midiToFrequency(smoothedMidi_));
    readout_.confidence = detectedConfidence_;
    readout_.correctionMix = wetAmount_;
    readout_.note = detectedFrequency_ > 0.0f
                        ? static_cast<int>(std::floor(frequencyToMidi(detectedFrequency_) + 0.5))
                        : -1;
    if (detectedFrequency_ > 0.0f) {
        const double inputMidi = frequencyToMidi(detectedFrequency_);
        const int targetNote = selectedNote_ >= 0
                                   ? selectedNote_
                                   : nearestScaleNote(inputMidi, parameters.key, parameters.scale);
        readout_.targetNote = targetNote;
        readout_.centsFromTarget = static_cast<float>((inputMidi - targetNote) * 100.0);
    } else {
        readout_.targetNote = -1;
        readout_.centsFromTarget = 0.0f;
    }

    ++frameIndex_;
}

void PitchCorrector::processBlock(const float* const* inputs,
                                 float* const* outputs,
                                 const std::uint32_t frames,
                                 const std::uint32_t channels,
                                 const TuningParameters& parameters) noexcept
{
    const std::uint32_t activeChannels = std::min(channels, 2u);
    for (std::uint32_t i = 0; i < frames; ++i) {
        const float left = inputs != nullptr && inputs[0] != nullptr ? inputs[0][i] : 0.0f;
        const float right = activeChannels > 1 && inputs != nullptr && inputs[1] != nullptr
                                ? inputs[1][i]
                                : left;
        float outputLeft = 0.0f;
        float outputRight = 0.0f;
        processSample(left, right, outputLeft, outputRight, parameters);
        if (outputs != nullptr && outputs[0] != nullptr)
            outputs[0][i] = outputLeft;
        if (activeChannels > 1 && outputs != nullptr && outputs[1] != nullptr)
            outputs[1][i] = outputRight;
    }
}

} // namespace mixaura
