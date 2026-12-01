#include "AutoTunePluginProcessor.h"
#include "AutoTunePluginEditor.h"

AutoTunePluginProcessor::AutoTunePluginProcessor()
    : AudioProcessor(
          BusesProperties()
              .withInput(
                  "Input",
                  juce::AudioChannelSet::stereo(),
                  true)
              .withOutput(
                  "Output",
                  juce::AudioChannelSet::stereo(),
                  true)),
      parameters(
          *this,
          nullptr,
          "AutoTuneParameters",
          createParameterLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout
AutoTunePluginProcessor::createParameterLayout()
{
    using ParameterLayout =
        juce::AudioProcessorValueTreeState::ParameterLayout;
    ParameterLayout layout;

    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{AutoTuneParameterIDs::rootNote, 1},
        "Root Note",
        juce::StringArray{
            "C", "C#", "D", "D#", "E", "F",
            "F#", "G", "G#", "A", "A#", "B"},
        0));
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{AutoTuneParameterIDs::scaleType, 1},
        "Scale",
        juce::StringArray{"Major", "Minor"},
        0));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{AutoTuneParameterIDs::retuneSpeed, 1},
        "Retune Speed",
        juce::NormalisableRange<float>(1.0f, 100.0f, 1.0f),
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{AutoTuneParameterIDs::flexTune, 1},
        "Flex Tune",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f),
        50.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{AutoTuneParameterIDs::naturalVibrato, 1},
        "Natural Vibrato",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f),
        30.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{AutoTuneParameterIDs::humanize, 1},
        "Humanize",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f),
        20.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));
    layout.add(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{AutoTuneParameterIDs::transpose, 1},
        "Transpose",
        -12,
        12,
        0,
        juce::AudioParameterIntAttributes().withLabel("st")));

    return layout;
}

const juce::String AutoTunePluginProcessor::getName() const
{
    return "AutoTune";
}

void AutoTunePluginProcessor::prepareToPlay(
    double sampleRate,
    int samplesPerBlock)
{
    juce::ignoreUnused(sampleRate, samplesPerBlock);
}

void AutoTunePluginProcessor::releaseResources()
{
}

bool AutoTunePluginProcessor::isBusesLayoutSupported(
    const BusesLayout& layouts) const
{
    const auto inputChannels = layouts.getMainInputChannelSet();
    const auto outputChannels = layouts.getMainOutputChannelSet();
    const bool monoOrStereo =
        inputChannels == juce::AudioChannelSet::mono() ||
        inputChannels == juce::AudioChannelSet::stereo();
    return monoOrStereo && inputChannels == outputChannels;
}

void AutoTunePluginProcessor::processBlock(
    juce::AudioBuffer<float>& buffer,
    juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    midiMessages.clear();

    const int inputChannels = getTotalNumInputChannels();
    for (int channel = inputChannels;
         channel < buffer.getNumChannels();
         ++channel)
    {
        buffer.clear(channel, 0, buffer.getNumSamples());
    }
}

bool AutoTunePluginProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* AutoTunePluginProcessor::createEditor()
{
    return new AutoTunePluginEditor(*this);
}

double AutoTunePluginProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

bool AutoTunePluginProcessor::acceptsMidi() const
{
    return false;
}

bool AutoTunePluginProcessor::producesMidi() const
{
    return false;
}

bool AutoTunePluginProcessor::isMidiEffect() const
{
    return false;
}

int AutoTunePluginProcessor::getNumPrograms()
{
    return 1;
}

int AutoTunePluginProcessor::getCurrentProgram()
{
    return 0;
}

void AutoTunePluginProcessor::setCurrentProgram(int index)
{
    juce::ignoreUnused(index);
}

const juce::String AutoTunePluginProcessor::getProgramName(int index)
{
    juce::ignoreUnused(index);
    return {};
}

void AutoTunePluginProcessor::changeProgramName(
    int index,
    const juce::String& newName)
{
    juce::ignoreUnused(index, newName);
}

void AutoTunePluginProcessor::getStateInformation(
    juce::MemoryBlock& destinationData)
{
    const auto state = parameters.copyState();
    if (const auto xml = state.createXml())
        copyXmlToBinary(*xml, destinationData);
}

void AutoTunePluginProcessor::setStateInformation(
    const void* data,
    int sizeInBytes)
{
    if (const auto xml = getXmlFromBinary(data, sizeInBytes);
        xml != nullptr &&
        xml->hasTagName(parameters.state.getType()))
    {
        parameters.replaceState(juce::ValueTree::fromXml(*xml));
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AutoTunePluginProcessor();
}
