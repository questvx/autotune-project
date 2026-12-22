#include "RealtimePluginDsp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <memory>
#include <utility>

namespace
{
constexpr float limiterKnee = 0.9f;
constexpr float limiterRange = 0.1f;

bool haveSameDspParameters(
    const RealtimePluginDspSettings& left,
    const RealtimePluginDspSettings& right)
{
    return left.rootNote == right.rootNote &&
        left.scaleType == right.scaleType &&
        left.retuneSpeedPercent == right.retuneSpeedPercent &&
        left.flexTunePercent == right.flexTunePercent &&
        left.naturalVibratoPercent == right.naturalVibratoPercent &&
        left.humanizePercent == right.humanizePercent &&
        left.transposeSemitones == right.transposeSemitones &&
        left.minimumPitchMidiNote == right.minimumPitchMidiNote &&
        left.maximumPitchMidiNote == right.maximumPitchMidiNote;
}
}

RealtimePluginDsp::RealtimePluginDsp()
    : inputQueue(queueCapacityFrames),
      qualityOutputQueue(queueCapacityFrames),
      lowLatencyOutputQueue(queueCapacityFrames)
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
        const double rateBasedQualityLatencyFrames = std::ceil(
            configuredSampleRate * 0.128 /
            static_cast<double>(workerBlockFrames)) *
            static_cast<double>(workerBlockFrames);
        const double rateBasedLowLatencyFrames = std::ceil(
            configuredSampleRate * 0.020 /
            static_cast<double>(workerBlockFrames)) *
            static_cast<double>(workerBlockFrames);
        if (!std::isfinite(rateBasedQualityLatencyFrames) ||
            !std::isfinite(rateBasedLowLatencyFrames) ||
            rateBasedQualityLatencyFrames >
                static_cast<double>(queueCapacityFrames / 2) ||
            rateBasedLowLatencyFrames >
                static_cast<double>(queueCapacityFrames / 2))
        {
            release();
            return false;
        }
        const size_t qualityLatencyFrames = std::max(
            minimumQualityLatencyFrames,
            static_cast<size_t>(rateBasedQualityLatencyFrames));
        const size_t lowLatencyFrames = std::max(
            minimumLowLatencyLatencyFrames,
            static_cast<size_t>(rateBasedLowLatencyFrames));
        qualityLatencySamples.store(
            static_cast<int>(qualityLatencyFrames),
            std::memory_order_relaxed);
        lowLatencyLatencySamples.store(
            static_cast<int>(lowLatencyFrames),
            std::memory_order_relaxed);
        delayCapacityFrames =
            std::max(qualityLatencyFrames, lowLatencyFrames) + 1;
        inputScratchFrames = workerBlockFrames;
        inputScratch.resize(inputScratchFrames * channelCount);
        workerInput.reserve(workerBlockFrames * channelCount);
        workerLeft.resize(workerBlockFrames);
        workerRight.resize(workerBlockFrames);
        dryDelay.assign(delayCapacityFrames * channelCount, 0.0f);
        crossfadeFrames = std::max(
            size_t{1},
            static_cast<size_t>(std::llround(
                static_cast<double>(configuredSampleRate) *
                static_cast<double>(crossfadeMilliseconds) / 1000.0)));

        if (!configureEngines(settings, 0))
        {
            release();
            return false;
        }
        lowLatencyAppliedSettings = settings;
        haveLowLatencyAppliedSettings = true;

        inputQueue.reset();
        qualityOutputQueue.reset();
        lowLatencyOutputQueue.reset();
        setParameters(settings);
        inputFrameCursor = 0;
        currentLowLatencyWeight = settings.lowLatencyMode ? 1.0f : 0.0f;
        crossfadeStartWeight = currentLowLatencyWeight;
        crossfadeTargetWeight = currentLowLatencyWeight;
        crossfadePosition = crossfadeFrames;
        activeLowLatencyMode.store(
            settings.lowLatencyMode,
            std::memory_order_relaxed);
        lowLatencyStreamActive = settings.lowLatencyMode;
        latencySamples.store(
            settings.lowLatencyMode
                ? static_cast<int>(lowLatencyFrames)
                : static_cast<int>(qualityLatencyFrames),
            std::memory_order_relaxed);
        latestPitchFrequency.store(0.0f, std::memory_order_relaxed);
        latestCorrectedPitchFrequency.store(0.0f, std::memory_order_relaxed);
        pitchUpdateCount.store(0, std::memory_order_relaxed);
        underrunFrames.store(0, std::memory_order_relaxed);
        skippedInputFrames.store(0, std::memory_order_relaxed);
        skippedOutputFrames.store(0, std::memory_order_relaxed);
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
    workerWake.notify_one();
    if (worker.joinable())
        worker.join();

    prepared = false;
    qualityEngine = {};
    lowLatencyEngine = {};
    lowLatencyAppliedSettings = {};
    haveLowLatencyAppliedSettings = false;
    inputQueue.reset();
    qualityOutputQueue.reset();
    lowLatencyOutputQueue.reset();
    inputScratch.clear();
    workerInput.clear();
    workerLeft.clear();
    workerRight.clear();
    dryDelay.clear();
    inputScratchFrames = 0;
    channelCount = 0;
    sampleRate = 0.0f;
    delayCapacityFrames = 0;
    inputFrameCursor = 0;
    currentLowLatencyWeight = 0.0f;
    crossfadeStartWeight = 0.0f;
    crossfadeTargetWeight = 0.0f;
    crossfadePosition = 0;
    lowLatencyStreamActive = false;
    latencySamples.store(0, std::memory_order_relaxed);
    qualityLatencySamples.store(0, std::memory_order_relaxed);
    lowLatencyLatencySamples.store(0, std::memory_order_relaxed);
    activeLowLatencyMode.store(false, std::memory_order_relaxed);
    latestPitchFrequency.store(0.0f, std::memory_order_relaxed);
    latestCorrectedPitchFrequency.store(0.0f, std::memory_order_relaxed);
    pitchUpdateCount.store(0, std::memory_order_relaxed);
    underrunFrames.store(0, std::memory_order_relaxed);
    skippedInputFrames.store(0, std::memory_order_relaxed);
    skippedOutputFrames.store(0, std::memory_order_relaxed);
    workerFailed.store(false, std::memory_order_relaxed);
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
    settingsVersion.fetch_add(1, std::memory_order_release);
}

void RealtimePluginDsp::acknowledgeLatencyChange(int) noexcept
{
}

void RealtimePluginDsp::setActiveMode(bool useLowLatencyMode) noexcept
{
    activeLowLatencyMode.store(
        useLowLatencyMode,
        std::memory_order_release);
    latencySamples.store(
        useLowLatencyMode
            ? lowLatencyLatencySamples.load(std::memory_order_acquire)
            : qualityLatencySamples.load(std::memory_order_acquire),
        std::memory_order_release);
}

bool RealtimePluginDsp::isLowLatencyModeActive() const noexcept
{
    return activeLowLatencyMode.load(std::memory_order_acquire);
}

int RealtimePluginDsp::getLatencySamplesForMode(
    bool useLowLatencyMode) const noexcept
{
    return useLowLatencyMode
        ? lowLatencyLatencySamples.load(std::memory_order_acquire)
        : qualityLatencySamples.load(std::memory_order_acquire);
}

void RealtimePluginDsp::processBlock(
    float* const* channels,
    unsigned int outputChannelCount,
    size_t frameCount) noexcept
{
    if (channels == nullptr ||
        !prepared ||
        outputChannelCount != channelCount)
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

    const uint64_t firstInputFrame = inputFrameCursor;
    const bool usingLowLatencyMode =
        activeLowLatencyMode.load(std::memory_order_acquire);
    if (usingLowLatencyMode && !lowLatencyStreamActive)
    {
        lowLatencyEngine.corrector->reset();
        lowLatencyEngine.correctionOutput.samples.clear();
        lowLatencyEngine.correctionOutput.frameAnalysis.clear();
        lowLatencyEngine.correctionOutput.frameDiagnostics.clear();
        lowLatencyEngine.output.clear();
        lowLatencyEngine.outputBaseFrame = firstInputFrame;
        lowLatencyEngine.outputFrames = 0;
        lowLatencyOutputQueue.reset();
        lowLatencyStreamActive = true;
    }
    else if (!usingLowLatencyMode)
    {
        lowLatencyStreamActive = false;
    }

    size_t frameOffset = 0;
    while (frameOffset < frameCount)
    {
        const size_t framesToWrite = std::min(
            inputScratchFrames,
            frameCount - frameOffset);
        for (size_t frame = 0; frame < framesToWrite; ++frame)
        {
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                const float* source = channels[channel];
                inputScratch[frame * channelCount + channel] =
                    source == nullptr
                    ? 0.0f
                    : source[frameOffset + frame];
            }
        }

        const size_t framesWritten = inputQueue.writeSequenced(
            inputScratch.data(),
            framesToWrite,
            channelCount,
            firstInputFrame + frameOffset);
        if (framesWritten < framesToWrite)
        {
            skippedInputFrames.fetch_add(
                framesToWrite - framesWritten,
                std::memory_order_relaxed);
        }
        if (usingLowLatencyMode)
        {
            const RealtimePluginDspSettings currentSettings =
                loadParameters();
            if (!haveLowLatencyAppliedSettings ||
                !haveSameDspParameters(
                    currentSettings,
                    lowLatencyAppliedSettings))
            {
                if (!applyParameters(lowLatencyEngine, currentSettings))
                {
                    failWorker(
                        "Low Latency DSP parameter update was rejected");
                    return;
                }
                lowLatencyAppliedSettings = currentSettings;
                haveLowLatencyAppliedSettings = true;
            }
            if (!processEngine(
                    lowLatencyEngine,
                    currentSettings,
                    inputScratch))
            {
                failWorker(
                    "synchronous Low Latency pitch-processing failed");
                return;
            }
            enqueueOutput(lowLatencyEngine, lowLatencyEngine.output);
        }

        frameOffset += framesToWrite;
    }
    inputFrameCursor += frameCount;
    workerWake.notify_one();

    const float requestedWeight =
        usingLowLatencyMode ? 1.0f : 0.0f;
    const size_t activeLatency = static_cast<size_t>(
        getLatencySamplesForMode(usingLowLatencyMode));
    if (requestedWeight != crossfadeTargetWeight)
    {
        crossfadeStartWeight = currentLowLatencyWeight;
        crossfadeTargetWeight = requestedWeight;
        crossfadePosition = 0;
    }

    float* qualityOutput[2] = {nullptr, nullptr};
    float* lowLatencyOutput[2] = {nullptr, nullptr};
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const uint64_t inputFrame = firstInputFrame + frame;
        const size_t writeSlot =
            static_cast<size_t>(inputFrame % delayCapacityFrames);
        for (unsigned int channel = 0; channel < channelCount; ++channel)
        {
            dryDelay[writeSlot * channelCount + channel] =
                channels[channel] == nullptr
                ? 0.0f
                : channels[channel][frame];
        }

        float qualitySample[2] = {0.0f, 0.0f};
        float lowLatencySample[2] = {0.0f, 0.0f};
        bool qualityReady = false;
        bool lowLatencyReady = false;
        uint64_t sourceFrame = 0;
        if (inputFrame >= activeLatency)
        {
            sourceFrame = inputFrame - activeLatency;
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                qualityOutput[channel] = &qualitySample[channel];
                lowLatencyOutput[channel] = &lowLatencySample[channel];
            }
            size_t skippedQualityFrames = 0;
            size_t skippedLowLatencyFrames = 0;
            qualityReady = qualityOutputQueue.readSequenced(
                sourceFrame,
                qualityOutput,
                channelCount,
                1,
                &skippedQualityFrames) == 1;
            lowLatencyReady = lowLatencyOutputQueue.readSequenced(
                sourceFrame,
                lowLatencyOutput,
                channelCount,
                1,
                &skippedLowLatencyFrames) == 1;
            if (skippedQualityFrames + skippedLowLatencyFrames > 0)
            {
                skippedOutputFrames.fetch_add(
                    skippedQualityFrames + skippedLowLatencyFrames,
                    std::memory_order_relaxed);
            }
        }

        float drySample[2] = {0.0f, 0.0f};
        if (inputFrame >= activeLatency)
        {
            const size_t readSlot =
                static_cast<size_t>(sourceFrame % delayCapacityFrames);
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                drySample[channel] =
                    dryDelay[readSlot * channelCount + channel];
            }
        }

        if (inputFrame >= activeLatency)
        {
            const bool activeReady =
                requestedWeight >= 0.5f ? lowLatencyReady : qualityReady;
            if (!activeReady)
                underrunFrames.fetch_add(1, std::memory_order_relaxed);
        }

        if (crossfadePosition < crossfadeFrames)
        {
            const float progress = static_cast<float>(
                crossfadePosition + 1) /
                static_cast<float>(crossfadeFrames);
            currentLowLatencyWeight =
                crossfadeStartWeight +
                (crossfadeTargetWeight - crossfadeStartWeight) * progress;
            ++crossfadePosition;
            if (crossfadePosition == crossfadeFrames)
                currentLowLatencyWeight = crossfadeTargetWeight;
        }

        for (unsigned int channel = 0; channel < channelCount; ++channel)
        {
            const float quality = qualityReady
                ? qualitySample[channel]
                : drySample[channel];
            const float lowLatency = lowLatencyReady
                ? lowLatencySample[channel]
                : drySample[channel];
            const float weight = currentLowLatencyWeight;
            const float output =
                quality * (1.0f - weight) + lowLatency * weight;
            if (channels[channel] != nullptr)
                channels[channel][frame] = limitOutput(output);
        }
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
    return qualityOutputQueue.availableFrames() +
        lowLatencyOutputQueue.availableFrames();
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

bool RealtimePluginDsp::configureEngines(
    const RealtimePluginDspSettings& settings,
    uint64_t sourceFrameBase)
{
    Engine configuredQuality;
    Engine configuredLowLatency;
    if (!configureEngine(
            configuredQuality,
            settings,
            false,
            sourceFrameBase) ||
        !configureEngine(
            configuredLowLatency,
            settings,
            true,
            sourceFrameBase))
    {
        return false;
    }

    qualityEngine = std::move(configuredQuality);
    lowLatencyEngine = std::move(configuredLowLatency);
    return true;
}

bool RealtimePluginDsp::configureEngine(
    Engine& engine,
    const RealtimePluginDspSettings& settings,
    bool useLowLatency,
    uint64_t sourceFrameBase)
{
    const size_t frameSize = useLowLatency
        ? lowLatencyCorrectionFrameSize
        : qualityCorrectionFrameSize;
    const size_t hopSize = useLowLatency
        ? lowLatencyCorrectionHopSize
        : qualityCorrectionHopSize;
    const Scale scale(settings.rootNote, settings.scaleType);
    PitchSearchRange pitchRange;
    if (!tryGetPitchSearchRange(
            settings.minimumPitchMidiNote,
            settings.maximumPitchMidiNote,
            pitchRange))
    {
        return false;
    }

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
            !useLowLatency,
            true,
            settings.flexTunePercent / 100.0f,
            settings.naturalVibratoPercent / 100.0f,
            settings.humanizePercent / 100.0f,
            useLowLatency ? settings.transposeSemitones : 0,
            !useLowLatency,
            useLowLatency ? 2 : 1);
    std::unique_ptr<FullBandPitchShifterStream> configuredTransposer;
    if (!useLowLatency)
    {
        configuredTransposer =
            std::make_unique<FullBandPitchShifterStream>(
                channelCount,
                settings.transposeSemitones,
                0,
                qualityFftOrder);
    }

    if (!configuredCorrector->isValid() ||
        (!useLowLatency &&
         (configuredTransposer == nullptr ||
          !configuredTransposer->isValid())))
    {
        return false;
    }

    engine.output.reserve(workerBlockFrames * channelCount);
    if (useLowLatency &&
        !configuredCorrector->prepareRealtime(
            workerBlockFrames,
            engine.correctionOutput))
    {
        return false;
    }

    engine.lowLatency = useLowLatency;
    engine.corrector = std::move(configuredCorrector);
    engine.transposer = std::move(configuredTransposer);
    engine.outputBaseFrame = sourceFrameBase;
    engine.outputFrames = 0;
    return true;
}

bool RealtimePluginDsp::applyParameters(
    Engine& engine,
    const RealtimePluginDspSettings& settings)
{
    PitchSearchRange pitchRange;
    const Scale scale(settings.rootNote, settings.scaleType);
    if (!tryGetPitchSearchRange(
            settings.minimumPitchMidiNote,
            settings.maximumPitchMidiNote,
            pitchRange) ||
        !engine.corrector->setFrequencyRange(
            pitchRange.minimumFrequency,
            pitchRange.maximumFrequency) ||
        !engine.corrector->setParameters(
            scale,
            settings.retuneSpeedPercent / 100.0f,
            settings.flexTunePercent / 100.0f,
            settings.naturalVibratoPercent / 100.0f,
            settings.humanizePercent / 100.0f))
    {
        return false;
    }

    if (engine.lowLatency)
        return engine.corrector->setTransposeSemitones(
            settings.transposeSemitones);
    return engine.transposer != nullptr &&
        engine.transposer->setSemitones(settings.transposeSemitones);
}

bool RealtimePluginDsp::processEngine(
    Engine& engine,
    const RealtimePluginDspSettings& settings,
    const std::vector<float>& input)
{
    if (!engine.corrector->processBlock(
            input,
            engine.correctionOutput))
    {
        return false;
    }

    const size_t analyzedFrameCount = std::min(
        engine.correctionOutput.frameAnalysis.size(),
        engine.correctionOutput.frameDiagnostics.size());
    if (engine.lowLatency ==
        activeLowLatencyMode.load(std::memory_order_acquire))
    {
        const float transposeRatio = std::pow(
            2.0f,
            static_cast<float>(settings.transposeSemitones) / 12.0f);
        for (size_t frame = 0; frame < analyzedFrameCount; ++frame)
        {
            const auto& diagnostics =
                engine.correctionOutput.frameDiagnostics[frame];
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
    }

    if (engine.lowLatency)
    {
        engine.output = engine.correctionOutput.samples;
        return true;
    }

    return engine.transposer->processBlock(
        engine.correctionOutput.samples,
        engine.output);
}

void RealtimePluginDsp::runWorker() noexcept
{
    try
    {
        float* inputChannels[2] = {
            workerLeft.data(),
            workerRight.data()};
        uint64_t expectedInputFrame = 0;
        RealtimePluginDspSettings appliedSettings;
        bool haveAppliedSettings = false;

        while (!stopRequested.load(std::memory_order_acquire))
        {
            if (inputQueue.availableFrames() == 0)
            {
                std::unique_lock<std::mutex> lock(workerWakeMutex);
                workerWake.wait_for(
                    lock,
                    std::chrono::milliseconds(10),
                    [this]
                    {
                        return stopRequested.load(
                                   std::memory_order_acquire) ||
                            inputQueue.availableFrames() > 0;
                    });
                continue;
            }

            uint64_t nextInputFrame = expectedInputFrame;
            if (inputQueue.peekSequence(nextInputFrame) &&
                nextInputFrame > expectedInputFrame)
            {
                const auto currentSettings = loadParameters();
                Engine recoveredQuality;
                if (!configureEngine(
                        recoveredQuality,
                        currentSettings,
                        false,
                        nextInputFrame))
                {
                    failWorker(
                        "DSP streams could not recover after an input gap");
                    return;
                }
                qualityEngine = std::move(recoveredQuality);
                expectedInputFrame = nextInputFrame;
                appliedSettings = currentSettings;
                haveAppliedSettings = true;
            }

            size_t discardedInputFrames = 0;
            const size_t framesRead = inputQueue.readSequenced(
                expectedInputFrame,
                inputChannels,
                channelCount,
                workerBlockFrames,
                &discardedInputFrames);
            if (discardedInputFrames > 0)
            {
                skippedInputFrames.fetch_add(
                    discardedInputFrames,
                    std::memory_order_relaxed);
            }
            if (framesRead == 0)
                continue;

            workerInput.resize(framesRead * channelCount);
            for (size_t frame = 0; frame < framesRead; ++frame)
            {
                for (unsigned int channel = 0;
                     channel < channelCount;
                     ++channel)
                {
                    workerInput[frame * channelCount + channel] =
                        inputChannels[channel][frame];
                }
            }

            const RealtimePluginDspSettings currentSettings =
                loadParameters();
            if (!haveAppliedSettings ||
                !haveSameDspParameters(currentSettings, appliedSettings))
            {
                if (!applyParameters(qualityEngine, currentSettings))
                {
                    failWorker("DSP parameter update was rejected");
                    return;
                }
                appliedSettings = currentSettings;
                haveAppliedSettings = true;
            }

            if (!processEngine(
                    qualityEngine,
                    currentSettings,
                    workerInput))
            {
                failWorker("quality pitch-processing stream failed");
                return;
            }
            enqueueOutput(qualityEngine, qualityEngine.output);

            expectedInputFrame += framesRead;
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
            "AutoTune VST DSP worker failed; using delayed dry audio: %s\n",
            message);
    }
}

void RealtimePluginDsp::enqueueOutput(
    Engine& engine,
    std::vector<float>& interleavedSamples) noexcept
{
    if (interleavedSamples.size() % channelCount != 0)
    {
        failWorker("DSP returned an invalid output frame count");
        return;
    }

    for (float& sample : interleavedSamples)
        sample = limitOutput(sample);

    const size_t totalFrames =
        interleavedSamples.size() / channelCount;
    if (engine.outputBaseFrame >
        std::numeric_limits<uint64_t>::max() - engine.outputFrames)
    {
        failWorker("DSP output sample sequence overflowed");
        return;
    }
    const uint64_t firstSequence =
        engine.outputBaseFrame + engine.outputFrames;
    BoundedAudioFrameQueue& queue = engine.lowLatency
        ? lowLatencyOutputQueue
        : qualityOutputQueue;
    const size_t framesWritten = queue.writeSequenced(
        interleavedSamples.data(),
        totalFrames,
        channelCount,
        firstSequence);
    if (framesWritten < totalFrames)
    {
        skippedOutputFrames.fetch_add(
            totalFrames - framesWritten,
            std::memory_order_relaxed);
    }
    engine.outputFrames += totalFrames;
}

float RealtimePluginDsp::limitOutput(float sample) noexcept
{
    if (!std::isfinite(sample))
        return 0.0f;

    const float magnitude = std::abs(sample);
    if (magnitude <= limiterKnee)
        return sample;

    const float limitedMagnitude = limiterKnee + limiterRange *
        std::tanh((magnitude - limiterKnee) / limiterRange);
    return std::copysign(limitedMagnitude, sample);
}
