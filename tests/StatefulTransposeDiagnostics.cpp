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

std::vector<float> makeSignal(unsigned int channelCount)
{
    constexpr size_t frameCount = 44100 + 137;
    std::vector<float> samples(frameCount * channelCount);
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const float time = static_cast<float>(frame) / sampleRate;
        samples[frame * channelCount] =
            0.45f * std::sin(2.0f * pi * 440.0f * time) +
            0.1f * std::sin(2.0f * pi * 1370.0f * time);
        if (channelCount == 2)
        {
            samples[frame * channelCount + 1] =
                0.2f * std::sin(2.0f * pi * 440.0f * time + 0.4f) +
                0.3f * std::sin(2.0f * pi * 1370.0f * time + 0.9f);
        }
    }
    return samples;
}

bool checkStreamingTranspose(
    const std::string& label,
    unsigned int channelCount,
    int semitones,
    const std::vector<size_t>& blockPattern)
{
    const std::vector<float> input = makeSignal(channelCount);
    const std::vector<float> expected =
        FullBandPitchShifter::processInterleaved(
            input,
            channelCount,
            semitones);
    if (expected.size() != input.size())
    {
        std::cout << label << ": FAIL, full-buffer render is invalid\n";
        return false;
    }

    FullBandPitchShifterStream processor(channelCount, semitones);
    if (!processor.isValid())
    {
        std::cout << label << ": FAIL, processor configuration rejected\n";
        return false;
    }

    std::vector<float> actual;
    std::vector<float> blockOutput;
    const size_t totalFrames = input.size() / channelCount;
    size_t inputFrame = 0;
    size_t blockIndex = 0;
    while (inputFrame < totalFrames)
    {
        const size_t blockFrames = std::min(
            blockPattern[blockIndex % blockPattern.size()],
            totalFrames - inputFrame);
        const size_t begin = inputFrame * channelCount;
        const size_t end = begin + blockFrames * channelCount;
        const std::vector<float> block(
            input.begin() + static_cast<std::ptrdiff_t>(begin),
            input.begin() + static_cast<std::ptrdiff_t>(end));
        if (!processor.processBlock(block, blockOutput))
        {
            std::cout << label << ": FAIL, input block was rejected\n";
            return false;
        }
        actual.insert(
            actual.end(),
            blockOutput.begin(),
            blockOutput.end());

        inputFrame += blockFrames;
        ++blockIndex;
    }

    if (!processor.finish(blockOutput))
    {
        std::cout << label << ": FAIL, finish rejected stream\n";
        return false;
    }
    actual.insert(
        actual.end(),
        blockOutput.begin(),
        blockOutput.end());

    float maximumSampleError = 0.0f;
    if (actual.size() == expected.size())
    {
        for (size_t i = 0; i < expected.size(); ++i)
        {
            maximumSampleError = std::max(
                maximumSampleError,
                std::abs(actual[i] - expected[i]));
        }
    }
    const bool passed =
        actual.size() == expected.size() &&
        maximumSampleError <= 1.0e-6f;
    std::cout << label << " blocks: "
              << (passed ? "PASS" : "FAIL")
              << ", input frames=" << totalFrames
              << ", output frames=" << actual.size() / channelCount
              << ", max error=" << maximumSampleError << '\n';
    return passed;
}

bool checkEmptyStream()
{
    FullBandPitchShifterStream processor(1, 2);
    std::vector<float> output{1.0f};
    if (!processor.isValid() ||
        !processor.finish(output) ||
        !output.empty() ||
        processor.processBlock({}, output) ||
        processor.finish(output))
    {
        return false;
    }

    FullBandPitchShifterStream invalidChannels(3, 0);
    FullBandPitchShifterStream invalidSemitones(1, 13);
    return !invalidChannels.isValid() && !invalidSemitones.isValid();
}
}

int main()
{
    const std::vector<std::vector<size_t>> blockPatterns{
        {64},
        {512},
        {64, 127, 256, 511, 1024}};
    bool passed = checkEmptyStream();
    for (const std::vector<size_t>& pattern : blockPatterns)
    {
        passed = checkStreamingTranspose(
                     "Mono +2 st",
                     1,
                     2,
                     pattern) &&
            passed;
        passed = checkStreamingTranspose(
                     "Stereo -3 st",
                     2,
                     -3,
                     pattern) &&
            passed;
    }
    passed = checkStreamingTranspose(
                 "Mono 0 st",
                 1,
                 0,
                 {64, 511, 1024}) &&
        passed;
    return passed ? 0 : 1;
}
