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
    const uint64_t skippedInputFrames = dsp.getSkippedInputFrames();
    const uint64_t pitchUpdateCount = dsp.getPitchUpdateCount();
    const float detectedPitch = dsp.getLatestPitchFrequency();
    const float correctedPitch =
        dsp.getLatestCorrectedPitchFrequency();
    const bool pitchTrackingPassed =
        pitchUpdateCount > 0 &&
        std::isfinite(detectedPitch) &&
        std::abs(detectedPitch - inputFrequency) < 20.0f &&
        std::isfinite(correctedPitch) &&
        correctedPitch > 0.0f &&
        std::abs(correctedPitch - detectedPitch) > 15.0f;
    const bool passed =
        !dsp.hasFailed() &&
        underruns == 0 &&
        skippedInputFrames == 0 &&
        pitchTrackingPassed &&
        differenceRms > 0.01;
    if (!passed)
    {
        std::cerr << "Realtime plugin DSP check failed: worker="
                  << (dsp.hasFailed() ? "failed" : "running")
                  << ", latency=" << latencySamples
                  << ", underrun frames=" << underruns
                  << ", skipped input frames=" << skippedInputFrames
                  << ", pitch updates=" << pitchUpdateCount
                  << ", detected pitch=" << detectedPitch
                  << ", corrected pitch=" << correctedPitch
                  << ", aligned output difference RMS=" << differenceRms
                  << '\n';
    }
    return passed;
}

bool runDynamicModeSwitchCheck()
{
    RealtimePluginDsp dsp;
    RealtimePluginDspSettings settings;
    settings.rootNote = 9;
    settings.scaleType = ScaleType::Major;
    settings.retuneSpeedPercent = 100.0f;
    settings.flexTunePercent = 0.0f;
    settings.naturalVibratoPercent = 0.0f;
    settings.humanizePercent = 0.0f;

    if (!dsp.prepare(sampleRate, 1, static_cast<int>(blockFrames), settings))
    {
        std::cerr << "The realtime plugin DSP could not prepare for mode switching.\n";
        return false;
    }

    constexpr size_t lowLatencySwitchBlock = 100;
    constexpr size_t transposerEnableBlock = 300;
    constexpr size_t transposerDisableBlock = 400;
    constexpr size_t qualitySwitchBlock = 500;
    constexpr size_t totalBlocks = 800;
    const int qualityLatency = dsp.getLatencySamples();
    int observedLatency = qualityLatency;
    bool sawLowLatency = false;
    bool sawTransposerLatency = false;
    bool sawBypassRestored = false;
    bool sawQualityAfterLowLatency = false;
    uint64_t underrunsBeforeTransposerEnable = 0;
    uint64_t underrunsBeforeTransposerDisable = 0;
    uint64_t underrunsAtQualitySwitch = 0;
    std::vector<float> block(blockFrames);
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);

    if (qualityLatency <= 0)
    {
        std::cerr << "The quality mode did not report a latency.\n";
        return false;
    }

    for (size_t blockIndex = 0; blockIndex < totalBlocks; ++blockIndex)
    {
        if (blockIndex == lowLatencySwitchBlock)
            settings.lowLatencyMode = true;
        else if (blockIndex == transposerEnableBlock)
        {
            settings.transposeSemitones = 3;
            underrunsBeforeTransposerEnable = dsp.getUnderrunFrames();
        }
        else if (blockIndex == transposerDisableBlock)
        {
            settings.transposeSemitones = 0;
            underrunsBeforeTransposerDisable = dsp.getUnderrunFrames();
        }
        else if (blockIndex == qualitySwitchBlock)
        {
            settings.lowLatencyMode = false;
            underrunsAtQualitySwitch = dsp.getUnderrunFrames();
        }

        for (size_t frame = 0; frame < blockFrames; ++frame)
        {
            const size_t absoluteFrame = blockIndex * blockFrames + frame;
            block[frame] = 0.5f * std::sin(
                2.0 * 3.14159265358979323846 *
                440.0 * static_cast<double>(absoluteFrame) / sampleRate);
        }

        dsp.setParameters(settings);
        float* channels[] = {block.data()};
        dsp.processBlock(channels, 1, blockFrames);

        const int currentLatency = dsp.getLatencySamples();
        if (currentLatency != observedLatency)
        {
            observedLatency = currentLatency;
            if (currentLatency == 1664 &&
                blockIndex >= lowLatencySwitchBlock &&
                blockIndex < transposerEnableBlock)
                sawLowLatency = true;
            else if (currentLatency == 2688 &&
                     blockIndex >= transposerEnableBlock &&
                     blockIndex < transposerDisableBlock)
                sawTransposerLatency = true;
            else if (currentLatency == 1664 &&
                     sawTransposerLatency &&
                     blockIndex >= transposerDisableBlock &&
                     blockIndex < qualitySwitchBlock)
                sawBypassRestored = true;
            else if (currentLatency == qualityLatency &&
                     sawBypassRestored &&
                     blockIndex >= qualitySwitchBlock)
                sawQualityAfterLowLatency = true;
            dsp.acknowledgeLatencyChange(currentLatency);
        }

        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    const bool passed =
        sawLowLatency &&
        sawTransposerLatency &&
        sawBypassRestored &&
        sawQualityAfterLowLatency &&
        !dsp.hasFailed() &&
        dsp.getUnderrunFrames() == 0;
    if (!passed)
    {
        std::cerr << "Realtime plugin mode switch check failed: low latency="
                  << (sawLowLatency ? "observed" : "missing")
                  << ", transposer latency="
                  << (sawTransposerLatency ? "observed" : "missing")
                  << ", transposer bypass restore="
                  << (sawBypassRestored ? "observed" : "missing")
                  << ", quality restore="
                  << (sawQualityAfterLowLatency ? "observed" : "missing")
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << ", underrun frames=" << dsp.getUnderrunFrames()
                  << ", underruns before quality switch="
                  << underrunsAtQualitySwitch
                  << ", before transposer enable="
                  << underrunsBeforeTransposerEnable
                  << ", before transposer disable="
                  << underrunsBeforeTransposerDisable
                  << ", final latency=" << dsp.getLatencySamples()
                  << '\n';
    }
    return passed;
}

bool runLowLatencyOutputQueueBoundCheck()
{
    RealtimePluginDsp dsp;
    RealtimePluginDspSettings settings;
    settings.lowLatencyMode = true;
    settings.transposeSemitones = 0;
    if (!dsp.prepare(sampleRate, 1, static_cast<int>(blockFrames), settings))
    {
        std::cerr << "The realtime plugin DSP could not prepare for queue test.\n";
        return false;
    }

    constexpr size_t totalBlocks = 3000;
    const size_t maximumExpectedQueuedFrames =
        static_cast<size_t>(dsp.getLatencySamples()) + 1024;
    std::vector<float> block(blockFrames);
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);
    size_t maximumQueuedFrames = 0;

    for (size_t blockIndex = 0; blockIndex < totalBlocks; ++blockIndex)
    {
        for (size_t frame = 0; frame < blockFrames; ++frame)
        {
            const size_t absoluteFrame =
                blockIndex * blockFrames + frame;
            block[frame] = 0.5f * std::sin(
                2.0 * 3.14159265358979323846 *
                440.0 * static_cast<double>(absoluteFrame) / sampleRate);
        }

        float* channels[] = {block.data()};
        dsp.processBlock(channels, 1, blockFrames);
        maximumQueuedFrames = std::max(
            maximumQueuedFrames,
            dsp.getQueuedOutputFrames());
        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    maximumQueuedFrames = std::max(
        maximumQueuedFrames,
        dsp.getQueuedOutputFrames());
    const uint64_t skippedOutputFrames = dsp.getSkippedOutputFrames();
    const bool passed =
        !dsp.hasFailed() &&
        maximumQueuedFrames <= maximumExpectedQueuedFrames;
    std::cout << "Low Latency output queue: maximum "
              << maximumQueuedFrames << " frames, bound "
              << maximumExpectedQueuedFrames
              << ", skipped output frames=" << skippedOutputFrames << '\n';
    if (!passed)
    {
        std::cerr << "Low Latency output queue bound failed: worker="
                  << (dsp.hasFailed() ? "failed" : "running")
                  << ", maximum queued output=" << maximumQueuedFrames
                  << ", skipped output frames=" << skippedOutputFrames
                  << '\n';
    }
    return passed;
}

bool runPitchSearchRangeCheck()
{
    PitchSearchRange range;
    if (!tryGetPitchSearchRange(31, 83, range) ||
        std::abs(range.minimumFrequency - 49.0f) > 1.0f ||
        std::abs(range.maximumFrequency - 987.8f) > 1.0f ||
        tryGetPitchSearchRange(50, 50, range) ||
        tryGetPitchSearchRange(60, 59, range) ||
        tryGetPitchSearchRange(30, 60, range) ||
        tryGetPitchSearchRange(60, 97, range))
    {
        std::cerr << "Custom pitch range conversion or validation failed.\n";
        return false;
    }

    RealtimePluginDsp dsp;
    RealtimePluginDspSettings settings;
    settings.minimumPitchMidiNote = 60;
    settings.maximumPitchMidiNote = 96;
    if (!dsp.prepare(sampleRate, 1, static_cast<int>(blockFrames), settings))
    {
        std::cerr << "The realtime plugin DSP could not prepare for pitch range testing.\n";
        return false;
    }

    constexpr size_t rangeSwitchBlock = 350;
    constexpr size_t totalBlocks = 800;
    constexpr float testFrequency = 110.0f;
    std::vector<float> block(blockFrames);
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);
    bool rejectedOutsideSelectedRange = false;
    bool detectedAfterRangeExpansion = false;

    for (size_t blockIndex = 0; blockIndex < totalBlocks; ++blockIndex)
    {
        if (blockIndex == rangeSwitchBlock)
        {
            settings.minimumPitchMidiNote = 31;
            settings.maximumPitchMidiNote = 59;
        }

        for (size_t frame = 0; frame < blockFrames; ++frame)
        {
            const size_t absoluteFrame = blockIndex * blockFrames + frame;
            block[frame] = 0.5f * std::sin(
                2.0 * 3.14159265358979323846 *
                testFrequency * static_cast<double>(absoluteFrame) /
                sampleRate);
        }

        dsp.setParameters(settings);
        float* channels[] = {block.data()};
        dsp.processBlock(channels, 1, blockFrames);

        const float detectedPitch = dsp.getLatestPitchFrequency();
        if (blockIndex > 100 &&
            blockIndex < rangeSwitchBlock &&
            detectedPitch == 0.0f &&
            dsp.getPitchUpdateCount() > 0)
        {
            rejectedOutsideSelectedRange = true;
        }
        if (blockIndex > rangeSwitchBlock + 150 &&
            detectedPitch > 80.0f &&
            detectedPitch < 140.0f)
        {
            detectedAfterRangeExpansion = true;
        }

        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    const bool passed =
        rejectedOutsideSelectedRange &&
        detectedAfterRangeExpansion &&
        !dsp.hasFailed();
    if (!passed)
    {
        std::cerr << "Realtime custom pitch range change failed: rejected outside initial range="
                  << (rejectedOutsideSelectedRange ? "yes" : "no")
                  << ", detected after range expansion="
                  << (detectedAfterRangeExpansion ? "yes" : "no")
                  << ", final detected pitch="
                  << dsp.getLatestPitchFrequency()
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << '\n';
    }
    return passed;
}
}

int main()
{
    if (!runWorkerPipelineCheck())
        return 1;
    if (!runDynamicModeSwitchCheck())
        return 1;
    if (!runLowLatencyOutputQueueBoundCheck())
        return 1;
    if (!runPitchSearchRangeCheck())
        return 1;

    std::cout << "Realtime plugin DSP pipeline and mode switching passed.\n";
    return 0;
}
