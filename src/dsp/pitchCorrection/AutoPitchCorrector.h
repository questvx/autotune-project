#pragma once

#include "../pitchAnalysis/PitchAnalysisResult.h"
#include "../../scale/Scale.h"

#include <cstddef>
#include <memory>
#include <vector>

struct PitchCorrectionFrameDiagnostics
{
    float trackedFrequency = 0.0f;
    float confidence = 0.0f;
    int targetMidi = -1;
    float targetFrequency = 0.0f;
    float smoothedTargetFrequency = 0.0f;
    float requestedCorrectionCents = 0.0f;
    float smoothedCorrectionCents = 0.0f;
    float pitchRatio = 1.0f;
    int phaseShiftSamples = 0;
    int phaseShiftSearchLimitSamples = 0;
    float phaseAlignmentCorrelation = 0.0f;
    float preservedVibratoCents = 0.0f;
    bool voiced = false;
    bool pitchShiftApplied = false;
    bool phaseAlignmentValid = false;
    bool phaseShiftAtSearchLimit = false;
};

struct AutoPitchCorrectionResult
{
    std::vector<float> samples;
    std::vector<PitchAnalysisResult> frameAnalysis;
    std::vector<PitchCorrectionFrameDiagnostics> frameDiagnostics;
};

class AutoPitchCorrector
{
public:
    static AutoPitchCorrectionResult processInterleaved(
        const std::vector<float>& interleavedSamples,
        unsigned int channelCount,
        float sampleRate,
        const Scale& scale,
        size_t frameSize,
        size_t hopSize,
        float minFrequency,
        float maxFrequency,
        float retuneSpeed,
        bool phaseAlignmentEnabled = true,
        bool phaseContinuityEnabled = true,
        float flexTune = 0.0f,
        float naturalVibrato = 0.0f,
        float humanize = 0.0f
    );

    static AutoPitchCorrectionResult process(
        const std::vector<float>& samples,
        float sampleRate,
        const Scale& scale,
        size_t frameSize,
        size_t hopSize,
        float minFrequency,
        float maxFrequency,
        float retuneSpeed,
        bool phaseAlignmentEnabled = true,
        bool phaseContinuityEnabled = true,
        float flexTune = 0.0f,
        float naturalVibrato = 0.0f,
        float humanize = 0.0f
    );
};

class AutoPitchCorrectorStream
{
public:
    AutoPitchCorrectorStream(
        unsigned int channelCount,
        unsigned int referenceChannel,
        float sampleRate,
        const Scale& scale,
        size_t frameSize,
        size_t hopSize,
        float minFrequency,
        float maxFrequency,
        float retuneSpeed,
        bool phaseAlignmentEnabled = true,
        bool phaseContinuityEnabled = true,
        float flexTune = 0.0f,
        float naturalVibrato = 0.0f,
        float humanize = 0.0f,
        int transposeSemitones = 0,
        bool frameLookaheadStabilization = true,
        size_t pitchDetectionSampleStride = 1);
    ~AutoPitchCorrectorStream();

    AutoPitchCorrectorStream(const AutoPitchCorrectorStream&) = delete;
    AutoPitchCorrectorStream& operator=(
        const AutoPitchCorrectorStream&) = delete;
    AutoPitchCorrectorStream(AutoPitchCorrectorStream&&) noexcept;
    AutoPitchCorrectorStream& operator=(
        AutoPitchCorrectorStream&&) noexcept;

    bool isValid() const;
    bool prepareRealtime(
        size_t maximumInputFrames,
        AutoPitchCorrectionResult& output);
    bool processBlock(
        const std::vector<float>& interleavedInput,
        AutoPitchCorrectionResult& output);
    bool setParameters(
        const Scale& scale,
        float retuneSpeed,
        float flexTune,
        float naturalVibrato,
        float humanize);
    bool setTransposeSemitones(int transposeSemitones);
    bool setFrequencyRange(float minFrequency, float maxFrequency);
    void reset() noexcept;
    bool finish(AutoPitchCorrectionResult& output);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
