#include "plugin/RealtimePluginDsp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <thread>
#include <vector>

namespace
{
constexpr double sampleRate = 44100.0;
constexpr size_t blockFrames = 64;
constexpr size_t inputFrames = blockFrames * 690;
constexpr float inputFrequency = 466.16f;

bool runWorkerPipelineCheck()
{
    RealtimePluginDsp dsp;
    RealtimePluginDspSettings settings;
    settings.rootNote = 0;
    settings.scaleType = ScaleType::Major;
    settings.retuneSpeedPercent = 100.0f;
    settings.flexTunePercent = 0.0f;
    settings.naturalVibratoPercent = 0.0f;
    settings.humanizePercent = 0.0f;
    settings.transposeSemitones = 0;
    if (!dsp.prepare(sampleRate, 1, static_cast<int>(blockFrames), settings))
    {
        std::cerr << "The realtime plugin DSP could not prepare.\n";
        return false;
    }

    const int latencySamples = dsp.getLatencySamples();
    if (latencySamples <= 0)
    {
        std::cerr << "The plugin DSP did not report its latency.\n";
        return false;
    }

    std::vector<float> original(inputFrames);
    std::vector<float> rendered(inputFrames);
    std::vector<float> block(blockFrames);
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);

    for (size_t frame = 0; frame < inputFrames; ++frame)
    {
        original[frame] = 0.5f * std::sin(
            2.0 * 3.14159265358979323846 *
            inputFrequency * static_cast<double>(frame) / sampleRate);
    }

    for (size_t offset = 0; offset < inputFrames; offset += blockFrames)
    {
        std::copy_n(
            original.data() + offset,
            blockFrames,
            block.data());
        float* channels[] = {block.data()};
        dsp.processBlock(channels, 1, blockFrames);
        std::copy_n(
            block.data(),
            blockFrames,
            rendered.data() + offset);
        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const size_t comparisonStart =
        static_cast<size_t>(latencySamples) + 4096;
    const size_t comparisonEnd = inputFrames - blockFrames;
    double differenceEnergy = 0.0;
    size_t differenceCount = 0;
    for (size_t outputFrame = comparisonStart;
         outputFrame < comparisonEnd;
         ++outputFrame)
    {
        const size_t inputFrame =
            outputFrame - static_cast<size_t>(latencySamples);
        const double difference =
            static_cast<double>(rendered[outputFrame]) -
            static_cast<double>(original[inputFrame]);
        differenceEnergy += difference * difference;
        ++differenceCount;
    }

    const double differenceRms = differenceCount > 0
        ? std::sqrt(differenceEnergy / static_cast<double>(differenceCount))
        : 0.0;
    const uint64_t underruns = dsp.getUnderrunFrames();
    const bool passed =
        !dsp.hasFailed() &&
        underruns == 0 &&
        differenceRms > 0.01;
    if (!passed)
    {
        std::cerr << "Realtime plugin DSP check failed: worker="
                  << (dsp.hasFailed() ? "failed" : "running")
                  << ", latency=" << latencySamples
                  << ", underrun frames=" << underruns
                  << ", aligned output difference RMS=" << differenceRms
                  << '\n';
    }
    return passed;
}
}

int main()
{
    if (!runWorkerPipelineCheck())
        return 1;

    std::cout << "Realtime plugin DSP pipeline passed.\n";
    return 0;
}
