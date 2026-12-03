#include "dsp/PitchCorrector.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

void require(const bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

double measureTone(const std::vector<float>& audio,
                   const std::uint32_t sampleRate,
                   const std::size_t start,
                   const std::size_t end,
                   const double frequency)
{
    double real = 0.0;
    double imaginary = 0.0;
    for (std::size_t i = start; i < end; ++i) {
        const double phase = 6.28318530717958647692 * frequency * i / sampleRate;
        real += audio[i] * std::cos(phase);
        imaginary -= audio[i] * std::sin(phase);
    }
    return 2.0 * std::hypot(real, imaginary) / static_cast<double>(end - start);
}

void testScaleSelection()
{
    using mixaura::PitchCorrector;
    using mixaura::Scale;

    require(PitchCorrector::nearestScaleNote(69.45, 9, Scale::major) == 69,
            "A major did not select A for an A-sharp input");
    require(PitchCorrector::nearestScaleNote(70.55, 9, Scale::major) == 71,
            "A major did not select B for an A-sharp input");
    require(PitchCorrector::nearestScaleNote(69.45, 9, Scale::minor) == 69,
            "A minor did not select A for an A-sharp input");
    require(PitchCorrector::nearestScaleNote(70.6, 9, Scale::chromatic) == 71,
            "Chromatic mode did not select the nearest semitone");
}

void testPitchCorrectionAtSampleRate(const std::uint32_t sampleRate,
                                     const std::uint32_t blockSize)
{
    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare supported sample rate");

    constexpr double inputFrequency = 452.0;
    const std::size_t totalFrames = static_cast<std::size_t>(sampleRate) * 2;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i)
        input[i] = 0.25f * static_cast<float>(std::sin(
                                6.28318530717958647692 * inputFrequency * i / sampleRate));

    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 20.0f;

    for (std::size_t offset = 0; offset < totalFrames;) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
        offset += count;
    }

    const auto readout = corrector.readout();
    require(readout.frequencyHz > 448.0f && readout.frequencyHz < 456.0f,
            "Fundamental-frequency detector missed the test tone");
    require(readout.confidence > 0.8f, "Pitch detector confidence was unexpectedly low");

    float peak = 0.0f;
    for (const float sample : output) {
        require(std::isfinite(sample), "Processor generated a non-finite output sample");
        peak = std::max(peak, std::abs(sample));
    }
    require(peak < 0.5f, "Synthetic sine test exceeded the expected peak bound");

    const std::size_t measurementStart = static_cast<std::size_t>(sampleRate * 0.8);
    const std::size_t measurementEnd = static_cast<std::size_t>(sampleRate * 1.8);
    const double correctedLevel =
        measureTone(output, sampleRate, measurementStart, measurementEnd, 440.0);
    const double inputLevel =
        measureTone(output, sampleRate, measurementStart, measurementEnd, inputFrequency);
    std::cout << sampleRate << " Hz / block " << blockSize << ": detected "
              << readout.frequencyHz << " Hz, target " << readout.targetFrequencyHz
              << " Hz, mix " << readout.correctionMix << ", spectral levels (440="
              << correctedLevel << ", 452=" << inputLevel << ")\n";
    require(correctedLevel > inputLevel * 1.5,
            "Selected pitch was not dominant in the corrected output");
}

void testPitchDetectorFrequencyRange(const std::uint32_t sampleRate,
                                     const double inputFrequency)
{
    mixaura::PitchCorrector detector;
    require(detector.prepare(sampleRate), "Could not prepare pitch range test");
    const std::size_t totalFrames = sampleRate;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        input[i] = 0.2f * static_cast<float>(std::sin(
                                6.28318530717958647692 * inputFrequency * i / sampleRate));
    }

    mixaura::TuningParameters parameters;
    parameters.correction = 0.0f;
    constexpr std::uint32_t blockSize = 127;
    for (std::size_t offset = 0; offset < totalFrames; offset += blockSize) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        detector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
    }

    const auto readout = detector.readout();
    const double tolerance = std::max(2.0, inputFrequency * 0.01);
    if (std::abs(readout.frequencyHz - inputFrequency) >= tolerance ||
        readout.confidence <= 0.78f) {
        std::cerr << "Pitch edge " << inputFrequency << " Hz at " << sampleRate
                  << " Hz sample rate: detected " << readout.frequencyHz
                  << " Hz, confidence " << readout.confidence << '\n';
    }
    require(std::abs(readout.frequencyHz - inputFrequency) < tolerance,
            "Pitch detector missed a frequency-range boundary");
    require(readout.confidence > 0.78f,
            "Pitch detector confidence was low at a frequency-range boundary");
}

void testHumanizeRecovery()
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr double inputFrequency = 452.0;
    constexpr std::uint32_t blockSize = 128;
    const std::size_t totalFrames = sampleRate;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        input[i] = 0.25f * static_cast<float>(std::sin(
                                6.28318530717958647692 * inputFrequency * i / sampleRate));
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare humanize test");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 15.0f;
    parameters.humanize = 1.0f;

    float earlyTarget = 0.0f;
    float sustainedTarget = 0.0f;
    for (std::size_t offset = 0; offset < totalFrames; offset += blockSize) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
        const std::size_t position = offset + count;
        if (position >= sampleRate / 10 && earlyTarget == 0.0f)
            earlyTarget = corrector.readout().targetFrequencyHz;
        if (position >= sampleRate * 4 / 5)
            sustainedTarget = corrector.readout().targetFrequencyHz;
    }

    require(earlyTarget > 444.0f,
            "Humanize did not preserve the initial pitch movement");
    require(sustainedTarget < 445.0f,
            "Humanize did not converge while retaining a small sustained pitch nuance");
}

float measureTargetPitchSpan(const float humanize, const float vibratoPreserve)
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::uint32_t blockSize = 128;
    constexpr double baseFrequency = 452.0;
    constexpr double vibratoCents = 30.0;
    constexpr double vibratoRate = 5.0;
    constexpr std::size_t totalFrames = sampleRate * 2;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    double phase = 0.0;
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double time = static_cast<double>(i) / sampleRate;
        const double cents = vibratoCents * std::sin(6.28318530717958647692 * vibratoRate * time);
        const double frequency = baseFrequency * std::pow(2.0, cents / 1200.0);
        input[i] = 0.25f * static_cast<float>(std::sin(phase));
        phase += 6.28318530717958647692 * frequency / sampleRate;
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare vibrato test");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 5.0f;
    parameters.humanize = humanize;
    parameters.vibratoPreserve = vibratoPreserve;

    float minimumMidi = 127.0f;
    float maximumMidi = 0.0f;
    for (std::size_t offset = 0; offset < totalFrames; offset += blockSize) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
        if (offset >= sampleRate) {
            const float targetMidi = static_cast<float>(
                mixaura::PitchCorrector::frequencyToMidi(corrector.readout().targetFrequencyHz));
            minimumMidi = std::min(minimumMidi, targetMidi);
            maximumMidi = std::max(maximumMidi, targetMidi);
        }
    }
    return (maximumMidi - minimumMidi) * 100.0f;
}

void testHumanizePreservesVibrato()
{
    const float preservedSpan = measureTargetPitchSpan(0.0f, 1.0f);
    const float humanizeOnlySpan = measureTargetPitchSpan(1.0f, 0.0f);
    const float flattenedSpan = measureTargetPitchSpan(0.0f, 0.0f);
    require(preservedSpan > 20.0f,
            "Vibrato Preserve did not retain sustained vocal vibrato");
    require(humanizeOnlySpan < preservedSpan * 0.5f,
            "Humanize incorrectly controls the independent vibrato path");
    require(flattenedSpan < 5.0f,
            "Zero Vibrato Preserve did not flatten the synthetic vibrato");
}

void testNoteTransitionHysteresis()
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::size_t transitionFrame = sampleRate / 4;
    const std::size_t totalFrames = sampleRate * 3 / 4;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double frequency = i < transitionFrame ? 440.0 : 466.1637615;
        input[i] = 0.25f * static_cast<float>(std::sin(
                                6.28318530717958647692 * frequency * i / sampleRate));
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare note-transition test");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 5.0f;

    const float* inputs[] = {input.data()};
    float* outputs[] = {output.data()};
    corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(totalFrames), 1, parameters);
    require(corrector.readout().frequencyHz > 464.0f,
            "Pitch tracker did not follow the transitioned input note");
    require(corrector.readout().targetNote == 69,
            "Scale-note hysteresis did not retain the selected target note");
    require(corrector.readout().centsFromTarget > 70.0f,
            "Scale target chattered across the note boundary without hysteresis");
}

float targetAtMode(const mixaura::CorrectionMode mode)
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::size_t totalFrames = sampleRate / 10;
    constexpr std::size_t sampleAt = sampleRate * 45 / 1000;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        input[i] = 0.25f * static_cast<float>(std::sin(
                                6.28318530717958647692 * 392.0 * i / sampleRate));
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare mode response test");
    mixaura::TuningParameters parameters;
    parameters.key = 0;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 5.0f;
    parameters.mode = mode;
    parameters.humanize = 0.0f;
    parameters.vibratoPreserve = 0.0f;
    for (std::size_t offset = 0; offset < totalFrames; offset += 64) {
        const std::size_t count = std::min<std::size_t>(64, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
        if (offset + count >= sampleAt)
            return corrector.readout().targetFrequencyHz;
    }
    return 0.0f;
}

void testCorrectionModes()
{
    const float natural = targetAtMode(mixaura::CorrectionMode::natural);
    const float modern = targetAtMode(mixaura::CorrectionMode::modern);
    const float hard = targetAtMode(mixaura::CorrectionMode::hardTune);
    const auto centsFromTarget = [](const float frequency) {
        return std::abs(1200.0 * std::log2(frequency / 392.0));
    };
    require(hard > 390.0f && hard < 395.0f,
            "Hard Tune did not approach the selected note quickly");
    require(centsFromTarget(natural) > centsFromTarget(hard) + 3.0,
            "Natural mode did not use a slower, smoother retune response");
    require(centsFromTarget(modern) >= centsFromTarget(hard) &&
                centsFromTarget(modern) <= centsFromTarget(natural),
            "Modern mode did not sit between Natural and Hard Tune response");
}

float finalTargetFrequency(const float inputFrequency, const float flexTuneCents)
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::uint32_t blockSize = 128;
    constexpr std::size_t totalFrames = sampleRate;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        input[i] = 0.2f * static_cast<float>(std::sin(
                                6.28318530717958647692 * inputFrequency * i / sampleRate));
    }
    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare Flex Tune test");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 8.0f;
    parameters.mode = mixaura::CorrectionMode::modern;
    parameters.flexTuneCents = flexTuneCents;
    parameters.humanize = 0.0f;
    parameters.vibratoPreserve = 0.0f;
    for (std::size_t offset = 0; offset < totalFrames; offset += blockSize) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
    }
    return corrector.readout().targetFrequencyHz;
}

void testFlexTuneAndReferenceTuning()
{
    const float snapped = finalTargetFrequency(442.5f, 0.0f);
    const float flexible = finalTargetFrequency(442.5f, 20.0f);
    const double snappedCents = std::abs(1200.0 * std::log2(snapped / 440.0));
    const double flexibleCents = std::abs(1200.0 * std::log2(flexible / 440.0));
    require(snappedCents < 3.0, "Flex Tune zero did not correct toward the scale note");
    require(flexibleCents > 7.0 && flexibleCents < 15.0,
            "Flex Tune did not retain small pitch deviations inside its tolerance");

    constexpr std::uint32_t sampleRate = 48000;
    mixaura::PitchCorrector tunedReference;
    require(tunedReference.prepare(sampleRate), "Could not prepare reference-tuning test");
    std::vector<float> input(sampleRate);
    std::vector<float> output(sampleRate);
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = 0.2f * static_cast<float>(std::sin(
                                6.28318530717958647692 * 442.0 * i / sampleRate));
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.referenceHz = 442.0f;
    parameters.humanize = 0.0f;
    parameters.vibratoPreserve = 0.0f;
    const float* inputs[] = {input.data()};
    float* outputs[] = {output.data()};
    tunedReference.processBlock(inputs, outputs, static_cast<std::uint32_t>(input.size()),
                                1, parameters);
    require(std::abs(tunedReference.readout().targetFrequencyHz - 442.0f) < 1.5f,
            "Reference tuning did not use the requested A4 frequency");
}

std::vector<float> renderFormantSetting(const bool preserveFormants)
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::size_t totalFrames = sampleRate;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double phase = 6.28318530717958647692 * 452.0 * i / sampleRate;
        input[i] = 0.18f * static_cast<float>(std::sin(phase)) +
                   0.08f * static_cast<float>(std::sin(2.0 * phase)) +
                   0.04f * static_cast<float>(std::sin(3.0 * phase));
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare formant-path test");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 10.0f;
    parameters.mode = mixaura::CorrectionMode::modern;
    parameters.humanize = 0.0f;
    parameters.vibratoPreserve = 0.0f;
    parameters.formantPreserve = preserveFormants;
    constexpr std::uint32_t blockSize = 128;
    for (std::size_t offset = 0; offset < totalFrames; offset += blockSize) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
    }
    return output;
}

void testFormantPreserveChangesResynthesis()
{
    const auto preserved = renderFormantSetting(true);
    const auto shifted = renderFormantSetting(false);
    double differenceEnergy = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 48000 / 2; i < preserved.size(); ++i) {
        const double difference = preserved[i] - shifted[i];
        differenceEnergy += difference * difference;
        ++count;
    }
    const double rmsDifference = std::sqrt(differenceEnergy / count);
    require(rmsDifference > 1.0e-4,
            "Formant Preserve did not select a distinct resynthesis path");
}

void testAutoKeyNeedsMusicalEvidence()
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::uint32_t blockSize = 128;
    constexpr std::size_t noteFrames = sampleRate * 2 / 5;
    constexpr std::array<double, 9> aMajorNotes{{
        440.0, 659.255, 554.365, 440.0, 493.883,
        587.330, 739.989, 659.255, 440.0
    }};
    const std::size_t totalFrames = noteFrames * aMajorNotes.size() * 2;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    double phase = 0.0;
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const std::size_t noteIndex = (i / noteFrames) % aMajorNotes.size();
        phase += 6.28318530717958647692 * aMajorNotes[noteIndex] / sampleRate;
        input[i] = 0.2f * static_cast<float>(std::sin(phase));
    }
    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare Auto-Key test");
    mixaura::TuningParameters parameters;
    parameters.correction = 0.0f;
    parameters.mode = mixaura::CorrectionMode::modern;
    parameters.humanize = 0.0f;
    parameters.vibratoPreserve = 0.0f;
    for (std::size_t offset = 0; offset < totalFrames; offset += blockSize) {
        const std::size_t count = std::min<std::size_t>(blockSize, totalFrames - offset);
        const float* inputs[] = {input.data() + offset};
        float* outputs[] = {output.data() + offset};
        corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(count), 1, parameters);
    }
    const auto suggestion = corrector.readout();
    std::cout << "Auto-Key synthetic A-major sequence: key " << suggestion.suggestedKey
              << ", scale " << static_cast<int>(suggestion.suggestedScale)
              << ", confidence " << suggestion.keyConfidence << '\n';
    require(suggestion.suggestedKey == 9 &&
                suggestion.suggestedScale == mixaura::Scale::major,
            "Auto-Key did not identify an A-major sequence");
    require(suggestion.keyConfidence >= 0.08f,
            "Auto-Key suggestion was not accompanied by meaningful confidence");

    mixaura::PitchCorrector singleNote;
    require(singleNote.prepare(sampleRate), "Could not prepare single-note Auto-Key test");
    std::vector<float> sustained(sampleRate * 2);
    std::vector<float> sustainedOutput(sustained.size());
    for (std::size_t i = 0; i < sustained.size(); ++i)
        sustained[i] = 0.2f * static_cast<float>(std::sin(
                                   6.28318530717958647692 * 440.0 * i / sampleRate));
    const float* sustainedInputs[] = {sustained.data()};
    float* sustainedOutputs[] = {sustainedOutput.data()};
    singleNote.processBlock(sustainedInputs, sustainedOutputs,
                            static_cast<std::uint32_t>(sustained.size()), 1, parameters);
    require(singleNote.readout().suggestedKey == -1 &&
                singleNote.readout().keyConfidence == 0.0f,
            "Auto-Key invented a tonal suggestion from a single sustained note");
}

void testNonFiniteInputIsSanitized()
{
    mixaura::PitchCorrector corrector;
    require(corrector.prepare(48000.0), "Could not prepare non-finite-input test");
    std::array<float, 512> input{};
    std::array<float, 512> output{};
    input[11] = std::numeric_limits<float>::quiet_NaN();
    input[237] = std::numeric_limits<float>::infinity();
    const float* inputs[] = {input.data()};
    float* outputs[] = {output.data()};
    mixaura::TuningParameters parameters;
    corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(input.size()),
                           1, parameters);
    require(std::all_of(output.begin(), output.end(),
                        [](const float sample) { return std::isfinite(sample); }),
            "Non-finite input propagated to the audio output");
}

void testWetDryLatencyAlignment()
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr std::size_t totalFrames = sampleRate * 2;
    constexpr std::size_t windowFrames = 960;
    std::vector<float> input(totalFrames);
    std::vector<float> output(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double modulation = 0.2 + 0.04 * std::sin(
                                                25.132741228718345 * i / sampleRate);
        input[i] = static_cast<float>(
            modulation * std::sin(6.28318530717958647692 * 440.0 * i / sampleRate));
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare wet/dry alignment test");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    parameters.correction = 1.0f;
    parameters.retuneMilliseconds = 5.0f;
    const float* inputs[] = {input.data()};
    float* outputs[] = {output.data()};
    corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(totalFrames), 1, parameters);

    const std::size_t latency = corrector.latencyFrames();
    double inputSum = 0.0;
    double outputSum = 0.0;
    double inputSquareSum = 0.0;
    double outputSquareSum = 0.0;
    double crossSum = 0.0;
    std::size_t count = 0;
    for (std::size_t start = sampleRate / 4; start + windowFrames < totalFrames;
         start += windowFrames) {
        double inputEnergy = 0.0;
        double outputEnergy = 0.0;
        for (std::size_t i = 0; i < windowFrames; ++i) {
            const double source = input[start + i - latency];
            const double processed = output[start + i];
            inputEnergy += source * source;
            outputEnergy += processed * processed;
        }
        const double inputLevel = std::sqrt(inputEnergy / windowFrames);
        const double outputLevel = std::sqrt(outputEnergy / windowFrames);
        inputSum += inputLevel;
        outputSum += outputLevel;
        inputSquareSum += inputLevel * inputLevel;
        outputSquareSum += outputLevel * outputLevel;
        crossSum += inputLevel * outputLevel;
        ++count;
    }

    const double covariance =
        crossSum - inputSum * outputSum / static_cast<double>(count);
    const double inputVariance =
        inputSquareSum - inputSum * inputSum / static_cast<double>(count);
    const double outputVariance =
        outputSquareSum - outputSum * outputSum / static_cast<double>(count);
    const double correlation =
        covariance / std::sqrt(inputVariance * outputVariance);
    require(correlation > 0.94,
            "Wet and dry paths were not aligned to the reported latency");
}

void testStereoCorrection()
{
    constexpr std::uint32_t sampleRate = 48000;
    constexpr double inputFrequency = 452.0;
    const std::size_t totalFrames = sampleRate * 2;
    std::vector<float> left(totalFrames);
    std::vector<float> right(totalFrames);
    std::vector<float> outputLeft(totalFrames);
    std::vector<float> outputRight(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double phase = 6.28318530717958647692 * inputFrequency * i / sampleRate;
        left[i] = 0.20f * static_cast<float>(std::sin(phase));
        right[i] = 0.12f * static_cast<float>(std::sin(phase + 0.3));
    }

    mixaura::PitchCorrector corrector;
    require(corrector.prepare(sampleRate), "Could not prepare stereo processor");
    mixaura::TuningParameters parameters;
    parameters.key = 9;
    parameters.scale = mixaura::Scale::major;
    const float* inputs[] = {left.data(), right.data()};
    float* outputs[] = {outputLeft.data(), outputRight.data()};
    corrector.processBlock(inputs, outputs, static_cast<std::uint32_t>(totalFrames), 2, parameters);

    const std::size_t start = sampleRate / 2;
    const double leftTarget = measureTone(outputLeft, sampleRate, start, totalFrames, 440.0);
    const double leftInput = measureTone(outputLeft, sampleRate, start, totalFrames, inputFrequency);
    const double rightTarget = measureTone(outputRight, sampleRate, start, totalFrames, 440.0);
    const double rightInput = measureTone(outputRight, sampleRate, start, totalFrames, inputFrequency);
    require(leftTarget > leftInput * 1.5, "Left stereo channel was not pitch-corrected");
    require(rightTarget > rightInput * 1.5, "Right stereo channel was not pitch-corrected");
}

void testSilenceAndLatencyAlignedBypass()
{
    constexpr std::uint32_t sampleRate = 48000;
    mixaura::PitchCorrector silent;
    require(silent.prepare(sampleRate), "Could not prepare silence test");
    std::vector<float> silence(12000, 0.0f);
    std::vector<float> silenceOutput(silence.size(), 1.0f);
    const float* silenceInputs[] = {silence.data()};
    float* silenceOutputs[] = {silenceOutput.data()};
    mixaura::TuningParameters parameters;
    silent.processBlock(silenceInputs, silenceOutputs,
                        static_cast<std::uint32_t>(silence.size()), 1, parameters);
    require(silent.readout().note == -1 && silent.readout().confidence == 0.0f,
            "Silence produced a voiced pitch estimate");
    require(std::all_of(silenceOutput.begin(), silenceOutput.end(),
                        [](const float sample) { return sample == 0.0f; }),
            "Silence produced non-zero output");

    mixaura::PitchCorrector bypassed;
    require(bypassed.prepare(sampleRate), "Could not prepare bypass test");
    std::vector<float> input(12000);
    std::vector<float> output(input.size());
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = 0.2f * static_cast<float>(std::sin(
                                6.28318530717958647692 * 440.0 * i / sampleRate));
    parameters.bypass = true;
    const float* inputs[] = {input.data()};
    float* outputs[] = {output.data()};
    bypassed.processBlock(inputs, outputs, static_cast<std::uint32_t>(input.size()), 1, parameters);
    const std::size_t latency = bypassed.latencyFrames();
    for (std::size_t i = latency; i < input.size(); ++i)
        require(std::abs(output[i] - input[i - latency]) < 1.0e-6f,
                "Bypass did not preserve the latency-aligned dry signal");

    mixaura::PitchCorrector zeroCorrection;
    require(zeroCorrection.prepare(sampleRate), "Could not prepare zero-correction test");
    parameters.bypass = false;
    parameters.correction = 0.0f;
    std::fill(output.begin(), output.end(), 0.0f);
    zeroCorrection.processBlock(inputs, outputs, static_cast<std::uint32_t>(input.size()), 1,
                                parameters);
    for (std::size_t i = zeroCorrection.latencyFrames(); i < input.size(); ++i) {
        require(std::abs(output[i] - input[i - zeroCorrection.latencyFrames()]) < 1.0e-6f,
                "Zero correction changed the delayed dry signal");
    }
}

void testInvalidSampleRate()
{
    mixaura::PitchCorrector corrector;
    require(!corrector.prepare(0.0), "Zero sample rate was accepted");
    require(!corrector.prepare(500000.0), "Unsupported sample rate was accepted");
}

} // namespace

int main()
{
    try {
        testScaleSelection();
        testInvalidSampleRate();
        testPitchCorrectionAtSampleRate(44100, 1);
        testPitchCorrectionAtSampleRate(48000, 64);
        testPitchCorrectionAtSampleRate(88200, 128);
        testPitchCorrectionAtSampleRate(96000, 257);
        for (const std::uint32_t sampleRate : {44100u, 48000u, 88200u, 96000u}) {
            testPitchDetectorFrequencyRange(sampleRate, 70.0);
            testPitchDetectorFrequencyRange(sampleRate, 1200.0);
        }
        testHumanizeRecovery();
        testHumanizePreservesVibrato();
        testCorrectionModes();
        testFlexTuneAndReferenceTuning();
        testFormantPreserveChangesResynthesis();
        testAutoKeyNeedsMusicalEvidence();
        testNonFiniteInputIsSanitized();
        testNoteTransitionHysteresis();
        testWetDryLatencyAlignment();
        testStereoCorrection();
        testSilenceAndLatencyAlignedBypass();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }

    std::cout << "All Mix Xaur DSP tests passed.\n";
    return 0;
}
