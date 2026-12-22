#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

class BoundedAudioFrameQueue
{
public:
    explicit BoundedAudioFrameQueue(size_t capacityFrames);

    BoundedAudioFrameQueue(const BoundedAudioFrameQueue&) = delete;
    BoundedAudioFrameQueue& operator=(
        const BoundedAudioFrameQueue&) = delete;

    void reset() noexcept;
    size_t write(
        const float* interleavedSamples,
        size_t frameCount,
        unsigned int sourceChannels) noexcept;
    size_t writeSequenced(
        const float* interleavedSamples,
        size_t frameCount,
        unsigned int sourceChannels,
        uint64_t firstSequence) noexcept;
    size_t read(
        float* const* destinationChannels,
        size_t destinationChannelCount,
        size_t frameCapacity) noexcept;
    size_t readSequenced(
        uint64_t firstSequence,
        float* const* destinationChannels,
        size_t destinationChannelCount,
        size_t frameCapacity,
        size_t* skippedFrames = nullptr) noexcept;
    bool peekSequence(uint64_t& sequence) const noexcept;
    size_t discardOldest(size_t frameCount) noexcept;
    size_t discardOldestUntil(size_t maximumQueuedFrames) noexcept;

    bool isValid() const noexcept;
    size_t availableFrames() const noexcept;
    size_t capacityFrames() const noexcept;

private:
    const size_t capacity;
    std::vector<float> samples;
    std::vector<uint64_t> sequences;
    std::atomic<size_t> readFrame{0};
    std::atomic<size_t> writeFrame{0};
};
