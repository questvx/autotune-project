#pragma once

#include "../pitchAnalysis/PitchAnalysisResult.h"

#include <cstddef>
#include <vector>

struct TrackedPitchFrame
{
    bool voiced = false;
    float frequency = 0.0f;
    float confidence = 0.0f;
    Note targetNote = {-1, "Invalid", 0.0f};
    float targetFrequency = 0.0f;
};

class PitchFrameStabilizer
{
public:
    static TrackedPitchFrame makeTrackedFrame(
        const PitchAnalysisResult& analysis,
        float minFrequency,
        float maxFrequency);

    static TrackedPitchFrame stabilizeLocalFrame(
        const TrackedPitchFrame* previous,
        TrackedPitchFrame current,
        const TrackedPitchFrame* next);

    static std::vector<TrackedPitchFrame> stabilize(
        const std::vector<PitchAnalysisResult>& analysis,
        float minFrequency,
        float maxFrequency);
};

class PitchFrameStabilizerState
{
public:
    TrackedPitchFrame process(TrackedPitchFrame frame);
    void reset();

private:
    int acceptedTargetMidi = -1;
    float acceptedTargetFrequency = 0.0f;
    int candidateTargetMidi = -1;
    float candidateTargetFrequency = 0.0f;
    std::size_t candidateFrameCount = 0;
    std::size_t unvoicedFrameCount = 0;
};
