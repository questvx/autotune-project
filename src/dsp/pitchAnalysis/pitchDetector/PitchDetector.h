// PitchDetector.h
#pragma once
#include "../../frameGenerator/AudioFrame.h"
#include "PitchResult.h"

#include <cstddef>
#include <vector>

class PitchDetector
{
public:
    bool prepareRealtime(size_t maximumFrameSize);
    PitchResult detectPitch(
        const AudioFrame& frame,
        float sampleRate,
        float minFrequency,
        float maxFrequency,
        size_t correlationSampleStride = 1);

private:
    std::vector<float> correlationResult;
    std::vector<double> squaredEnergyPrefix;
};