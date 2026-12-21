#pragma once

#include "../dsp/pitchCorrection/AutoPitchCorrector.h"
#include "../dsp/pitchCorrection/PitchSearchRange.h"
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
    RealtimePluginDspSettings loadParameters() const noexcept;
    void runWorker() noexcept;
    void failWorker(const char* message) noexcept;
    bool configureStreams(
        const RealtimePluginDspSettings& settings);
    bool enqueueOutput(
        const std::vector<float>& interleavedSamples) noexcept;

    static constexpr size_t queueCapacityFrames = 32768;
    static constexpr size_t workerBlockFrames = 256;
    static constexpr size_t lowLatencyMaxInputBacklogFrames =
        workerBlockFrames * 2;
    static constexpr size_t lowLatencyMaxOutputBacklogFrames =
        workerBlockFrames * 2;
    static constexpr size_t inputDiscontinuityFadeFrames = 64;
    static constexpr size_t outputDiscontinuityFadeFrames = 64;
    static constexpr size_t qualityLatencyFrames = 5120;
    static constexpr size_t lowLatencyFrames = 2688;
    static constexpr size_t lowLatencyBypassFrames = 1664;
    static constexpr size_t qualityCorrectionFrameSize = 2048;
    static constexpr size_t qualityCorrectionHopSize = 512;
    static constexpr size_t lowLatencyCorrectionFrameSize = 1024;
    static constexpr size_t lowLatencyCorrectionHopSize = 256;
    static constexpr size_t qualityFftOrder = 11;
    static constexpr size_t lowLatencyFftOrder = 10;

    static bool shouldBypassTransposer(
        const RealtimePluginDspSettings& settings) noexcept;
    static size_t latencyFramesForMode(
        bool lowLatencyMode,
        bool transposerBypassed) noexcept;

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
    float sampleRate = 0.0f;
    std::atomic<int> latencySamples{0};
    std::atomic<int> acknowledgedLatencySamples{0};
    std::atomic<float> latestPitchFrequency{0.0f};
    std::atomic<float> latestCorrectedPitchFrequency{0.0f};
    std::atomic<uint64_t> pitchUpdateCount{0};
    std::atomic<bool> appliedLowLatencyMode{false};
    std::atomic<bool> appliedTransposerBypassed{false};
    std::atomic<bool> modeTransitionRequested{false};
    bool prepared = false;

    std::atomic<bool> stopRequested{true};
    std::atomic<bool> workerFailed{false};
    std::atomic<bool> inputOverrunDetected{false};
    std::atomic<uint64_t> underrunFrames{0};
    std::atomic<uint64_t> skippedInputFrames{0};
    std::atomic<uint64_t> skippedOutputFrames{0};

    float lastOutputSamples[2]{};
    float outputFadeStartSamples[2]{};
    size_t outputFadeRemaining = 0;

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
    std::atomic<bool> transposerBypassRequested{false};
};
