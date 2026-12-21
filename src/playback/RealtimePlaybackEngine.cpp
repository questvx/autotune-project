#include "RealtimePlaybackEngine.h"

#include "../dsp/pitchCorrection/AutoPitchCorrector.h"
#include "../dsp/pitchShifter/FullBandPitchShifter.h"
#include "../wavReader/WavReader.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <new>
#include <exception>
#include <system_error>
#include <vector>

namespace
{
constexpr size_t inputBlockFrames = 2048;
constexpr size_t prefillFrames = 8192;

class StreamingLinearResampler
{
public:
    StreamingLinearResampler(
        unsigned int configuredChannelCount,
        double configuredStep,
        size_t configuredFinalOutputFrames)
        : channelCount(configuredChannelCount),
          step(configuredStep),
          finalOutputFrames(configuredFinalOutputFrames)
    {
    }

    bool processBlock(
        const std::vector<float>& input,
        bool finalBlock,
        std::vector<float>& output)
    {
        output.clear();
        if ((channelCount != 1 && channelCount != 2) ||
            !std::isfinite(step) ||
            step <= 0.0 ||
            input.size() % channelCount != 0 ||
            input.size() >
                pendingSamples.max_size() - pendingSamples.size())
        {
            return false;
        }

        pendingSamples.insert(
            pendingSamples.end(),
            input.begin(),
            input.end());
        const size_t pendingFrames =
            pendingSamples.size() / channelCount;
        if (pendingFrames >
            std::numeric_limits<size_t>::max() - baseFrame)
        {
            return false;
        }
        const size_t totalFrames = baseFrame + pendingFrames;

        while (true)
        {
            if (finalBlock && emittedFrames >= finalOutputFrames)
                break;

            const long double sourcePosition =
                static_cast<long double>(emittedFrames) *
                static_cast<long double>(step);
            if (sourcePosition >= static_cast<long double>(totalFrames))
                break;

            const long double leftValue = std::floor(sourcePosition);
            if (!finalBlock &&
                leftValue + 1.0L >=
                    static_cast<long double>(totalFrames))
            {
                break;
            }
            if (leftValue >
                static_cast<long double>(
                    std::numeric_limits<size_t>::max() - 1))
            {
                return false;
            }
            const size_t leftFrame =
                static_cast<size_t>(leftValue);
            if (leftFrame < baseFrame)
                return false;
            const size_t rightFrame =
                std::min(leftFrame + 1, totalFrames - 1);
            const size_t leftOffset =
                (leftFrame - baseFrame) * channelCount;
            const size_t rightOffset =
                (rightFrame - baseFrame) * channelCount;
            const float fraction = static_cast<float>(
                sourcePosition - leftValue);
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                const float left = pendingSamples[leftOffset + channel];
                const float right = pendingSamples[rightOffset + channel];
                output.push_back(left + (right - left) * fraction);
            }
            if (emittedFrames == std::numeric_limits<size_t>::max())
                return false;
            ++emittedFrames;
        }

        const long double nextSourcePosition =
            static_cast<long double>(emittedFrames) *
            static_cast<long double>(step);
        const size_t firstNeededFrame =
            nextSourcePosition >= static_cast<long double>(totalFrames)
            ? totalFrames
            : static_cast<size_t>(std::floor(nextSourcePosition));
        if (firstNeededFrame > baseFrame)
        {
            const size_t discardFrames = firstNeededFrame - baseFrame;
            const size_t discardSamples = discardFrames * channelCount;
            pendingSamples.erase(
                pendingSamples.begin(),
                pendingSamples.begin() +
                    static_cast<std::ptrdiff_t>(discardSamples));
            baseFrame = firstNeededFrame;
        }
        return true;
    }

private:
    unsigned int channelCount;
    double step;
    size_t finalOutputFrames;
    size_t emittedFrames = 0;
    size_t baseFrame = 0;
    std::vector<float> pendingSamples;
};
}

RealtimePlaybackEngine::RealtimePlaybackEngine(size_t queueCapacityFrames)
    : outputQueue(queueCapacityFrames)
{
}

RealtimePlaybackEngine::~RealtimePlaybackEngine()
{
    stop();
}

bool RealtimePlaybackEngine::start(
    const std::filesystem::path& inputPath,
    const RealtimePlaybackSettings& initialSettings)
{
    stop();
    if (!outputQueue.isValid())
    {
        setErrorMessage("The playback audio queue has invalid capacity.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        errorOccurred.store(true, std::memory_order_release);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(settingsMutex);
        settings = initialSettings;
    }
    {
        std::lock_guard<std::mutex> lock(errorMutex);
        errorMessage.clear();
    }

    outputQueue.reset();
    stopRequested.store(false, std::memory_order_release);
    outputEnabled.store(false, std::memory_order_seq_cst);
    readyToPlay.store(false, std::memory_order_release);
    workerFinished.store(false, std::memory_order_release);
    errorOccurred.store(false, std::memory_order_release);
    underrunCount.store(0, std::memory_order_relaxed);
    underrunFrames.store(0, std::memory_order_relaxed);
    minimumQueuedFrames.store(
        outputQueue.capacityFrames(),
        std::memory_order_relaxed);
    processingNanoseconds.store(0, std::memory_order_relaxed);
    audioNanoseconds.store(0, std::memory_order_relaxed);
    correctionProcessingNanoseconds.store(0, std::memory_order_relaxed);
    transposeProcessingNanoseconds.store(0, std::memory_order_relaxed);
    resamplingProcessingNanoseconds.store(0, std::memory_order_relaxed);
    maximumBlockLoadMillionths.store(0, std::memory_order_relaxed);

    try
    {
        worker = std::thread(
            [this, inputPath]
            {
                try
                {
                    run(inputPath);
                }
                catch (const std::bad_alloc&)
                {
                    setErrorMessage(
                        "Realtime playback ran out of memory.");
                    workerFinished.store(true, std::memory_order_release);
                    readyToPlay.store(true, std::memory_order_release);
                }
                catch (const std::exception& error)
                {
                    setErrorMessage(
                        std::string("Realtime playback failed: ") +
                        error.what());
                    workerFinished.store(true, std::memory_order_release);
                    readyToPlay.store(true, std::memory_order_release);
                }
            });
    }
    catch (const std::system_error& error)
    {
        setErrorMessage(
            std::string("Could not start the playback worker: ") +
            error.what());
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return false;
    }

    return true;
}

void RealtimePlaybackEngine::setSettings(
    const RealtimePlaybackSettings& updatedSettings)
{
    std::lock_guard<std::mutex> lock(settingsMutex);
    settings = updatedSettings;
}

void RealtimePlaybackEngine::setOutputSampleRate(double sampleRate) noexcept
{
    outputSampleRate.store(
        std::isfinite(sampleRate) && sampleRate > 0.0 ? sampleRate : 0.0,
        std::memory_order_release);
}

void RealtimePlaybackEngine::setOutputEnabled(bool enabled) noexcept
{
    outputEnabled.store(
        enabled && readyToPlay.load(std::memory_order_acquire) &&
            !errorOccurred.load(std::memory_order_acquire),
        std::memory_order_seq_cst);
}

void RealtimePlaybackEngine::stop()
{
    outputEnabled.store(false, std::memory_order_seq_cst);
    stopRequested.store(true, std::memory_order_release);
    while (activeReaders.load(std::memory_order_seq_cst) != 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    if (worker.joinable())
        worker.join();

    stopRequested.store(false, std::memory_order_release);
    readyToPlay.store(false, std::memory_order_release);
    workerFinished.store(false, std::memory_order_release);
    outputQueue.reset();
}

size_t RealtimePlaybackEngine::read(
    float* const* destinationChannels,
    size_t destinationChannelCount,
    size_t frameCapacity) noexcept
{
    activeReaders.fetch_add(1, std::memory_order_seq_cst);
    if (!outputEnabled.load(std::memory_order_seq_cst))
    {
        activeReaders.fetch_sub(1, std::memory_order_seq_cst);
        return 0;
    }

    const size_t queuedBeforeRead = outputQueue.availableFrames();
    size_t minimum = minimumQueuedFrames.load(std::memory_order_relaxed);
    while (queuedBeforeRead < minimum &&
           !minimumQueuedFrames.compare_exchange_weak(
               minimum,
               queuedBeforeRead,
               std::memory_order_relaxed))
    {
    }

    const size_t framesRead = outputQueue.read(
        destinationChannels,
        destinationChannelCount,
        frameCapacity);
    if (framesRead < frameCapacity &&
        !workerFinished.load(std::memory_order_acquire))
    {
        underrunCount.fetch_add(1, std::memory_order_relaxed);
        underrunFrames.fetch_add(
            frameCapacity - framesRead,
            std::memory_order_relaxed);
    }
    activeReaders.fetch_sub(1, std::memory_order_seq_cst);
    return framesRead;
}

bool RealtimePlaybackEngine::isReadyToPlay() const noexcept
{
    return readyToPlay.load(std::memory_order_acquire);
}

bool RealtimePlaybackEngine::isWorkerFinished() const noexcept
{
    return workerFinished.load(std::memory_order_acquire);
}

bool RealtimePlaybackEngine::isDrained() const noexcept
{
    return isWorkerFinished() && outputQueue.availableFrames() == 0;
}

bool RealtimePlaybackEngine::hasError() const noexcept
{
    return errorOccurred.load(std::memory_order_acquire);
}

std::string RealtimePlaybackEngine::getErrorMessage() const
{
    std::lock_guard<std::mutex> lock(errorMutex);
    return errorMessage;
}

size_t RealtimePlaybackEngine::getQueuedFrames() const noexcept
{
    return outputQueue.availableFrames();
}

size_t RealtimePlaybackEngine::getQueueCapacityFrames() const noexcept
{
    return outputQueue.capacityFrames();
}

size_t RealtimePlaybackEngine::getUnderrunCount() const noexcept
{
    return underrunCount.load(std::memory_order_relaxed);
}

size_t RealtimePlaybackEngine::getUnderrunFrames() const noexcept
{
    return underrunFrames.load(std::memory_order_relaxed);
}

size_t RealtimePlaybackEngine::getMinimumQueuedFrames() const noexcept
{
    return minimumQueuedFrames.load(std::memory_order_relaxed);
}

double RealtimePlaybackEngine::getAverageProcessingLoadPercent() const noexcept
{
    const uint64_t processingTime =
        processingNanoseconds.load(std::memory_order_relaxed);
    const uint64_t audioTime =
        audioNanoseconds.load(std::memory_order_relaxed);
    return audioTime > 0
        ? static_cast<double>(processingTime) * 100.0 /
            static_cast<double>(audioTime)
        : 0.0;
}

double RealtimePlaybackEngine::
    getMaximumBlockProcessingLoadPercent() const noexcept
{
    return static_cast<double>(
        maximumBlockLoadMillionths.load(std::memory_order_relaxed)) /
        10000.0;
}

double RealtimePlaybackEngine::getCorrectionProcessingLoadPercent() const noexcept
{
    return getStageProcessingLoadPercent(correctionProcessingNanoseconds);
}

double RealtimePlaybackEngine::getTransposeProcessingLoadPercent() const noexcept
{
    return getStageProcessingLoadPercent(transposeProcessingNanoseconds);
}

double RealtimePlaybackEngine::getResamplingProcessingLoadPercent() const noexcept
{
    return getStageProcessingLoadPercent(resamplingProcessingNanoseconds);
}

bool RealtimePlaybackEngine::isOutputEnabled() const noexcept
{
    return outputEnabled.load(std::memory_order_acquire);
}

void RealtimePlaybackEngine::recordStageTiming(
    std::atomic<uint64_t>& stageNanoseconds,
    std::chrono::steady_clock::duration processingTime) noexcept
{
    const auto processingNs =
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            processingTime).count();
    if (processingNs > 0)
    {
        stageNanoseconds.fetch_add(
            static_cast<uint64_t>(processingNs),
            std::memory_order_relaxed);
    }
}

double RealtimePlaybackEngine::getStageProcessingLoadPercent(
    const std::atomic<uint64_t>& stageNanoseconds) const noexcept
{
    const uint64_t audioTime =
        audioNanoseconds.load(std::memory_order_relaxed);
    return audioTime > 0
        ? static_cast<double>(
              stageNanoseconds.load(std::memory_order_relaxed)) *
              100.0 /
              static_cast<double>(audioTime)
        : 0.0;
}

void RealtimePlaybackEngine::recordBlockTiming(
    std::chrono::steady_clock::duration processingTime,
    size_t sourceFrames,
    double sourceSampleRate) noexcept
{
    const auto processingNs =
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            processingTime).count();
    if (processingNs <= 0 ||
        sourceFrames == 0 ||
        !std::isfinite(sourceSampleRate) ||
        sourceSampleRate <= 0.0)
    {
        return;
    }

    const long double audioNsValue =
        static_cast<long double>(sourceFrames) /
        static_cast<long double>(sourceSampleRate) *
        1000000000.0L;
    if (audioNsValue <= 0.0L ||
        audioNsValue >
            static_cast<long double>(
                std::numeric_limits<uint64_t>::max()))
    {
        return;
    }

    const uint64_t processingNanosecondsForBlock =
        static_cast<uint64_t>(processingNs);
    const uint64_t audioNanosecondsForBlock =
        static_cast<uint64_t>(audioNsValue);
    processingNanoseconds.fetch_add(
        processingNanosecondsForBlock,
        std::memory_order_relaxed);
    audioNanoseconds.fetch_add(
        audioNanosecondsForBlock,
        std::memory_order_relaxed);

    const long double loadMillionths =
        static_cast<long double>(processingNanosecondsForBlock) *
        1000000.0L /
        static_cast<long double>(audioNanosecondsForBlock);
    const uint64_t blockLoad = loadMillionths >=
            static_cast<long double>(
                std::numeric_limits<uint64_t>::max())
        ? std::numeric_limits<uint64_t>::max()
        : static_cast<uint64_t>(loadMillionths);
    uint64_t maximum =
        maximumBlockLoadMillionths.load(std::memory_order_relaxed);
    while (blockLoad > maximum &&
           !maximumBlockLoadMillionths.compare_exchange_weak(
               maximum,
               blockLoad,
               std::memory_order_relaxed))
    {
    }
}

void RealtimePlaybackEngine::run(
    const std::filesystem::path& inputPath)
{
    WavStreamReader reader;
    if (!reader.open(inputPath))
    {
        setErrorMessage("Could not open the selected mono/stereo WAV file.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }

    const unsigned int channelCount = reader.getChannels();
    const float sampleRate =
        static_cast<float>(reader.getSampleRate());
    const size_t totalFrames = reader.getTotalFrames();
    if ((channelCount != 1 && channelCount != 2) ||
        !std::isfinite(sampleRate) ||
        sampleRate <= 0.0f)
    {
        setErrorMessage("The selected WAV has invalid audio format data.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }

    std::vector<float> ioBuffer(inputBlockFrames * channelCount, 0.0f);
    double channelEnergy[2]{0.0, 0.0};
    size_t scannedFrames = 0;
    while (scannedFrames < totalFrames &&
           !stopRequested.load(std::memory_order_acquire))
    {
        const size_t requestedFrames = std::min(
            inputBlockFrames,
            totalFrames - scannedFrames);
        size_t framesRead = 0;
        if (!reader.readFrames(
                ioBuffer.data(),
                requestedFrames,
                framesRead) ||
            framesRead != requestedFrames)
        {
            setErrorMessage("Could not read all frames from the WAV file.");
            workerFinished.store(true, std::memory_order_release);
            readyToPlay.store(true, std::memory_order_release);
            return;
        }

        for (size_t frame = 0; frame < framesRead; ++frame)
        {
            for (unsigned int channel = 0; channel < channelCount; ++channel)
            {
                const double sample =
                    ioBuffer[frame * channelCount + channel];
                if (!std::isfinite(sample))
                {
                    setErrorMessage(
                        "The WAV contains non-finite audio samples.");
                    workerFinished.store(true, std::memory_order_release);
                    readyToPlay.store(true, std::memory_order_release);
                    return;
                }
                channelEnergy[channel] += sample * sample;
            }
        }
        scannedFrames += framesRead;
    }

    if (stopRequested.load(std::memory_order_acquire))
    {
        workerFinished.store(true, std::memory_order_release);
        return;
    }

    if (!reader.seekToStart())
    {
        setErrorMessage("Could not rewind the WAV after format analysis.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }

    const unsigned int referenceChannel =
        channelCount == 2 && channelEnergy[1] > channelEnergy[0]
        ? 1u
        : 0u;
    const double configuredOutputRate =
        outputSampleRate.load(std::memory_order_acquire);
    const double targetSampleRate =
        configuredOutputRate > 0.0
        ? configuredOutputRate
        : static_cast<double>(sampleRate);
    const double resampleStep =
        static_cast<double>(sampleRate) / targetSampleRate;
    if (!std::isfinite(resampleStep) || resampleStep <= 0.0)
    {
        setErrorMessage("The playback output sample rate is invalid.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }
    const long double expectedFramesValue =
        static_cast<long double>(totalFrames) *
        static_cast<long double>(targetSampleRate) /
        static_cast<long double>(sampleRate);
    if (!std::isfinite(expectedFramesValue) ||
        expectedFramesValue >=
        static_cast<long double>(std::numeric_limits<size_t>::max()))
    {
        setErrorMessage(
            "The resampled WAV exceeds the supported frame count.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }
    const long double nearestInteger = std::round(expectedFramesValue);
    const long double roundingTolerance =
        std::numeric_limits<long double>::epsilon() *
        std::max(1.0L, std::abs(expectedFramesValue)) * 8.0L;
    const long double outputFrameCount =
        std::abs(expectedFramesValue - nearestInteger) <=
                roundingTolerance
        ? nearestInteger
        : std::ceil(expectedFramesValue);
    const size_t expectedOutputFrames =
        static_cast<size_t>(outputFrameCount);
    StreamingLinearResampler resampler(
        channelCount,
        resampleStep,
        expectedOutputFrames);
    const size_t requiredPrefillFrames = std::min(
        std::min(prefillFrames, expectedOutputFrames),
        outputQueue.capacityFrames());
    auto resampleSamples = [&resampler](
                               const std::vector<float>& samples,
                               std::vector<float>& resampledSamples)
    {
        return resampler.processBlock(
                   samples,
                   false,
                   resampledSamples);
    };
    auto publishSamples = [this, channelCount, &resampleSamples](
                              const std::vector<float>& samples)
    {
        std::vector<float> resampledSamples;
        return resampleSamples(samples, resampledSamples) &&
            enqueueSamples(resampledSamples, channelCount);
    };

    RealtimePlaybackSettings currentSettings = getSettings();
    const Scale initialScale(
        currentSettings.rootMidi,
        currentSettings.scaleType);
    PitchSearchRange pitchRange;
    if (!tryGetPitchSearchRange(
            currentSettings.minimumPitchMidiNote,
            currentSettings.maximumPitchMidiNote,
            pitchRange))
    {
        setErrorMessage("The selected voice range is invalid.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }
    AutoPitchCorrectorStream corrector(
        channelCount,
        referenceChannel,
        sampleRate,
        initialScale,
        2048,
        512,
        pitchRange.minimumFrequency,
        pitchRange.maximumFrequency,
        currentSettings.retuneSpeed,
        true,
        true,
        currentSettings.flexTune,
        currentSettings.naturalVibrato,
        currentSettings.humanize);
    FullBandPitchShifterStream transposer(
        channelCount,
        currentSettings.transposeSemitones,
        referenceChannel);
    if (!corrector.isValid() || !transposer.isValid())
    {
        setErrorMessage("Could not initialize realtime audio processing.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }

    size_t processedFrames = 0;
    while (processedFrames < totalFrames &&
           !stopRequested.load(std::memory_order_acquire))
    {
        currentSettings = getSettings();
        const Scale scale(
            currentSettings.rootMidi,
            currentSettings.scaleType);
        if (!tryGetPitchSearchRange(
                currentSettings.minimumPitchMidiNote,
                currentSettings.maximumPitchMidiNote,
                pitchRange) ||
            !corrector.setFrequencyRange(
                pitchRange.minimumFrequency,
                pitchRange.maximumFrequency) ||
            !corrector.setParameters(
                scale,
                currentSettings.retuneSpeed,
                currentSettings.flexTune,
                currentSettings.naturalVibrato,
                currentSettings.humanize) ||
            !transposer.setSemitones(
                currentSettings.transposeSemitones))
        {
            setErrorMessage(
                "Realtime settings were outside the supported range.");
            workerFinished.store(true, std::memory_order_release);
            readyToPlay.store(true, std::memory_order_release);
            return;
        }

        const size_t requestedFrames = std::min(
            inputBlockFrames,
            totalFrames - processedFrames);
        const auto blockProcessingStart =
            std::chrono::steady_clock::now();
        size_t framesRead = 0;
        if (!reader.readFrames(
                ioBuffer.data(),
                requestedFrames,
                framesRead) ||
            framesRead != requestedFrames)
        {
            setErrorMessage("Could not read the next WAV audio block.");
            workerFinished.store(true, std::memory_order_release);
            readyToPlay.store(true, std::memory_order_release);
            return;
        }

        const size_t sampleCount = framesRead * channelCount;
        std::vector<float> inputBlock(
            ioBuffer.begin(),
            ioBuffer.begin() +
                static_cast<std::ptrdiff_t>(sampleCount));
        AutoPitchCorrectionResult correctedBlock;
        const auto correctionStart =
            std::chrono::steady_clock::now();
        const bool correctionSucceeded =
            corrector.processBlock(inputBlock, correctedBlock);
        recordStageTiming(
            correctionProcessingNanoseconds,
            std::chrono::steady_clock::now() - correctionStart);
        if (!correctionSucceeded)
        {
            setErrorMessage("Realtime pitch correction failed.");
            workerFinished.store(true, std::memory_order_release);
            readyToPlay.store(true, std::memory_order_release);
            return;
        }

        std::vector<float> transposedBlock;
        std::vector<float> resampledBlock;
        const auto transposeStart =
            std::chrono::steady_clock::now();
        const bool transposeSucceeded = transposer.processBlock(
            correctedBlock.samples,
            transposedBlock);
        recordStageTiming(
            transposeProcessingNanoseconds,
            std::chrono::steady_clock::now() - transposeStart);
        const auto resamplingStart =
            std::chrono::steady_clock::now();
        const bool resamplingSucceeded =
            transposeSucceeded &&
            resampleSamples(transposedBlock, resampledBlock);
        recordStageTiming(
            resamplingProcessingNanoseconds,
            std::chrono::steady_clock::now() - resamplingStart);
        if (!resamplingSucceeded)
        {
            if (!stopRequested.load(std::memory_order_acquire))
            {
                setErrorMessage("Realtime transpose processing failed.");
                workerFinished.store(true, std::memory_order_release);
                readyToPlay.store(true, std::memory_order_release);
            }
            return;
        }

        recordBlockTiming(
            std::chrono::steady_clock::now() - blockProcessingStart,
            framesRead,
            static_cast<double>(sampleRate));
        if (!enqueueSamples(resampledBlock, channelCount))
        {
            if (!stopRequested.load(std::memory_order_acquire))
            {
                setErrorMessage("Could not enqueue the processed audio block.");
                workerFinished.store(true, std::memory_order_release);
                readyToPlay.store(true, std::memory_order_release);
            }
            return;
        }

        processedFrames += framesRead;
        if (outputQueue.availableFrames() >= requiredPrefillFrames)
        {
            readyToPlay.store(true, std::memory_order_release);
        }
    }

    if (stopRequested.load(std::memory_order_acquire))
    {
        workerFinished.store(true, std::memory_order_release);
        return;
    }

    AutoPitchCorrectionResult correctionTail;
    if (!corrector.finish(correctionTail))
    {
        setErrorMessage("Could not finish realtime pitch correction.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }

    std::vector<float> transposedTail;
    if (!transposer.processBlock(
            correctionTail.samples,
            transposedTail) ||
        !publishSamples(transposedTail))
    {
        if (!stopRequested.load(std::memory_order_acquire))
        {
            setErrorMessage("Could not process the final transpose block.");
            workerFinished.store(true, std::memory_order_release);
            readyToPlay.store(true, std::memory_order_release);
        }
        return;
    }

    currentSettings = getSettings();
    if (!transposer.setSemitones(currentSettings.transposeSemitones))
    {
        setErrorMessage("The final transpose setting is invalid.");
        workerFinished.store(true, std::memory_order_release);
        readyToPlay.store(true, std::memory_order_release);
        return;
    }

    std::vector<float> transposeFinal;
    if (!transposer.finish(transposeFinal))
    {
        if (!stopRequested.load(std::memory_order_acquire))
        {
            setErrorMessage("Could not finish realtime transpose.");
            workerFinished.store(true, std::memory_order_release);
            readyToPlay.store(true, std::memory_order_release);
        }
        return;
    }

    std::vector<float> resampledFinal;
    if (!resampler.processBlock(transposeFinal, true, resampledFinal) ||
        !enqueueSamples(resampledFinal, channelCount))
    {
        if (!stopRequested.load(std::memory_order_acquire))
        {
            setErrorMessage("Could not resample the final playback block.");
        }
    }

    workerFinished.store(true, std::memory_order_release);
    readyToPlay.store(true, std::memory_order_release);
}

bool RealtimePlaybackEngine::enqueueSamples(
    const std::vector<float>& interleavedSamples,
    unsigned int channelCount)
{
    if (interleavedSamples.empty())
        return true;
    if ((channelCount != 1 && channelCount != 2) ||
        interleavedSamples.size() % channelCount != 0)
    {
        setErrorMessage(
            "Realtime processing returned an invalid interleaved block.");
        return false;
    }

    const size_t frames = interleavedSamples.size() / channelCount;
    size_t offset = 0;
    while (offset < frames)
    {
        if (stopRequested.load(std::memory_order_acquire))
            return false;

        const size_t written = outputQueue.write(
            interleavedSamples.data() + offset * channelCount,
            frames - offset,
            channelCount);
        offset += written;
        if (written == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));

        if (outputQueue.availableFrames() >=
            std::min(prefillFrames, outputQueue.capacityFrames()))
            readyToPlay.store(true, std::memory_order_release);
    }
    return true;
}

RealtimePlaybackSettings RealtimePlaybackEngine::getSettings() const
{
    std::lock_guard<std::mutex> lock(settingsMutex);
    return settings;
}

void RealtimePlaybackEngine::setErrorMessage(
    const std::string& message)
{
    {
        std::lock_guard<std::mutex> lock(errorMutex);
        errorMessage = message;
    }
    errorOccurred.store(true, std::memory_order_release);
}
