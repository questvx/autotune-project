#include "PitchDetector.h"

#include <algorithm>
#include <cmath>
#include <limits>

bool PitchDetector::prepareRealtime(size_t maximumFrameSize)
{
    if (maximumFrameSize == 0 ||
        maximumFrameSize >= correlationResult.max_size() ||
        maximumFrameSize >= squaredEnergyPrefix.max_size())
        return false;

    correlationResult.reserve(maximumFrameSize);
    squaredEnergyPrefix.reserve(maximumFrameSize + 1);
    return true;
}

PitchResult PitchDetector::detectPitch(
    const AudioFrame& frame,
    float sampleRate,
    float minFrequency,
    float maxFrequency,
    size_t correlationSampleStride)
{
    if (correlationSampleStride == 0)
        return {0.0f, 0.0f};

    const bool containsSignal = std::any_of(
        frame.frameSamples.begin(),
        frame.frameSamples.end(),
        [](float sample)
        {
            return std::abs(sample) >
                std::numeric_limits<float>::epsilon();
        });
    if (!containsSignal)
        return {0.0f, 0.0f};

    if (frame.frameSamples.size() < 2)
        return {0.0f, 0.0f};

    size_t minLag = static_cast<size_t>(
        sampleRate / maxFrequency);
    size_t maxLag = static_cast<size_t>(
        sampleRate / minFrequency);

    // Handle edge case
    if (maxLag >= frame.frameSamples.size())
    {
        maxLag = frame.frameSamples.size() - 1;
    }

    if (minLag == 0 || minLag > maxLag)
        return {0.0f, 0.0f};

    squaredEnergyPrefix.resize(frame.frameSamples.size() + 1);
    squaredEnergyPrefix[0] = 0.0;
    for (size_t i = 0; i < frame.frameSamples.size(); ++i)
    {
        const double sample = frame.frameSamples[i];
        squaredEnergyPrefix[i + 1] =
            squaredEnergyPrefix[i] + sample * sample;
    }

    correlationResult.resize(maxLag - minLag + 1);
    const float threshold = 0.75f; // Threshold for correlation

    for (size_t lag = minLag; lag <= maxLag; ++lag)
    {
        float correlation = 0.0f;
        size_t comparedSamples = 0;
        for (size_t i = 0;
             i < frame.frameSamples.size() - lag;
             i += correlationSampleStride)
        {
            correlation += frame.frameSamples[i] *
                frame.frameSamples[i + lag];
            ++comparedSamples;
        }
        if (comparedSamples == 0)
            continue;
        correlation *= static_cast<float>(
            frame.frameSamples.size() - lag) /
            static_cast<float>(comparedSamples);

        const double energy1 =
            squaredEnergyPrefix[frame.frameSamples.size() - lag];
        const double energy2 =
            squaredEnergyPrefix.back() - squaredEnergyPrefix[lag];
        float normalizedCorrelation = 0.0f;
        if (energy1 > 0.0f && energy2 > 0.0f)
        {
            normalizedCorrelation = static_cast<float>(
                correlation / std::sqrt(energy1 * energy2));
        }
        if (correlationSampleStride > 1)
        {
            normalizedCorrelation = std::max(
                -1.0f,
                std::min(1.0f, normalizedCorrelation));
        }
        correlationResult[lag - minLag] = normalizedCorrelation;
    }

    auto maxIt = std::max_element(
        correlationResult.begin(),
        correlationResult.end());
    size_t maxIndex = static_cast<size_t>(
        std::distance(correlationResult.begin(), maxIt));
    float maxCorrelation = *maxIt;

    const float peakThreshold = std::max(threshold, maxCorrelation * 0.9f);
    for (size_t i = 1; i + 1 < correlationResult.size(); ++i)
    {
        const float candidate = correlationResult[i];
        if (candidate >= peakThreshold &&
            candidate >= correlationResult[i - 1] &&
            candidate > correlationResult[i + 1])
        {
            maxIndex = i;
            break;
        }
    }

    float bestLag = static_cast<float>(minLag + maxIndex);

    // Interpolation
    if (maxIndex > 0 && maxIndex < correlationResult.size() - 1)
    {
        float y0 = correlationResult[maxIndex - 1];
        float y1 = correlationResult[maxIndex];
        float y2 = correlationResult[maxIndex + 1];

        float denominator = y0 - 2.0f * y1 + y2;

        if (denominator != 0.0f)
        {
            float delta = 0.5f * (y0 - y2) / denominator;
            bestLag += delta;
        }
    }

    if (maxCorrelation < threshold)
    {
        return PitchResult{0.0f, maxCorrelation};
    }

    float detectedPitch = sampleRate / bestLag;

    // std::cout << "Best lag: " << bestLag << "\n";
    // std::cout << "Detected pitch: " << detectedPitch << " Hz\n";
    // std::cout << "Correlation: " << maxCorrelation << "\n";

    PitchResult result;
    result.frequency = detectedPitch;
    result.correlation = maxCorrelation;

    return result;
}