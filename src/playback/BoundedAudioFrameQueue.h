#pragma once

#include <atomic>
#include <cstddef>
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
    size_t read(
        float* const* destinationChannels,
        size_t destinationChannelCount,
        size_t frameCapacity) noexcept;
    size_t discardOldest(size_t frameCount) noexcept;
    size_t discardOldestUntil(size_t maximumQueuedFrames) noexcept;

    bool isValid() const noexcept;
    size_t availableFrames() const noexcept;
    size_t capacityFrames() const noexcept;

private:
    const size_t capacity;
    std::vector<float> samples;
    std::atomic<size_t> readFrame{0};
    std::atomic<size_t> writeFrame{0};
};
