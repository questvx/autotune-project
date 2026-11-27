#include "PitchFrameStabilizer.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
constexpr float minimumPitchConfidence = 0.75f;
constexpr float minimumTargetChangeAdvantageCents = 20.0f;
constexpr size_t minimumTargetChangeFrames = 4;
}

TrackedPitchFrame PitchFrameStabilizer::makeTrackedFrame(
    const PitchAnalysisResult& analysis,
    float minFrequency,
    float maxFrequency)
{
    TrackedPitchFrame tracked;
    tracked.confidence = analysis.pitchResult.correlation;
    if (std::isfinite(analysis.pitchResult.frequency) &&
        analysis.pitchResult.frequency >= minFrequency &&
        analysis.pitchResult.frequency <= maxFrequency &&
        analysis.pitchResult.correlation >= minimumPitchConfidence &&
        analysis.targetNote.midi >= 0 &&
        std::isfinite(analysis.targetFrequency) &&
        analysis.targetFrequency > 0.0f)
    {
        tracked.voiced = true;
        tracked.frequency = analysis.pitchResult.frequency;
        tracked.targetNote = analysis.targetNote;
        tracked.targetFrequency = analysis.targetFrequency;
    }

    return tracked;
}

TrackedPitchFrame PitchFrameStabilizer::stabilizeLocalFrame(
    const TrackedPitchFrame* previous,
    TrackedPitchFrame current,
    const TrackedPitchFrame* next)
{
    if (previous == nullptr ||
        next == nullptr ||
        !previous->voiced ||
        !next->voiced ||
        previous->targetNote.midi != next->targetNote.midi)
    {
        return current;
    }

    const float neighborFrequency = std::sqrt(
        previous->frequency * next->frequency);
    const float neighborDeviation = std::abs(
        1200.0f * std::log2(previous->frequency / next->frequency));
    if (neighborDeviation > 100.0f)
        return current;

    if (!current.voiced)
    {
        current = *previous;
        current.frequency = neighborFrequency;
        current.confidence = std::min(
            previous->confidence,
            next->confidence);
        return current;
    }

    const float currentDeviation = std::abs(
        1200.0f * std::log2(current.frequency / neighborFrequency));
    const bool isolatedTargetFlip =
        current.targetNote.midi != previous->targetNote.midi &&
        currentDeviation <= 150.0f;
    const bool octaveOutlier = currentDeviation >= 600.0f;
    if (isolatedTargetFlip || octaveOutlier)
    {
        current.targetNote = previous->targetNote;
        current.targetFrequency = previous->targetFrequency;
        if (octaveOutlier)
            current.frequency = neighborFrequency;
    }

    return current;
}

TrackedPitchFrame PitchFrameStabilizerState::process(
    TrackedPitchFrame frame)
{
    if (!frame.voiced)
    {
        ++unvoicedFrameCount;
        candidateTargetMidi = -1;
        candidateFrameCount = 0;
        if (unvoicedFrameCount > 2)
        {
            acceptedTargetMidi = -1;
            acceptedTargetFrequency = 0.0f;
        }
        return frame;
    }

    unvoicedFrameCount = 0;
    if (acceptedTargetMidi < 0)
    {
        acceptedTargetMidi = frame.targetNote.midi;
        acceptedTargetFrequency = frame.targetFrequency;
        candidateTargetMidi = -1;
        candidateFrameCount = 0;
        return frame;
    }

    if (frame.targetNote.midi == acceptedTargetMidi)
    {
        candidateTargetMidi = -1;
        candidateFrameCount = 0;
        return frame;
    }

    const float acceptedTargetDeviationCents = std::abs(
        1200.0f * std::log2(frame.frequency / acceptedTargetFrequency));
    const float currentTargetDeviationCents = std::abs(
        1200.0f * std::log2(frame.frequency / frame.targetFrequency));
    const float targetChangeAdvantageCents =
        acceptedTargetDeviationCents - currentTargetDeviationCents;
    if (acceptedTargetDeviationCents >= 250.0f &&
        targetChangeAdvantageCents >= 100.0f)
    {
        acceptedTargetMidi = frame.targetNote.midi;
        acceptedTargetFrequency = frame.targetFrequency;
        candidateTargetMidi = -1;
        candidateFrameCount = 0;
        return frame;
    }

    if (targetChangeAdvantageCents < minimumTargetChangeAdvantageCents)
    {
        candidateTargetMidi = -1;
        candidateFrameCount = 0;
        frame.targetNote.midi = acceptedTargetMidi;
        frame.targetFrequency = acceptedTargetFrequency;
        return frame;
    }

    if (frame.targetNote.midi == candidateTargetMidi)
    {
        ++candidateFrameCount;
    }
    else
    {
        candidateTargetMidi = frame.targetNote.midi;
        candidateTargetFrequency = frame.targetFrequency;
        candidateFrameCount = 1;
    }

    if (candidateFrameCount >= minimumTargetChangeFrames)
    {
        acceptedTargetMidi = candidateTargetMidi;
        acceptedTargetFrequency = candidateTargetFrequency;
        candidateTargetMidi = -1;
        candidateFrameCount = 0;
    }
    else
    {
        frame.targetNote.midi = acceptedTargetMidi;
        frame.targetFrequency = acceptedTargetFrequency;
    }

    return frame;
}

void PitchFrameStabilizerState::reset()
{
    acceptedTargetMidi = -1;
    acceptedTargetFrequency = 0.0f;
    candidateTargetMidi = -1;
    candidateTargetFrequency = 0.0f;
    candidateFrameCount = 0;
    unvoicedFrameCount = 0;
}

std::vector<TrackedPitchFrame> PitchFrameStabilizer::stabilize(
    const std::vector<PitchAnalysisResult>& analysis,
    float minFrequency,
    float maxFrequency)
{
    std::vector<TrackedPitchFrame> rawFrames;
    rawFrames.reserve(analysis.size());
    for (const PitchAnalysisResult& frame : analysis)
    {
        rawFrames.push_back(
            makeTrackedFrame(frame, minFrequency, maxFrequency));
    }

    std::vector<TrackedPitchFrame> locallyStabilized = rawFrames;
    for (size_t i = 0; i < rawFrames.size(); ++i)
    {
        const TrackedPitchFrame* previous =
            i > 0 ? &rawFrames[i - 1] : nullptr;
        const TrackedPitchFrame* next =
            i + 1 < rawFrames.size() ? &rawFrames[i + 1] : nullptr;
        locallyStabilized[i] = stabilizeLocalFrame(
            previous,
            rawFrames[i],
            next);
    }

    std::vector<TrackedPitchFrame> stabilizedFrames;
    stabilizedFrames.reserve(locallyStabilized.size());
    PitchFrameStabilizerState state;
    for (TrackedPitchFrame frame : locallyStabilized)
        stabilizedFrames.push_back(state.process(frame));

    return stabilizedFrames;
}
