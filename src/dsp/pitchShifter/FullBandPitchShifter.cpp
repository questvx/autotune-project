#include "FullBandPitchShifter.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace
{
constexpr size_t fftOrder = 11;
constexpr size_t fftSize = 1u << fftOrder;
constexpr size_t analysisHop = fftSize / 4;
constexpr size_t binCount = fftSize / 2 + 1;
constexpr size_t outputPadding = fftSize;
constexpr float pi = 3.14159265358979323846f;
constexpr float twoPi = 2.0f * pi;

float wrapPhase(float phase)
{
    return std::remainder(phase, twoPi);
}

float hannWindow(size_t index, size_t windowSize = fftSize)
{
    const float position =
        (static_cast<float>(index) + 0.5f) /
        static_cast<float>(windowSize);
    return 0.5f * (1.0f - std::cos(twoPi * position));
}

size_t validStreamingFftOrder(size_t order)
{
    return order == 10 || order == 11 ? order : fftOrder;
}
}

std::vector<float> FullBandPitchShifter::processInterleaved(
    const std::vector<float>& interleavedSamples,
    unsigned int channelCount,
    int semitones)
{
    if ((channelCount != 1 && channelCount != 2) ||
        interleavedSamples.empty() ||
        interleavedSamples.size() % channelCount != 0 ||
        semitones < -12 ||
        semitones > 12)
    {
        return {};
    }

    for (const float sample : interleavedSamples)
    {
        if (!std::isfinite(sample))
            return {};
    }

    if (semitones == 0)
        return interleavedSamples;

    const size_t sampleFrameCount =
        interleavedSamples.size() / channelCount;
    const double pitchRatio = std::pow(
        2.0,
        static_cast<double>(semitones) / 12.0);
    const double stretchedLengthValue = std::ceil(
        static_cast<double>(sampleFrameCount) * pitchRatio);
    const size_t maximumSafeSize =
        std::numeric_limits<size_t>::max() -
        2 * outputPadding -
        fftSize;
    if (!std::isfinite(stretchedLengthValue) ||
        stretchedLengthValue < 1.0 ||
        stretchedLengthValue > static_cast<double>(maximumSafeSize))
    {
        return {};
    }

    const size_t stretchedLength =
        static_cast<size_t>(stretchedLengthValue);
    const size_t frameCount =
        sampleFrameCount / analysisHop +
        (sampleFrameCount % analysisHop == 0 ? 1 : 2);
    const size_t outputBufferSize =
        stretchedLength + 2 * outputPadding + fftSize;
    const size_t referenceChannel = [&]
    {
        if (channelCount == 1)
            return size_t{0};

        double channelEnergies[2]{0.0, 0.0};
        for (size_t frame = 0; frame < sampleFrameCount; ++frame)
        {
            for (size_t channel = 0; channel < 2; ++channel)
            {
                const double sample =
                    interleavedSamples[frame * 2 + channel];
                channelEnergies[channel] += sample * sample;
            }
        }
        return channelEnergies[1] > channelEnergies[0]
            ? size_t{1}
            : size_t{0};
    }();

    juce::dsp::FFT fft(static_cast<int>(fftOrder));
    std::vector<std::vector<float>> fftBuffers(
        channelCount,
        std::vector<float>(fftSize * 2, 0.0f));
    std::vector<std::vector<float>> magnitudes(
        channelCount,
        std::vector<float>(binCount, 0.0f));
    std::vector<std::vector<float>> phases(
        channelCount,
        std::vector<float>(binCount, 0.0f));
    std::vector<float> previousReferencePhase(binCount, 0.0f);
    std::vector<float> synthesisReferencePhase(binCount, 0.0f);
    std::vector<std::vector<float>> output(
        channelCount,
        std::vector<float>(outputBufferSize, 0.0f));
    std::vector<float> windowSum(outputBufferSize, 0.0f);

    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const long long inputCentre =
            static_cast<long long>(frame * analysisHop);
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            std::vector<float>& fftBuffer = fftBuffers[channel];
            std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);

            for (size_t i = 0; i < fftSize; ++i)
            {
                const long long inputIndex =
                    inputCentre + static_cast<long long>(i) -
                    static_cast<long long>(fftSize / 2);
                if (inputIndex >= 0 &&
                    static_cast<size_t>(inputIndex) < sampleFrameCount)
                {
                    fftBuffer[i] =
                        interleavedSamples[
                            static_cast<size_t>(inputIndex) * channelCount +
                            channel] *
                        hannWindow(i);
                }
            }

            fft.performRealOnlyForwardTransform(fftBuffer.data(), true);
            for (size_t bin = 0; bin < binCount; ++bin)
            {
                const float real = fftBuffer[bin * 2];
                const float imaginary = fftBuffer[bin * 2 + 1];
                magnitudes[channel][bin] =
                    std::hypot(real, imaginary);
                phases[channel][bin] = std::atan2(imaginary, real);
            }
        }

        const std::vector<float>& referencePhase =
            phases[referenceChannel];
        if (frame == 0)
        {
            synthesisReferencePhase = referencePhase;
        }
        else
        {
            for (size_t bin = 0; bin < binCount; ++bin)
            {
                const float expectedAdvance =
                    twoPi * static_cast<float>(bin * analysisHop) /
                    static_cast<float>(fftSize);
                const float phaseDeviation = wrapPhase(
                    referencePhase[bin] -
                    previousReferencePhase[bin] -
                    expectedAdvance);
                synthesisReferencePhase[bin] +=
                    (expectedAdvance + phaseDeviation) *
                    static_cast<float>(pitchRatio);
            }
        }

        const double outputCentreValue =
            static_cast<double>(frame * analysisHop) * pitchRatio;
        if (!std::isfinite(outputCentreValue) ||
            outputCentreValue >
                static_cast<double>(outputBufferSize - outputPadding))
        {
            return {};
        }
        const size_t outputCentre = outputPadding +
            static_cast<size_t>(std::llround(outputCentreValue));
        const size_t outputStart = outputCentre - fftSize / 2;

        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            std::vector<float>& fftBuffer = fftBuffers[channel];
            for (size_t bin = 1; bin + 1 < binCount; ++bin)
            {
                const float relativePhase = wrapPhase(
                    phases[channel][bin] - referencePhase[bin]);
                const float outputPhase =
                    synthesisReferencePhase[bin] + relativePhase;
                fftBuffer[bin * 2] =
                    magnitudes[channel][bin] * std::cos(outputPhase);
                fftBuffer[bin * 2 + 1] =
                    magnitudes[channel][bin] * std::sin(outputPhase);
            }
            fftBuffer[1] = 0.0f;
            fftBuffer[fftSize + 1] = 0.0f;
            fft.performRealOnlyInverseTransform(fftBuffer.data());

            for (size_t i = 0; i < fftSize; ++i)
            {
                const size_t outputIndex = outputStart + i;
                const float window = hannWindow(i);
                output[channel][outputIndex] +=
                    fftBuffer[i] * window;
            }
        }

        for (size_t i = 0; i < fftSize; ++i)
        {
            const size_t outputIndex = outputStart + i;
            const float window = hannWindow(i);
            windowSum[outputIndex] += window * window;
        }

        previousReferencePhase = referencePhase;
    }

    std::vector<std::vector<float>> stretched(
        channelCount,
        std::vector<float>(stretchedLength, 0.0f));
    for (size_t frame = 0; frame < stretchedLength; ++frame)
    {
        const size_t outputIndex = outputPadding + frame;
        if (windowSum[outputIndex] <=
            std::numeric_limits<float>::epsilon())
        {
            return {};
        }

        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            stretched[channel][frame] =
                output[channel][outputIndex] / windowSum[outputIndex];
        }
    }

    std::vector<float> shifted(interleavedSamples.size(), 0.0f);
    for (size_t frame = 0; frame < sampleFrameCount; ++frame)
    {
        const double sourcePosition =
            static_cast<double>(frame) * pitchRatio;
        const size_t leftIndex = static_cast<size_t>(sourcePosition);
        const size_t rightIndex =
            std::min(leftIndex + 1, stretchedLength - 1);
        const float fraction = static_cast<float>(
            sourcePosition - static_cast<double>(leftIndex));
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            const float left = stretched[channel][leftIndex];
            const float right = stretched[channel][rightIndex];
            shifted[frame * channelCount + channel] =
                left + (right - left) * fraction;
        }
    }

    return shifted;
}

struct FullBandPitchShifterStream::Impl
{
    Impl(
        unsigned int configuredChannelCount,
        int configuredSemitones,
        unsigned int configuredReferenceChannel,
        size_t configuredFftOrder)
        : fftOrder(validStreamingFftOrder(configuredFftOrder)),
          fftSize(static_cast<size_t>(1) << fftOrder),
          analysisHop(fftSize / 4),
          binCount(fftSize / 2 + 1),
          outputPadding(fftSize),
          fft(static_cast<int>(fftOrder)),
          channelCount(configuredChannelCount),
          referenceChannel(configuredReferenceChannel),
          semitones(configuredSemitones),
          targetSemitones(static_cast<double>(configuredSemitones)),
          currentSemitones(static_cast<double>(configuredSemitones)),
          valid((channelCount == 1 || channelCount == 2) &&
                referenceChannel < channelCount &&
                semitones >= -12 &&
                semitones <= 12 &&
                (configuredFftOrder == 10 || configuredFftOrder == 11))
    {
        fftBuffers.assign(
            channelCount,
            std::vector<float>(fftSize * 2, 0.0f));
        magnitudes.assign(
            channelCount,
            std::vector<float>(binCount, 0.0f));
        phases.assign(
            channelCount,
            std::vector<float>(binCount, 0.0f));
        previousReferencePhase.assign(binCount, 0.0f);
        synthesisReferencePhase.assign(binCount, 0.0f);
    }

    bool processBlock(
        const std::vector<float>& interleavedInput,
        std::vector<float>& output)
    {
        output.clear();
        if (!valid || finished || failed ||
            interleavedInput.size() % channelCount != 0 ||
            interleavedInput.size() >
                inputSamples.max_size() - inputSamples.size() ||
            interleavedInput.size() / channelCount >
                std::numeric_limits<size_t>::max() - receivedFrames)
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

        while (canProcessNextFrame())
        {
            if (!processNextFrame(output))
            {
                failed = true;
                output.clear();
                return false;
            }
        }

        discardConsumedInput();
        return true;
    }

    bool canProcessNextFrame() const
    {
        if (nextAnalysisFrame >
            std::numeric_limits<size_t>::max() / analysisHop)
        {
            return false;
        }
        const size_t centre = nextAnalysisFrame * analysisHop;
        return centre <= receivedFrames &&
            fftSize / 2 <= receivedFrames - centre;
    }

    bool processNextFrame(std::vector<float>& output)
    {
        const size_t centre = nextAnalysisFrame * analysisHop;
        const size_t halfFrame = fftSize / 2;
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            std::vector<float>& fftBuffer = fftBuffers[channel];
            std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);
            for (size_t i = 0; i < fftSize; ++i)
            {
                const long long inputIndex =
                    static_cast<long long>(centre) +
                    static_cast<long long>(i) -
                    static_cast<long long>(halfFrame);
                if (inputIndex < 0 ||
                    static_cast<size_t>(inputIndex) >= receivedFrames)
                {
                    continue;
                }

                if (static_cast<size_t>(inputIndex) < inputBaseFrame)
                    return false;
                const size_t localFrame =
                    static_cast<size_t>(inputIndex) - inputBaseFrame;
                const size_t localSample =
                    localFrame * channelCount + channel;
                if (localSample >= inputSamples.size())
                    return false;

                fftBuffer[i] =
                    inputSamples[localSample] * hannWindow(i, fftSize);
            }

            fft.performRealOnlyForwardTransform(fftBuffer.data(), true);
            for (size_t bin = 0; bin < binCount; ++bin)
            {
                const float real = fftBuffer[bin * 2];
                const float imaginary = fftBuffer[bin * 2 + 1];
                magnitudes[channel][bin] =
                    std::hypot(real, imaginary);
                phases[channel][bin] = std::atan2(imaginary, real);
            }
        }

        if (dynamicParameters)
        {
            currentSemitones +=
                (targetSemitones - currentSemitones) * 0.2;
            if (std::abs(targetSemitones - currentSemitones) < 0.001)
                currentSemitones = targetSemitones;
        }
        const double ratio = std::pow(2.0, currentSemitones / 12.0);
        const float floatRatio = static_cast<float>(ratio);
        if (!std::isfinite(ratio) ||
            ratio < 0.5 ||
            ratio > 2.0 ||
            !std::isfinite(floatRatio))
        {
            return false;
        }

        const std::vector<float>& referencePhase = phases[referenceChannel];
        if (nextAnalysisFrame == 0)
        {
            synthesisReferencePhase = referencePhase;
            accumulatedOutputCentre = 0.0;
        }
        else
        {
            for (size_t bin = 0; bin < binCount; ++bin)
            {
                const float expectedAdvance =
                    twoPi * static_cast<float>(bin * analysisHop) /
                    static_cast<float>(fftSize);
                const float phaseDeviation = wrapPhase(
                    referencePhase[bin] -
                    previousReferencePhase[bin] -
                    expectedAdvance);
                synthesisReferencePhase[bin] +=
                    (expectedAdvance + phaseDeviation) * floatRatio;
            }
            accumulatedOutputCentre +=
                static_cast<double>(analysisHop) * ratio;
        }

        const double outputCentreValue = dynamicParameters
            ? accumulatedOutputCentre
            : static_cast<double>(centre) * ratio;
        if (!std::isfinite(outputCentreValue) ||
            outputCentreValue >
                static_cast<double>(
                    std::numeric_limits<size_t>::max() -
                    outputPadding -
                    fftSize))
        {
            return false;
        }
        const size_t outputCentre = outputPadding +
            static_cast<size_t>(std::llround(outputCentreValue));
        if (outputCentre < halfFrame)
            return false;
        const size_t outputStart = outputCentre - halfFrame;
        if (!accumulateFrame(outputStart))
            return false;

        previousReferencePhase = referencePhase;
        ++nextAnalysisFrame;

        const double minimumNextAdvance =
            static_cast<double>(analysisHop) * 0.5;
        const double conservativeNextCentre =
            outputCentreValue + minimumNextAdvance;
        if (!std::isfinite(conservativeNextCentre) ||
            conservativeNextCentre >
                static_cast<double>(
                    std::numeric_limits<size_t>::max() -
                    outputPadding -
                    fftSize))
        {
            return false;
        }
        const size_t safeEnd = outputPadding +
            static_cast<size_t>(std::llround(conservativeNextCentre)) -
            halfFrame;

        if (!emitAvailable(safeEnd, false, output))
            return false;
        discardConsumedInput();
        return true;
    }

    bool accumulateFrame(size_t outputStart)
    {
        if (outputStart >
                std::numeric_limits<size_t>::max() - fftSize)
        {
            return false;
        }
        const size_t outputEnd = outputStart + fftSize;
        if (outputEnd <= outputBaseFrame)
            return true;
        const size_t requiredFrames = outputEnd - outputBaseFrame;
        if (requiredFrames > stretchedWindowSum.size())
        {
            stretchedWindowSum.resize(requiredFrames, 0.0f);
            if (requiredFrames >
                std::numeric_limits<size_t>::max() / channelCount)
            {
                return false;
            }
            stretchedSamples.resize(
                requiredFrames * channelCount,
                0.0f);
        }

        const size_t firstFrameIndex =
            outputStart < outputBaseFrame
            ? outputBaseFrame - outputStart
            : 0;
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            std::vector<float>& fftBuffer = fftBuffers[channel];
            for (size_t bin = 1; bin + 1 < binCount; ++bin)
            {
                const float relativePhase = wrapPhase(
                    phases[channel][bin] -
                    phases[referenceChannel][bin]);
                const float outputPhase =
                    synthesisReferencePhase[bin] + relativePhase;
                fftBuffer[bin * 2] =
                    magnitudes[channel][bin] * std::cos(outputPhase);
                fftBuffer[bin * 2 + 1] =
                    magnitudes[channel][bin] * std::sin(outputPhase);
            }
            fftBuffer[1] = 0.0f;
            fftBuffer[fftSize + 1] = 0.0f;
            fft.performRealOnlyInverseTransform(fftBuffer.data());

            for (size_t i = firstFrameIndex; i < fftSize; ++i)
            {
                const size_t localFrame =
                    outputStart + i - outputBaseFrame;
                stretchedSamples[localFrame * channelCount + channel] +=
                    fftBuffer[i] * hannWindow(i, fftSize);
            }
        }

        for (size_t i = firstFrameIndex; i < fftSize; ++i)
        {
            const size_t localFrame =
                outputStart + i - outputBaseFrame;
            const float window = hannWindow(i, fftSize);
            stretchedWindowSum[localFrame] += window * window;
        }
        return true;
    }

    float readStretchedSample(size_t frame, unsigned int channel) const
    {
        if (frame < outputBaseFrame)
            return 0.0f;
        const size_t localFrame = frame - outputBaseFrame;
        if (localFrame >= stretchedWindowSum.size() ||
            localFrame * channelCount + channel >=
                stretchedSamples.size() ||
            stretchedWindowSum[localFrame] <=
                std::numeric_limits<float>::epsilon())
        {
            return 0.0f;
        }
        return stretchedSamples[localFrame * channelCount + channel] /
            stretchedWindowSum[localFrame];
    }

    bool emitAvailable(
        size_t safeEnd,
        bool isFinal,
        std::vector<float>& output)
    {
        size_t finalStretchLength = 0;
        if (isFinal)
        {
            const double remainingFrames =
                static_cast<double>(receivedFrames - nextOutputFrame);
            const double finalLength = dynamicParameters
                ? sourcePosition + remainingFrames *
                    std::pow(2.0, currentSemitones / 12.0)
                : static_cast<double>(receivedFrames) *
                    std::pow(2.0, currentSemitones / 12.0);
            if (!std::isfinite(finalLength) ||
                finalLength < 1.0 ||
                finalLength >
                    static_cast<double>(
                        std::numeric_limits<size_t>::max()))
            {
                return false;
            }
            finalStretchLength =
                static_cast<size_t>(std::ceil(finalLength));
        }

        while (nextOutputFrame < receivedFrames)
        {
            const double leftValue = sourcePosition;
            if (!std::isfinite(leftValue) || leftValue < 0.0 ||
                leftValue >
                    static_cast<double>(
                        std::numeric_limits<size_t>::max() - 1))
            {
                return false;
            }
            const size_t leftIndex =
                static_cast<size_t>(std::floor(leftValue));
            const size_t rightIndex = isFinal
                ? std::min(leftIndex + 1, finalStretchLength - 1)
                : leftIndex + 1;
            if (!isFinal &&
                (safeEnd < outputPadding ||
                 outputPadding + rightIndex >= safeEnd))
            {
                break;
            }

            const size_t inputFrameOffset =
                nextOutputFrame - inputBaseFrame;
            if (inputFrameOffset >= receivedFrames - inputBaseFrame)
                return false;
            const float interpolation = static_cast<float>(
                leftValue - static_cast<double>(leftIndex));
            const float wetMix = static_cast<float>(std::min(
                1.0,
                std::abs(currentSemitones) / 0.25));
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                const float drySample =
                    inputSamples[inputFrameOffset * channelCount + channel];
                const float left =
                    readStretchedSample(outputPadding + leftIndex, channel);
                const float right =
                    readStretchedSample(outputPadding + rightIndex, channel);
                const float wetSample =
                    left + (right - left) * interpolation;
                output.push_back(
                    drySample + (wetSample - drySample) * wetMix);
            }

            ++nextOutputFrame;
            sourcePosition +=
                std::pow(2.0, currentSemitones / 12.0);
        }

        discardOutput();
        return true;
    }

    void discardConsumedInput()
    {
        const size_t nextCentre =
            nextAnalysisFrame <=
                    std::numeric_limits<size_t>::max() / analysisHop
            ? nextAnalysisFrame * analysisHop
            : receivedFrames;
        const size_t firstNeededForAnalysis =
            nextCentre > fftSize / 2
            ? nextCentre - fftSize / 2
            : 0;
        const size_t firstNeeded =
            std::min(firstNeededForAnalysis, nextOutputFrame);
        if (firstNeeded <= inputBaseFrame)
            return;

        const size_t discardFrames = firstNeeded - inputBaseFrame;
        const size_t discardSamples = discardFrames * channelCount;
        inputSamples.erase(
            inputSamples.begin(),
            inputSamples.begin() +
                static_cast<std::ptrdiff_t>(discardSamples));
        inputBaseFrame = firstNeeded;
    }

    void discardOutput()
    {
        if (sourcePosition < 0.0 ||
            sourcePosition >
                static_cast<double>(
                    std::numeric_limits<size_t>::max() - outputPadding))
        {
            return;
        }
        const size_t firstNeeded =
            outputPadding + static_cast<size_t>(std::floor(sourcePosition));
        if (firstNeeded <= outputBaseFrame)
            return;

        const size_t discardFrames = std::min(
            firstNeeded - outputBaseFrame,
            stretchedWindowSum.size());
        const size_t discardSamples = discardFrames * channelCount;
        stretchedSamples.erase(
            stretchedSamples.begin(),
            stretchedSamples.begin() +
                static_cast<std::ptrdiff_t>(discardSamples));
        stretchedWindowSum.erase(
            stretchedWindowSum.begin(),
            stretchedWindowSum.begin() +
                static_cast<std::ptrdiff_t>(discardFrames));
        outputBaseFrame += discardFrames;
    }

    bool setSemitones(int updatedSemitones)
    {
        if (!valid || finished || failed ||
            updatedSemitones < -12 ||
            updatedSemitones > 12)
        {
            return false;
        }

        targetSemitones = static_cast<double>(updatedSemitones);
        if (nextAnalysisFrame == 0)
        {
            currentSemitones = targetSemitones;
            semitones = updatedSemitones;
        }
        else if (updatedSemitones != semitones)
        {
            dynamicParameters = true;
            semitones = updatedSemitones;
        }
        return true;
    }

    bool finish(std::vector<float>& output)
    {
        output.clear();
        if (!valid || finished || failed)
            return false;

        if (receivedFrames == 0)
        {
            finished = true;
            return true;
        }

        const size_t targetFrame =
            receivedFrames / analysisHop +
            (receivedFrames % analysisHop == 0 ? 0 : 1);
        while (nextAnalysisFrame <= targetFrame)
        {
            if (!processPaddedFrame())
            {
                failed = true;
                output.clear();
                return false;
            }
        }

        const size_t framesToEmit =
            receivedFrames - nextOutputFrame;
        if (framesToEmit >
                std::numeric_limits<size_t>::max() / channelCount ||
            !emitAvailable(
                std::numeric_limits<size_t>::max(),
                true,
                output) ||
            output.size() != framesToEmit * channelCount)
        {
            failed = true;
            output.clear();
            return false;
        }

        finished = true;
        inputSamples.clear();
        stretchedSamples.clear();
        stretchedWindowSum.clear();
        return true;
    }

    bool processPaddedFrame()
    {
        const size_t centre = nextAnalysisFrame * analysisHop;
        const size_t halfFrame = fftSize / 2;
        for (size_t channel = 0; channel < channelCount; ++channel)
        {
            std::vector<float>& fftBuffer = fftBuffers[channel];
            std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);
            for (size_t i = 0; i < fftSize; ++i)
            {
                const long long inputIndex =
                    static_cast<long long>(centre) +
                    static_cast<long long>(i) -
                    static_cast<long long>(halfFrame);
                if (inputIndex < 0 ||
                    static_cast<size_t>(inputIndex) >= receivedFrames)
                    continue;
                if (static_cast<size_t>(inputIndex) < inputBaseFrame)
                    return false;

                const size_t localFrame =
                    static_cast<size_t>(inputIndex) - inputBaseFrame;
                const size_t localSample =
                    localFrame * channelCount + channel;
                if (localSample >= inputSamples.size())
                    return false;
                fftBuffer[i] =
                    inputSamples[localSample] * hannWindow(i, fftSize);
            }
            fft.performRealOnlyForwardTransform(fftBuffer.data(), true);
            for (size_t bin = 0; bin < binCount; ++bin)
            {
                const float real = fftBuffer[bin * 2];
                const float imaginary = fftBuffer[bin * 2 + 1];
                magnitudes[channel][bin] =
                    std::hypot(real, imaginary);
                phases[channel][bin] = std::atan2(imaginary, real);
            }
        }

        if (dynamicParameters)
        {
            currentSemitones +=
                (targetSemitones - currentSemitones) * 0.2;
            if (std::abs(targetSemitones - currentSemitones) < 0.001)
                currentSemitones = targetSemitones;
        }
        const double ratio = std::pow(2.0, currentSemitones / 12.0);
        const float floatRatio = static_cast<float>(ratio);
        const std::vector<float>& referencePhase = phases[referenceChannel];
        if (nextAnalysisFrame == 0)
        {
            synthesisReferencePhase = referencePhase;
            accumulatedOutputCentre = 0.0;
        }
        else
        {
            for (size_t bin = 0; bin < binCount; ++bin)
            {
                const float expectedAdvance =
                    twoPi * static_cast<float>(bin * analysisHop) /
                    static_cast<float>(fftSize);
                const float phaseDeviation = wrapPhase(
                    referencePhase[bin] -
                    previousReferencePhase[bin] -
                    expectedAdvance);
                synthesisReferencePhase[bin] +=
                    (expectedAdvance + phaseDeviation) * floatRatio;
            }
            accumulatedOutputCentre +=
                static_cast<double>(analysisHop) * ratio;
        }

        const double outputCentreValue = dynamicParameters
            ? accumulatedOutputCentre
            : static_cast<double>(centre) * ratio;
        if (!std::isfinite(outputCentreValue))
            return false;
        const size_t outputCentre = outputPadding +
            static_cast<size_t>(std::llround(outputCentreValue));
        if (outputCentre < halfFrame ||
            !accumulateFrame(outputCentre - halfFrame))
        {
            return false;
        }
        previousReferencePhase = referencePhase;
        ++nextAnalysisFrame;
        return true;
    }

    size_t fftOrder;
    size_t fftSize;
    size_t analysisHop;
    size_t binCount;
    size_t outputPadding;
    juce::dsp::FFT fft;
    unsigned int channelCount;
    unsigned int referenceChannel;
    int semitones;
    double targetSemitones;
    double currentSemitones;
    bool valid;
    bool finished = false;
    bool failed = false;
    bool dynamicParameters = false;
    std::vector<float> inputSamples;
    size_t inputBaseFrame = 0;
    size_t receivedFrames = 0;
    size_t nextAnalysisFrame = 0;
    size_t nextOutputFrame = 0;
    double sourcePosition = 0.0;
    double accumulatedOutputCentre = 0.0;
    std::vector<std::vector<float>> fftBuffers;
    std::vector<std::vector<float>> magnitudes;
    std::vector<std::vector<float>> phases;
    std::vector<float> previousReferencePhase;
    std::vector<float> synthesisReferencePhase;
    std::vector<float> stretchedSamples;
    std::vector<float> stretchedWindowSum;
    size_t outputBaseFrame = 0;
};

FullBandPitchShifterStream::FullBandPitchShifterStream(
    unsigned int channelCount,
    int semitones,
    unsigned int referenceChannel,
    size_t configuredFftOrder)
    : impl(std::make_unique<Impl>(
          channelCount,
          semitones,
          referenceChannel,
          configuredFftOrder))
{
}

FullBandPitchShifterStream::~FullBandPitchShifterStream() = default;

FullBandPitchShifterStream::FullBandPitchShifterStream(
    FullBandPitchShifterStream&&) noexcept = default;

FullBandPitchShifterStream& FullBandPitchShifterStream::operator=(
    FullBandPitchShifterStream&&) noexcept = default;

bool FullBandPitchShifterStream::isValid() const
{
    return impl != nullptr && impl->valid;
}

bool FullBandPitchShifterStream::processBlock(
    const std::vector<float>& interleavedInput,
    std::vector<float>& output)
{
    return impl != nullptr &&
        impl->processBlock(interleavedInput, output);
}

bool FullBandPitchShifterStream::setSemitones(int semitones)
{
    return impl != nullptr && impl->setSemitones(semitones);
}

bool FullBandPitchShifterStream::finish(std::vector<float>& output)
{
    return impl != nullptr && impl->finish(output);
}
