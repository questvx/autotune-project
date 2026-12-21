#pragma once

#include "BoundedAudioFrameQueue.h"
#include "../dsp/pitchCorrection/PitchSearchRange.h"
#include "../scale/Scale.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

struct RealtimePlaybackSettings
{
    int rootMidi = 60;
    ScaleType scaleType = ScaleType::Major;
    float retuneSpeed = 1.0f;
    float flexTune = 0.0f;
    float naturalVibrato = 0.0f;
    float humanize = 0.0f;
    int transposeSemitones = 0;
    int minimumPitchMidiNote = 31;
    int maximumPitchMidiNote = 83;
};

class RealtimePlaybackEngine
{
public:
    explicit RealtimePlaybackEngine(size_t queueCapacityFrames = 32768);
    ~RealtimePlaybackEngine();

    RealtimePlaybackEngine(const RealtimePlaybackEngine&) = delete;
    RealtimePlaybackEngine& operator=(
        const RealtimePlaybackEngine&) = delete;

    bool start(
        const std::filesystem::path& inputPath,
        const RealtimePlaybackSettings& settings);
    void setOutputSampleRate(double sampleRate) noexcept;
    void setSettings(const RealtimePlaybackSettings& settings);
    void setOutputEnabled(bool enabled) noexcept;
    void stop();

    size_t read(
        float* const* destinationChannels,
        size_t destinationChannelCount,
        size_t frameCapacity) noexcept;

    bool isReadyToPlay() const noexcept;
    bool isWorkerFinished() const noexcept;
    bool isDrained() const noexcept;
    bool hasError() const noexcept;
    std::string getErrorMessage() const;
    size_t getQueuedFrames() const noexcept;
    size_t getQueueCapacityFrames() const noexcept;
    size_t getUnderrunCount() const noexcept;
    size_t getUnderrunFrames() const noexcept;
    size_t getMinimumQueuedFrames() const noexcept;
    double getAverageProcessingLoadPercent() const noexcept;
    double getMaximumBlockProcessingLoadPercent() const noexcept;
    double getCorrectionProcessingLoadPercent() const noexcept;
    double getTransposeProcessingLoadPercent() const noexcept;
    double getResamplingProcessingLoadPercent() const noexcept;
    bool isOutputEnabled() const noexcept;

private:
    void run(const std::filesystem::path& inputPath);
    bool enqueueSamples(
        const std::vector<float>& interleavedSamples,
        unsigned int channelCount);
    RealtimePlaybackSettings getSettings() const;
    void setErrorMessage(const std::string& message);
    void recordBlockTiming(
        std::chrono::steady_clock::duration processingTime,
        size_t sourceFrames,
        double sourceSampleRate) noexcept;
    void recordStageTiming(
        std::atomic<uint64_t>& stageNanoseconds,
        std::chrono::steady_clock::duration processingTime) noexcept;
    double getStageProcessingLoadPercent(
        const std::atomic<uint64_t>& stageNanoseconds) const noexcept;

    BoundedAudioFrameQueue outputQueue;
    std::thread worker;
    mutable std::mutex settingsMutex;
    RealtimePlaybackSettings settings;
    mutable std::mutex errorMutex;
    std::string errorMessage;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> outputEnabled{false};
    std::atomic<bool> readyToPlay{false};
    std::atomic<bool> workerFinished{false};
    std::atomic<bool> errorOccurred{false};
    std::atomic<size_t> activeReaders{0};
    std::atomic<size_t> underrunCount{0};
    std::atomic<size_t> underrunFrames{0};
    std::atomic<size_t> minimumQueuedFrames{0};
    std::atomic<uint64_t> processingNanoseconds{0};
    std::atomic<uint64_t> audioNanoseconds{0};
    std::atomic<uint64_t> correctionProcessingNanoseconds{0};
    std::atomic<uint64_t> transposeProcessingNanoseconds{0};
    std::atomic<uint64_t> resamplingProcessingNanoseconds{0};
    std::atomic<uint64_t> maximumBlockLoadMillionths{0};
    std::atomic<double> outputSampleRate{0.0};
};
