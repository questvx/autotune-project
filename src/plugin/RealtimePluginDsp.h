#pragma once

#include "../dsp/pitchCorrection/AutoPitchCorrector.h"
#include "../dsp/pitchCorrection/PitchSearchRange.h"
#include "../dsp/pitchShifter/FullBandPitchShifter.h"
#include "../playback/BoundedAudioFrameQueue.h"
#include "../scale/Scale.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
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
    bool lowLatencyMode = false;
    int minimumPitchMidiNote = 31;
    int maximumPitchMidiNote = 83;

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
    void setActiveMode(bool lowLatencyMode) noexcept;
    bool isLowLatencyModeActive() const noexcept;
    int getLatencySamplesForMode(bool lowLatencyMode) const noexcept;
    void acknowledgeLatencyChange(int latencySamples) noexcept;
    void processBlock(
        float* const* channels,
        unsigned int outputChannelCount,
        size_t frameCount) noexcept;

    int getLatencySamples() const noexcept;
    float getLatestPitchFrequency() const noexcept;
    float getLatestCorrectedPitchFrequency() const noexcept;
    uint64_t getPitchUpdateCount() const noexcept;
    uint64_t getUnderrunFrames() const noexcept;
    uint64_t getSkippedInputFrames() const noexcept;
    uint64_t getSkippedOutputFrames() const noexcept;
    size_t getQueuedOutputFrames() const noexcept;
    bool hasFailed() const noexcept;

private:
    struct Engine
    {
        bool lowLatency = false;
        std::unique_ptr<AutoPitchCorrectorStream> corrector;
        std::unique_ptr<FullBandPitchShifterStream> transposer;
        AutoPitchCorrectionResult correctionOutput;
        std::vector<float> output;
        uint64_t outputBaseFrame = 0;
        uint64_t outputFrames = 0;
    };

    static constexpr size_t queueCapacityFrames = 65536;
    static constexpr size_t workerBlockFrames = 256;
    static constexpr size_t minimumQualityLatencyFrames = 6144;
    static constexpr size_t minimumLowLatencyLatencyFrames = 1024;
    static constexpr size_t crossfadeMilliseconds = 20;
    static constexpr size_t lowLatencyCorrectionFrameSize = 1024;
    static constexpr size_t lowLatencyCorrectionHopSize = 256;
    static constexpr size_t qualityCorrectionFrameSize = 2048;
    static constexpr size_t qualityCorrectionHopSize = 512;
    static constexpr size_t qualityFftOrder = 11;

    RealtimePluginDspSettings loadParameters() const noexcept;
    bool configureEngines(
        const RealtimePluginDspSettings& settings,
        uint64_t sourceFrameBase);
    bool configureEngine(
        Engine& engine,
        const RealtimePluginDspSettings& settings,
        bool lowLatency,
        uint64_t sourceFrameBase);
    bool applyParameters(
        Engine& engine,
        const RealtimePluginDspSettings& settings);
    bool processEngine(
        Engine& engine,
        const RealtimePluginDspSettings& settings,
        const std::vector<float>& input);
    void runWorker() noexcept;
    void failWorker(const char* message) noexcept;
    void enqueueOutput(
        Engine& engine,
        std::vector<float>& interleavedSamples) noexcept;
    static float limitOutput(float sample) noexcept;

    BoundedAudioFrameQueue inputQueue;
    BoundedAudioFrameQueue qualityOutputQueue;
    BoundedAudioFrameQueue lowLatencyOutputQueue;
    Engine qualityEngine;
    Engine lowLatencyEngine;
    RealtimePluginDspSettings lowLatencyAppliedSettings;
    bool haveLowLatencyAppliedSettings = false;
    std::thread worker;
    std::vector<float> inputScratch;
    std::vector<float> workerInput;
    std::vector<float> workerLeft;
    std::vector<float> workerRight;
    std::vector<float> dryDelay;
    size_t inputScratchFrames = 0;
    unsigned int channelCount = 0;
    float sampleRate = 0.0f;
    size_t delayCapacityFrames = 0;
    size_t crossfadeFrames = 1;
    uint64_t inputFrameCursor = 0;
    float currentLowLatencyWeight = 0.0f;
    float crossfadeStartWeight = 0.0f;
    float crossfadeTargetWeight = 0.0f;
    size_t crossfadePosition = 0;
    bool lowLatencyStreamActive = false;
    std::atomic<int> latencySamples{0};
    std::atomic<int> qualityLatencySamples{0};
    std::atomic<int> lowLatencyLatencySamples{0};
    std::atomic<float> latestPitchFrequency{0.0f};
    std::atomic<float> latestCorrectedPitchFrequency{0.0f};
    std::atomic<uint64_t> pitchUpdateCount{0};
    std::atomic<uint64_t> underrunFrames{0};
    std::atomic<uint64_t> skippedInputFrames{0};
    std::atomic<uint64_t> skippedOutputFrames{0};
    std::atomic<bool> workerFailed{false};
    std::atomic<bool> stopRequested{true};
    std::mutex workerWakeMutex;
    std::condition_variable workerWake;
    std::atomic<uint64_t> settingsVersion{0};
    std::atomic<int> rootNote{0};
    std::atomic<int> scaleType{static_cast<int>(ScaleType::Major)};
    std::atomic<float> retuneSpeedPercent{100.0f};
    std::atomic<float> flexTunePercent{50.0f};
    std::atomic<float> naturalVibratoPercent{30.0f};
    std::atomic<float> humanizePercent{20.0f};
    std::atomic<int> transposeSemitones{0};
    std::atomic<int> minimumPitchMidiNote{31};
    std::atomic<int> maximumPitchMidiNote{83};
    std::atomic<bool> lowLatencyMode{false};
    std::atomic<bool> activeLowLatencyMode{false};
    bool prepared = false;
};
