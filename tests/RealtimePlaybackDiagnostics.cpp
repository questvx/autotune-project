#include "dsp/pitchCorrection/AutoPitchCorrector.h"
#include "dsp/pitchShifter/FullBandPitchShifter.h"
#include "playback/BoundedAudioFrameQueue.h"
#include "playback/RealtimePlaybackEngine.h"
#include "scale/Scale.h"
#include "wavReader/WavReader.h"
#include "wavWriter/WavWriter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <thread>
#include <vector>

namespace
{
constexpr unsigned int testSampleRate = 44100;

bool checkQueue()
{
    BoundedAudioFrameQueue queue(3);
    BoundedAudioFrameQueue invalidQueue(0);
    const float stereoInput[]{1.0f, 10.0f, 2.0f, 20.0f,
                              3.0f, 30.0f, 4.0f, 40.0f,
                              5.0f, 50.0f};
    if (invalidQueue.isValid() ||
        queue.write(stereoInput, 4, 2) != 3 ||
        queue.availableFrames() != 3)
    {
        return false;
    }

    float left[3]{};
    float right[3]{};
    float* stereoOutput[]{left, right};
    if (queue.read(stereoOutput, 2, 2) != 2 ||
        left[0] != 1.0f || right[0] != 10.0f ||
        left[1] != 2.0f || right[1] != 20.0f)
    {
        return false;
    }

    if (queue.write(stereoInput + 6, 2, 2) != 2 ||
        queue.read(stereoOutput, 2, 3) != 3 ||
        left[0] != 3.0f || right[0] != 30.0f ||
        left[1] != 4.0f || right[1] != 40.0f ||
        left[2] != 5.0f || right[2] != 50.0f)
    {
        return false;
    }

    queue.reset();
    if (queue.write(stereoInput, 3, 2) != 3 ||
        queue.read(stereoOutput, 2, 2) != 2 ||
        queue.write(stereoInput + 6, 2, 2) != 2 ||
        queue.discardOldest(2) != 2 ||
        queue.availableFrames() != 1 ||
        queue.read(stereoOutput, 2, 1) != 1 ||
        left[0] != 5.0f || right[0] != 50.0f)
    {
        return false;
    }

    queue.reset();
    if (queue.write(stereoInput, 3, 2) != 3 ||
        queue.discardOldestUntil(1) != 2 ||
        queue.availableFrames() != 1 ||
        queue.read(stereoOutput, 2, 1) != 1 ||
        left[0] != 3.0f || right[0] != 30.0f)
    {
        return false;
    }

    queue.reset();
    const float monoInput[]{-0.5f, 0.25f};
    float monoOutput[2]{};
    float* monoChannels[]{monoOutput};
    return queue.write(monoInput, 2, 1) == 2 &&
        queue.read(monoChannels, 1, 2) == 2 &&
        monoOutput[0] == -0.5f &&
        monoOutput[1] == 0.25f &&
        queue.availableFrames() == 0;
}

std::vector<float> makeTone(
    size_t frameCount,
    float frequency = 440.0f)
{
    std::vector<float> samples(frameCount);
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const float time =
            static_cast<float>(frame) / static_cast<float>(testSampleRate);
        samples[frame] =
            0.35f * std::sin(2.0f * 3.14159265358979323846f *
                             frequency * time);
    }
    return samples;
}

bool checkStreamReader(const std::filesystem::path& path)
{
    const std::vector<float> expected = makeTone(10003);
    if (!WavWriter::writeFloatWav(path, testSampleRate, expected, 1))
        return false;

    WavStreamReader reader;
    if (!reader.open(path) ||
        !reader.isOpen() ||
        reader.getSampleRate() != testSampleRate ||
        reader.getChannels() != 1 ||
        reader.getTotalFrames() != expected.size())
    {
        return false;
    }

    std::vector<float> actual;
    std::vector<float> block(997);
    size_t framesRead = 0;
    while (actual.size() < expected.size())
    {
        const size_t requested = std::min(
            block.size(),
            expected.size() - actual.size());
        if (!reader.readFrames(block.data(), requested, framesRead) ||
            framesRead != requested)
        {
            return false;
        }
        actual.insert(
            actual.end(),
            block.begin(),
            block.begin() + static_cast<std::ptrdiff_t>(framesRead));
    }

    if (!reader.readFrames(block.data(), block.size(), framesRead) ||
        framesRead != 0)
    {
        return false;
    }
    if (!reader.seekToStart() ||
        !reader.readFrames(block.data(), 3, framesRead) ||
        framesRead != 3)
    {
        return false;
    }

    for (size_t i = 0; i < expected.size(); ++i)
    {
        if (std::abs(actual[i] - expected[i]) > 1.0e-7f)
            return false;
    }
    return true;
}

float estimateFrequency(
    const std::vector<float>& samples,
    size_t firstFrame,
    double sampleRate);

bool checkRealtimeEngine(const std::filesystem::path& path)
{
    constexpr size_t inputFrames = 88200;
    constexpr size_t outputFrames = 96000;
    const std::vector<float> input = makeTone(inputFrames);
    if (!WavWriter::writeFloatWav(path, testSampleRate, input, 1))
        return false;

    RealtimePlaybackEngine invalidEngine(0);
    if (invalidEngine.start(
            std::filesystem::path(),
            RealtimePlaybackSettings{}) ||
        !invalidEngine.hasError())
    {
        return false;
    }

    RealtimePlaybackEngine engine;
    engine.setOutputSampleRate(48000.0);
    RealtimePlaybackSettings settings;
    settings.rootMidi = 60;
    settings.scaleType = ScaleType::Minor;
    settings.transposeSemitones = 0;
    if (!engine.start(path, settings))
        return false;

    const auto preparationDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!engine.isReadyToPlay() &&
           !engine.hasError() &&
           std::chrono::steady_clock::now() < preparationDeadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (!engine.isReadyToPlay() || engine.hasError())
    {
        std::cerr << "Realtime engine preparation failed: "
                  << engine.getErrorMessage() << '\n';
        engine.stop();
        return false;
    }

    engine.setOutputEnabled(true);
    std::vector<float> rendered;
    float left[1024]{};
    float right[1024]{};
    float* outputs[]{left, right};
    bool changedSettings = false;
    const auto playbackDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    const auto callbackPeriod =
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(1024.0 / 48000.0));
    auto nextCallback = std::chrono::steady_clock::now();
    while (!engine.isDrained() &&
           std::chrono::steady_clock::now() < playbackDeadline)
    {
        const size_t framesRead = engine.read(outputs, 2, 1024);
        rendered.insert(rendered.end(), left, left + framesRead);
        if (!changedSettings && rendered.size() >= 4096)
        {
            settings.rootMidi = 69;
            settings.scaleType = ScaleType::Major;
            settings.retuneSpeed = 0.8f;
            settings.transposeSemitones = 3;
            engine.setSettings(settings);
            changedSettings = true;
        }
        if (framesRead == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (engine.hasError())
            break;
        nextCallback += callbackPeriod;
        std::this_thread::sleep_until(nextCallback);
    }

    const double averageLoad =
        engine.getAverageProcessingLoadPercent();
    const double maximumBlockLoad =
        engine.getMaximumBlockProcessingLoadPercent();
    const size_t underrunFrames = engine.getUnderrunFrames();
    const size_t underrunCallbacks = engine.getUnderrunCount();
    const size_t minimumQueuedFrames =
        engine.getMinimumQueuedFrames();
    std::cout << std::fixed << std::setprecision(1)
              << "48 kHz paced playback: DSP avg/max "
              << averageLoad << "/" << maximumBlockLoad
              << "%, underrun frames=" << underrunFrames
              << ", minimum queue=" << minimumQueuedFrames << '\n';

    const bool passed =
        !engine.hasError() &&
        engine.isDrained() &&
        changedSettings &&
        rendered.size() == outputFrames &&
        std::isfinite(averageLoad) &&
        std::isfinite(maximumBlockLoad) &&
        maximumBlockLoad + 0.1 >= averageLoad &&
        underrunFrames <= underrunCallbacks * 1024 &&
        minimumQueuedFrames <= engine.getQueueCapacityFrames() &&
        estimateFrequency(
            rendered,
            outputFrames * 3 / 4,
            48000.0) > 505.0f &&
        estimateFrequency(
            rendered,
            outputFrames * 3 / 4,
            48000.0) < 545.0f &&
        std::any_of(
            rendered.begin(),
            rendered.end(),
            [](float sample) { return std::abs(sample) > 0.1f; });
    if (!passed)
    {
        std::cerr << "Realtime engine output mismatch: error="
                  << engine.getErrorMessage()
                  << ", frames=" << rendered.size()
                  << ", final frequency="
                  << estimateFrequency(
                         rendered,
                         outputFrames * 3 / 4,
                         48000.0)
                  << ", queued=" << engine.getQueuedFrames() << '\n';
    }
    engine.stop();
    return passed;
}

bool runDspBlockPass(
    const std::vector<float>& input,
    size_t blockFrames,
    std::vector<double>& callbackLoads,
    std::vector<double>& correctionLoads,
    std::vector<double>& transposeLoads,
    uint64_t& correctionNanoseconds,
    uint64_t& transposeNanoseconds,
    uint64_t& totalNanoseconds,
    size_t& outputSamples,
    bool& outputFinite)
{
    if (blockFrames == 0 || input.size() % blockFrames != 0)
        return false;

    const size_t blockCount = input.size() / blockFrames;
    const Scale scale(60, ScaleType::Major);
    AutoPitchCorrectorStream corrector(
        1,
        0,
        static_cast<float>(testSampleRate),
        scale,
        2048,
        512,
        50.0f,
        1000.0f,
        1.0f);
    FullBandPitchShifterStream transposer(1, 3, 0);
    if (!corrector.isValid() || !transposer.isValid())
        return false;

    std::vector<float> inputBlock(blockFrames);
    const double audioBlockNanoseconds =
        static_cast<double>(blockFrames) /
        static_cast<double>(testSampleRate) *
        1000000000.0;

    for (size_t block = 0; block < blockCount; ++block)
    {
        const auto blockStart = std::chrono::steady_clock::now();
        const auto inputStart = input.begin() +
            static_cast<std::ptrdiff_t>(block * blockFrames);
        std::copy(
            inputStart,
            inputStart + static_cast<std::ptrdiff_t>(blockFrames),
            inputBlock.begin());

        AutoPitchCorrectionResult correctedBlock;
        const auto correctionStart = std::chrono::steady_clock::now();
        const bool correctionSucceeded =
            corrector.processBlock(inputBlock, correctedBlock);
        const auto correctionTime =
            std::chrono::steady_clock::now() - correctionStart;
        const auto correctionBlockNanoseconds =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                correctionTime).count();
        correctionNanoseconds += static_cast<uint64_t>(
            correctionBlockNanoseconds);
        correctionLoads.push_back(
            static_cast<double>(correctionBlockNanoseconds) *
            100.0 / audioBlockNanoseconds);
        if (!correctionSucceeded)
            return false;

        std::vector<float> transposedBlock;
        const auto transposeStart = std::chrono::steady_clock::now();
        const bool transposeSucceeded = transposer.processBlock(
            correctedBlock.samples,
            transposedBlock);
        const auto transposeTime =
            std::chrono::steady_clock::now() - transposeStart;
        const auto transposeBlockNanoseconds =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                transposeTime).count();
        transposeNanoseconds += static_cast<uint64_t>(
            transposeBlockNanoseconds);
        transposeLoads.push_back(
            static_cast<double>(transposeBlockNanoseconds) *
            100.0 / audioBlockNanoseconds);
        if (!transposeSucceeded)
            return false;

        const auto blockTime = std::chrono::steady_clock::now() - blockStart;
        const auto processingNanoseconds =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                blockTime).count();
        totalNanoseconds += static_cast<uint64_t>(processingNanoseconds);
        callbackLoads.push_back(
            static_cast<double>(processingNanoseconds) *
            100.0 / audioBlockNanoseconds);

        outputSamples += transposedBlock.size();
        outputFinite = outputFinite &&
            std::all_of(
                transposedBlock.begin(),
                transposedBlock.end(),
                [](float sample) { return std::isfinite(sample); });
    }

    AutoPitchCorrectionResult correctionTail;
    const auto correctionFinishStart = std::chrono::steady_clock::now();
    const bool correctionFinished = corrector.finish(correctionTail);
    const auto correctionFinishTime =
        std::chrono::steady_clock::now() - correctionFinishStart;
    const auto correctionFinishNanoseconds =
        static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                correctionFinishTime).count());
    correctionNanoseconds += correctionFinishNanoseconds;
    totalNanoseconds += correctionFinishNanoseconds;
    if (!correctionFinished)
        return false;

    std::vector<float> transposedTail;
    const auto transposeTailStart = std::chrono::steady_clock::now();
    const bool transposeTailSucceeded = transposer.processBlock(
        correctionTail.samples,
        transposedTail);
    const auto transposeTailTime =
        std::chrono::steady_clock::now() - transposeTailStart;
    const auto transposeTailNanoseconds =
        static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                transposeTailTime).count());
    transposeNanoseconds += transposeTailNanoseconds;
    totalNanoseconds += transposeTailNanoseconds;
    if (!transposeTailSucceeded)
        return false;

    std::vector<float> transposeFinal;
    const auto transposeFinishStart = std::chrono::steady_clock::now();
    const bool transposeFinished = transposer.finish(transposeFinal);
    const auto transposeFinishTime =
        std::chrono::steady_clock::now() - transposeFinishStart;
    const auto transposeFinishNanoseconds =
        static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                transposeFinishTime).count());
    transposeNanoseconds += transposeFinishNanoseconds;
    totalNanoseconds += transposeFinishNanoseconds;
    if (!transposeFinished)
        return false;

    outputSamples += transposedTail.size() + transposeFinal.size();
    outputFinite = outputFinite &&
        std::all_of(
            transposedTail.begin(),
            transposedTail.end(),
            [](float sample) { return std::isfinite(sample); }) &&
        std::all_of(
            transposeFinal.begin(),
            transposeFinal.end(),
            [](float sample) { return std::isfinite(sample); });
    return true;
}

bool benchmarkDspBlockSizes()
{
    constexpr size_t inputFrames = 64 * 2048;
    constexpr size_t repetitions = 5;
    const size_t blockSizes[]{64, 128, 256, 512};
    const std::vector<float> input = makeTone(inputFrames, 310.0f);
    bool passed = true;

    for (const size_t blockFrames : blockSizes)
    {
        const size_t blockCount = inputFrames / blockFrames;
        std::vector<double> callbackLoads;
        std::vector<double> correctionLoads;
        std::vector<double> transposeLoads;
        callbackLoads.reserve(blockCount * repetitions);
        correctionLoads.reserve(blockCount * repetitions);
        transposeLoads.reserve(blockCount * repetitions);
        uint64_t correctionNanoseconds = 0;
        uint64_t transposeNanoseconds = 0;
        uint64_t totalNanoseconds = 0;
        size_t outputSamples = 0;
        bool outputFinite = true;

        for (size_t repetition = 0; repetition < repetitions; ++repetition)
        {
            if (!runDspBlockPass(
                    input,
                    blockFrames,
                    callbackLoads,
                    correctionLoads,
                    transposeLoads,
                    correctionNanoseconds,
                    transposeNanoseconds,
                    totalNanoseconds,
                    outputSamples,
                    outputFinite))
            {
                return false;
            }
        }

        std::sort(callbackLoads.begin(), callbackLoads.end());
        std::sort(correctionLoads.begin(), correctionLoads.end());
        std::sort(transposeLoads.begin(), transposeLoads.end());

        const double audioNanoseconds =
            static_cast<double>(inputFrames) /
            static_cast<double>(testSampleRate) *
            1000000000.0 * static_cast<double>(repetitions);
        const double totalLoad =
            static_cast<double>(totalNanoseconds) * 100.0 /
            audioNanoseconds;
        const double correctionLoad =
            static_cast<double>(correctionNanoseconds) * 100.0 /
            audioNanoseconds;
        const double transposeLoad =
            static_cast<double>(transposeNanoseconds) * 100.0 /
            audioNanoseconds;
        const size_t p99Index =
            (callbackLoads.size() * 99 + 99) / 100 - 1;
        const size_t correctionP99Index =
            (correctionLoads.size() * 99 + 99) / 100 - 1;
        const size_t transposeP99Index =
            (transposeLoads.size() * 99 + 99) / 100 - 1;
        const size_t overDeadlineCallbacks = static_cast<size_t>(
            std::count_if(
                callbackLoads.begin(),
                callbackLoads.end(),
                [](double load) { return load > 100.0; }));

        std::cout << std::fixed << std::setprecision(1)
                  << blockFrames << "-frame blocks x " << repetitions
                  << ": avg=" << totalLoad << "% (correction="
                  << correctionLoad << "%, transpose=" << transposeLoad
                  << "%), p99/max=" << callbackLoads[p99Index] << "/"
                  << callbackLoads.back()
                  << "%, over deadline=" << overDeadlineCallbacks << "/"
                  << callbackLoads.size()
                  << ", correction p99/max="
                  << correctionLoads[correctionP99Index] << "/"
                  << correctionLoads.back()
                  << "%, transpose p99/max="
                  << transposeLoads[transposeP99Index] << "/"
                  << transposeLoads.back()
                  << "%, output samples/run="
                  << outputSamples / repetitions << '\n';

        passed = passed &&
            outputSamples > 0 &&
            outputFinite &&
            std::isfinite(totalLoad) &&
            std::isfinite(callbackLoads.back()) &&
            std::isfinite(callbackLoads[p99Index]);
    }

    return passed;
}

float estimateFrequency(
    const std::vector<float>& samples,
    size_t firstFrame,
    double sampleRate)
{
    if (firstFrame >= samples.size() ||
        samples.size() - firstFrame < 2)
    {
        return 0.0f;
    }

    size_t positiveCrossings = 0;
    for (size_t frame = firstFrame + 1; frame < samples.size(); ++frame)
    {
        if (samples[frame - 1] <= 0.0f && samples[frame] > 0.0f)
            ++positiveCrossings;
    }
    return static_cast<float>(positiveCrossings) *
        static_cast<float>(sampleRate) /
        static_cast<float>(samples.size() - firstFrame);
}
}

int main()
{
    const auto uniqueId =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path wavPath =
        std::filesystem::temp_directory_path() /
        ("autotune-realtime-" + std::to_string(uniqueId) + ".wav");

    const bool queuePassed = checkQueue();
    const bool readerPassed = checkStreamReader(wavPath);
    const bool enginePassed = readerPassed && checkRealtimeEngine(wavPath);
    const bool blockBenchmarkPassed = benchmarkDspBlockSizes();
    std::error_code removeError;
    std::filesystem::remove(wavPath, removeError);

    std::cout << "Bounded audio queue: "
              << (queuePassed ? "PASS" : "FAIL") << '\n'
              << "WAV stream reader: "
              << (readerPassed ? "PASS" : "FAIL") << '\n'
              << "Realtime worker and live settings: "
              << (enginePassed ? "PASS" : "FAIL") << '\n'
              << "DSP block-size benchmark: "
              << (blockBenchmarkPassed ? "PASS" : "FAIL") << '\n';
    return queuePassed && readerPassed && enginePassed &&
        blockBenchmarkPassed ? 0 : 1;
}
