#include "dsp/PitchCorrector.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t renderBlockSize = 256;

std::uint16_t readU16(const std::uint8_t* bytes)
{
    return static_cast<std::uint16_t>(bytes[0]) |
           static_cast<std::uint16_t>(bytes[1] << 8);
}

std::uint32_t readU32(const std::uint8_t* bytes)
{
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

void writeU16(std::ostream& stream, const std::uint16_t value)
{
    const std::array<std::uint8_t, 2> bytes{{
        static_cast<std::uint8_t>(value & 0xff),
        static_cast<std::uint8_t>((value >> 8) & 0xff)
    }};
    stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

void writeU32(std::ostream& stream, const std::uint32_t value)
{
    const std::array<std::uint8_t, 4> bytes{{
        static_cast<std::uint8_t>(value & 0xff),
        static_cast<std::uint8_t>((value >> 8) & 0xff),
        static_cast<std::uint8_t>((value >> 16) & 0xff),
        static_cast<std::uint8_t>((value >> 24) & 0xff)
    }};
    stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

struct WavAudio {
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 0;
    std::vector<std::vector<float>> samples;
};

WavAudio readWav(const std::string& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open input WAV: " + path);

    std::array<std::uint8_t, 12> header{};
    input.read(reinterpret_cast<char*>(header.data()), header.size());
    if (!input || std::string(reinterpret_cast<char*>(header.data()), 4) != "RIFF" ||
        std::string(reinterpret_cast<char*>(header.data() + 8), 4) != "WAVE")
        throw std::runtime_error("Input must be a little-endian RIFF/WAVE file");

    std::uint16_t format = 0;
    std::uint16_t channels = 0;
    std::uint16_t bitsPerSample = 0;
    std::uint16_t blockAlign = 0;
    std::uint32_t sampleRate = 0;
    std::vector<std::uint8_t> audioBytes;

    while (input) {
        std::array<std::uint8_t, 8> chunkHeader{};
        input.read(reinterpret_cast<char*>(chunkHeader.data()), chunkHeader.size());
        if (input.gcount() == 0)
            break;
        if (input.gcount() != static_cast<std::streamsize>(chunkHeader.size()))
            throw std::runtime_error("Truncated WAV chunk header");

        const std::string chunkId(reinterpret_cast<char*>(chunkHeader.data()), 4);
        const std::uint32_t chunkSize = readU32(chunkHeader.data() + 4);
        if (chunkId == "fmt ") {
            if (chunkSize < 16)
                throw std::runtime_error("Invalid WAV format chunk");
            std::array<std::uint8_t, 16> formatBytes{};
            input.read(reinterpret_cast<char*>(formatBytes.data()), formatBytes.size());
            if (!input)
                throw std::runtime_error("Truncated WAV format chunk");
            format = readU16(formatBytes.data());
            channels = readU16(formatBytes.data() + 2);
            sampleRate = readU32(formatBytes.data() + 4);
            blockAlign = readU16(formatBytes.data() + 12);
            bitsPerSample = readU16(formatBytes.data() + 14);
            input.seekg(static_cast<std::streamoff>(chunkSize - formatBytes.size()),
                        std::ios::cur);
        } else if (chunkId == "data") {
            audioBytes.resize(chunkSize);
            input.read(reinterpret_cast<char*>(audioBytes.data()), audioBytes.size());
            if (!input)
                throw std::runtime_error("Truncated WAV audio data");
        } else {
            input.seekg(chunkSize, std::ios::cur);
        }
        if ((chunkSize & 1u) != 0u)
            input.seekg(1, std::ios::cur);
    }

    if (format != 1 || (channels != 1 && channels != 2) || bitsPerSample != 16 ||
        sampleRate < 8000 || blockAlign != channels * sizeof(std::int16_t) ||
        audioBytes.empty() || audioBytes.size() % blockAlign != 0)
        throw std::runtime_error("Supported input: mono/stereo, 16-bit PCM WAV");

    WavAudio audio;
    audio.sampleRate = sampleRate;
    audio.channels = channels;
    audio.samples.resize(channels);
    const std::size_t frameCount = audioBytes.size() / blockAlign;
    for (auto& channel : audio.samples)
        channel.resize(frameCount);
    for (std::size_t frame = 0; frame < frameCount; ++frame) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const auto offset = frame * blockAlign + channel * sizeof(std::int16_t);
            const auto value = static_cast<std::int16_t>(readU16(audioBytes.data() + offset));
            audio.samples[channel][frame] = static_cast<float>(value) / 32768.0f;
        }
    }
    return audio;
}

void writeWav(const std::string& path, const WavAudio& audio)
{
    const std::uint64_t dataSize64 =
        audio.samples[0].size() * audio.channels * sizeof(std::int16_t);
    if (dataSize64 > std::numeric_limits<std::uint32_t>::max() - 36)
        throw std::runtime_error("Rendered WAV exceeds the RIFF size limit");

    std::ofstream output(path, std::ios::binary);
    if (!output)
        throw std::runtime_error("Cannot create output WAV: " + path);
    output.write("RIFF", 4);
    writeU32(output, static_cast<std::uint32_t>(36 + dataSize64));
    output.write("WAVEfmt ", 8);
    writeU32(output, 16);
    writeU16(output, 1);
    writeU16(output, audio.channels);
    writeU32(output, audio.sampleRate);
    const auto byteRate = audio.sampleRate * audio.channels * sizeof(std::int16_t);
    writeU32(output, byteRate);
    writeU16(output, static_cast<std::uint16_t>(audio.channels * sizeof(std::int16_t)));
    writeU16(output, 16);
    output.write("data", 4);
    writeU32(output, static_cast<std::uint32_t>(dataSize64));

    for (std::size_t frame = 0; frame < audio.samples[0].size(); ++frame) {
        for (std::size_t channel = 0; channel < audio.channels; ++channel) {
            const float sample = std::clamp(audio.samples[channel][frame], -1.0f, 1.0f);
            const auto value = static_cast<std::int16_t>(
                std::lrint(sample * (sample < 0.0f ? 32768.0f : 32767.0f)));
            writeU16(output, static_cast<std::uint16_t>(value));
        }
    }
    if (!output)
        throw std::runtime_error("Failed while writing output WAV: " + path);
}

std::filesystem::path normalizedPath(const std::string& path)
{
    std::error_code error;
    auto normalized = std::filesystem::weakly_canonical(path, error);
    if (!error)
        return normalized;
    return std::filesystem::absolute(path).lexically_normal();
}

void validateOutputPaths(const std::string& inputPath,
                         const std::string& dryPath,
                         const std::string& processedPath)
{
    const auto input = normalizedPath(inputPath);
    const auto dry = normalizedPath(dryPath);
    const auto processed = normalizedPath(processedPath);
    if (input == dry || input == processed || dry == processed)
        throw std::runtime_error("Input and output paths must be different");
    if (std::filesystem::exists(dryPath) || std::filesystem::exists(processedPath))
        throw std::runtime_error("Refusing to overwrite an existing output file");
}

double calculateRms(const std::vector<std::vector<float>>& samples)
{
    double sum = 0.0;
    std::size_t count = 0;
    for (const auto& channel : samples) {
        for (const float sample : channel) {
            sum += static_cast<double>(sample) * sample;
            ++count;
        }
    }
    return count == 0 ? 0.0 : std::sqrt(sum / count);
}

float calculatePeak(const std::vector<std::vector<float>>& samples)
{
    float peak = 0.0f;
    for (const auto& channel : samples) {
        for (const float sample : channel)
            peak = std::max(peak, std::abs(sample));
    }
    return peak;
}

} // namespace

int main(const int argc, char** argv)
{
    if (argc != 4) {
        std::cerr << "Usage: mixaura_voice_render input.wav dry_aligned.wav "
                     "processed.wav\n"
                     "Input must be mono/stereo 16-bit PCM WAV. The dry output is "
                     "latency-aligned to the processed output.\n";
        return 2;
    }

    try {
        validateOutputPaths(argv[1], argv[2], argv[3]);
        const WavAudio input = readWav(argv[1]);
        mixaura::PitchCorrector corrector;
        if (!corrector.prepare(input.sampleRate))
            throw std::runtime_error("The DSP rejected the WAV sample rate");

        const std::uint32_t latency = corrector.latencyFrames();
        const std::size_t inputFrames = input.samples[0].size();
        const std::size_t renderFrames = inputFrames + latency;
        WavAudio dry = input;
        WavAudio wet;
        wet.sampleRate = input.sampleRate;
        wet.channels = input.channels;
        dry.samples.resize(input.channels);
        wet.samples.resize(input.channels);
        for (std::size_t channel = 0; channel < input.channels; ++channel) {
            dry.samples[channel].assign(renderFrames, 0.0f);
            wet.samples[channel].assign(renderFrames, 0.0f);
            std::copy(input.samples[channel].begin(), input.samples[channel].end(),
                      dry.samples[channel].begin() + latency);
        }

        mixaura::TuningParameters parameters;
        parameters.correction = 0.78f;
        parameters.retuneMilliseconds = 68.0f;
        parameters.scale = mixaura::Scale::chromatic;
        parameters.mode = mixaura::CorrectionMode::natural;
        parameters.humanize = 0.62f;
        parameters.vibratoPreserve = 0.78f;
        parameters.formantPreserve = true;

        std::array<std::vector<float>, 2> inputBlocks;
        std::array<std::vector<float>, 2> outputBlocks;
        for (std::uint32_t channel = 0; channel < input.channels; ++channel) {
            inputBlocks[channel].resize(renderBlockSize);
            outputBlocks[channel].resize(renderBlockSize);
        }

        mixaura::PitchReadout bestPitchReadout;
        mixaura::PitchReadout bestKeyReadout;
        for (std::size_t offset = 0; offset < renderFrames;) {
            const auto frames = static_cast<std::uint32_t>(
                std::min<std::size_t>(renderBlockSize, renderFrames - offset));
            const float* inputPointers[2]{};
            float* outputPointers[2]{};
            for (std::uint32_t channel = 0; channel < input.channels; ++channel) {
                for (std::uint32_t frame = 0; frame < frames; ++frame) {
                    const std::size_t sourceFrame = offset + frame;
                    inputBlocks[channel][frame] = sourceFrame < inputFrames
                        ? input.samples[channel][sourceFrame] : 0.0f;
                }
                inputPointers[channel] = inputBlocks[channel].data();
                outputPointers[channel] = outputBlocks[channel].data();
            }
            corrector.processBlock(inputPointers, outputPointers, frames,
                                   input.channels, parameters);
            if (offset < inputFrames) {
                const auto readout = corrector.readout();
                if (readout.confidence > bestPitchReadout.confidence)
                    bestPitchReadout = readout;
                if (readout.keyConfidence > bestKeyReadout.keyConfidence)
                    bestKeyReadout = readout;
            }
            for (std::uint32_t channel = 0; channel < input.channels; ++channel) {
                std::copy_n(outputBlocks[channel].begin(), frames,
                            wet.samples[channel].begin() + offset);
            }
            offset += frames;
        }

        writeWav(argv[2], dry);
        writeWav(argv[3], wet);
        std::cout << "Input: " << input.sampleRate << " Hz, " << input.channels
                  << " channel(s), " << inputFrames << " frames\n"
                  << "Aligned dry / processed: " << argv[2] << " / " << argv[3]
                  << "\nDSP latency: " << latency << " frames ("
                  << 1000.0 * latency / input.sampleRate << " ms)\n"
                  << "Best pitch readout: " << bestPitchReadout.frequencyHz << " Hz, "
                  << "confidence " << bestPitchReadout.confidence << ", target "
                  << bestPitchReadout.targetFrequencyHz << " Hz\n"
                  << "Best Auto-Key candidate: " << bestKeyReadout.suggestedKey
                  << " / " << static_cast<int>(bestKeyReadout.suggestedScale)
                  << " at " << bestKeyReadout.keyConfidence
                  << " confidence (suggestion not applied)\n"
                  << "Aligned dry RMS/peak: " << calculateRms(dry.samples) << " / "
                  << calculatePeak(dry.samples) << "\nProcessed RMS/peak: "
                  << calculateRms(wet.samples) << " / "
                  << calculatePeak(wet.samples) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Render failed: " << error.what() << '\n';
        return 1;
    }
}
