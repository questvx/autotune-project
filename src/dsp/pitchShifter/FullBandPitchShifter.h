#pragma once

#include <cstddef>
#include <memory>
#include <vector>

class FullBandPitchShifter
{
public:
    static std::vector<float> processInterleaved(
        const std::vector<float>& interleavedSamples,
        unsigned int channelCount,
        int semitones);
};

class FullBandPitchShifterStream
{
public:
    FullBandPitchShifterStream(
        unsigned int channelCount,
        int semitones,
        unsigned int referenceChannel = 0,
        size_t configuredFftOrder = 11);
    ~FullBandPitchShifterStream();

    FullBandPitchShifterStream(const FullBandPitchShifterStream&) = delete;
    FullBandPitchShifterStream& operator=(
        const FullBandPitchShifterStream&) = delete;
    FullBandPitchShifterStream(FullBandPitchShifterStream&&) noexcept;
    FullBandPitchShifterStream& operator=(
        FullBandPitchShifterStream&&) noexcept;

    bool isValid() const;
    bool processBlock(
        const std::vector<float>& interleavedInput,
        std::vector<float>& output);
    bool setSemitones(int semitones);
    bool finish(std::vector<float>& output);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
