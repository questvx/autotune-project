#pragma once

#include "../dsp/pitchCorrection/AutoPitchCorrector.h"
#include "../dsp/pitchShifter/FullBandPitchShifter.h"
#include "../playback/BoundedAudioFrameQueue.h"
#include "../scale/Scale.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

struct RealtimePluginDspSettings
{
    int rootNote = 0;
    ScaleType scaleType = ScaleType::Major;
    float retuneSpeedPercent = 100.0f;
    float flexTunePercent = 50.0f;
    float naturalVibratoPercent = 30.0f;
    float humanizePercent = 20.0f;
    int transposeSemitones = 0;

    bool operator==(const RealtimePluginDspSettings&) const = default;
};

class RealtimePluginDsp
{
public:
    RealtimePluginDsp();
    ~RealtimePluginDsp();

    RealtimePluginDsp(const RealtimePluginDsp&) = delete;
    RealtimePluginDsp& operator=(const RealtimePluginDsp&) = delete;

    bool prepare(
        double sampleRate,
        unsigned int channelCount,
        int samplesPerBlock,
        const RealtimePluginDspSettings& settings);
    void release() noexcept;
    void setParameters(
        const RealtimePluginDspSettings& settings) noexcept;
    void processBlock(
        float* const* channels,
        unsigned int outputChannelCount,
        size_t frameCount) noexcept;

    int getLatencySamples() const noexcept;
    uint64_t getUnderrunFrames() const noexcept;
    bool hasFailed() const noexcept;

private:
    RealtimePluginDspSettings loadParameters() const noexcept;
    void runWorker() noexcept;
    void failWorker(const char* message) noexcept;
    bool enqueueOutput(
        const std::vector<float>& interleavedSamples) noexcept;

    static constexpr size_t queueCapacityFrames = 32768;
    static constexpr size_t workerBlockFrames = 256;
    static constexpr size_t reportedLatencyFrames = 5120;
    static constexpr size_t correctionFrameSize = 2048;
    static constexpr size_t correctionHopSize = 512;

    BoundedAudioFrameQueue inputQueue;
    BoundedAudioFrameQueue outputQueue;
    std::unique_ptr<AutoPitchCorrectorStream> corrector;
    std::unique_ptr<FullBandPitchShifterStream> transposer;
    std::thread worker;
    std::vector<float> inputScratch;
    std::vector<float> workerInput;
    std::vector<float> workerLeft;
    std::vector<float> workerRight;
    AutoPitchCorrectionResult correctionOutput;
    std::vector<float> transposedOutput;
    size_t inputScratchFrames = 0;
    size_t remainingInitialSilence = 0;
    unsigned int channelCount = 0;
    int latencySamples = 0;
    bool prepared = false;

    std::atomic<bool> stopRequested{true};
    std::atomic<bool> workerFailed{false};
    std::atomic<bool> inputOverrunDetected{false};
    std::atomic<uint64_t> underrunFrames{0};

    std::atomic<uint64_t> settingsVersion{0};
    std::atomic<int> rootNote{0};
    std::atomic<int> scaleType{static_cast<int>(ScaleType::Major)};
    std::atomic<float> retuneSpeedPercent{100.0f};
    std::atomic<float> flexTunePercent{50.0f};
    std::atomic<float> naturalVibratoPercent{30.0f};
    std::atomic<float> humanizePercent{20.0f};
    std::atomic<int> transposeSemitones{0};
};
