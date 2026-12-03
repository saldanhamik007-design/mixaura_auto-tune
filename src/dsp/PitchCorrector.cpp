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
    pitchCenterCoefficient_ =
        static_cast<float>(1.0 - std::exp(-1.0 / (0.045 * sampleRate_)));
    sustainCenterCoefficient_ =
        static_cast<float>(1.0 - std::exp(-1.0 / (0.65 * sampleRate_)));
    sustainRiseCoefficient_ =
        static_cast<float>(1.0 - std::exp(-1.0 / (0.55 * sampleRate_)));
    wetCoefficient_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.012 * sampleRate_)));
    vibratoCoefficient_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.02 * sampleRate_)));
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
    detectedMidi_ = 0.0f;
    detectedConfidence_ = 0.0f;
    detectedReferenceHz_ = 440.0f;
    analysisUpdated_ = false;
    targetMidi_ = 69.0f;
    smoothedMidi_ = 69.0f;
    wetAmount_ = 0.0f;
    selectedNote_ = -1;
    unvoicedFrames_ = 0;
    humanizeRecovery_ = 0.0f;
    sustainProgress_ = 0.0f;
    pitchCenterMidi_ = 69.0f;
    sustainCenterMidi_ = 69.0f;
    pitchClassHistogram_.fill(0.0f);
    keyEvidence_ = 0.0f;
    suggestedKey_ = -1;
    suggestedScale_ = Scale::major;
    keyConfidence_ = 0.0f;
    vibratoAmount_ = 0.0f;
    synthesisPhase_ = 0.0;
    readout_ = {};
}

double PitchCorrector::midiToFrequency(const double midi, const double referenceHz) noexcept
{
    const double safeReference = std::isfinite(referenceHz) && referenceHz >= 400.0 &&
                                         referenceHz <= 480.0
                                     ? referenceHz
                                     : 440.0;
    return safeReference * std::pow(2.0, (midi - 69.0) / 12.0);
}

double PitchCorrector::frequencyToMidi(const double frequency, const double referenceHz) noexcept
{
    if (!(frequency > 0.0) || !std::isfinite(frequency))
        return 0.0;
    const double safeReference = std::isfinite(referenceHz) && referenceHz >= 400.0 &&
                                         referenceHz <= 480.0
                                     ? referenceHz
                                     : 440.0;
    return 69.0 + 12.0 * std::log2(frequency / safeReference);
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

void PitchCorrector::analyze(const float referenceHz, const VoiceRange voiceRange) noexcept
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
    float rangeMinimum = minimumFrequency;
    float rangeMaximum = maximumFrequency;
    switch (voiceRange) {
    case VoiceRange::low:
        rangeMinimum = 70.0f;
        rangeMaximum = 420.0f;
        break;
    case VoiceRange::mid:
        rangeMinimum = 100.0f;
        rangeMaximum = 750.0f;
        break;
    case VoiceRange::high:
        rangeMinimum = 150.0f;
        rangeMaximum = 1200.0f;
        break;
    case VoiceRange::autoDetect:
        break;
    }
    const int minLag = std::max(2, static_cast<int>(analysisRate / rangeMaximum));
    const int maxLag = std::min(static_cast<int>(analysisSize / 2) - 1,
                                static_cast<int>(std::ceil(analysisRate / rangeMinimum)) + 1);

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
    detectedMidi_ = 0.0f;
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
        refinedLag = std::clamp(refinedLag, analysisRate / rangeMaximum,
                                analysisRate / rangeMinimum);
        const double frequency = analysisRate / refinedLag;
        if (frequency >= rangeMinimum && frequency <= rangeMaximum) {
            detectedFrequency_ = static_cast<float>(frequency);
            detectedMidi_ = static_cast<float>(frequencyToMidi(frequency, referenceHz));
            detectedConfidence_ = std::clamp(1.0f - bestValue, 0.0f, 1.0f);
        }
    }
    detectedReferenceHz_ = referenceHz;
    analysisUpdated_ = true;
}

void PitchCorrector::updateKeySuggestion() noexcept
{
    static constexpr std::array<float, 12> majorProfile{{
        6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f,
        2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f
    }};
    static constexpr std::array<float, 12> minorProfile{{
        6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f,
        2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f
    }};

    float maximumBin = 0.0f;
    std::uint32_t activePitchClasses = 0;
    float sum = 0.0f;
    for (const float value : pitchClassHistogram_) {
        maximumBin = std::max(maximumBin, value);
        sum += value;
    }
    if (maximumBin <= 1.0e-5f || sum <= 0.0f || keyEvidence_ < 1.5f) {
        suggestedKey_ = -1;
        keyConfidence_ = 0.0f;
        return;
    }
    for (const float value : pitchClassHistogram_) {
        if (value >= maximumBin * 0.08f && value >= 0.025f)
            ++activePitchClasses;
    }
    if (activePitchClasses < 3) {
        suggestedKey_ = -1;
        keyConfidence_ = 0.0f;
        return;
    }

    std::array<float, 12> observed{};
    const float meanObserved = sum / 12.0f;
    float observedEnergy = 0.0f;
    for (std::size_t i = 0; i < observed.size(); ++i) {
        observed[i] = pitchClassHistogram_[i] - meanObserved;
        observedEnergy += observed[i] * observed[i];
    }
    if (observedEnergy <= 1.0e-9f) {
        suggestedKey_ = -1;
        keyConfidence_ = 0.0f;
        return;
    }

    float bestScore = -2.0f;
    float secondScore = -2.0f;
    int bestKey = -1;
    Scale bestScale = Scale::major;
    for (int tonic = 0; tonic < 12; ++tonic) {
        for (const Scale scale : {Scale::major, Scale::minor}) {
            const auto& profile = scale == Scale::major ? majorProfile : minorProfile;
            float meanProfile = 0.0f;
            for (const float value : profile)
                meanProfile += value / 12.0f;
            float dot = 0.0f;
            float profileEnergy = 0.0f;
            for (int pitchClass = 0; pitchClass < 12; ++pitchClass) {
                const int degree = (pitchClass - tonic + 12) % 12;
                const float centered = profile[static_cast<std::size_t>(degree)] - meanProfile;
                dot += observed[static_cast<std::size_t>(pitchClass)] * centered;
                profileEnergy += centered * centered;
            }
            const float score = dot / std::sqrt(observedEnergy * profileEnergy);
            if (score > bestScore) {
                secondScore = bestScore;
                bestScore = score;
                bestKey = tonic;
                bestScale = scale;
            } else if (score > secondScore) {
                secondScore = score;
            }
        }
    }

    const float noteVariety = std::min(1.0f, static_cast<float>(activePitchClasses) / 5.0f);
    const float evidence = std::min(1.0f, keyEvidence_ / 8.0f);
    suggestedKey_ = bestKey;
    suggestedScale_ = bestScale;
    keyConfidence_ = std::clamp((bestScore - secondScore) * 9.0f, 0.0f, 1.0f) *
                     noteVariety * evidence;
    if (keyConfidence_ < 0.08f)
        suggestedKey_ = -1;
}

void PitchCorrector::scheduleGrain(const std::int64_t sourceCenter,
                                   const double sourceFrequency,
                                   const double targetFrequency,
                                   const bool preserveFormants,
                                   const std::int64_t outputCenter) noexcept
{
    if (sourceFrequency < minimumFrequency || sourceFrequency > maximumFrequency ||
        !(targetFrequency > 0.0) || !std::isfinite(targetFrequency))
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
        const double ratio = preserveFormants
                                 ? 1.0
                                 : std::clamp(targetFrequency / sourceFrequency, 0.5, 2.0);
        const auto sourceOffset = static_cast<std::int64_t>(std::llround(offset * ratio));
        overlapAudio_[index][0] += inputAt(peak + sourceOffset, 0) * window;
        overlapAudio_[index][1] += inputAt(peak + sourceOffset, 1) * window;
        overlapWeight_[index] += window;
    }
}

void PitchCorrector::processSample(const float left,
                                   const float right,
                                   float& outputLeft,
                                   float& outputRight,
                                   const TuningParameters& parameters,
                                   const float retuneCoefficient) noexcept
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
            const float reference = std::clamp(parameters.referenceHz, 400.0f, 480.0f);
            analyze(reference, parameters.voiceRange);
        }
    }

    const float correction = std::clamp(parameters.correction, 0.0f, 1.0f);
    bool noteChanged = false;
    if (analysisUpdated_) {
        analysisUpdated_ = false;
        const float analysisInterval =
            static_cast<float>(128.0 * decimation_ / sampleRate_);
        const float histogramDecay = std::exp(-analysisInterval / 12.0f);
        for (float& value : pitchClassHistogram_)
            value *= histogramDecay;
        keyEvidence_ *= histogramDecay;
        if (detectedConfidence_ >= minimumConfidence && detectedFrequency_ > 0.0f) {
            const int pitchClass =
                ((static_cast<int>(std::lround(detectedMidi_)) % 12) + 12) % 12;
            pitchClassHistogram_[static_cast<std::size_t>(pitchClass)] +=
                analysisInterval * detectedConfidence_;
            keyEvidence_ = std::min(30.0f, keyEvidence_ + analysisInterval);
            const int candidateNote =
                nearestScaleNote(detectedMidi_, parameters.key, parameters.scale);
            if (selectedNote_ < 0) {
                selectedNote_ = candidateNote;
                humanizeRecovery_ = 0.0f;
                pitchCenterMidi_ = detectedMidi_;
                sustainCenterMidi_ = detectedMidi_;
                sustainProgress_ = 0.0f;
                noteChanged = true;
            } else if (candidateNote != selectedNote_) {
                const double candidateDistance = std::abs(detectedMidi_ - candidateNote);
                const double selectedDistance = std::abs(detectedMidi_ - selectedNote_);
                if (candidateDistance + 0.12 < selectedDistance) {
                    selectedNote_ = candidateNote;
                    humanizeRecovery_ = 0.0f;
                    pitchCenterMidi_ = detectedMidi_;
                    sustainCenterMidi_ = detectedMidi_;
                    sustainProgress_ = 0.0f;
                    noteChanged = true;
                }
            }
        }
        updateKeySuggestion();
    }

    if (detectedConfidence_ >= minimumConfidence && detectedFrequency_ > 0.0f) {
        if (!noteChanged) {
            humanizeRecovery_ +=
                (1.0f - humanizeRecovery_) * humanizeRecoveryCoefficient_;
            sustainProgress_ +=
                (1.0f - sustainProgress_) * sustainRiseCoefficient_;
        }
        pitchCenterMidi_ +=
            (detectedMidi_ - pitchCenterMidi_) * pitchCenterCoefficient_;
        sustainCenterMidi_ +=
            (detectedMidi_ - sustainCenterMidi_) * sustainCenterCoefficient_;
        unvoicedFrames_ = 0;

        const float humanize = std::clamp(parameters.humanize, 0.0f, 1.0f);
        float modeCorrection = correction;
        float modeVibratoScale = 1.0f;
        switch (parameters.mode) {
        case CorrectionMode::natural:
            break;
        case CorrectionMode::modern:
            break;
        case CorrectionMode::hardTune:
            modeVibratoScale = 0.12f;
            break;
        }
        const float distanceCents =
            std::abs(detectedMidi_ - static_cast<float>(selectedNote_)) * 100.0f;
        const float flex = std::clamp(parameters.flexTuneCents, 0.0f, 50.0f);
        if (distanceCents <= flex) {
            modeCorrection = 0.0f;
        } else if (flex > 0.0f && distanceCents > 0.0f) {
            modeCorrection *= std::clamp((distanceCents - flex) / distanceCents, 0.0f, 1.0f);
        }
        const float onsetProtection =
            1.0f - humanize * (1.0f - humanizeRecovery_) * 0.8f;
        const float effectiveCorrection = modeCorrection * onsetProtection;
        const float slowPitchNuance =
            std::clamp(sustainCenterMidi_ - static_cast<float>(selectedNote_), -0.15f, 0.15f) *
            humanize * sustainProgress_;
        const float vibratoPreserve =
            std::clamp(parameters.vibratoPreserve, 0.0f, 1.0f);
        vibratoAmount_ +=
            (vibratoPreserve - vibratoAmount_) * vibratoCoefficient_;
        const float vibrato =
            (detectedMidi_ - pitchCenterMidi_) * vibratoAmount_ * modeVibratoScale;
        const float corrected =
            detectedMidi_ + (static_cast<float>(selectedNote_) - detectedMidi_) *
                                effectiveCorrection;
        targetMidi_ = corrected + slowPitchNuance + vibrato;
    } else {
        unvoicedFrames_ = std::min(
            unvoicedFrames_ + 1, static_cast<std::uint32_t>(sampleRate_));
        sustainProgress_ += (0.0f - sustainProgress_) * sustainRiseCoefficient_;
        if (unvoicedFrames_ >= static_cast<std::uint32_t>(sampleRate_ * 0.12)) {
            selectedNote_ = -1;
            humanizeRecovery_ = 0.0f;
        }
    }

    smoothedMidi_ += (targetMidi_ - smoothedMidi_) * retuneCoefficient;
    const float wantedWet = parameters.bypass || correction == 0.0f ||
                                    detectedConfidence_ < minimumConfidence
                                ? 0.0f
                                : detectedConfidence_;
    wetAmount_ += (wantedWet - wetAmount_) * wetCoefficient_;

    targetMidiHistory_[currentIndex] = smoothedMidi_;
    sourceFrequencyHistory_[currentIndex] = detectedFrequency_;
    confidenceHistory_[currentIndex] = detectedConfidence_;
    wetHistory_[currentIndex] = wetAmount_;

    const std::int64_t analysisAge =
        static_cast<std::int64_t>(analysisSize / 2) * decimation_;
    const std::int64_t sourceLookAhead = latencyFrames_ / 2;
    const std::int64_t sourceFrame = currentFrame - sourceLookAhead;
    const std::int64_t parameterFrame = sourceFrame + analysisAge;
    if (parameterFrame >= 0 && sourceFrame >= 0) {
        const std::size_t parameterIndex = ringIndex(parameterFrame);
        const float sourceFrequency = sourceFrequencyHistory_[parameterIndex];
        const float wet = wetHistory_[parameterIndex];
        const float targetFrequency = static_cast<float>(
            midiToFrequency(targetMidiHistory_[parameterIndex], detectedReferenceHz_));

        if (sourceFrequency >= minimumFrequency && wet > 0.01f) {
            synthesisPhase_ += std::clamp(targetFrequency, minimumFrequency, maximumFrequency) /
                               static_cast<float>(sampleRate_);
            if (synthesisPhase_ >= 1.0) {
                synthesisPhase_ -= std::floor(synthesisPhase_);
                scheduleGrain(sourceFrame, sourceFrequency, targetFrequency,
                              parameters.formantPreserve, sourceFrame);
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
    readout_.targetFrequencyHz =
        static_cast<float>(midiToFrequency(smoothedMidi_, parameters.referenceHz));
    readout_.confidence = detectedConfidence_;
    readout_.correctionMix = wetAmount_;
    readout_.note = detectedFrequency_ > 0.0f
                        ? static_cast<int>(std::floor(detectedMidi_ + 0.5f))
                        : -1;
    if (detectedFrequency_ > 0.0f) {
        const int targetNote = selectedNote_ >= 0
                                   ? selectedNote_
                                   : nearestScaleNote(detectedMidi_, parameters.key, parameters.scale);
        readout_.targetNote = targetNote;
        readout_.centsFromTarget = (detectedMidi_ - targetNote) * 100.0f;
    } else {
        readout_.targetNote = -1;
        readout_.centsFromTarget = 0.0f;
    }
    readout_.suggestedKey = suggestedKey_;
    readout_.suggestedScale = suggestedScale_;
    readout_.keyConfidence = keyConfidence_;

    ++frameIndex_;
}

void PitchCorrector::processBlock(const float* const* inputs,
                                 float* const* outputs,
                                 const std::uint32_t frames,
                                 const std::uint32_t channels,
                                 const TuningParameters& parameters) noexcept
{
    const std::uint32_t activeChannels = std::min(channels, 2u);
    float retuneMs = std::clamp(parameters.retuneMilliseconds, 5.0f, 200.0f);
    if (parameters.mode == CorrectionMode::natural)
        retuneMs = std::min(200.0f, retuneMs * 1.8f);
    else if (parameters.mode == CorrectionMode::modern)
        retuneMs = std::max(5.0f, retuneMs * 0.8f);
    else if (parameters.mode == CorrectionMode::hardTune)
        retuneMs = std::max(1.0f, retuneMs * 0.16f);
    const float retuneCoefficient =
        static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * retuneMs * sampleRate_)));
    for (std::uint32_t i = 0; i < frames; ++i) {
        const float inputLeft =
            inputs != nullptr && inputs[0] != nullptr ? inputs[0][i] : 0.0f;
        const float inputRight =
            activeChannels > 1 && inputs != nullptr && inputs[1] != nullptr
                ? inputs[1][i]
                : inputLeft;
        const float left = std::isfinite(inputLeft) ? inputLeft : 0.0f;
        const float right = std::isfinite(inputRight) ? inputRight : 0.0f;
        float outputLeft = 0.0f;
        float outputRight = 0.0f;
        processSample(left, right, outputLeft, outputRight, parameters, retuneCoefficient);
        if (outputs != nullptr && outputs[0] != nullptr)
            outputs[0][i] = outputLeft;
        if (activeChannels > 1 && outputs != nullptr && outputs[1] != nullptr)
            outputs[1][i] = outputRight;
    }
}

} // namespace mixaura
