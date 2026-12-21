// main.cpp
#include <charconv>
#include <iostream>
#include <iomanip>
#include <filesystem>
#include <string_view>
#include "wavReader/WavReader.h"
#include "wavWriter/WavWriter.h"
#include "dsp/pitchCorrection/AutoPitchCorrector.h"
#include "dsp/pitchShifter/FullBandPitchShifter.h"
#include "scale/Scale.h"

using namespace std;

// Function to get the absolute path of the executable
static filesystem::path getExecutablePath(const char *argv0)
{
    filesystem::path exePath(argv0);
    if (exePath.is_relative())
    {
        exePath = filesystem::current_path() / exePath;
    }
    return filesystem::weakly_canonical(exePath);
}

static filesystem::path getAssetPath(const filesystem::path &exePath)
{
    return exePath.parent_path() / ".." / ".." / "assets" / "rainbow.wav";
}

static bool parseTransposeSemitones(
    int argc,
    char **argv,
    int &transposeSemitones)
{
    if (argc == 1)
    {
        transposeSemitones = 0;
        return true;
    }

    if (argc != 3 || string_view(argv[1]) != "--transpose")
        return false;

    const string_view value(argv[2]);
    const auto parsed = from_chars(
        value.data(),
        value.data() + value.size(),
        transposeSemitones);
    return parsed.ec == errc{} &&
        parsed.ptr == value.data() + value.size() &&
        transposeSemitones >= -12 &&
        transposeSemitones <= 12;
}

// ----- Main function -----
int main(int argc, char **argv)
{
    int transposeSemitones = 0;
    if (!parseTransposeSemitones(argc, argv, transposeSemitones))
    {
        cerr << "Usage: " << argv[0]
             << " [--transpose -12..12]\n";
        return 2;
    }

    WavReader reader;
    Scale scale(60, ScaleType::Major);

    filesystem::path exePath = getExecutablePath(argv[0]);
    filesystem::path assetPath = getAssetPath(exePath);

    cout << "Executable path: " << exePath << "\n";
    cout << "Asset path: " << assetPath << "\n";
    cout << "\n=======Launching AutoTune=======" << endl;

    if (!reader.load(assetPath))
    {
        return 1;
    }

    const float sampleRate = static_cast<float>(reader.getSampleRate());
    AutoPitchCorrectionResult correction =
        AutoPitchCorrector::processInterleaved(
        reader.getSamples(),
        reader.getChannels(),
        sampleRate,
        scale,
        2048,
        512,
        50.0f,
        1000.0f,
        1.0f);
    if (correction.samples.size() != reader.getSamples().size() ||
        correction.frameAnalysis.empty() ||
        correction.frameDiagnostics.size() !=
            correction.frameAnalysis.size())
    {
        std::cerr << "Failed to automatically correct the input audio.\n";
        return 1;
    }

    const vector<float> transposedSamples =
        FullBandPitchShifter::processInterleaved(
            correction.samples,
            reader.getChannels(),
            transposeSemitones);
    if (transposedSamples.size() != correction.samples.size())
    {
        cerr << "Failed to transpose the corrected audio.\n";
        return 1;
    }

    std::cout << "Output samples: "
              << transposedSamples.size() << '\n';
    std::cout << "Transpose: "
              << transposeSemitones << " semitones\n";
    std::cout << "Analyzed frames: "
              << correction.frameAnalysis.size() << '\n';

    const bool saved = WavWriter::writeFloatWav(
        "output_3.wav",
        reader.getSampleRate(),
        transposedSamples,
        reader.getChannels());

    if (saved)
        std::cout << "Output saved to output_3.wav\n";
    else
        std::cout << "Failed to save output_3.wav\n";
    //------------------------------------------------------------------------

    for (size_t i = 0; i < correction.frameAnalysis.size(); ++i)
    {
        const PitchAnalysisResult& analysis = correction.frameAnalysis[i];
        const PitchCorrectionFrameDiagnostics& diagnostics =
            correction.frameDiagnostics[i];
        const float time = static_cast<float>(i * 512) /
            static_cast<float>(reader.getSampleRate());

        const char *noteName = analysis.note.name ? analysis.note.name : "Invalid";
        const char *targetNoteName = analysis.targetNote.name ? analysis.targetNote.name : "Invalid";

        std::cout << "\nTime: "
                  << std::fixed << std::setprecision(3)
                  << time
                  << " s      Pitch: "
                  << analysis.pitchResult.frequency
                  << " | Frequency: "
                  << analysis.targetFrequency
                  << " Hz | Correlation: "
                  << analysis.pitchResult.correlation
                  << "      Note: "
                  << noteName
                  << " | MIDI: "
                  << analysis.note.midi
                  << "| Cents: "
                  << analysis.cents
                  << " ct | Target Note: "
                  << targetNoteName
                  << " | MIDI: "
                  << analysis.targetNote.midi
                  << " | Tracked F0: "
                  << diagnostics.trackedFrequency
                  << " Hz | Stable target MIDI: "
                  << diagnostics.targetMidi
                  << " | Smoothed target: "
                  << diagnostics.smoothedTargetFrequency
                  << " Hz | Requested correction: "
                  << diagnostics.requestedCorrectionCents
                  << " ct | Applied correction: "
                  << diagnostics.smoothedCorrectionCents
                  << " ct | Ratio: "
                  << diagnostics.pitchRatio
                  << " | Local phase shift: "
                  << diagnostics.phaseShiftSamples
                  << " samples | PSOLA: "
                  << (diagnostics.pitchShiftApplied ? "yes" : "no")
                  << " | Phase alignment correlation: "
                  << diagnostics.phaseAlignmentCorrelation
                  << " | Search limit: "
                  << diagnostics.phaseShiftSearchLimitSamples
                  << " samples | Boundary hit: "
                  << (diagnostics.phaseShiftAtSearchLimit ? "yes" : "no")
                  << " | Alignment valid: "
                  << (diagnostics.phaseAlignmentValid ? "yes" : "no");
    }

    return 0;
}