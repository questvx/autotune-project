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
}

class AutoTunePluginProcessor final : public juce::AudioProcessor
{
public:
    AutoTunePluginProcessor();
    ~AutoTunePluginProcessor() override = default;

    juce::AudioProcessorValueTreeState parameters;

    const juce::String getName() const override;
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(
        juce::AudioBuffer<float>& buffer,
        juce::MidiBuffer& midiMessages) override;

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
    RealtimePluginDsp dsp;
    std::atomic<float>* rootNoteParameter = nullptr;
    std::atomic<float>* scaleTypeParameter = nullptr;
    std::atomic<float>* retuneSpeedParameter = nullptr;
    std::atomic<float>* flexTuneParameter = nullptr;
    std::atomic<float>* naturalVibratoParameter = nullptr;
    std::atomic<float>* humanizeParameter = nullptr;
    std::atomic<float>* transposeParameter = nullptr;

    RealtimePluginDspSettings readDspSettings() const noexcept;

    static juce::AudioProcessorValueTreeState::ParameterLayout
        createParameterLayout();
};
