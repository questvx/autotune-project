//PitchAnalyzer.h

#pragma once

#include "../PitchAnalysisResult.h"
#include "../pitchDetector/PitchDetector.h"
#include "../../frameGenerator/AudioFrame.h"
#include "../../../scale/Scale.h"

#include <cstddef>

class PitchAnalyzer
{
public:
    bool prepareRealtime(size_t maximumFrameSize);
    PitchAnalysisResult analyze(
        const AudioFrame& frame,
        float sampleRate,
        float minFrequency,
        float maxFrequency,
        const Scale& scale,
        size_t correlationSampleStride = 1
    );

private:
    PitchDetector pitchDetector;
};