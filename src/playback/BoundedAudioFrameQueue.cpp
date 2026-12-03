#include "BoundedAudioFrameQueue.h"

#include <algorithm>
#include <limits>

BoundedAudioFrameQueue::BoundedAudioFrameQueue(size_t capacityFrames)
    : capacity(capacityFrames),
      samples(
          capacityFrames <=
                  std::numeric_limits<size_t>::max() / 2
              ? capacityFrames * 2
              : 0,
          0.0f)
{
}

void BoundedAudioFrameQueue::reset() noexcept
{
    readFrame.store(0, std::memory_order_relaxed);
    writeFrame.store(0, std::memory_order_relaxed);
}

size_t BoundedAudioFrameQueue::write(
    const float* interleavedSamples,
    size_t frameCount,
    unsigned int sourceChannels) noexcept
{
    if (interleavedSamples == nullptr ||
        (sourceChannels != 1 && sourceChannels != 2) ||
        capacity == 0 ||
        capacity > std::numeric_limits<size_t>::max() / 2 ||
        samples.size() != capacity * 2)
    {
        return 0;
    }

    const size_t currentWrite = writeFrame.load(std::memory_order_relaxed);
    const size_t currentRead = readFrame.load(std::memory_order_acquire);
    const size_t queued = currentWrite - currentRead;
    const size_t framesToWrite =
        std::min(frameCount, capacity - std::min(queued, capacity));

    for (size_t frame = 0; frame < framesToWrite; ++frame)
    {
        const size_t queueFrame = (currentWrite + frame) % capacity;
        const float left =
            interleavedSamples[frame * sourceChannels];
        const float right = sourceChannels == 2
            ? interleavedSamples[frame * 2 + 1]
            : left;
        samples[queueFrame * 2] = left;
        samples[queueFrame * 2 + 1] = right;
    }

    writeFrame.store(currentWrite + framesToWrite, std::memory_order_release);
    return framesToWrite;
}

size_t BoundedAudioFrameQueue::read(
    float* const* destinationChannels,
    size_t destinationChannelCount,
    size_t frameCapacity) noexcept
{
    if (destinationChannels == nullptr ||
        destinationChannelCount == 0 ||
        capacity == 0 ||
        capacity > std::numeric_limits<size_t>::max() / 2 ||
        samples.size() != capacity * 2)
    {
        return 0;
    }

    const size_t currentRead = readFrame.load(std::memory_order_relaxed);
    const size_t currentWrite = writeFrame.load(std::memory_order_acquire);
    const size_t queued = currentWrite - currentRead;
    const size_t framesToRead = std::min(frameCapacity, queued);

    for (size_t frame = 0; frame < framesToRead; ++frame)
    {
        const size_t queueFrame = (currentRead + frame) % capacity;
        const float left = samples[queueFrame * 2];
        const float right = samples[queueFrame * 2 + 1];
        if (destinationChannelCount == 1)
        {
            if (destinationChannels[0] != nullptr)
                destinationChannels[0][frame] = (left + right) * 0.5f;
            continue;
        }

        if (destinationChannels[0] != nullptr)
            destinationChannels[0][frame] = left;
        if (destinationChannels[1] != nullptr)
            destinationChannels[1][frame] = right;
        for (size_t channel = 2; channel < destinationChannelCount; ++channel)
        {
            if (destinationChannels[channel] != nullptr)
                destinationChannels[channel][frame] = 0.0f;
        }
    }

    readFrame.store(currentRead + framesToRead, std::memory_order_release);
    return framesToRead;
}

size_t BoundedAudioFrameQueue::availableFrames() const noexcept
{
    const size_t currentRead = readFrame.load(std::memory_order_acquire);
    const size_t currentWrite = writeFrame.load(std::memory_order_acquire);
    return std::min(currentWrite - currentRead, capacity);
}

size_t BoundedAudioFrameQueue::discardOldest(size_t frameCount) noexcept
{
    const size_t currentRead = readFrame.load(std::memory_order_relaxed);
    const size_t currentWrite = writeFrame.load(std::memory_order_acquire);
    const size_t queuedFrames =
        std::min(currentWrite - currentRead, capacity);
    const size_t framesToDiscard = std::min(frameCount, queuedFrames);
    readFrame.store(
        currentRead + framesToDiscard,
        std::memory_order_release);
    return framesToDiscard;
}

size_t BoundedAudioFrameQueue::discardOldestUntil(
    size_t maximumQueuedFrames) noexcept
{
    const size_t currentRead = readFrame.load(std::memory_order_relaxed);
    const size_t currentWrite = writeFrame.load(std::memory_order_acquire);
    const size_t queuedFrames =
        std::min(currentWrite - currentRead, capacity);
    const size_t framesToDiscard = queuedFrames > maximumQueuedFrames
        ? queuedFrames - maximumQueuedFrames
        : 0;
    readFrame.store(
        currentRead + framesToDiscard,
        std::memory_order_release);
    return framesToDiscard;
}

bool BoundedAudioFrameQueue::isValid() const noexcept
{
    return capacity > 0 &&
        capacity <= std::numeric_limits<size_t>::max() / 2 &&
        samples.size() == capacity * 2;
}

size_t BoundedAudioFrameQueue::capacityFrames() const noexcept
{
    return capacity;
}
