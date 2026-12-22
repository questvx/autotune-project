#include "AutoPitchCorrector.h"

#include "../frameGenerator/FrameGenerator.h"
#include "../pitchAnalysis/pitchAnalyzer/PitchAnalyzer.h"
#include "../pitchShifter/PitchMarks.h"
#include "../pitchShifter/PSOLAGrain.h"
#include "../pitchShifter/PSOLAProcessor.h"
#include "PitchCorrection.h"
#include "PitchFrameStabilizer.h"
#include "../retuneSpeed/RetuneSpeed.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace
{
constexpr float minimumEffectiveCorrectionCents = 5.0f;
constexpr float humanizeStartSeconds = 0.25f;
constexpr float humanizeFullEffectSeconds = 1.0f;
constexpr float maximumHumanizeSpeedReduction = 0.95f;
constexpr float minimumPhaseAlignmentCorrelation = 0.85f;

float getHumanizeProgress(
    size_t noteFrameCount,
    size_t hopSize,
    float sampleRate)
{
    const float noteDurationSeconds =
        static_cast<float>(noteFrameCount) *
        static_cast<float>(hopSize) / sampleRate;
    const float linearProgress = std::max(
        0.0f,
        std::min(
            1.0f,
            (noteDurationSeconds - humanizeStartSeconds) /
                (humanizeFullEffectSeconds - humanizeStartSeconds)));
    return linearProgress * linearProgress *
        (3.0f - 2.0f * linearProgress);
}

float applyFlexTune(
    float correctionCents,
    float flexTune,
    int targetMidi,
    bool inputPitchAboveTarget,
    const Scale& scale)
{
    if (flexTune <= 0.0f)
        return correctionCents;

    if (flexTune >= 1.0f)
        return 0.0f;

    const int direction = inputPitchAboveTarget ? 1 : -1;
    int adjacentMidi = targetMidi + direction;
    while (std::abs(adjacentMidi - targetMidi) < 12 &&
           !scale.isNoteAllowed(adjacentMidi))
    {
        adjacentMidi += direction;
    }

    if (!scale.isNoteAllowed(adjacentMidi))
        return correctionCents;

    const float correctionBoundaryCents =
        static_cast<float>(std::abs(adjacentMidi - targetMidi)) * 50.0f;
    const float deadZoneCents = correctionBoundaryCents * flexTune;
    const float correctionMagnitude = std::abs(correctionCents);

    if (correctionMagnitude <= deadZoneCents)
        return 0.0f;

    if (correctionMagnitude >= correctionBoundaryCents)
        return correctionCents;

    const float transitionPosition =
        (correctionMagnitude - deadZoneCents) /
        (correctionBoundaryCents - deadZoneCents);
    const float correctionWeight =
        transitionPosition * transitionPosition *
        (3.0f - 2.0f * transitionPosition);
    return correctionCents * correctionWeight;
}

struct PhaseAlignmentResult
{
    int shiftSamples = 0;
    int searchLimitSamples = 0;
    float correlation = 0.0f;
    bool valid = false;
};

float phaseCorrelationAtShift(
    const std::vector<float>& frame,
    const std::vector<float>& accumulatedSamples,
    const std::vector<float>& windowSum,
    size_t accumulatedBaseFrame,
    size_t frameStart,
    int maxShift,
    int shift)
{
    double crossProduct = 0.0;
    double frameEnergy = 0.0;
    double accumulatedEnergy = 0.0;

    for (size_t i = static_cast<size_t>(maxShift);
         i + static_cast<size_t>(maxShift) < frame.size();
         ++i)
    {
        const size_t outputIndex = frameStart + i;
        if (outputIndex < accumulatedBaseFrame)
            continue;
        const size_t localOutputIndex =
            outputIndex - accumulatedBaseFrame;
        if (localOutputIndex >= accumulatedSamples.size() ||
            localOutputIndex >= windowSum.size() ||
            windowSum[localOutputIndex] <=
                std::numeric_limits<float>::epsilon())
        {
            continue;
        }

        const size_t frameIndex = static_cast<size_t>(
            (static_cast<long long>(i) + shift +
             static_cast<long long>(frame.size())) %
            static_cast<long long>(frame.size()));
        const double frameSample = frame[frameIndex];
        const double accumulatedSample =
            accumulatedSamples[localOutputIndex] /
            windowSum[localOutputIndex];
        crossProduct += frameSample * accumulatedSample;
        frameEnergy += frameSample * frameSample;
        accumulatedEnergy += accumulatedSample * accumulatedSample;
    }

    if (frameEnergy == 0.0 || accumulatedEnergy == 0.0)
        return -std::numeric_limits<float>::infinity();

    return static_cast<float>(
        crossProduct / std::sqrt(frameEnergy * accumulatedEnergy));
}

PhaseAlignmentResult findPhaseAlignment(
    const std::vector<float>& frame,
    const std::vector<float>& accumulatedSamples,
    const std::vector<float>& windowSum,
    size_t accumulatedBaseFrame,
    size_t frameStart,
    float targetFrequency,
    float sampleRate)
{
    if (frame.empty() ||
        !std::isfinite(targetFrequency) ||
        targetFrequency <= 0.0f)
    {
        return {};
    }

    const int maxShift = std::min(
        static_cast<int>(frame.size() / 4),
        static_cast<int>(std::round(
            sampleRate / targetFrequency * 0.5f)));
    if (maxShift == 0)
        return {};

    PhaseAlignmentResult result;
    result.searchLimitSamples = maxShift;
    const float unshiftedCorrelation = phaseCorrelationAtShift(
        frame,
        accumulatedSamples,
        windowSum,
        accumulatedBaseFrame,
        frameStart,
        maxShift,
        0);
    if (std::isfinite(unshiftedCorrelation) &&
        unshiftedCorrelation >= minimumPhaseAlignmentCorrelation)
    {
        result.correlation = unshiftedCorrelation;
        result.valid = true;
        return result;
    }

    int bestShift = 0;
    double bestCorrelation = -std::numeric_limits<double>::infinity();
    for (int shift = -maxShift; shift <= maxShift; ++shift)
    {
        const float correlation = phaseCorrelationAtShift(
            frame,
            accumulatedSamples,
            windowSum,
            accumulatedBaseFrame,
            frameStart,
            maxShift,
            shift);
        if (!std::isfinite(correlation))
            continue;

        if (correlation > bestCorrelation)
        {
            bestCorrelation = correlation;
            bestShift = shift;
        }
    }

    if (std::isfinite(bestCorrelation) &&
        bestCorrelation >= minimumPhaseAlignmentCorrelation)
    {
        result.shiftSamples = bestShift;
        result.correlation = static_cast<float>(bestCorrelation);
        result.valid = true;
    }

    return result;
}

std::vector<float> renderChannelWithSharedDiagnostics(
    const std::vector<float>& samples,
    const std::vector<float>& referenceSamples,
    float sampleRate,
    size_t frameSize,
    size_t hopSize,
    const std::vector<PitchCorrectionFrameDiagnostics>& diagnostics)
{
    if (samples.empty() ||
        samples.size() != referenceSamples.size())
    {
        return {};
    }

    FrameGenerator frameGenerator;
    const std::vector<AudioFrame> frames =
        frameGenerator.generateFrames(samples, frameSize, hopSize);
    const std::vector<AudioFrame> referenceFrames =
        frameGenerator.generateFrames(
            referenceSamples,
            frameSize,
            hopSize);
    if (frames.empty() ||
        frames.size() != referenceFrames.size() ||
        frames.size() != diagnostics.size())
    {
        return {};
    }

    std::vector<float> output(samples.size(), 0.0f);
    std::vector<float> windowSum(samples.size(), 0.0f);
    for (size_t frameIndex = 0; frameIndex < frames.size(); ++frameIndex)
    {
        const AudioFrame& frame = frames[frameIndex];
        const AudioFrame& referenceFrame = referenceFrames[frameIndex];
        const PitchCorrectionFrameDiagnostics& frameDiagnostics =
            diagnostics[frameIndex];
        std::vector<float> correctedFrame = frame.frameSamples;

        if (frameDiagnostics.pitchShiftApplied)
        {
            const float trackedFrequency =
                frameDiagnostics.trackedFrequency;
            const float periodValue = sampleRate / trackedFrequency;
            if (!std::isfinite(periodValue) ||
                periodValue < 1.0f ||
                periodValue > static_cast<float>(
                    std::numeric_limits<int>::max()) ||
                !std::isfinite(frameDiagnostics.pitchRatio) ||
                frameDiagnostics.pitchRatio <= 0.0f)
            {
                return {};
            }

            const int period = static_cast<int>(std::round(periodValue));
            const std::vector<int> pitchMarks = PitchMarks::detect(
                referenceFrame.frameSamples,
                trackedFrequency,
                sampleRate);
            correctedFrame = PSOLAProcessor::process(
                frame.frameSamples,
                pitchMarks,
                frameDiagnostics.pitchRatio,
                period);
            if (correctedFrame.size() != frameSize)
                return {};
        }

        const long long frameLength =
            static_cast<long long>(frameSize);
        const long long shift =
            frameDiagnostics.pitchShiftApplied
            ? frameDiagnostics.phaseShiftSamples
            : 0;
        const size_t frameStart = frameIndex * hopSize;
        for (size_t i = 0; i < frameSize; ++i)
        {
            const size_t outputIndex = frameStart + i;
            if (outputIndex >= samples.size())
                break;

            const size_t shiftedIndex = static_cast<size_t>(
                (static_cast<long long>(i) + shift + frameLength) %
                frameLength);
            const float window = PSOLAGrain::hannWindow(i, frameSize);
            output[outputIndex] += correctedFrame[shiftedIndex] * window;
            windowSum[outputIndex] += window;
        }
    }

    for (size_t i = 0; i < output.size(); ++i)
    {
        if (windowSum[i] <= std::numeric_limits<float>::epsilon())
            return {};
        output[i] /= windowSum[i];
    }

    return output;
}
}

struct AutoPitchCorrectorStream::Impl
{
    struct PendingFrame
    {
        size_t start = 0;
        std::vector<std::vector<float>> channels;
        PitchAnalysisResult analysis;
        TrackedPitchFrame rawTrack;
    };

    Impl(
        unsigned int configuredChannelCount,
        unsigned int configuredReferenceChannel,
        float configuredSampleRate,
        const Scale& configuredScale,
        size_t configuredFrameSize,
        size_t configuredHopSize,
        float configuredMinFrequency,
        float configuredMaxFrequency,
        float configuredRetuneSpeed,
        bool configuredPhaseAlignmentEnabled,
        bool configuredPhaseContinuityEnabled,
        float configuredFlexTune,
        float configuredNaturalVibrato,
        float configuredHumanize,
        int configuredTransposeSemitones,
        bool configuredFrameLookaheadStabilization,
        size_t configuredPitchDetectionSampleStride)
        : channelCount(configuredChannelCount),
          referenceChannel(configuredReferenceChannel),
          sampleRate(configuredSampleRate),
          scale(configuredScale),
          frameSize(configuredFrameSize),
          hopSize(configuredHopSize),
          minFrequency(configuredMinFrequency),
          maxFrequency(configuredMaxFrequency),
          retuneSpeed(configuredRetuneSpeed),
          phaseAlignmentEnabled(configuredPhaseAlignmentEnabled),
          phaseContinuityEnabled(configuredPhaseContinuityEnabled),
          flexTune(configuredFlexTune),
          naturalVibrato(configuredNaturalVibrato),
          humanize(configuredHumanize),
          transposeSemitones(configuredTransposeSemitones),
          frameLookaheadStabilization(
              configuredFrameLookaheadStabilization),
          pitchDetectionSampleStride(
              configuredPitchDetectionSampleStride),
          correctionSmoother(configuredRetuneSpeed)
    {
        valid =
            (channelCount == 1 || channelCount == 2) &&
            referenceChannel < channelCount &&
            std::isfinite(sampleRate) &&
            sampleRate > 0.0f &&
            frameSize > 0 &&
            frameSize <= static_cast<size_t>(
                std::numeric_limits<int>::max()) &&
            hopSize > 0 &&
            hopSize <= frameSize &&
            std::isfinite(minFrequency) &&
            minFrequency > 0.0f &&
            std::isfinite(maxFrequency) &&
            maxFrequency > minFrequency &&
            std::isfinite(retuneSpeed) &&
            retuneSpeed > 0.0f &&
            retuneSpeed <= 1.0f &&
            std::isfinite(flexTune) &&
            flexTune >= 0.0f &&
            flexTune <= 1.0f &&
            std::isfinite(naturalVibrato) &&
            naturalVibrato >= 0.0f &&
            naturalVibrato <= 1.0f &&
            std::isfinite(humanize) &&
            humanize >= 0.0f &&
            humanize <= 1.0f &&
            pitchDetectionSampleStride > 0 &&
            transposeSemitones >= -12 &&
            transposeSemitones <= 12;
        if (valid)
        {
            vibratoBaselineAlpha = 1.0f - std::exp(
                -2.0f * static_cast<float>(std::acos(-1.0)) * 2.0f *
                static_cast<float>(hopSize) / sampleRate);
        }
    }

    bool processBlock(
        const std::vector<float>& interleavedInput,
        AutoPitchCorrectionResult& output)
    {
        clearOutput(output);
        if (!valid || finished || failed ||
            interleavedInput.size() % channelCount != 0 ||
            interleavedInput.size() >
                inputSamples.max_size() - inputSamples.size() ||
            (realtimePrepared &&
             interleavedInput.size() >
                 maximumRealtimeInputFrames * channelCount))
        {
            return false;
        }

        for (const float sample : interleavedInput)
        {
            if (!std::isfinite(sample))
                return false;
        }

        inputSamples.insert(
            inputSamples.end(),
            interleavedInput.begin(),
            interleavedInput.end());
        receivedFrames += interleavedInput.size() / channelCount;

        while (nextFrameStart <= receivedFrames &&
               frameSize <= receivedFrames - nextFrameStart)
        {
            bool rendered = false;
            if (frameLookaheadStabilization)
            {
                PendingFrame frame = makeFrame(nextFrameStart);
                rendered = acceptFrame(std::move(frame), output);
            }
            else
            {
                if (!makeFrameInto(nextFrameStart, realtimeFrameScratch))
                {
                    failed = true;
                    return false;
                }
                const TrackedPitchFrame tracked =
                    stabilizer.process(realtimeFrameScratch.rawTrack);
                rendered = renderFrame(
                    realtimeFrameScratch,
                    tracked,
                    output);
            }
            if (!rendered)
            {
                failed = true;
                return false;
            }

            if (nextFrameStart >
                std::numeric_limits<size_t>::max() - hopSize)
            {
                failed = true;
                return false;
            }
            nextFrameStart += hopSize;
        }

        discardConsumedInput();
        return true;
    }

    bool setTransposeSemitones(int updatedTransposeSemitones)
    {
        if (!valid || finished || failed ||
            updatedTransposeSemitones < -12 ||
            updatedTransposeSemitones > 12)
        {
            return false;
        }

        transposeSemitones = updatedTransposeSemitones;
        return true;
    }

    bool setParameters(
        const Scale& updatedScale,
        float updatedRetuneSpeed,
        float updatedFlexTune,
        float updatedNaturalVibrato,
        float updatedHumanize)
    {
        if (!valid || finished || failed ||
            !std::isfinite(updatedRetuneSpeed) ||
            updatedRetuneSpeed <= 0.0f ||
            updatedRetuneSpeed > 1.0f ||
            !std::isfinite(updatedFlexTune) ||
            updatedFlexTune < 0.0f ||
            updatedFlexTune > 1.0f ||
            !std::isfinite(updatedNaturalVibrato) ||
            updatedNaturalVibrato < 0.0f ||
            updatedNaturalVibrato > 1.0f ||
            !std::isfinite(updatedHumanize) ||
            updatedHumanize < 0.0f ||
            updatedHumanize > 1.0f)
        {
            return false;
        }

        scale = updatedScale;
        retuneSpeed = updatedRetuneSpeed;
        flexTune = updatedFlexTune;
        naturalVibrato = updatedNaturalVibrato;
        humanize = updatedHumanize;
        return true;
    }

    bool setFrequencyRange(
        float updatedMinFrequency,
        float updatedMaxFrequency)
    {
        if (!valid || finished || failed ||
            !std::isfinite(updatedMinFrequency) ||
            updatedMinFrequency <= 0.0f ||
            !std::isfinite(updatedMaxFrequency) ||
            updatedMaxFrequency <= updatedMinFrequency)
        {
            return false;
        }

        if (minFrequency == updatedMinFrequency &&
            maxFrequency == updatedMaxFrequency)
        {
            return true;
        }

        minFrequency = updatedMinFrequency;
        maxFrequency = updatedMaxFrequency;
        stabilizer.reset();
        hasPreviousRawTrack = false;
        return true;
    }

    void reset() noexcept
    {
        inputSamples.clear();
        inputBaseFrame = 0;
        receivedFrames = 0;
        nextFrameStart = 0;
        emittedFrames = 0;
        overlapSamples.clear();
        referenceOverlapSamples.clear();
        overlapWindowSum.clear();
        overlapBaseFrame = 0;
        pendingFrame.start = 0;
        pendingFrame.analysis = {};
        pendingFrame.rawTrack = {};
        hasPendingFrame = false;
        previousRawTrack = {};
        hasPreviousRawTrack = false;
        hasPreviousUnwrappedPhaseShift = false;
        previousUnwrappedPhaseShift = 0.0f;
        hasVibratoBaseline = false;
        vibratoTargetMidi = -1;
        vibratoBaselineCents = 0.0f;
        humanizeTargetMidi = -1;
        humanizeNoteFrames = 0;
        stabilizer.reset();
        correctionSmoother.reset();
        finished = false;
        failed = false;
    }

    bool finish(AutoPitchCorrectionResult& output)
    {
        clearOutput(output);
        if (!valid || finished || failed)
            return false;

        if (receivedFrames == 0)
        {
            finished = true;
            return true;
        }

        size_t frameCount = 1;
        if (receivedFrames > frameSize)
        {
            const size_t remaining =
                receivedFrames - frameSize;
            frameCount += remaining / hopSize +
                (remaining % hopSize == 0 ? 0 : 1);
        }

        const size_t targetFrameStart =
            (frameCount - 1) * hopSize;
        while (nextFrameStart <= targetFrameStart)
        {
            PendingFrame frame = makeFrame(nextFrameStart);
            if (!acceptFrame(std::move(frame), output))
            {
                failed = true;
                return false;
            }

            if (nextFrameStart >
                std::numeric_limits<size_t>::max() - hopSize)
            {
                failed = true;
                return false;
            }
            nextFrameStart += hopSize;
        }

        if (hasPendingFrame)
        {
            const TrackedPitchFrame tracked =
                stabilizer.process(pendingFrame.rawTrack);
            if (!renderFrame(pendingFrame, tracked, output))
            {
                failed = true;
                return false;
            }
            hasPendingFrame = false;
        }

        if (!emitAvailable(receivedFrames, output))
        {
            failed = true;
            return false;
        }

        inputSamples.clear();
        overlapSamples.clear();
        referenceOverlapSamples.clear();
        overlapWindowSum.clear();
        finished = true;
        return true;
    }

    bool prepareRealtime(
        size_t maximumInputFrames,
        AutoPitchCorrectionResult& output)
    {
        if (!valid || maximumInputFrames == 0 ||
            frameLookaheadStabilization)
            return false;

        if (frameSize > std::numeric_limits<size_t>::max() -
                maximumInputFrames ||
            frameSize + maximumInputFrames >
                std::numeric_limits<size_t>::max() / channelCount)
            return false;

        const size_t maximumPeriod = static_cast<size_t>(
            std::ceil(static_cast<double>(sampleRate) / 20.0));
        if (maximumPeriod == 0 ||
            maximumPeriod >
                (std::numeric_limits<size_t>::max() - frameSize - 1) / 8)
            return false;
        const size_t maximumSynthesisHalfLength = maximumPeriod * 4;
        const size_t maximumPaddedSize =
            frameSize + maximumSynthesisHalfLength * 2 + 1;
        if (!pitchAnalyzer.prepareRealtime(frameSize))
            return false;

        inputSamples.reserve(
            (frameSize + maximumInputFrames) * channelCount);
        overlapSamples.reserve(frameSize * channelCount);
        referenceOverlapSamples.reserve(frameSize);
        overlapWindowSum.reserve(frameSize);
        output.samples.reserve(maximumInputFrames * channelCount);
        output.frameAnalysis.reserve(
            maximumInputFrames / hopSize + 2);
        output.frameDiagnostics.reserve(
            maximumInputFrames / hopSize + 2);

        realtimeFrameScratch.channels.resize(channelCount);
        for (auto& channel : realtimeFrameScratch.channels)
            channel.resize(frameSize);
        referenceFrameScratch.frameSamples.resize(frameSize);
        correctedFramesScratch.resize(channelCount);
        for (auto& channel : correctedFramesScratch)
            channel.reserve(frameSize);

        pitchMarksScratch.reserve(frameSize + 1);
        analysisMarksScratch.reserve(frameSize + 1);
        paddedOutputScratch.reserve(maximumPaddedSize);
        windowSumScratch.reserve(maximumPaddedSize);
        grainScratch.reserve(maximumSynthesisHalfLength * 2 + 1);
        sourceGrainScratch.reserve(maximumPeriod * 2 + 1);
        maximumRealtimeInputFrames = maximumInputFrames;
        realtimePrepared = true;
        return true;
    }

    static void clearOutput(AutoPitchCorrectionResult& output)
    {
        output.samples.clear();
        output.frameAnalysis.clear();
        output.frameDiagnostics.clear();
    }

    PendingFrame makeFrame(size_t start)
    {
        PendingFrame frame;
        frame.start = start;
        frame.channels.assign(
            channelCount,
            std::vector<float>(frameSize, 0.0f));
        for (size_t i = 0; i < frameSize; ++i)
        {
            const size_t inputFrame = start + i;
            if (inputFrame >= receivedFrames)
                break;
            if (inputFrame < inputBaseFrame)
                return {};

            for (size_t channel = 0; channel < channelCount; ++channel)
            {
                frame.channels[channel][i] =
                    inputSamples[
                        (inputFrame - inputBaseFrame) * channelCount +
                        channel];
            }
        }

        AudioFrame referenceFrame;
        referenceFrame.frameSamples = frame.channels[referenceChannel];
        frame.analysis = pitchAnalyzer.analyze(
            referenceFrame,
            sampleRate,
            minFrequency,
            maxFrequency,
            scale,
            pitchDetectionSampleStride);
        frame.rawTrack = PitchFrameStabilizer::makeTrackedFrame(
            frame.analysis,
            minFrequency,
            maxFrequency);
        return frame;
    }

    bool makeFrameInto(size_t start, PendingFrame& frame)
    {
        if (frame.channels.size() != channelCount ||
            referenceFrameScratch.frameSamples.size() != frameSize)
            return false;

        frame.start = start;
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            if (frame.channels[channel].size() != frameSize)
                return false;
            std::fill(
                frame.channels[channel].begin(),
                frame.channels[channel].end(),
                0.0f);
        }
        for (size_t i = 0; i < frameSize; ++i)
        {
            const size_t inputFrame = start + i;
            if (inputFrame >= receivedFrames)
                break;
            if (inputFrame < inputBaseFrame)
                return false;
            for (size_t channel = 0; channel < channelCount; ++channel)
            {
                frame.channels[channel][i] =
                    inputSamples[
                        (inputFrame - inputBaseFrame) * channelCount +
                        channel];
            }
        }

        std::copy(
            frame.channels[referenceChannel].begin(),
            frame.channels[referenceChannel].end(),
            referenceFrameScratch.frameSamples.begin());
        frame.analysis = pitchAnalyzer.analyze(
            referenceFrameScratch,
            sampleRate,
            minFrequency,
            maxFrequency,
            scale,
            pitchDetectionSampleStride);
        frame.rawTrack = PitchFrameStabilizer::makeTrackedFrame(
            frame.analysis,
            minFrequency,
            maxFrequency);
        return true;
    }

    bool acceptFrame(
        PendingFrame frame,
        AutoPitchCorrectionResult& output)
    {
        if (!hasPendingFrame)
        {
            pendingFrame = std::move(frame);
            hasPendingFrame = true;
            return true;
        }

        TrackedPitchFrame tracked;
        if (hasPreviousRawTrack)
        {
            tracked = PitchFrameStabilizer::stabilizeLocalFrame(
                &previousRawTrack,
                pendingFrame.rawTrack,
                &frame.rawTrack);
        }
        else
        {
            tracked = pendingFrame.rawTrack;
        }
        tracked = stabilizer.process(tracked);

        const TrackedPitchFrame completedRawTrack =
            pendingFrame.rawTrack;
        if (!renderFrame(pendingFrame, tracked, output))
            return false;

        previousRawTrack = completedRawTrack;
        hasPreviousRawTrack = true;
        pendingFrame = std::move(frame);
        hasPendingFrame = true;
        return true;
    }

    bool renderFrame(
        const PendingFrame& frame,
        const TrackedPitchFrame& tracked,
        AutoPitchCorrectionResult& result)
    {
        PitchCorrectionFrameDiagnostics diagnostics;
        diagnostics.trackedFrequency = tracked.frequency;
        diagnostics.confidence = frame.analysis.pitchResult.correlation;
        diagnostics.targetMidi = tracked.targetNote.midi;
        diagnostics.targetFrequency = tracked.targetFrequency;
        diagnostics.smoothedTargetFrequency = tracked.targetFrequency;
        diagnostics.voiced = tracked.voiced;

        const float targetCorrection = tracked.voiced
            ? PitchCorrection::calculate(
                1200.0f * std::log2(
                    tracked.frequency / tracked.targetFrequency))
            : 0.0f;
        diagnostics.requestedCorrectionCents = targetCorrection;

        float humanizeProgress = 0.0f;
        if (tracked.voiced)
        {
            if (humanizeTargetMidi != tracked.targetNote.midi)
            {
                humanizeTargetMidi = tracked.targetNote.midi;
                humanizeNoteFrames = 0;
            }

            humanizeProgress = getHumanizeProgress(
                humanizeNoteFrames,
                hopSize,
                sampleRate);
            ++humanizeNoteFrames;
        }
        else
        {
            humanizeTargetMidi = -1;
            humanizeNoteFrames = 0;
        }

        float preservedVibratoCents = 0.0f;
        if (tracked.voiced &&
            naturalVibrato > 0.0f &&
            tracked.targetFrequency > 0.0f)
        {
            const float pitchDeviationCents =
                1200.0f * std::log2(
                    tracked.frequency / tracked.targetFrequency);
            if (!hasVibratoBaseline ||
                vibratoTargetMidi != tracked.targetNote.midi)
            {
                vibratoBaselineCents = pitchDeviationCents;
                vibratoTargetMidi = tracked.targetNote.midi;
                hasVibratoBaseline = true;
            }
            else
            {
                vibratoBaselineCents += vibratoBaselineAlpha *
                    (pitchDeviationCents - vibratoBaselineCents);
                preservedVibratoCents =
                    (pitchDeviationCents - vibratoBaselineCents) *
                    naturalVibrato;
            }
        }
        else
        {
            hasVibratoBaseline = false;
            vibratoTargetMidi = -1;
        }
        diagnostics.preservedVibratoCents = preservedVibratoCents;

        const float vibratoAwareCorrection =
            targetCorrection + preservedVibratoCents;
        const float humanizedRetuneSpeed = retuneSpeed *
            (1.0f - maximumHumanizeSpeedReduction *
                humanize * humanizeProgress);
        const float flexTunedCorrection = applyFlexTune(
            vibratoAwareCorrection,
            flexTune,
            tracked.targetNote.midi,
            tracked.frequency > tracked.targetFrequency,
            scale);
        const float smoothedCorrection = flexTune >= 1.0f
            ? correctionSmoother.process(0.0f, 1.0f)
            : correctionSmoother.process(
                  flexTunedCorrection,
                  humanizedRetuneSpeed);
        diagnostics.smoothedCorrectionCents = smoothedCorrection;

        const float ratio = std::pow(
            2.0f,
            smoothedCorrection / 1200.0f);
        const float transposeRatio = std::pow(
            2.0f,
            static_cast<float>(transposeSemitones) / 12.0f);
        const float outputRatio = ratio * transposeRatio;
        if (!std::isfinite(ratio) || ratio <= 0.0f ||
            !std::isfinite(transposeRatio) ||
            !std::isfinite(outputRatio) ||
            outputRatio <= 0.0f)
            return false;

        const bool needsPitchShift = tracked.voiced &&
            std::abs(1200.0f * std::log2(outputRatio)) >
                minimumEffectiveCorrectionCents;
        if (realtimePrepared)
        {
            if (correctedFramesScratch.size() != channelCount)
                return false;
            for (size_t channel = 0; channel < channelCount; ++channel)
            {
                correctedFramesScratch[channel].resize(frameSize);
                if (frame.channels[channel].size() != frameSize)
                    return false;
                std::copy(
                    frame.channels[channel].begin(),
                    frame.channels[channel].end(),
                    correctedFramesScratch[channel].begin());
            }
        }
        else
        {
            correctedFramesScratch = frame.channels;
        }
        if (needsPitchShift)
        {
            const float periodValue =
                sampleRate / tracked.frequency;
            if (!std::isfinite(periodValue) ||
                periodValue < 1.0f ||
                periodValue > static_cast<float>(
                    std::numeric_limits<int>::max()))
            {
                return false;
            }

            const int period = static_cast<int>(std::round(periodValue));
            PitchMarks::detect(
                frame.channels[referenceChannel],
                tracked.frequency,
                sampleRate,
                pitchMarksScratch);
            if (pitchMarksScratch.empty())
                return false;
            for (size_t channel = 0; channel < channelCount; ++channel)
            {
                if (realtimePrepared)
                {
                    if (!PSOLAProcessor::processRealtime(
                            frame.channels[channel],
                            pitchMarksScratch,
                            outputRatio,
                            period,
                            correctedFramesScratch[channel],
                            analysisMarksScratch,
                            paddedOutputScratch,
                            windowSumScratch,
                            grainScratch,
                            sourceGrainScratch))
                        return false;
                }
                else
                {
                    correctedFramesScratch[channel] =
                        PSOLAProcessor::process(
                            frame.channels[channel],
                            pitchMarksScratch,
                            outputRatio,
                            period);
                    if (correctedFramesScratch[channel].size() != frameSize)
                        return false;
                }
            }
        }

        const size_t outputEnd = frame.start + frameSize;
        if (outputEnd < overlapBaseFrame)
            return false;
        const size_t requiredOverlapFrames =
            outputEnd - overlapBaseFrame;
        if (requiredOverlapFrames > overlapWindowSum.size())
        {
            overlapWindowSum.resize(requiredOverlapFrames, 0.0f);
            referenceOverlapSamples.resize(
                requiredOverlapFrames,
                0.0f);
            if (requiredOverlapFrames >
                std::numeric_limits<size_t>::max() / channelCount)
            {
                return false;
            }
            overlapSamples.resize(
                requiredOverlapFrames * channelCount,
                0.0f);
        }

        PhaseAlignmentResult phaseAlignment;
        if (needsPitchShift && phaseAlignmentEnabled)
        {
            phaseAlignment = findPhaseAlignment(
                correctedFramesScratch[referenceChannel],
                referenceOverlapSamples,
                overlapWindowSum,
                overlapBaseFrame,
                frame.start,
                tracked.targetFrequency * transposeRatio,
                sampleRate);
        }
        else if (needsPitchShift && phaseContinuityEnabled)
        {
            const float outputTargetFrequency =
                tracked.targetFrequency * transposeRatio;
            if (std::isfinite(outputTargetFrequency) &&
                outputTargetFrequency > 0.0f)
            {
                phaseAlignment.searchLimitSamples = std::min(
                    static_cast<int>(frameSize / 4),
                    static_cast<int>(std::round(
                        sampleRate / outputTargetFrequency * 0.5f)));
                phaseAlignment.valid =
                    phaseAlignment.searchLimitSamples > 0;
            }
        }

        if (phaseContinuityEnabled &&
            needsPitchShift &&
            phaseAlignment.valid)
        {
            if (hasPreviousUnwrappedPhaseShift)
            {
                constexpr float lowCorrelation = 0.85f;
                constexpr float fullCorrelation = 0.98f;
                const float measuredWeight = std::max(
                    0.0f,
                    std::min(
                        1.0f,
                        (phaseAlignment.correlation - lowCorrelation) /
                            (fullCorrelation - lowCorrelation)));
                const float outputFrequency =
                    tracked.frequency * outputRatio;
                const float phasePeriod = sampleRate / outputFrequency;
                const float expectedShift =
                    previousUnwrappedPhaseShift +
                    static_cast<float>(hopSize) *
                        (1.0f - 1.0f / ratio);
                const float measuredShift =
                    static_cast<float>(phaseAlignment.shiftSamples) +
                    std::round(
                        (expectedShift -
                         static_cast<float>(
                             phaseAlignment.shiftSamples)) /
                        phasePeriod) *
                        phasePeriod;
                const float regularizedShift =
                    expectedShift +
                    measuredWeight * (measuredShift - expectedShift);
                const int periodSamples =
                    static_cast<int>(std::round(phasePeriod));
                int wrappedShift = static_cast<int>(std::round(
                    regularizedShift -
                    std::round(regularizedShift / phasePeriod) *
                        phasePeriod));
                while (wrappedShift >
                       phaseAlignment.searchLimitSamples)
                {
                    wrappedShift -= periodSamples;
                }
                while (wrappedShift <
                       -phaseAlignment.searchLimitSamples)
                {
                    wrappedShift += periodSamples;
                }
                phaseAlignment.shiftSamples = wrappedShift;
                if (phaseAlignmentEnabled)
                {
                    phaseAlignment.correlation = phaseCorrelationAtShift(
                        correctedFramesScratch[referenceChannel],
                        referenceOverlapSamples,
                        overlapWindowSum,
                        overlapBaseFrame,
                        frame.start,
                        phaseAlignment.searchLimitSamples,
                        phaseAlignment.shiftSamples);
                }
                previousUnwrappedPhaseShift =
                    static_cast<float>(phaseAlignment.shiftSamples) +
                    std::round(
                        (regularizedShift -
                         static_cast<float>(
                             phaseAlignment.shiftSamples)) /
                        phasePeriod) *
                        phasePeriod;
            }
            else
            {
                previousUnwrappedPhaseShift =
                    static_cast<float>(phaseAlignment.shiftSamples);
            }
            hasPreviousUnwrappedPhaseShift = true;
        }
        else
        {
            hasPreviousUnwrappedPhaseShift = false;
        }

        diagnostics.pitchShiftApplied = needsPitchShift;
        diagnostics.pitchRatio = needsPitchShift ? ratio : 1.0f;
        diagnostics.phaseShiftSamples = phaseAlignment.shiftSamples;
        diagnostics.phaseShiftSearchLimitSamples =
            phaseAlignment.searchLimitSamples;
        diagnostics.phaseAlignmentCorrelation = phaseAlignment.correlation;
        diagnostics.phaseAlignmentValid = phaseAlignment.valid;
        diagnostics.phaseShiftAtSearchLimit = phaseAlignment.valid &&
            std::abs(phaseAlignment.shiftSamples) ==
                phaseAlignment.searchLimitSamples;

        const long long frameLength =
            static_cast<long long>(frameSize);
        for (size_t i = 0; i < frameSize; ++i)
        {
            const size_t outputIndex = frame.start + i;
            const size_t localOutputIndex =
                outputIndex - overlapBaseFrame;
            const size_t shiftedIndex = static_cast<size_t>(
                (static_cast<long long>(i) +
                 phaseAlignment.shiftSamples + frameLength) %
                frameLength);
            const float window = PSOLAGrain::hannWindow(i, frameSize);
            referenceOverlapSamples[localOutputIndex] +=
                correctedFramesScratch[referenceChannel][shiftedIndex] *
                window;
            overlapWindowSum[localOutputIndex] += window;
            for (size_t channel = 0; channel < channelCount; ++channel)
            {
                overlapSamples[
                    localOutputIndex * channelCount + channel] +=
                    correctedFramesScratch[channel][shiftedIndex] * window;
            }
        }

        result.frameAnalysis.push_back(frame.analysis);
        result.frameDiagnostics.push_back(diagnostics);
        return emitAvailable(
            std::min(receivedFrames, frame.start + hopSize),
            result);
    }

    bool emitAvailable(
        size_t readyEnd,
        AutoPitchCorrectionResult& output)
    {
        readyEnd = std::min(readyEnd, receivedFrames);
        if (readyEnd < emittedFrames)
            return false;

        const size_t availableFrames = readyEnd - emittedFrames;
        if (availableFrames >
            output.samples.max_size() / channelCount)
        {
            return false;
        }
        output.samples.reserve(availableFrames * channelCount);
        for (size_t frame = emittedFrames; frame < readyEnd; ++frame)
        {
            if (frame < overlapBaseFrame)
                return false;
            const size_t localFrame = frame - overlapBaseFrame;
            if (localFrame >= overlapWindowSum.size() ||
                overlapWindowSum[localFrame] <=
                    std::numeric_limits<float>::epsilon())
            {
                return false;
            }
            for (size_t channel = 0; channel < channelCount; ++channel)
            {
                output.samples.push_back(
                    overlapSamples[localFrame * channelCount + channel] /
                    overlapWindowSum[localFrame]);
            }
        }
        emittedFrames = readyEnd;
        discardEmittedOverlap();
        return true;
    }

    void discardConsumedInput()
    {
        const size_t newBaseFrame =
            std::min(nextFrameStart, receivedFrames);
        if (newBaseFrame <= inputBaseFrame)
            return;

        const size_t discardFrames = newBaseFrame - inputBaseFrame;
        const size_t discardSamples = discardFrames * channelCount;
        inputSamples.erase(
            inputSamples.begin(),
            inputSamples.begin() +
                static_cast<std::ptrdiff_t>(discardSamples));
        inputBaseFrame = newBaseFrame;
    }

    void discardEmittedOverlap()
    {
        if (emittedFrames <= overlapBaseFrame)
            return;

        const size_t discardFrames = emittedFrames - overlapBaseFrame;
        const size_t discardSamples = discardFrames * channelCount;
        overlapSamples.erase(
            overlapSamples.begin(),
            overlapSamples.begin() +
                static_cast<std::ptrdiff_t>(discardSamples));
        referenceOverlapSamples.erase(
            referenceOverlapSamples.begin(),
            referenceOverlapSamples.begin() +
                static_cast<std::ptrdiff_t>(discardFrames));
        overlapWindowSum.erase(
            overlapWindowSum.begin(),
            overlapWindowSum.begin() +
                static_cast<std::ptrdiff_t>(discardFrames));
        overlapBaseFrame = emittedFrames;
    }

    unsigned int channelCount;
    unsigned int referenceChannel;
    float sampleRate;
    Scale scale;
    size_t frameSize;
    size_t hopSize;
    float minFrequency;
    float maxFrequency;
    float retuneSpeed;
    bool phaseAlignmentEnabled;
    bool phaseContinuityEnabled;
    float flexTune;
    float naturalVibrato;
    float humanize;
    int transposeSemitones;
    bool frameLookaheadStabilization;
    size_t pitchDetectionSampleStride;
    bool valid = false;
    bool finished = false;
    bool failed = false;
    bool realtimePrepared = false;
    size_t maximumRealtimeInputFrames = 0;
    PitchAnalyzer pitchAnalyzer;
    AudioFrame referenceFrameScratch;
    PitchFrameStabilizerState stabilizer;
    RetuneSpeed correctionSmoother;
    PendingFrame realtimeFrameScratch;
    std::vector<std::vector<float>> correctedFramesScratch;
    std::vector<int> pitchMarksScratch;
    std::vector<int> analysisMarksScratch;
    std::vector<float> paddedOutputScratch;
    std::vector<float> windowSumScratch;
    std::vector<float> grainScratch;
    std::vector<float> sourceGrainScratch;
    std::vector<float> inputSamples;
    size_t inputBaseFrame = 0;
    size_t receivedFrames = 0;
    size_t nextFrameStart = 0;
    size_t emittedFrames = 0;
    std::vector<float> overlapSamples;
    std::vector<float> referenceOverlapSamples;
    std::vector<float> overlapWindowSum;
    size_t overlapBaseFrame = 0;
    PendingFrame pendingFrame;
    bool hasPendingFrame = false;
    TrackedPitchFrame previousRawTrack;
    bool hasPreviousRawTrack = false;
    bool hasPreviousUnwrappedPhaseShift = false;
    float previousUnwrappedPhaseShift = 0.0f;
    bool hasVibratoBaseline = false;
    int vibratoTargetMidi = -1;
    float vibratoBaselineCents = 0.0f;
    float vibratoBaselineAlpha = 0.0f;
    int humanizeTargetMidi = -1;
    size_t humanizeNoteFrames = 0;
};

AutoPitchCorrectorStream::AutoPitchCorrectorStream(
    unsigned int channelCount,
    unsigned int referenceChannel,
    float sampleRate,
    const Scale& scale,
    size_t frameSize,
    size_t hopSize,
    float minFrequency,
    float maxFrequency,
    float retuneSpeed,
    bool phaseAlignmentEnabled,
    bool phaseContinuityEnabled,
    float flexTune,
    float naturalVibrato,
    float humanize,
    int transposeSemitones,
    bool frameLookaheadStabilization,
    size_t pitchDetectionSampleStride)
    : impl(std::make_unique<Impl>(
          channelCount,
          referenceChannel,
          sampleRate,
          scale,
          frameSize,
          hopSize,
          minFrequency,
          maxFrequency,
          retuneSpeed,
          phaseAlignmentEnabled,
          phaseContinuityEnabled,
          flexTune,
          naturalVibrato,
          humanize,
          transposeSemitones,
          frameLookaheadStabilization,
          pitchDetectionSampleStride))
{
}

AutoPitchCorrectorStream::~AutoPitchCorrectorStream() = default;
AutoPitchCorrectorStream::AutoPitchCorrectorStream(
    AutoPitchCorrectorStream&&) noexcept = default;
AutoPitchCorrectorStream& AutoPitchCorrectorStream::operator=(
    AutoPitchCorrectorStream&&) noexcept = default;

bool AutoPitchCorrectorStream::isValid() const
{
    return impl != nullptr && impl->valid;
}

bool AutoPitchCorrectorStream::prepareRealtime(
    size_t maximumInputFrames,
    AutoPitchCorrectionResult& output)
{
    return impl != nullptr &&
        impl->prepareRealtime(maximumInputFrames, output);
}

bool AutoPitchCorrectorStream::processBlock(
    const std::vector<float>& interleavedInput,
    AutoPitchCorrectionResult& output)
{
    return impl != nullptr &&
        impl->processBlock(interleavedInput, output);
}

bool AutoPitchCorrectorStream::setParameters(
    const Scale& scale,
    float retuneSpeed,
    float flexTune,
    float naturalVibrato,
    float humanize)
{
    return impl != nullptr &&
        impl->setParameters(
            scale,
            retuneSpeed,
            flexTune,
            naturalVibrato,
            humanize);
}

bool AutoPitchCorrectorStream::setTransposeSemitones(
    int transposeSemitones)
{
    return impl != nullptr &&
        impl->setTransposeSemitones(transposeSemitones);
}

bool AutoPitchCorrectorStream::setFrequencyRange(
    float minFrequency,
    float maxFrequency)
{
    return impl != nullptr &&
        impl->setFrequencyRange(minFrequency, maxFrequency);
}

void AutoPitchCorrectorStream::reset() noexcept
{
    if (impl != nullptr)
        impl->reset();
}

bool AutoPitchCorrectorStream::finish(
    AutoPitchCorrectionResult& output)
{
    return impl != nullptr && impl->finish(output);
}

AutoPitchCorrectionResult AutoPitchCorrector::processInterleaved(
    const std::vector<float>& interleavedSamples,
    unsigned int channelCount,
    float sampleRate,
    const Scale& scale,
    size_t frameSize,
    size_t hopSize,
    float minFrequency,
    float maxFrequency,
    float retuneSpeed,
    bool phaseAlignmentEnabled,
    bool phaseContinuityEnabled,
    float flexTune,
    float naturalVibrato,
    float humanize)
{
    if (channelCount != 1 && channelCount != 2)
        return {};
    if (interleavedSamples.empty() ||
        interleavedSamples.size() % channelCount != 0)
    {
        return {};
    }

    if (channelCount == 1)
    {
        return process(
            interleavedSamples,
            sampleRate,
            scale,
            frameSize,
            hopSize,
            minFrequency,
            maxFrequency,
            retuneSpeed,
            phaseAlignmentEnabled,
            phaseContinuityEnabled,
            flexTune,
            naturalVibrato,
            humanize);
    }

    const size_t frameCount = interleavedSamples.size() / channelCount;
    std::vector<float> leftChannel(frameCount);
    std::vector<float> rightChannel(frameCount);
    double leftEnergy = 0.0;
    double rightEnergy = 0.0;
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const float left = interleavedSamples[frame * 2];
        const float right = interleavedSamples[frame * 2 + 1];
        if (!std::isfinite(left) || !std::isfinite(right))
            return {};

        leftChannel[frame] = left;
        rightChannel[frame] = right;
        leftEnergy += static_cast<double>(left) * left;
        rightEnergy += static_cast<double>(right) * right;
    }

    const bool referenceIsRight = rightEnergy > leftEnergy;
    const std::vector<float>& referenceChannel =
        referenceIsRight ? rightChannel : leftChannel;
    const std::vector<float>& otherChannel =
        referenceIsRight ? leftChannel : rightChannel;
    AutoPitchCorrectionResult result = process(
        referenceChannel,
        sampleRate,
        scale,
        frameSize,
        hopSize,
        minFrequency,
        maxFrequency,
        retuneSpeed,
        phaseAlignmentEnabled,
        phaseContinuityEnabled,
        flexTune,
        naturalVibrato,
        humanize);
    if (result.samples.size() != frameCount ||
        result.frameDiagnostics.empty())
    {
        return {};
    }

    const std::vector<float> otherOutput =
        renderChannelWithSharedDiagnostics(
            otherChannel,
            referenceChannel,
            sampleRate,
            frameSize,
            hopSize,
            result.frameDiagnostics);
    if (otherOutput.size() != frameCount)
        return {};

    std::vector<float> interleavedOutput(interleavedSamples.size());
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const float referenceSample = result.samples[frame];
        const float otherSample = otherOutput[frame];
        interleavedOutput[frame * 2] =
            referenceIsRight ? otherSample : referenceSample;
        interleavedOutput[frame * 2 + 1] =
            referenceIsRight ? referenceSample : otherSample;
    }
    result.samples = std::move(interleavedOutput);
    return result;
}

AutoPitchCorrectionResult AutoPitchCorrector::process(
    const std::vector<float>& samples,
    float sampleRate,
    const Scale& scale,
    size_t frameSize,
    size_t hopSize,
    float minFrequency,
    float maxFrequency,
    float retuneSpeed,
    bool phaseAlignmentEnabled,
    bool phaseContinuityEnabled,
    float flexTune,
    float naturalVibrato,
    float humanize)
{
    AutoPitchCorrectionResult result;
    if (samples.empty() ||
        !std::isfinite(sampleRate) ||
        sampleRate <= 0.0f ||
        frameSize == 0 ||
        hopSize == 0 ||
        hopSize > frameSize ||
        !std::isfinite(minFrequency) ||
        !std::isfinite(maxFrequency) ||
        minFrequency <= 0.0f ||
        maxFrequency <= minFrequency ||
        !std::isfinite(retuneSpeed) ||
        retuneSpeed <= 0.0f ||
        retuneSpeed > 1.0f ||
        !std::isfinite(flexTune) ||
        flexTune < 0.0f ||
        flexTune > 1.0f ||
        !std::isfinite(naturalVibrato) ||
        naturalVibrato < 0.0f ||
        naturalVibrato > 1.0f ||
        !std::isfinite(humanize) ||
        humanize < 0.0f ||
        humanize > 1.0f)
    {
        return result;
    }

    FrameGenerator frameGenerator;
    PitchAnalyzer pitchAnalyzer;
    const std::vector<AudioFrame> frames =
        frameGenerator.generateFrames(samples, frameSize, hopSize);
    if (frames.empty())
        return result;

    result.frameAnalysis.reserve(frames.size());
    for (const AudioFrame& frame : frames)
    {
        result.frameAnalysis.push_back(pitchAnalyzer.analyze(
            frame,
            sampleRate,
            minFrequency,
            maxFrequency,
            scale));
    }

    const std::vector<TrackedPitchFrame> trackedFrames =
        PitchFrameStabilizer::stabilize(
            result.frameAnalysis,
            minFrequency,
            maxFrequency);
    result.samples.assign(samples.size(), 0.0f);
    result.frameDiagnostics.reserve(frames.size());
    std::vector<float> windowSum(samples.size(), 0.0f);
    RetuneSpeed correctionSmoother(retuneSpeed);
    bool hasPreviousUnwrappedPhaseShift = false;
    float previousUnwrappedPhaseShift = 0.0f;
    bool hasVibratoBaseline = false;
    int vibratoTargetMidi = -1;
    float vibratoBaselineCents = 0.0f;
    int humanizeTargetMidi = -1;
    size_t humanizeNoteFrames = 0;
    const float vibratoBaselineAlpha = 1.0f - std::exp(
        -2.0f * static_cast<float>(std::acos(-1.0)) * 2.0f *
        static_cast<float>(hopSize) / sampleRate);
    for (size_t frameIndex = 0; frameIndex < frames.size(); ++frameIndex)
    {
        const AudioFrame& frame = frames[frameIndex];
        const PitchAnalysisResult& analysis =
            result.frameAnalysis[frameIndex];
        const TrackedPitchFrame& tracked = trackedFrames[frameIndex];

        PitchCorrectionFrameDiagnostics diagnostics;
        diagnostics.trackedFrequency = tracked.frequency;
        diagnostics.confidence = analysis.pitchResult.correlation;
        diagnostics.targetMidi = tracked.targetNote.midi;
        diagnostics.targetFrequency = tracked.targetFrequency;
        diagnostics.smoothedTargetFrequency = tracked.targetFrequency;
        diagnostics.voiced = tracked.voiced;

        const float targetCorrection = tracked.voiced
            ? PitchCorrection::calculate(
                1200.0f * std::log2(
                    tracked.frequency / tracked.targetFrequency))
            : 0.0f;
        diagnostics.requestedCorrectionCents = targetCorrection;

        float humanizeProgress = 0.0f;
        if (tracked.voiced)
        {
            if (humanizeTargetMidi != tracked.targetNote.midi)
            {
                humanizeTargetMidi = tracked.targetNote.midi;
                humanizeNoteFrames = 0;
            }

            humanizeProgress = getHumanizeProgress(
                humanizeNoteFrames,
                hopSize,
                sampleRate);
            ++humanizeNoteFrames;
        }
        else
        {
            humanizeTargetMidi = -1;
            humanizeNoteFrames = 0;
        }

        float preservedVibratoCents = 0.0f;
        if (tracked.voiced &&
            naturalVibrato > 0.0f &&
            tracked.targetFrequency > 0.0f)
        {
            const float pitchDeviationCents =
                1200.0f * std::log2(
                    tracked.frequency / tracked.targetFrequency);
            if (!hasVibratoBaseline ||
                vibratoTargetMidi != tracked.targetNote.midi)
            {
                vibratoBaselineCents = pitchDeviationCents;
                vibratoTargetMidi = tracked.targetNote.midi;
                hasVibratoBaseline = true;
            }
            else
            {
                vibratoBaselineCents += vibratoBaselineAlpha *
                    (pitchDeviationCents - vibratoBaselineCents);
                preservedVibratoCents =
                    (pitchDeviationCents - vibratoBaselineCents) *
                    naturalVibrato;
            }
        }
        else
        {
            hasVibratoBaseline = false;
            vibratoTargetMidi = -1;
        }
        diagnostics.preservedVibratoCents = preservedVibratoCents;

        const float vibratoAwareCorrection =
            targetCorrection + preservedVibratoCents;
        const float humanizedRetuneSpeed = retuneSpeed *
            (1.0f - maximumHumanizeSpeedReduction *
                humanize * humanizeProgress);
        const float flexTunedCorrection = applyFlexTune(
            vibratoAwareCorrection,
            flexTune,
            tracked.targetNote.midi,
            tracked.frequency > tracked.targetFrequency,
            scale);
        const float smoothedCorrection = flexTune >= 1.0f
            ? correctionSmoother.process(0.0f, 1.0f)
            : correctionSmoother.process(
                  flexTunedCorrection,
                  humanizedRetuneSpeed);
        diagnostics.smoothedCorrectionCents = smoothedCorrection;

        const float ratio = std::pow(
            2.0f,
            smoothedCorrection / 1200.0f);
        if (!std::isfinite(ratio) || ratio <= 0.0f)
            return {};

        const bool needsPitchShift = tracked.voiced &&
            std::abs(smoothedCorrection) >
                minimumEffectiveCorrectionCents;
        std::vector<float> correctedFrame;
        if (needsPitchShift)
        {
            const float periodValue =
                sampleRate / tracked.frequency;
            if (!std::isfinite(periodValue) ||
                periodValue < 1.0f ||
                periodValue > static_cast<float>(
                    std::numeric_limits<int>::max()))
            {
                return {};
            }

            const int period = static_cast<int>(std::round(periodValue));
            const std::vector<int> pitchMarks = PitchMarks::detect(
                frame.frameSamples,
                tracked.frequency,
                sampleRate);
            correctedFrame = PSOLAProcessor::process(
                frame.frameSamples,
                pitchMarks,
                ratio,
                period);
            if (correctedFrame.size() != frame.frameSamples.size())
                return {};
        }
        else
        {
            correctedFrame = frame.frameSamples;
        }

        const size_t frameStart = frameIndex * hopSize;
        PhaseAlignmentResult phaseAlignment =
            needsPitchShift && phaseAlignmentEnabled
            ? findPhaseAlignment(
                correctedFrame,
                result.samples,
                windowSum,
                0,
                frameStart,
                tracked.targetFrequency,
                sampleRate)
            : PhaseAlignmentResult{};

        if (phaseContinuityEnabled &&
            needsPitchShift &&
            phaseAlignmentEnabled &&
            phaseAlignment.valid)
        {
            if (hasPreviousUnwrappedPhaseShift)
            {
                constexpr float lowCorrelation = 0.85f;
                constexpr float fullCorrelation = 0.98f;
                const float measuredWeight = std::max(
                    0.0f,
                    std::min(
                        1.0f,
                        (phaseAlignment.correlation - lowCorrelation) /
                            (fullCorrelation - lowCorrelation)));
                const float outputFrequency = tracked.frequency * ratio;
                const float phasePeriod = sampleRate / outputFrequency;
                const float expectedShift =
                    previousUnwrappedPhaseShift +
                    static_cast<float>(hopSize) *
                        (1.0f - 1.0f / ratio);
                const float measuredShift =
                    static_cast<float>(phaseAlignment.shiftSamples) +
                    std::round(
                        (expectedShift -
                         static_cast<float>(phaseAlignment.shiftSamples)) /
                        phasePeriod) *
                        phasePeriod;
                const float regularizedShift =
                    expectedShift +
                    measuredWeight * (measuredShift - expectedShift);
                const int periodSamples =
                    static_cast<int>(std::round(phasePeriod));
                int wrappedShift = static_cast<int>(std::round(
                    regularizedShift -
                    std::round(regularizedShift / phasePeriod) *
                        phasePeriod));
                while (wrappedShift > phaseAlignment.searchLimitSamples)
                    wrappedShift -= periodSamples;
                while (wrappedShift < -phaseAlignment.searchLimitSamples)
                    wrappedShift += periodSamples;
                phaseAlignment.shiftSamples = wrappedShift;
                phaseAlignment.correlation = phaseCorrelationAtShift(
                    correctedFrame,
                    result.samples,
                    windowSum,
                    0,
                    frameStart,
                    phaseAlignment.searchLimitSamples,
                    phaseAlignment.shiftSamples);
                previousUnwrappedPhaseShift =
                    static_cast<float>(phaseAlignment.shiftSamples) +
                    std::round(
                        (regularizedShift -
                         static_cast<float>(phaseAlignment.shiftSamples)) /
                        phasePeriod) *
                        phasePeriod;
            }
            else
            {
                previousUnwrappedPhaseShift =
                    static_cast<float>(phaseAlignment.shiftSamples);
            }
            hasPreviousUnwrappedPhaseShift = true;
        }
        else
        {
            hasPreviousUnwrappedPhaseShift = false;
        }

        diagnostics.pitchShiftApplied = needsPitchShift;
        diagnostics.pitchRatio = needsPitchShift ? ratio : 1.0f;
        diagnostics.phaseShiftSamples = phaseAlignment.shiftSamples;
        diagnostics.phaseShiftSearchLimitSamples =
            phaseAlignment.searchLimitSamples;
        diagnostics.phaseAlignmentCorrelation = phaseAlignment.correlation;
        diagnostics.phaseAlignmentValid = phaseAlignment.valid;
        diagnostics.phaseShiftAtSearchLimit = phaseAlignment.valid &&
            std::abs(phaseAlignment.shiftSamples) ==
                phaseAlignment.searchLimitSamples;
        result.frameDiagnostics.push_back(diagnostics);

        for (size_t i = 0; i < frameSize; ++i)
        {
            const size_t outputIndex = frameStart + i;
            if (outputIndex >= samples.size())
                break;

            const size_t shiftedIndex = static_cast<size_t>(
                (static_cast<long long>(i) + phaseAlignment.shiftSamples +
                 static_cast<long long>(frameSize)) %
                static_cast<long long>(frameSize));
            const float window = PSOLAGrain::hannWindow(i, frameSize);
            result.samples[outputIndex] +=
                correctedFrame[shiftedIndex] * window;
            windowSum[outputIndex] += window;
        }
    }

    for (size_t i = 0; i < result.samples.size(); ++i)
    {
        if (windowSum[i] > std::numeric_limits<float>::epsilon())
            result.samples[i] /= windowSum[i];
        else
            return {};
    }

    return result;
}
