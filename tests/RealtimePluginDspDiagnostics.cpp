#include "plugin/RealtimePluginDsp.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <new>
#include <thread>
#include <vector>

namespace
{
thread_local bool countAudioThreadAllocations = false;
std::atomic<size_t> audioThreadAllocationCount{0};
}

void* operator new(std::size_t size)
{
    if (countAudioThreadAllocations)
        audioThreadAllocationCount.fetch_add(1, std::memory_order_relaxed);
    if (void* memory = std::malloc(size == 0 ? 1 : size))
        return memory;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size)
{
    if (countAudioThreadAllocations)
        audioThreadAllocationCount.fetch_add(1, std::memory_order_relaxed);
    if (void* memory = std::malloc(size == 0 ? 1 : size))
        return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept
{
    std::free(memory);
}

void operator delete[](void* memory) noexcept
{
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept
{
    std::free(memory);
}

void operator delete[](void* memory, std::size_t) noexcept
{
    std::free(memory);
}

namespace
{
constexpr double sampleRate = 48000.0;
constexpr float pi = 3.14159265358979323846f;

RealtimePluginDspSettings makeSettings(bool lowLatencyMode)
{
    RealtimePluginDspSettings settings;
    settings.rootNote = 0;
    settings.scaleType = ScaleType::Major;
    settings.retuneSpeedPercent = 100.0f;
    settings.flexTunePercent = 0.0f;
    settings.naturalVibratoPercent = 0.0f;
    settings.humanizePercent = 0.0f;
    settings.transposeSemitones = 0;
    settings.lowLatencyMode = lowLatencyMode;
    settings.minimumPitchMidiNote = 31;
    settings.maximumPitchMidiNote = 83;
    return settings;
}

bool runImpulsePdcCheck(size_t blockFrames, bool lowLatencyMode)
{
    RealtimePluginDsp dsp;
    const auto settings = makeSettings(lowLatencyMode);
    if (!dsp.prepare(
            sampleRate,
            1,
            static_cast<int>(blockFrames),
            settings))
    {
        std::cerr << "Impulse test DSP preparation failed.\n";
        return false;
    }

    const int latency = dsp.getLatencySamples();
    const size_t totalFrames = static_cast<size_t>(latency) + 1024;
    std::vector<float> rendered(totalFrames, 0.0f);
    std::vector<float> block(blockFrames, 0.0f);
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);

    for (size_t offset = 0; offset < totalFrames; offset += blockFrames)
    {
        const size_t frames = std::min(blockFrames, totalFrames - offset);
        std::fill(block.begin(), block.end(), 0.0f);
        if (offset == 0)
            block[0] = 0.75f;
        float* channels[] = {block.data()};
        dsp.processBlock(channels, 1, frames);
        std::copy_n(block.data(), frames, rendered.data() + offset);
        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    const auto peak = std::max_element(
        rendered.begin(),
        rendered.end(),
        [](float left, float right)
        {
            return std::abs(left) < std::abs(right);
        });
    const size_t measuredLatency =
        static_cast<size_t>(peak - rendered.begin());
    const int expectedLatency = lowLatencyMode ? 1024 : 6144;
    const bool passed =
        dsp.getLatencySamplesForMode(lowLatencyMode) == expectedLatency &&
        latency == expectedLatency &&
        measuredLatency == static_cast<size_t>(latency) &&
        dsp.getUnderrunFrames() == 0 &&
        dsp.getSkippedInputFrames() == 0 &&
        !dsp.hasFailed();
    std::cout << "PDC impulse: mode="
              << (lowLatencyMode ? "Low Latency" : "Quality")
              << ", block=" << blockFrames
              << ", reported=" << latency
              << " samples, measured=" << measuredLatency
              << " samples (" << 1000.0 * measuredLatency / sampleRate
              << " ms), wet fallbacks=" << dsp.getUnderrunFrames()
              << ", skipped input=" << dsp.getSkippedInputFrames() << '\n';
    if (!passed)
    {
        std::cerr << "PDC impulse assertion failed: block="
                  << blockFrames << ", reported=" << latency
                  << ", measured=" << measuredLatency
                  << ", wet fallbacks=" << dsp.getUnderrunFrames()
                  << ", skipped input=" << dsp.getSkippedInputFrames()
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << '\n';
    }
    return passed;
}

bool runModeSwitchCheck()
{
    constexpr size_t blockFrames = 256;
    constexpr size_t totalFrames = 18000;
    constexpr size_t switchFrame = 8960;
    RealtimePluginDsp dsp;
    auto settings = makeSettings(false);
    if (!dsp.prepare(
            sampleRate,
            1,
            static_cast<int>(blockFrames),
            settings))
    {
        std::cerr << "Mode-switch DSP preparation failed.\n";
        return false;
    }

    const int latencyBeforeSwitch = dsp.getLatencySamples();
    const int lowLatencyDelay =
        dsp.getLatencySamplesForMode(true);
    std::vector<float> rendered(totalFrames, 0.0f);
    std::vector<float> block(blockFrames, 0.0f);
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);
    for (size_t offset = 0; offset < totalFrames; offset += blockFrames)
    {
        if (offset == switchFrame)
        {
            settings.lowLatencyMode = true;
            dsp.setParameters(settings);
            if (dsp.isLowLatencyModeActive() ||
                dsp.getLatencySamples() != latencyBeforeSwitch)
            {
                std::cerr << "A requested mode change activated before PDC update.\n";
                return false;
            }
            dsp.setActiveMode(true);
        }

        const size_t frames = std::min(blockFrames, totalFrames - offset);
        for (size_t frame = 0; frame < frames; ++frame)
        {
            const size_t absoluteFrame = offset + frame;
            block[frame] = 0.2f * std::sin(
                2.0f * pi * 440.0f *
                static_cast<float>(absoluteFrame) /
                static_cast<float>(sampleRate));
        }
        float* channels[] = {block.data()};
        dsp.processBlock(channels, 1, frames);
        std::copy_n(block.data(), frames, rendered.data() + offset);
        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);

        if (offset >= switchFrame &&
            dsp.getLatencySamples() != lowLatencyDelay)
        {
            std::cerr << "Mode-specific PDC was not applied.\n";
            return false;
        }
    }

    float maximumAdjacentDifference = 0.0f;
    size_t nonFiniteSamples = 0;
    for (size_t frame = switchFrame - 64;
         frame < switchFrame + 1024;
         ++frame)
    {
        if (!std::isfinite(rendered[frame]))
            ++nonFiniteSamples;
        maximumAdjacentDifference = std::max(
            maximumAdjacentDifference,
            std::abs(rendered[frame] - rendered[frame - 1]));
    }
    const bool passed =
        latencyBeforeSwitch == 6144 &&
        lowLatencyDelay == 1024 &&
        latencyBeforeSwitch == dsp.getLatencySamplesForMode(false) &&
        dsp.getLatencySamples() == lowLatencyDelay &&
        maximumAdjacentDifference < 0.35f &&
        nonFiniteSamples == 0 &&
        !dsp.hasFailed();
    if (!passed)
    {
        std::cerr << "Mode-switch continuity failed: latency="
                  << dsp.getLatencySamples()
                  << ", maximum adjacent difference="
                  << maximumAdjacentDifference
                  << ", non-finite samples=" << nonFiniteSamples
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << '\n';
    }
    return passed;
}

float estimatePitchFromZeroCrossings(
    const std::vector<float>& samples,
    size_t firstFrame,
    size_t frameCount)
{
    std::vector<double> crossings;
    const size_t endFrame = std::min(samples.size(), firstFrame + frameCount);
    for (size_t frame = firstFrame + 1; frame < endFrame; ++frame)
    {
        const float previous = samples[frame - 1];
        const float current = samples[frame];
        if (previous <= 0.0f && current > 0.0f)
        {
            const double fraction =
                -static_cast<double>(previous) /
                static_cast<double>(current - previous);
            crossings.push_back(
                static_cast<double>(frame - 1) + fraction);
        }
    }

    if (crossings.size() < 3)
        return 0.0f;

    double periodSum = 0.0;
    for (size_t index = 1; index < crossings.size(); ++index)
        periodSum += crossings[index] - crossings[index - 1];
    const double averagePeriod =
        periodSum / static_cast<double>(crossings.size() - 1);
    return averagePeriod > 0.0
        ? static_cast<float>(sampleRate / averagePeriod)
        : 0.0f;
}

bool runTuningAndSafetyCheck(bool lowLatencyMode, unsigned int channelCount)
{
    constexpr size_t blockFrames = 256;
    constexpr float inputFrequency = 455.0f;
    constexpr float expectedCorrectedFrequency = 440.0f;
    RealtimePluginDsp dsp;
    const auto settings = makeSettings(lowLatencyMode);
    if (!dsp.prepare(
            sampleRate,
            channelCount,
            static_cast<int>(blockFrames),
            settings))
    {
        std::cerr << "Tuning test DSP preparation failed.\n";
        return false;
    }

    const size_t latency =
        static_cast<size_t>(dsp.getLatencySamples());
    const size_t totalFrames = latency + 16384;
    std::vector<std::vector<float>> blocks(
        channelCount,
        std::vector<float>(blockFrames, 0.0f));
    std::vector<std::vector<float>> rendered(
        channelCount,
        std::vector<float>(totalFrames, 0.0f));
    std::vector<float*> channelPointers(channelCount, nullptr);
    for (unsigned int channel = 0; channel < channelCount; ++channel)
        channelPointers[channel] = blocks[channel].data();

    float peak = 0.0f;
    bool finiteOutput = true;
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);
    for (size_t offset = 0; offset < totalFrames; offset += blockFrames)
    {
        for (size_t frame = 0; frame < blockFrames; ++frame)
        {
            const size_t absoluteFrame = offset + frame;
            const float phase = 2.0f * pi * inputFrequency *
                static_cast<float>(absoluteFrame) /
                static_cast<float>(sampleRate);
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                blocks[channel][frame] =
                    0.25f * std::sin(phase + 0.2f * channel);
            }
        }

        dsp.processBlock(channelPointers.data(), channelCount, blockFrames);
        for (unsigned int channel = 0;
             channel < channelCount;
             ++channel)
        {
            std::copy_n(
                blocks[channel].data(),
                blockFrames,
                rendered[channel].data() + offset);
            for (const float sample : blocks[channel])
            {
                finiteOutput = finiteOutput && std::isfinite(sample);
                peak = std::max(peak, std::abs(sample));
            }
        }

        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    const float detectedPitch = dsp.getLatestPitchFrequency();
    const float correctedPitch =
        dsp.getLatestCorrectedPitchFrequency();
    const float renderedPitch = estimatePitchFromZeroCrossings(
        rendered[0],
        latency + 4096,
        8192);
    const bool pitchTrackingPassed =
        dsp.getPitchUpdateCount() > 0 &&
        std::isfinite(detectedPitch) &&
        std::abs(detectedPitch - inputFrequency) < 20.0f &&
        std::isfinite(correctedPitch) &&
        correctedPitch > 0.0f &&
        std::abs(correctedPitch - detectedPitch) > 10.0f &&
        std::isfinite(renderedPitch) &&
        std::abs(renderedPitch - expectedCorrectedFrequency) < 15.0f;
    const bool passed =
        finiteOutput &&
        peak <= 1.0f &&
        dsp.getUnderrunFrames() == 0 &&
        pitchTrackingPassed &&
        !dsp.hasFailed();
    if (!passed)
    {
        std::cerr << "Tuning/safety check failed: mode="
                  << (lowLatencyMode ? "Low Latency" : "Quality")
                  << ", channels=" << channelCount
                  << ", peak=" << peak
                  << ", detected pitch=" << detectedPitch
                  << ", corrected pitch=" << correctedPitch
                  << ", rendered pitch=" << renderedPitch
                  << ", wet fallbacks=" << dsp.getUnderrunFrames()
                  << ", updates=" << dsp.getPitchUpdateCount()
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << '\n';
    }
    return passed;
}

bool runLowLatencyLowPitchCheck()
{
    constexpr size_t blockFrames = 256;
    constexpr float inputFrequency = 123.47f;
    constexpr float expectedCorrectedFrequency = 130.81f;
    RealtimePluginDsp dsp;
    const auto settings = makeSettings(true);
    if (!dsp.prepare(
            sampleRate,
            1,
            static_cast<int>(blockFrames),
            settings))
    {
        std::cerr << "Low-pitch DSP preparation failed.\n";
        return false;
    }

    const size_t latency =
        static_cast<size_t>(dsp.getLatencySamples());
    const size_t totalFrames = latency + 8192;
    std::vector<float> block(blockFrames, 0.0f);
    std::vector<float> rendered(totalFrames, 0.0f);
    float* channels[] = {block.data()};
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);
    float peak = 0.0f;
    bool finiteOutput = true;

    for (size_t offset = 0; offset < totalFrames; offset += blockFrames)
    {
        for (size_t frame = 0; frame < blockFrames; ++frame)
        {
            const float phase = 2.0f * pi * inputFrequency *
                static_cast<float>(offset + frame) /
                static_cast<float>(sampleRate);
            block[frame] =
                0.55f * std::sin(phase) +
                0.16f * std::sin(2.0f * phase + 0.2f) +
                0.08f * std::sin(3.0f * phase + 0.4f) +
                0.04f * std::sin(4.0f * phase + 0.6f);
        }

        dsp.processBlock(channels, 1, blockFrames);
        std::copy_n(block.data(), blockFrames, rendered.data() + offset);
        for (const float sample : block)
        {
            finiteOutput = finiteOutput && std::isfinite(sample);
            peak = std::max(peak, std::abs(sample));
        }

        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    const float detectedPitch = dsp.getLatestPitchFrequency();
    const float correctedPitch = dsp.getLatestCorrectedPitchFrequency();
    const size_t nonZeroSamples = static_cast<size_t>(std::count_if(
        rendered.begin() + static_cast<std::ptrdiff_t>(latency),
        rendered.end(),
        [](float sample) { return std::abs(sample) > 1.0e-4f; }));
    const bool passed =
        dsp.getPitchUpdateCount() > 0 &&
        std::isfinite(detectedPitch) &&
        std::abs(detectedPitch - inputFrequency) < 20.0f &&
        std::isfinite(correctedPitch) &&
        std::abs(correctedPitch - expectedCorrectedFrequency) < 15.0f &&
        nonZeroSamples > 0 &&
        finiteOutput &&
        peak <= 1.0f &&
        dsp.getUnderrunFrames() == 0 &&
        !dsp.hasFailed();
    if (!passed)
    {
        std::cerr << "Low-pitch tuning check failed: detected="
                  << detectedPitch << ", corrected=" << correctedPitch
                  << ", peak=" << peak
                  << ", non-zero output=" << nonZeroSamples
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << '\n';
    }
    return passed;
}

bool runRealtimeAllocationAndDeadlineCheck(
    size_t blockFrames,
    bool lowLatencyMode)
{
    RealtimePluginDsp dsp;
    const auto settings = makeSettings(lowLatencyMode);
    if (!dsp.prepare(
            sampleRate,
            1,
            static_cast<int>(blockFrames),
            settings))
    {
        std::cerr << "Real-time callback test DSP preparation failed.\n";
        return false;
    }

    std::vector<float> block(blockFrames, 0.0f);
    float* channels[] = {block.data()};
    size_t absoluteFrame = 0;
    auto nextDeadline = std::chrono::steady_clock::now();
    const auto blockDuration = std::chrono::duration<double>(
        static_cast<double>(blockFrames) / sampleRate);
    auto processTone = [&]
    {
        for (size_t frame = 0; frame < blockFrames; ++frame)
        {
            block[frame] = 0.2f * std::sin(
                2.0f * pi * 455.0f *
                static_cast<float>(absoluteFrame + frame) /
                static_cast<float>(sampleRate));
        }
        absoluteFrame += blockFrames;
    };

    for (size_t block = 0; block < 32; ++block)
    {
        processTone();
        dsp.processBlock(channels, 1, blockFrames);
        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    audioThreadAllocationCount.store(0, std::memory_order_relaxed);
    auto maximumDuration = std::chrono::steady_clock::duration::zero();
    for (size_t block = 0; block < 16; ++block)
    {
        processTone();
        const auto start = std::chrono::steady_clock::now();
        countAudioThreadAllocations = true;
        dsp.processBlock(channels, 1, blockFrames);
        countAudioThreadAllocations = false;
        maximumDuration = std::max(
            maximumDuration,
            std::chrono::steady_clock::now() - start);
        nextDeadline += std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(blockDuration);
        std::this_thread::sleep_until(nextDeadline);
    }

    const size_t allocationCount =
        audioThreadAllocationCount.load(std::memory_order_relaxed);
    const double maximumMilliseconds =
        std::chrono::duration<double, std::milli>(maximumDuration).count();
    const double callbackBudgetMilliseconds =
        1000.0 * static_cast<double>(blockFrames) / sampleRate;
    const bool passed =
        allocationCount == 0 &&
        maximumMilliseconds < callbackBudgetMilliseconds &&
        dsp.getPitchUpdateCount() > 0 &&
        dsp.getUnderrunFrames() == 0 &&
        !dsp.hasFailed();
    std::cout << (lowLatencyMode ? "Low Latency" : "Quality")
              << " callback: block=" << blockFrames
              << ", audio-thread allocations=" << allocationCount
              << ", max=" << maximumMilliseconds
              << " ms / budget=" << callbackBudgetMilliseconds << " ms\n";
    if (!passed)
    {
        std::cerr << "Real-time allocation/deadline check failed: mode="
                  << (lowLatencyMode ? "Low Latency" : "Quality")
                  << ", block="
                  << blockFrames << ", allocations=" << allocationCount
                  << ", max callback=" << maximumMilliseconds
                  << " ms, budget=" << callbackBudgetMilliseconds
                  << " ms, pitch updates=" << dsp.getPitchUpdateCount()
                  << ", wet fallbacks=" << dsp.getUnderrunFrames()
                  << ", worker=" << (dsp.hasFailed() ? "failed" : "running")
                  << '\n';
    }
    return passed;
}
}

int main()
{
    for (const size_t blockFrames : {size_t{64}, size_t{2048}})
    {
        for (const bool lowLatencyMode : {false, true})
        {
            if (!runImpulsePdcCheck(blockFrames, lowLatencyMode))
                return 1;
        }
    }

    if (!runModeSwitchCheck())
        return 1;

    for (const size_t blockFrames : {size_t{64}, size_t{2048}})
    {
        for (const bool lowLatencyMode : {false, true})
        {
            if (!runRealtimeAllocationAndDeadlineCheck(
                    blockFrames,
                    lowLatencyMode))
                return 1;
        }
    }

    for (const bool lowLatencyMode : {false, true})
    {
        for (const unsigned int channelCount : {1u, 2u})
        {
            if (!runTuningAndSafetyCheck(
                    lowLatencyMode,
                    channelCount))
            {
                return 1;
            }
        }
    }

    if (!runLowLatencyLowPitchCheck())
        return 1;

    std::cout << "Realtime plugin DSP latency, transitions, tuning, and safety passed.\n";
    return 0;
}
