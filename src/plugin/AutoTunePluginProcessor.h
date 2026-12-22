#pragma once

#include "RealtimePluginDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace AutoTuneParameterIDs
{
inline constexpr char rootNote[] = "rootNote";
inline constexpr char scaleType[] = "scaleType";
inline constexpr char retuneSpeed[] = "retuneSpeed";
inline constexpr char flexTune[] = "flexTune";
inline constexpr char naturalVibrato[] = "naturalVibrato";
inline constexpr char humanize[] = "humanize";
inline constexpr char transpose[] = "transpose";
inline constexpr char processingMode[] = "processingMode";
inline constexpr char minimumPitchMidiNote[] = "minimumPitchMidiNote";
inline constexpr char maximumPitchMidiNote[] = "maximumPitchMidiNote";
}

class AutoTunePluginProcessor final
    : public juce::AudioProcessor
    , private juce::AudioProcessorValueTreeState::Listener
    , private juce::Timer
{
public:
    AutoTunePluginProcessor();
    ~AutoTunePluginProcessor() override;

    juce::AudioProcessorValueTreeState parameters;

    const juce::String getName() const override;
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(
        juce::AudioBuffer<float>& buffer,
        juce::MidiBuffer& midiMessages) override;
    float getLatestPitchFrequency() const noexcept;
    float getLatestCorrectedPitchFrequency() const noexcept;
    uint64_t getPitchUpdateCount() const noexcept;
    int getMinimumPitchMidiNote() const noexcept;
    int getMaximumPitchMidiNote() const noexcept;
    bool setPitchSearchRange(
        int minimumMidiNote,
        int maximumMidiNote);

    bool hasEditor() const override;
    juce::AudioProcessorEditor* createEditor() override;

    double getTailLengthSeconds() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destinationData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    void parameterChanged(
        const juce::String& parameterID,
        float newValue) override;
    void applyPendingProcessingModeChange();
    void timerCallback() override;

    RealtimePluginDsp dsp;
    std::atomic<bool> transportPlaying{false};
    std::atomic<float>* rootNoteParameter = nullptr;
    std::atomic<float>* scaleTypeParameter = nullptr;
    std::atomic<float>* retuneSpeedParameter = nullptr;
    std::atomic<float>* flexTuneParameter = nullptr;
    std::atomic<float>* naturalVibratoParameter = nullptr;
    std::atomic<float>* humanizeParameter = nullptr;
    std::atomic<float>* transposeParameter = nullptr;
    std::atomic<float>* processingModeParameter = nullptr;
    std::atomic<float>* minimumPitchMidiNoteParameter = nullptr;
    std::atomic<float>* maximumPitchMidiNoteParameter = nullptr;

    RealtimePluginDspSettings readDspSettings() const noexcept;

    static juce::AudioProcessorValueTreeState::ParameterLayout
        createParameterLayout();
};
