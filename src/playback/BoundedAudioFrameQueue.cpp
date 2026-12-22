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
          0.0f),
      sequences(capacityFrames, 0)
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

size_t BoundedAudioFrameQueue::writeSequenced(
    const float* interleavedSamples,
    size_t frameCount,
    unsigned int sourceChannels,
    uint64_t firstSequence) noexcept
{
    if (interleavedSamples == nullptr ||
        (sourceChannels != 1 && sourceChannels != 2) ||
        capacity == 0 ||
        capacity > std::numeric_limits<size_t>::max() / 2 ||
        samples.size() != capacity * 2 ||
        sequences.size() != capacity)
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
        sequences[queueFrame] = firstSequence + frame;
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

size_t BoundedAudioFrameQueue::readSequenced(
    uint64_t firstSequence,
    float* const* destinationChannels,
    size_t destinationChannelCount,
    size_t frameCapacity,
    size_t* skippedFrames) noexcept
{
    if (skippedFrames != nullptr)
        *skippedFrames = 0;
    if (destinationChannels == nullptr ||
        destinationChannelCount == 0 ||
        capacity == 0 ||
        capacity > std::numeric_limits<size_t>::max() / 2 ||
        samples.size() != capacity * 2 ||
        sequences.size() != capacity)
    {
        return 0;
    }

    size_t currentRead = readFrame.load(std::memory_order_relaxed);
    const size_t currentWrite = writeFrame.load(std::memory_order_acquire);
    const size_t queued = std::min(currentWrite - currentRead, capacity);
    size_t skipped = 0;
    while (skipped < queued &&
           sequences[(currentRead + skipped) % capacity] < firstSequence)
    {
        ++skipped;
    }

    currentRead += skipped;
    size_t framesRead = 0;
    while (framesRead < frameCapacity &&
           skipped + framesRead < queued)
    {
        const size_t queueFrame = (currentRead + framesRead) % capacity;
        if (sequences[queueFrame] != firstSequence + framesRead)
            break;

        const float left = samples[queueFrame * 2];
        const float right = samples[queueFrame * 2 + 1];
        if (destinationChannelCount == 1)
        {
            if (destinationChannels[0] != nullptr)
                destinationChannels[0][framesRead] = (left + right) * 0.5f;
        }
        else
        {
            if (destinationChannels[0] != nullptr)
                destinationChannels[0][framesRead] = left;
            if (destinationChannels[1] != nullptr)
                destinationChannels[1][framesRead] = right;
            for (size_t channel = 2;
                 channel < destinationChannelCount;
                 ++channel)
            {
                if (destinationChannels[channel] != nullptr)
                    destinationChannels[channel][framesRead] = 0.0f;
            }
        }
        ++framesRead;
    }

    readFrame.store(currentRead + framesRead, std::memory_order_release);
    if (skippedFrames != nullptr)
        *skippedFrames = skipped;
    return framesRead;
}

bool BoundedAudioFrameQueue::peekSequence(uint64_t& sequence) const noexcept
{
    if (capacity == 0 || sequences.size() != capacity)
        return false;

    const size_t currentRead = readFrame.load(std::memory_order_relaxed);
    const size_t currentWrite = writeFrame.load(std::memory_order_acquire);
    if (currentRead == currentWrite)
        return false;

    sequence = sequences[currentRead % capacity];
    return true;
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
        samples.size() == capacity * 2 &&
        sequences.size() == capacity;
}

size_t BoundedAudioFrameQueue::capacityFrames() const noexcept
{
    return capacity;
}
