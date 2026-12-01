#include "RealtimePluginDsp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <system_error>

RealtimePluginDsp::RealtimePluginDsp()
    : inputQueue(queueCapacityFrames),
      outputQueue(queueCapacityFrames)
{
}

RealtimePluginDsp::~RealtimePluginDsp()
{
    release();
}

bool RealtimePluginDsp::prepare(
    double sampleRate,
    unsigned int configuredChannelCount,
    int samplesPerBlock,
    const RealtimePluginDspSettings& settings)
{
    release();
    if (!std::isfinite(sampleRate) ||
        sampleRate <= 0.0 ||
        (configuredChannelCount != 1 && configuredChannelCount != 2) ||
        samplesPerBlock <= 0)
    {
        return false;
    }

    try
    {
        channelCount = configuredChannelCount;
        inputScratchFrames = std::max(
            workerBlockFrames,
            std::min(
                static_cast<size_t>(samplesPerBlock),
                queueCapacityFrames));
        inputScratch.resize(inputScratchFrames * channelCount);
        workerInput.resize(workerBlockFrames * channelCount);
        workerLeft.resize(workerBlockFrames);
        workerRight.resize(workerBlockFrames);

        const Scale scale(settings.rootNote, settings.scaleType);
        corrector = std::make_unique<AutoPitchCorrectorStream>(
            channelCount,
            0,
            static_cast<float>(sampleRate),
            scale,
            correctionFrameSize,
            correctionHopSize,
            50.0f,
            1000.0f,
            settings.retuneSpeedPercent / 100.0f,
            true,
            true,
            settings.flexTunePercent / 100.0f,
            settings.naturalVibratoPercent / 100.0f,
            settings.humanizePercent / 100.0f);
        transposer = std::make_unique<FullBandPitchShifterStream>(
            channelCount,
            settings.transposeSemitones,
            0);

        if (!corrector->isValid() || !transposer->isValid())
        {
            release();
            return false;
        }

        inputQueue.reset();
        outputQueue.reset();
        setParameters(settings);
        remainingInitialSilence = reportedLatencyFrames;
        latencySamples = static_cast<int>(reportedLatencyFrames);
        underrunFrames.store(0, std::memory_order_relaxed);
        inputOverrunDetected.store(false, std::memory_order_relaxed);
        workerFailed.store(false, std::memory_order_relaxed);
        stopRequested.store(false, std::memory_order_release);
        prepared = true;
        worker = std::thread([this] { runWorker(); });
    }
    catch (const std::exception&)
    {
        release();
        return false;
    }

    return true;
}

void RealtimePluginDsp::release() noexcept
{
    stopRequested.store(true, std::memory_order_release);
    if (worker.joinable())
        worker.join();

    prepared = false;
    corrector.reset();
    transposer.reset();
    inputQueue.reset();
    outputQueue.reset();
    inputScratch.clear();
    workerInput.clear();
    workerLeft.clear();
    workerRight.clear();
    correctionOutput = {};
    transposedOutput.clear();
    inputScratchFrames = 0;
    remainingInitialSilence = 0;
    channelCount = 0;
    latencySamples = 0;
}

void RealtimePluginDsp::setParameters(
    const RealtimePluginDspSettings& settings) noexcept
{
    settingsVersion.fetch_add(1, std::memory_order_acq_rel);
    rootNote.store(settings.rootNote, std::memory_order_relaxed);
    scaleType.store(
        static_cast<int>(settings.scaleType),
        std::memory_order_relaxed);
    retuneSpeedPercent.store(
        settings.retuneSpeedPercent,
        std::memory_order_relaxed);
    flexTunePercent.store(
        settings.flexTunePercent,
        std::memory_order_relaxed);
    naturalVibratoPercent.store(
        settings.naturalVibratoPercent,
        std::memory_order_relaxed);
    humanizePercent.store(
        settings.humanizePercent,
        std::memory_order_relaxed);
    transposeSemitones.store(
        settings.transposeSemitones,
        std::memory_order_relaxed);
    settingsVersion.fetch_add(1, std::memory_order_release);
}

void RealtimePluginDsp::processBlock(
    float* const* channels,
    unsigned int outputChannelCount,
    size_t frameCount) noexcept
{
    if (channels == nullptr ||
        !prepared ||
        outputChannelCount != channelCount ||
        workerFailed.load(std::memory_order_acquire))
    {
        if (channels != nullptr)
        {
            for (unsigned int channel = 0;
                 channel < outputChannelCount;
                 ++channel)
            {
                if (channels[channel] != nullptr)
                    std::fill_n(channels[channel], frameCount, 0.0f);
            }
        }
        return;
    }

    size_t frameOffset = 0;
    while (frameOffset < frameCount)
    {
        const size_t framesToWrite = std::min(
            inputScratchFrames,
            frameCount - frameOffset);
        for (size_t frame = 0; frame < framesToWrite; ++frame)
        {
            for (unsigned int channel = 0; channel < channelCount; ++channel)
            {
                const float* source = channels[channel];
                inputScratch[frame * channelCount + channel] =
                    source == nullptr
                    ? 0.0f
                    : source[frameOffset + frame];
            }
        }

        if (inputQueue.write(
                inputScratch.data(),
                framesToWrite,
                channelCount) != framesToWrite)
        {
            inputOverrunDetected.store(true, std::memory_order_release);
            for (unsigned int channel = 0; channel < channelCount; ++channel)
            {
                if (channels[channel] != nullptr)
                    std::fill_n(channels[channel], frameCount, 0.0f);
            }
            return;
        }
        frameOffset += framesToWrite;
    }

    const size_t silenceFrames =
        std::min(remainingInitialSilence, frameCount);
    for (unsigned int channel = 0; channel < channelCount; ++channel)
    {
        if (channels[channel] != nullptr)
            std::fill_n(channels[channel], silenceFrames, 0.0f);
    }
    remainingInitialSilence -= silenceFrames;

    if (silenceFrames == frameCount)
        return;

    float* outputChannels[2] = {nullptr, nullptr};
    for (unsigned int channel = 0; channel < channelCount; ++channel)
    {
        if (channels[channel] != nullptr)
            outputChannels[channel] = channels[channel] + silenceFrames;
    }

    const size_t requestedFrames = frameCount - silenceFrames;
    const size_t framesRead = outputQueue.read(
        outputChannels,
        channelCount,
        requestedFrames);
    for (unsigned int channel = 0; channel < channelCount; ++channel)
    {
        if (channels[channel] != nullptr && framesRead < requestedFrames)
        {
            std::fill_n(
                channels[channel] + silenceFrames + framesRead,
                requestedFrames - framesRead,
                0.0f);
        }
    }
    if (framesRead < requestedFrames)
    {
        underrunFrames.fetch_add(
            requestedFrames - framesRead,
            std::memory_order_relaxed);
    }
}

int RealtimePluginDsp::getLatencySamples() const noexcept
{
    return latencySamples;
}

uint64_t RealtimePluginDsp::getUnderrunFrames() const noexcept
{
    return underrunFrames.load(std::memory_order_relaxed);
}

bool RealtimePluginDsp::hasFailed() const noexcept
{
    return workerFailed.load(std::memory_order_acquire);
}

RealtimePluginDspSettings RealtimePluginDsp::loadParameters() const noexcept
{
    RealtimePluginDspSettings settings;
    for (;;)
    {
        const uint64_t initialVersion =
            settingsVersion.load(std::memory_order_acquire);
        if ((initialVersion & 1u) != 0)
            continue;

        settings.rootNote = rootNote.load(std::memory_order_relaxed);
        settings.scaleType = static_cast<ScaleType>(
            scaleType.load(std::memory_order_relaxed));
        settings.retuneSpeedPercent =
            retuneSpeedPercent.load(std::memory_order_relaxed);
        settings.flexTunePercent =
            flexTunePercent.load(std::memory_order_relaxed);
        settings.naturalVibratoPercent =
            naturalVibratoPercent.load(std::memory_order_relaxed);
        settings.humanizePercent =
            humanizePercent.load(std::memory_order_relaxed);
        settings.transposeSemitones =
            transposeSemitones.load(std::memory_order_relaxed);

        if (settingsVersion.load(std::memory_order_acquire) == initialVersion)
            return settings;
    }
}

void RealtimePluginDsp::runWorker() noexcept
{
    try
    {
        RealtimePluginDspSettings appliedSettings;
        bool haveAppliedSettings = false;
        float* inputChannels[2] = {
            workerLeft.data(),
            workerRight.data()};

        while (!stopRequested.load(std::memory_order_acquire))
        {
            if (inputOverrunDetected.load(std::memory_order_acquire))
            {
                failWorker("input queue overflowed");
                return;
            }

            const size_t availableFrames = inputQueue.availableFrames();
            if (availableFrames == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            const size_t framesToRead =
                std::min(availableFrames, workerBlockFrames);
            const size_t framesRead = inputQueue.read(
                inputChannels,
                channelCount,
                framesToRead);
            if (framesRead == 0)
                continue;

            workerInput.resize(framesRead * channelCount);
            for (size_t frame = 0; frame < framesRead; ++frame)
            {
                for (unsigned int channel = 0; channel < channelCount; ++channel)
                {
                    workerInput[frame * channelCount + channel] =
                        inputChannels[channel][frame];
                }
            }

            const RealtimePluginDspSettings currentSettings = loadParameters();
            if (!haveAppliedSettings || currentSettings != appliedSettings)
            {
                const Scale scale(
                    currentSettings.rootNote,
                    currentSettings.scaleType);
                if (!corrector->setParameters(
                        scale,
                        currentSettings.retuneSpeedPercent / 100.0f,
                        currentSettings.flexTunePercent / 100.0f,
                        currentSettings.naturalVibratoPercent / 100.0f,
                        currentSettings.humanizePercent / 100.0f) ||
                    !transposer->setSemitones(
                        currentSettings.transposeSemitones))
                {
                    failWorker("DSP parameter update was rejected");
                    return;
                }
                appliedSettings = currentSettings;
                haveAppliedSettings = true;
            }

            if (!corrector->processBlock(workerInput, correctionOutput))
            {
                failWorker("pitch correction stream failed");
                return;
            }
            if (!transposer->processBlock(
                    correctionOutput.samples,
                    transposedOutput))
            {
                failWorker("pitch shifter stream failed");
                return;
            }
            if (!enqueueOutput(transposedOutput))
                return;
        }
    }
    catch (const std::exception& error)
    {
        failWorker(error.what());
    }
}

void RealtimePluginDsp::failWorker(const char* message) noexcept
{
    if (!workerFailed.exchange(true, std::memory_order_acq_rel))
    {
        std::fprintf(
            stderr,
            "AutoTune VST DSP worker failed: %s\n",
            message);
    }
}

bool RealtimePluginDsp::enqueueOutput(
    const std::vector<float>& interleavedSamples) noexcept
{
    if (interleavedSamples.size() % channelCount != 0)
    {
        failWorker("DSP returned an invalid output frame count");
        return false;
    }

    const size_t totalFrames = interleavedSamples.size() / channelCount;
    size_t framesWritten = 0;
    while (framesWritten < totalFrames &&
           !stopRequested.load(std::memory_order_acquire))
    {
        const size_t written = outputQueue.write(
            interleavedSamples.data() + framesWritten * channelCount,
            totalFrames - framesWritten,
            channelCount);
        framesWritten += written;
        if (written == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return framesWritten == totalFrames;
}
