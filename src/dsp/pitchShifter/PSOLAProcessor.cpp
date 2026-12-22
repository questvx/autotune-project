#include "PSOLAProcessor.h"
#include "PSOLAGrain.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

std::vector<float> PSOLAProcessor::process(
    const std::vector<float>& samples,
    const std::vector<int>& pitchMarks,
    float pitchRatio,
    int period)
{
    std::vector<float> output;
    std::vector<int> analysisMarks;
    std::vector<float> paddedOutput;
    std::vector<float> windowSum;
    std::vector<float> grainScratch;
    std::vector<float> sourceGrainScratch;
    if (!samples.empty() && period > 0 && std::isfinite(pitchRatio) &&
        pitchRatio > 0.0f)
    {
        const double halfLength =
            std::ceil(static_cast<double>(period) / pitchRatio);
        if (std::isfinite(halfLength) &&
            halfLength <= static_cast<double>(
                std::numeric_limits<size_t>::max() / 2))
        {
            const size_t half = static_cast<size_t>(halfLength);
            const size_t padding = half;
            if (padding <=
                (std::numeric_limits<size_t>::max() -
                 samples.size() - 1) / 2)
            {
                paddedOutput.reserve(samples.size() + 2 * padding + 1);
                windowSum.reserve(samples.size() + 2 * padding + 1);
                grainScratch.reserve(2 * half + 1);
                sourceGrainScratch.reserve(
                    static_cast<size_t>(period) * 2 + 1);
                analysisMarks.reserve(pitchMarks.size());
                output.reserve(samples.size());
            }
        }
    }
    if (!processRealtime(
            samples,
            pitchMarks,
            pitchRatio,
            period,
            output,
            analysisMarks,
            paddedOutput,
            windowSum,
            grainScratch,
            sourceGrainScratch))
        output.clear();
    return output;
}

bool PSOLAProcessor::processRealtime(
    const std::vector<float>& samples,
    const std::vector<int>& pitchMarks,
    float pitchRatio,
    int period,
    std::vector<float>& result,
    std::vector<int>& analysisMarks,
    std::vector<float>& output,
    std::vector<float>& windowSum,
    std::vector<float>& grainScratch,
    std::vector<float>& sourceGrainScratch)
{
    result.clear();
    analysisMarks.clear();
    output.clear();
    windowSum.clear();
    grainScratch.clear();
    sourceGrainScratch.clear();

    if (samples.empty() ||
        pitchMarks.empty() ||
        !std::isfinite(pitchRatio) ||
        pitchRatio <= 0.0f ||
        period <= 0)
    {
        return false;
    }

    if (analysisMarks.capacity() < pitchMarks.size())
        return false;
    for (int pitchMark : pitchMarks)
    {
        if (pitchMark >= 0 &&
            static_cast<size_t>(pitchMark) < samples.size())
        {
            analysisMarks.push_back(pitchMark);
        }
    }

    if (analysisMarks.empty())
        return false;

    std::sort(analysisMarks.begin(), analysisMarks.end());
    analysisMarks.erase(
        std::unique(analysisMarks.begin(), analysisMarks.end()),
        analysisMarks.end());

    const double synthesisPeriod =
        static_cast<double>(period) / pitchRatio;
    if (!std::isfinite(synthesisPeriod) ||
        synthesisPeriod < 1.0 ||
        synthesisPeriod >
            static_cast<double>(std::numeric_limits<size_t>::max() / 2))
        return false;

    const size_t synthesisHalfLength =
        static_cast<size_t>(std::ceil(synthesisPeriod));
    const size_t padding = synthesisHalfLength;
    if (samples.size() == std::numeric_limits<size_t>::max() ||
        padding >
            (std::numeric_limits<size_t>::max() - samples.size() - 1) / 2)
        return false;

    const size_t paddedSize = samples.size() + 2 * padding + 1;
    const size_t grainSize = 2 * synthesisHalfLength + 1;
    const size_t sourceGrainSize =
        static_cast<size_t>(period) * 2 + 1;
    if (output.capacity() < paddedSize ||
        windowSum.capacity() < paddedSize ||
        grainScratch.capacity() < grainSize ||
        sourceGrainScratch.capacity() < sourceGrainSize ||
        result.capacity() < samples.size())
        return false;
    output.assign(paddedSize, 0.0f);
    windowSum.assign(paddedSize, 0.0f);

    double outputPosition = analysisMarks.front();
    size_t sourceMarkIndex = 0;

    while (outputPosition < static_cast<double>(samples.size()))
    {
        const size_t roundedPosition =
            static_cast<size_t>(std::round(outputPosition));

        while (sourceMarkIndex + 1 < analysisMarks.size() &&
               static_cast<size_t>(analysisMarks[sourceMarkIndex + 1]) <=
                   roundedPosition)
        {
            ++sourceMarkIndex;
        }

        if (sourceMarkIndex + 1 < analysisMarks.size())
        {
            const size_t currentMark =
                static_cast<size_t>(analysisMarks[sourceMarkIndex]);
            const size_t nextMark =
                static_cast<size_t>(analysisMarks[sourceMarkIndex + 1]);
            const size_t currentDistance = roundedPosition >= currentMark
                ? roundedPosition - currentMark
                : currentMark - roundedPosition;
            const size_t nextDistance = roundedPosition >= nextMark
                ? roundedPosition - nextMark
                : nextMark - roundedPosition;
            if (nextDistance < currentDistance)
                ++sourceMarkIndex;
        }

        if (!PSOLAGrain::extract(
                samples,
                analysisMarks[sourceMarkIndex],
                period,
                synthesisHalfLength,
                grainScratch,
                sourceGrainScratch))
        {
            outputPosition += synthesisPeriod;
            continue;
        }

        const size_t outputStart = roundedPosition;

        for (size_t i = 0; i < grainScratch.size(); ++i)
        {
            const size_t outputIndex = outputStart + i;

            output[outputIndex] += grainScratch[i];
            windowSum[outputIndex] +=
                PSOLAGrain::hannWindow(i, grainScratch.size());
        }

        outputPosition += synthesisPeriod;
    }

    for (size_t i = 0; i < output.size(); ++i)
    {
        if (windowSum[i] > std::numeric_limits<float>::epsilon())
            output[i] /= windowSum[i];
    }

    result.resize(samples.size());
    std::copy_n(
        output.begin() + static_cast<std::ptrdiff_t>(padding),
        samples.size(),
        result.begin());
    return true;
}