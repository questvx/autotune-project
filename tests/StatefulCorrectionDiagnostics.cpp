#include "dsp/pitchCorrection/AutoPitchCorrector.h"
#include "scale/Scale.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float sampleRate = 44100.0f;
constexpr float pi = 3.14159265358979323846f;

std::vector<float> makeCorrectionSignal(unsigned int channelCount)
{
    constexpr size_t frameCount =
        static_cast<size_t>(sampleRate * 0.8f);
    constexpr size_t noteChangeFrame = frameCount / 2;
    constexpr size_t silenceStart =
        static_cast<size_t>(sampleRate * 0.34f);
    constexpr size_t silenceEnd =
        static_cast<size_t>(sampleRate * 0.38f);
    std::vector<float> samples(frameCount * channelCount);
    float phase = 0.0f;
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const float frequency = frame < noteChangeFrame
            ? 277.1826f
            : 293.6648f;
        const bool silent = frame >= silenceStart && frame < silenceEnd;
        samples[frame * channelCount] =
            silent ? 0.0f : 0.5f * std::sin(phase);
        if (channelCount == 2)
        {
            samples[frame * channelCount + 1] = silent
                ? 0.0f
                : 0.3f * std::sin(phase + 0.35f);
        }
        phase += 2.0f * pi * frequency / sampleRate;
    }

    return samples;
}

void appendResult(
    AutoPitchCorrectionResult& destination,
    AutoPitchCorrectionResult&& source)
{
    destination.samples.insert(
        destination.samples.end(),
        source.samples.begin(),
        source.samples.end());
    destination.frameAnalysis.insert(
        destination.frameAnalysis.end(),
        source.frameAnalysis.begin(),
        source.frameAnalysis.end());
    destination.frameDiagnostics.insert(
        destination.frameDiagnostics.end(),
        source.frameDiagnostics.begin(),
        source.frameDiagnostics.end());
}

bool checkStreamingCorrection(
    const std::string& label,
    unsigned int channelCount,
    const std::vector<float>& input,
    const std::vector<size_t>& blockPattern)
{
    double channelEnergy[2]{0.0, 0.0};
    for (size_t frame = 0; frame < input.size() / channelCount; ++frame)
    {
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            const double sample = input[frame * channelCount + channel];
            channelEnergy[channel] += sample * sample;
        }
    }
    const unsigned int referenceChannel =
        channelCount == 2 && channelEnergy[1] > channelEnergy[0]
        ? 1u
        : 0u;

    const Scale scale(60, ScaleType::Major);
    const AutoPitchCorrectionResult expected =
        AutoPitchCorrector::processInterleaved(
            input,
            channelCount,
            sampleRate,
            scale,
            2048,
            512,
            50.0f,
            1000.0f,
            0.8f,
            true,
            true,
            0.25f,
            0.2f,
            0.1f);
    if (expected.samples.size() != input.size())
    {
        std::cout << label << ": FAIL, full-buffer reference is invalid\n";
        return false;
    }

    AutoPitchCorrectorStream processor(
        channelCount,
        referenceChannel,
        sampleRate,
        scale,
        2048,
        512,
        50.0f,
        1000.0f,
        0.8f,
        true,
        true,
        0.25f,
        0.2f,
        0.1f);
    if (!processor.isValid())
    {
        std::cout << label << ": FAIL, processor configuration rejected\n";
        return false;
    }

    AutoPitchCorrectionResult actual;
    const size_t totalFrames = input.size() / channelCount;
    size_t inputFrame = 0;
    size_t blockIndex = 0;
    while (inputFrame < totalFrames)
    {
        const size_t blockFrames = std::min(
            blockPattern[blockIndex % blockPattern.size()],
            totalFrames - inputFrame);
        const size_t begin = inputFrame * channelCount;
        const size_t count = blockFrames * channelCount;
        std::vector<float> block(
            input.begin() + static_cast<std::ptrdiff_t>(begin),
            input.begin() + static_cast<std::ptrdiff_t>(begin + count));
        AutoPitchCorrectionResult blockResult;
        if (!processor.processBlock(block, blockResult))
        {
            std::cout << label << ": FAIL, processBlock rejected input\n";
            return false;
        }
        appendResult(actual, std::move(blockResult));
        inputFrame += blockFrames;
        ++blockIndex;
    }

    AutoPitchCorrectionResult finalResult;
    if (!processor.finish(finalResult))
    {
        std::cout << label << ": FAIL, finish rejected stream\n";
        return false;
    }
    appendResult(actual, std::move(finalResult));

    float maximumSampleError = 0.0f;
    if (actual.samples.size() == expected.samples.size())
    {
        for (size_t i = 0; i < expected.samples.size(); ++i)
        {
            maximumSampleError = std::max(
                maximumSampleError,
                std::abs(actual.samples[i] - expected.samples[i]));
        }
    }

    bool diagnosticsMatch =
        actual.frameAnalysis.size() == expected.frameAnalysis.size() &&
        actual.frameDiagnostics.size() ==
            expected.frameDiagnostics.size();
    if (diagnosticsMatch)
    {
        for (size_t i = 0; i < expected.frameDiagnostics.size(); ++i)
        {
            const PitchCorrectionFrameDiagnostics& expectedFrame =
                expected.frameDiagnostics[i];
            const PitchCorrectionFrameDiagnostics& actualFrame =
                actual.frameDiagnostics[i];
            if (expectedFrame.targetMidi != actualFrame.targetMidi ||
                expectedFrame.pitchShiftApplied !=
                    actualFrame.pitchShiftApplied ||
                expectedFrame.phaseShiftSamples !=
                    actualFrame.phaseShiftSamples ||
                std::abs(
                    expectedFrame.pitchRatio -
                    actualFrame.pitchRatio) > 1.0e-6f)
            {
                diagnosticsMatch = false;
                break;
            }
        }
    }

    const bool passed =
        actual.samples.size() == input.size() &&
        maximumSampleError <= 1.0e-6f &&
        diagnosticsMatch;
    std::cout << label << " streaming blocks: "
              << (passed ? "PASS" : "FAIL")
              << ", input frames=" << totalFrames
              << ", output frames="
              << actual.samples.size() / channelCount
              << ", analyzed frames=" << actual.frameAnalysis.size()
              << ", max error=" << maximumSampleError
              << ", diagnostics match="
              << (diagnosticsMatch ? "yes" : "no") << '\n';
    return passed;
}

bool checkStatefulAutoPitchCorrection()
{
    const std::vector<size_t> blockPatterns[] = {
        {64},
        {512},
        {64, 127, 256, 511, 1024}};
    bool passed = true;
    for (const unsigned int channelCount : {1u, 2u})
    {
        const std::vector<float> input =
            makeCorrectionSignal(channelCount);
        for (const std::vector<size_t>& pattern : blockPatterns)
        {
            passed = checkStreamingCorrection(
                         channelCount == 1 ? "Mono" : "Stereo",
                         channelCount,
                         input,
                         pattern) &&
                passed;
        }
    }

    std::vector<float> shortInput = makeCorrectionSignal(1);
    shortInput.resize(1301);
    passed = checkStreamingCorrection(
                 "Mono short final frame",
                 1,
                 shortInput,
                 {127, 256}) &&
        passed;

    AutoPitchCorrectorStream emptyStream(
        1,
        0,
        sampleRate,
        Scale(60, ScaleType::Major),
        2048,
        512,
        50.0f,
        1000.0f,
        0.8f);
    AutoPitchCorrectionResult emptyBlock;
    AutoPitchCorrectionResult emptyFinal;
    const bool emptyStreamPassed =
        emptyStream.isValid() &&
        emptyStream.processBlock({}, emptyBlock) &&
        emptyStream.finish(emptyFinal) &&
        emptyFinal.samples.empty() &&
        !emptyStream.processBlock({0.0f}, emptyBlock);
    std::cout << "Empty stream lifecycle: "
              << (emptyStreamPassed ? "PASS" : "FAIL") << '\n';
    passed = emptyStreamPassed && passed;
    return passed;
}
}

int main()
{
    return checkStatefulAutoPitchCorrection() ? 0 : 1;
}
