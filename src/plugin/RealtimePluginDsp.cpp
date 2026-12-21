#include "RealtimePluginDsp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <system_error>
#include <utility>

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
    double configuredSampleRate,
    unsigned int configuredChannelCount,
    int samplesPerBlock,
    const RealtimePluginDspSettings& settings)
{
    release();
    if (!std::isfinite(configuredSampleRate) ||
        configuredSampleRate <= 0.0 ||
        (configuredChannelCount != 1 && configuredChannelCount != 2) ||
        samplesPerBlock <= 0)
    {
        return false;
    }

    try
    {
        channelCount = configuredChannelCount;
        sampleRate = static_cast<float>(configuredSampleRate);
        inputScratchFrames = std::max(
            workerBlockFrames,
            std::min(
                static_cast<size_t>(samplesPerBlock),
                queueCapacityFrames));
        inputScratch.resize(inputScratchFrames * channelCount);
        workerInput.resize(workerBlockFrames * channelCount);
        workerLeft.resize(workerBlockFrames);
        workerRight.resize(workerBlockFrames);

        if (!configureStreams(settings))
        {
            release();
            return false;
        }

        inputQueue.reset();
        outputQueue.reset();
        setParameters(settings);
        const bool transposerBypassed =
            shouldBypassTransposer(settings);
        const int initialLatency = static_cast<int>(
            latencyFramesForMode(
                settings.lowLatencyMode,
                transposerBypassed));
        remainingInitialSilence = static_cast<size_t>(initialLatency);
        latencySamples.store(initialLatency, std::memory_order_relaxed);
        acknowledgedLatencySamples.store(
            initialLatency,
            std::memory_order_relaxed);
        appliedLowLatencyMode.store(
            settings.lowLatencyMode,
            std::memory_order_relaxed);
        appliedTransposerBypassed.store(
            transposerBypassed,
            std::memory_order_relaxed);
        modeTransitionRequested.store(false, std::memory_order_relaxed);
        underrunFrames.store(0, std::memory_order_relaxed);
        skippedInputFrames.store(0, std::memory_order_relaxed);
        skippedOutputFrames.store(0, std::memory_order_relaxed);
        inputOverrunDetected.store(false, std::memory_order_relaxed);
        workerFailed.store(false, std::memory_order_relaxed);
        lastOutputSamples[0] = 0.0f;
        lastOutputSamples[1] = 0.0f;
        outputFadeStartSamples[0] = 0.0f;
        outputFadeStartSamples[1] = 0.0f;
        outputFadeRemaining = 0;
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
    sampleRate = 0.0f;
    latencySamples.store(0, std::memory_order_relaxed);
    acknowledgedLatencySamples.store(0, std::memory_order_relaxed);
    latestPitchFrequency.store(0.0f, std::memory_order_relaxed);
    latestCorrectedPitchFrequency.store(0.0f, std::memory_order_relaxed);
    pitchUpdateCount.store(0, std::memory_order_relaxed);
    appliedLowLatencyMode.store(false, std::memory_order_relaxed);
    appliedTransposerBypassed.store(false, std::memory_order_relaxed);
    modeTransitionRequested.store(false, std::memory_order_relaxed);
    skippedOutputFrames.store(0, std::memory_order_relaxed);
    lastOutputSamples[0] = 0.0f;
    lastOutputSamples[1] = 0.0f;
    outputFadeStartSamples[0] = 0.0f;
    outputFadeStartSamples[1] = 0.0f;
    outputFadeRemaining = 0;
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
    minimumPitchMidiNote.store(
        settings.minimumPitchMidiNote,
        std::memory_order_relaxed);
    maximumPitchMidiNote.store(
        settings.maximumPitchMidiNote,
        std::memory_order_relaxed);
    lowLatencyMode.store(
        settings.lowLatencyMode,
        std::memory_order_relaxed);
    transposerBypassRequested.store(
        shouldBypassTransposer(settings),
        std::memory_order_relaxed);
    settingsVersion.fetch_add(1, std::memory_order_release);
}

void RealtimePluginDsp::acknowledgeLatencyChange(
    int configuredLatencySamples) noexcept
{
    acknowledgedLatencySamples.store(
        configuredLatencySamples,
        std::memory_order_release);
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

    const bool requestedMode =
        lowLatencyMode.load(std::memory_order_acquire);
    const bool requestedTransposerBypassed =
        transposerBypassRequested.load(std::memory_order_acquire);
    if (requestedMode !=
            appliedLowLatencyMode.load(std::memory_order_acquire) ||
        requestedTransposerBypassed !=
            appliedTransposerBypassed.load(std::memory_order_acquire))
    {
        modeTransitionRequested.store(true, std::memory_order_release);
    }

    if (modeTransitionRequested.load(std::memory_order_acquire))
    {
        float* transitionChannels[2] = {nullptr, nullptr};
        for (unsigned int channel = 0; channel < channelCount; ++channel)
            transitionChannels[channel] = channels[channel];

        outputQueue.read(
            transitionChannels,
            channelCount,
            frameCount);
        for (unsigned int channel = 0; channel < channelCount; ++channel)
        {
            if (channels[channel] != nullptr)
                std::fill_n(channels[channel], frameCount, 0.0f);
            lastOutputSamples[channel] = 0.0f;
        }
        outputFadeRemaining = 0;

        const int currentLatency =
            latencySamples.load(std::memory_order_acquire);
        if (lowLatencyMode.load(std::memory_order_acquire) ==
                appliedLowLatencyMode.load(std::memory_order_acquire) &&
            transposerBypassRequested.load(std::memory_order_acquire) ==
                appliedTransposerBypassed.load(std::memory_order_acquire) &&
            acknowledgedLatencySamples.load(std::memory_order_acquire) ==
                currentLatency)
        {
            remainingInitialSilence =
                static_cast<size_t>(currentLatency);
            modeTransitionRequested.store(false, std::memory_order_release);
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
                lastOutputSamples[channel] = 0.0f;
            }
            outputFadeRemaining = 0;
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
        lastOutputSamples[channel] = 0.0f;
    }
    if (silenceFrames > 0)
        outputFadeRemaining = 0;
    remainingInitialSilence -= silenceFrames;

    if (silenceFrames == frameCount)
        return;

    if (appliedLowLatencyMode.load(std::memory_order_acquire))
    {
        const size_t maximumQueuedOutputFrames =
            static_cast<size_t>(
                latencySamples.load(std::memory_order_acquire)) +
            lowLatencyMaxOutputBacklogFrames;
        const size_t discardedFrames =
            outputQueue.discardOldestUntil(maximumQueuedOutputFrames);
        if (discardedFrames > 0)
        {
            skippedOutputFrames.fetch_add(
                discardedFrames,
                std::memory_order_relaxed);
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                outputFadeStartSamples[channel] =
                    lastOutputSamples[channel];
            }
            outputFadeRemaining = outputDiscontinuityFadeFrames;
        }
    }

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
    for (size_t frame = 0; frame < framesRead; ++frame)
    {
        if (outputFadeRemaining > 0)
        {
            const float blend =
                static_cast<float>(
                    outputDiscontinuityFadeFrames -
                    outputFadeRemaining + 1) /
                static_cast<float>(outputDiscontinuityFadeFrames);
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                if (channels[channel] != nullptr)
                {
                    float& sample =
                        channels[channel][silenceFrames + frame];
                    sample = outputFadeStartSamples[channel] *
                            (1.0f - blend) +
                        sample * blend;
                    lastOutputSamples[channel] = sample;
                }
                else
                {
                    lastOutputSamples[channel] = 0.0f;
                }
            }
            --outputFadeRemaining;
        }
        else
        {
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                lastOutputSamples[channel] =
                    channels[channel] == nullptr
                    ? 0.0f
                    : channels[channel][silenceFrames + frame];
            }
        }
    }
    for (unsigned int channel = 0; channel < channelCount; ++channel)
    {
        if (channels[channel] != nullptr && framesRead < requestedFrames)
        {
            std::fill_n(
                channels[channel] + silenceFrames + framesRead,
                requestedFrames - framesRead,
                0.0f);
        }
        if (framesRead < requestedFrames)
        {
            lastOutputSamples[channel] = 0.0f;
            outputFadeRemaining = 0;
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
    return latencySamples.load(std::memory_order_acquire);
}

float RealtimePluginDsp::getLatestPitchFrequency() const noexcept
{
    return latestPitchFrequency.load(std::memory_order_acquire);
}

float RealtimePluginDsp::getLatestCorrectedPitchFrequency() const noexcept
{
    return latestCorrectedPitchFrequency.load(std::memory_order_acquire);
}

uint64_t RealtimePluginDsp::getPitchUpdateCount() const noexcept
{
    return pitchUpdateCount.load(std::memory_order_acquire);
}

uint64_t RealtimePluginDsp::getUnderrunFrames() const noexcept
{
    return underrunFrames.load(std::memory_order_relaxed);
}

uint64_t RealtimePluginDsp::getSkippedInputFrames() const noexcept
{
    return skippedInputFrames.load(std::memory_order_relaxed);
}

uint64_t RealtimePluginDsp::getSkippedOutputFrames() const noexcept
{
    return skippedOutputFrames.load(std::memory_order_relaxed);
}

size_t RealtimePluginDsp::getQueuedOutputFrames() const noexcept
{
    return outputQueue.availableFrames();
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
        settings.lowLatencyMode =
            lowLatencyMode.load(std::memory_order_relaxed);
        settings.minimumPitchMidiNote =
            minimumPitchMidiNote.load(std::memory_order_relaxed);
        settings.maximumPitchMidiNote =
            maximumPitchMidiNote.load(std::memory_order_relaxed);

        if (settingsVersion.load(std::memory_order_acquire) == initialVersion)
            return settings;
    }
}

bool RealtimePluginDsp::shouldBypassTransposer(
    const RealtimePluginDspSettings& settings) noexcept
{
    return settings.lowLatencyMode &&
        settings.transposeSemitones == 0;
}

size_t RealtimePluginDsp::latencyFramesForMode(
    bool lowLatencyMode,
    bool transposerBypassed) noexcept
{
    if (!lowLatencyMode)
        return qualityLatencyFrames;
    return transposerBypassed
        ? lowLatencyBypassFrames
        : lowLatencyFrames;
}

bool RealtimePluginDsp::configureStreams(
    const RealtimePluginDspSettings& settings)
{
    const bool useLowLatency = settings.lowLatencyMode;
    const size_t frameSize = useLowLatency
        ? lowLatencyCorrectionFrameSize
        : qualityCorrectionFrameSize;
    const size_t hopSize = useLowLatency
        ? lowLatencyCorrectionHopSize
        : qualityCorrectionHopSize;
    const size_t fftOrder = useLowLatency
        ? lowLatencyFftOrder
        : qualityFftOrder;

    const Scale scale(settings.rootNote, settings.scaleType);
    PitchSearchRange pitchRange;
    if (!tryGetPitchSearchRange(
            settings.minimumPitchMidiNote,
            settings.maximumPitchMidiNote,
            pitchRange))
        return false;

    auto configuredCorrector =
        std::make_unique<AutoPitchCorrectorStream>(
            channelCount,
            0,
            sampleRate,
            scale,
            frameSize,
            hopSize,
            pitchRange.minimumFrequency,
            pitchRange.maximumFrequency,
            settings.retuneSpeedPercent / 100.0f,
            true,
            true,
            settings.flexTunePercent / 100.0f,
            settings.naturalVibratoPercent / 100.0f,
            settings.humanizePercent / 100.0f);
    auto configuredTransposer =
        std::make_unique<FullBandPitchShifterStream>(
            channelCount,
            settings.transposeSemitones,
            0,
            fftOrder);

    if (!configuredCorrector->isValid() ||
        !configuredTransposer->isValid())
    {
        return false;
    }

    corrector = std::move(configuredCorrector);
    transposer = std::move(configuredTransposer);
    return true;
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
        float lastInputSamples[2] = {0.0f, 0.0f};
        bool fadeAfterInputDrop = false;

        const auto discardQueuedInput = [this, &inputChannels]
        {
            for (;;)
            {
                const size_t availableFrames = inputQueue.availableFrames();
                if (availableFrames == 0)
                    return;

                const size_t framesRead = inputQueue.read(
                    inputChannels,
                    channelCount,
                    std::min(availableFrames, workerBlockFrames));
                if (framesRead == 0)
                    return;
            }
        };

        while (!stopRequested.load(std::memory_order_acquire))
        {
            if (inputOverrunDetected.load(std::memory_order_acquire))
            {
                failWorker("input queue overflowed");
                return;
            }

            if (modeTransitionRequested.load(std::memory_order_acquire))
            {
                discardQueuedInput();
                while (modeTransitionRequested.load(
                           std::memory_order_acquire) &&
                       !stopRequested.load(std::memory_order_acquire))
                {
                    discardQueuedInput();
                    const RealtimePluginDspSettings requestedSettings =
                        loadParameters();
                    const bool requestedTransposerBypassed =
                        shouldBypassTransposer(requestedSettings);
                    const bool activeLowLatency =
                        appliedLowLatencyMode.load(
                            std::memory_order_acquire);
                    const bool activeTransposerBypassed =
                        appliedTransposerBypassed.load(
                            std::memory_order_acquire);
                    if (requestedSettings.lowLatencyMode != activeLowLatency ||
                        requestedTransposerBypassed !=
                            activeTransposerBypassed)
                    {
                        if (outputQueue.availableFrames() != 0)
                        {
                            std::this_thread::sleep_for(
                                std::chrono::milliseconds(1));
                            continue;
                        }

                        if (!configureStreams(requestedSettings))
                        {
                            failWorker(
                                "DSP mode update could not configure streams");
                            return;
                        }
                        appliedSettings = requestedSettings;
                        haveAppliedSettings = true;
                        latencySamples.store(
                            static_cast<int>(latencyFramesForMode(
                                requestedSettings.lowLatencyMode,
                                requestedTransposerBypassed)),
                            std::memory_order_release);
                        appliedLowLatencyMode.store(
                            requestedSettings.lowLatencyMode,
                            std::memory_order_release);
                        appliedTransposerBypassed.store(
                            requestedTransposerBypassed,
                            std::memory_order_release);
                    }

                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(1));
                }
                continue;
            }

            size_t availableFrames = inputQueue.availableFrames();
            if (appliedLowLatencyMode.load(std::memory_order_acquire) &&
                availableFrames > lowLatencyMaxInputBacklogFrames)
            {
                const size_t framesToDiscard =
                    availableFrames - lowLatencyMaxInputBacklogFrames;
                const size_t discardedFrames =
                    inputQueue.discardOldest(framesToDiscard);
                if (discardedFrames > 0)
                {
                    skippedInputFrames.fetch_add(
                        discardedFrames,
                        std::memory_order_relaxed);
                    fadeAfterInputDrop = true;
                }
                availableFrames = inputQueue.availableFrames();
            }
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

            if (fadeAfterInputDrop)
            {
                const size_t fadeFrames = std::min(
                    inputDiscontinuityFadeFrames,
                    framesRead);
                for (size_t frame = 0; frame < fadeFrames; ++frame)
                {
                    const float blend =
                        static_cast<float>(frame + 1) /
                        static_cast<float>(fadeFrames);
                    for (unsigned int channel = 0;
                         channel < channelCount;
                         ++channel)
                    {
                        const size_t sampleIndex =
                            frame * channelCount + channel;
                        workerInput[sampleIndex] =
                            lastInputSamples[channel] * (1.0f - blend) +
                            workerInput[sampleIndex] * blend;
                    }
                }
                fadeAfterInputDrop = false;
            }
            for (unsigned int channel = 0; channel < channelCount; ++channel)
            {
                lastInputSamples[channel] =
                    workerInput[(framesRead - 1) * channelCount + channel];
            }

            const RealtimePluginDspSettings currentSettings = loadParameters();
            if (!haveAppliedSettings || currentSettings != appliedSettings)
            {
                const Scale scale(
                    currentSettings.rootNote,
                    currentSettings.scaleType);
                PitchSearchRange pitchRange;
                if (!tryGetPitchSearchRange(
                        currentSettings.minimumPitchMidiNote,
                        currentSettings.maximumPitchMidiNote,
                        pitchRange) ||
                    !corrector->setFrequencyRange(
                        pitchRange.minimumFrequency,
                        pitchRange.maximumFrequency) ||
                    !corrector->setParameters(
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
            const size_t analyzedFrameCount = std::min(
                correctionOutput.frameAnalysis.size(),
                correctionOutput.frameDiagnostics.size());
            const float transposeRatio = std::pow(
                2.0f,
                static_cast<float>(currentSettings.transposeSemitones) /
                    12.0f);
            for (size_t frame = 0; frame < analyzedFrameCount; ++frame)
            {
                const auto& diagnostics =
                    correctionOutput.frameDiagnostics[frame];
                const float frequency = diagnostics.voiced &&
                        std::isfinite(diagnostics.trackedFrequency) &&
                        diagnostics.trackedFrequency > 0.0f
                    ? diagnostics.trackedFrequency
                    : 0.0f;
                const float correctedFrequency =
                    frequency > 0.0f &&
                            std::isfinite(diagnostics.pitchRatio) &&
                            diagnostics.pitchRatio > 0.0f
                        ? frequency * diagnostics.pitchRatio * transposeRatio
                        : 0.0f;
                latestPitchFrequency.store(
                    frequency,
                    std::memory_order_relaxed);
                latestCorrectedPitchFrequency.store(
                    std::isfinite(correctedFrequency)
                        ? correctedFrequency
                        : 0.0f,
                    std::memory_order_relaxed);
                pitchUpdateCount.fetch_add(1, std::memory_order_release);
            }
            if (shouldBypassTransposer(currentSettings))
            {
                transposedOutput = correctionOutput.samples;
            }
            else if (!transposer->processBlock(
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
