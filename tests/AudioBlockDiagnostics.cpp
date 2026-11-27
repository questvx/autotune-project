#include "dsp/pitchShifter/FullBandPitchShifter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace
{
constexpr float sampleRate = 44100.0f;
constexpr float pi = 3.14159265358979323846f;

struct BlockPlaybackResult
{
    std::vector<float> samples;
    size_t framesCopied = 0;
    bool finalBlockWasPadded = false;
};

double calculateRms(const std::vector<float>& samples)
{
    double sumSquares = 0.0;
    for (const float sample : samples)
        sumSquares += static_cast<double>(sample) * sample;
    return std::sqrt(sumSquares / static_cast<double>(samples.size()));
}

std::vector<float> makeSignal(unsigned int channelCount)
{
    constexpr size_t frameCount = 44100 + 137;
    std::vector<float> samples(frameCount * channelCount);
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const float time = static_cast<float>(frame) / sampleRate;
        const float tone440 = std::sin(2.0f * pi * 440.0f * time);
        const float tone1370 = std::sin(2.0f * pi * 1370.0f * time);
        samples[frame * channelCount] =
            0.45f * tone440 + 0.1f * tone1370;
        if (channelCount == 2)
        {
            samples[frame * channelCount + 1] =
                0.2f * std::sin(2.0f * pi * 440.0f * time + 0.4f) +
                0.3f * std::sin(2.0f * pi * 1370.0f * time + 0.9f);
        }
    }

    return samples;
}

BlockPlaybackResult pullBlocks(
    const std::vector<float>& reference,
    unsigned int channelCount,
    const std::vector<size_t>& requestedBlockFrames)
{
    BlockPlaybackResult result;
    if (channelCount == 0 ||
        reference.empty() ||
        reference.size() % channelCount != 0 ||
        requestedBlockFrames.empty())
    {
        return result;
    }

    const size_t totalFrames = reference.size() / channelCount;
    result.samples.reserve(reference.size());
    size_t cursor = 0;
    size_t requestIndex = 0;
    while (cursor < totalFrames)
    {
        const size_t blockCapacity =
            requestedBlockFrames[requestIndex % requestedBlockFrames.size()];
        ++requestIndex;
        if (blockCapacity == 0)
            return {};

        const size_t framesToCopy =
            std::min(blockCapacity, totalFrames - cursor);
        std::vector<float> block(blockCapacity * channelCount, 0.0f);
        const size_t samplesToCopy = framesToCopy * channelCount;
        const size_t sourceOffset = cursor * channelCount;
        std::copy_n(
            reference.begin() + static_cast<std::ptrdiff_t>(sourceOffset),
            samplesToCopy,
            block.begin());
        result.samples.insert(
            result.samples.end(),
            block.begin(),
            block.begin() +
                static_cast<std::ptrdiff_t>(samplesToCopy));
        if (framesToCopy < blockCapacity)
            result.finalBlockWasPadded = true;

        cursor += framesToCopy;
        result.framesCopied += framesToCopy;
    }

    return result;
}

bool checkBlockPlayback(
    const std::string& label,
    unsigned int channelCount,
    const std::vector<float>& reference,
    const std::vector<size_t>& blockSizes)
{
    const BlockPlaybackResult playback =
        pullBlocks(reference, channelCount, blockSizes);
    const bool samplesMatch =
        playback.samples == reference;
    const bool lengthMatches =
        playback.framesCopied * channelCount == reference.size();
    const bool passed =
        samplesMatch &&
        lengthMatches &&
        playback.finalBlockWasPadded;

    std::cout << label << " blocks [";
    for (size_t i = 0; i < blockSizes.size(); ++i)
    {
        if (i != 0)
            std::cout << ", ";
        std::cout << blockSizes[i];
    }
    std::cout << "] frames: "
              << (passed ? "PASS" : "FAIL")
              << ", frames copied=" << playback.framesCopied
              << ", expected=" << reference.size() / channelCount
              << ", exact sample sequence="
              << (samplesMatch ? "yes" : "no")
              << ", final block padded="
              << (playback.finalBlockWasPadded ? "yes" : "no")
              << '\n';
    return passed;
}

bool runChannelCase(
    const std::string& label,
    unsigned int channelCount,
    int semitones)
{
    const std::vector<float> input = makeSignal(channelCount);
    const std::vector<float> processed =
        FullBandPitchShifter::processInterleaved(
            input,
            channelCount,
            semitones);
    if (processed.size() != input.size())
    {
        std::cout << label << ": FAIL, full-file render has invalid length\n";
        return false;
    }

    const double inputRms = calculateRms(input);
    const double outputRms = calculateRms(processed);
    const double rmsRatio = outputRms / inputRms;
    const bool levelPreserved = rmsRatio >= 0.8 && rmsRatio <= 1.2;
    std::cout << label << " full-file signal level: "
              << (levelPreserved ? "PASS" : "FAIL")
              << ", output/input RMS=" << rmsRatio << '\n';

    const std::vector<std::vector<size_t>> blockSizePatterns{
        {64},
        {127},
        {256},
        {511},
        {512},
        {1024},
        {2048},
        {4096},
        {64, 127, 256, 511, 1024, 2048}};

    bool passed = levelPreserved;
    for (const std::vector<size_t>& pattern : blockSizePatterns)
    {
        passed = checkBlockPlayback(
                     label,
                     channelCount,
                     processed,
                     pattern) &&
            passed;
    }

    return passed;
}
}

int main()
{
    bool passed = true;
    passed = runChannelCase("Mono +2 st", 1, 2) && passed;
    passed = runChannelCase("Stereo -3 st", 2, -3) && passed;
    return passed ? 0 : 1;
}
