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
    rootNoteParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::rootNote);
    scaleTypeParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::scaleType);
    retuneSpeedParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::retuneSpeed);
    flexTuneParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::flexTune);
    naturalVibratoParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::naturalVibrato);
    humanizeParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::humanize);
    transposeParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::transpose);
    processingModeParameter =
        parameters.getRawParameterValue(AutoTuneParameterIDs::processingMode);
    jassert(
        rootNoteParameter != nullptr &&
        scaleTypeParameter != nullptr &&
        retuneSpeedParameter != nullptr &&
        flexTuneParameter != nullptr &&
        naturalVibratoParameter != nullptr &&
        humanizeParameter != nullptr &&
        transposeParameter != nullptr &&
        processingModeParameter != nullptr);
    startTimer(20);
}

AutoTunePluginProcessor::~AutoTunePluginProcessor()
{
    stopTimer();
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
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{AutoTuneParameterIDs::processingMode, 1},
        "Processing Mode",
        juce::StringArray{"Quality", "Low Latency"},
        0));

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
    const auto settings = readDspSettings();
    const bool prepared = dsp.prepare(
        sampleRate,
        static_cast<unsigned int>(getTotalNumInputChannels()),
        samplesPerBlock,
        settings);
    const int latency = prepared ? dsp.getLatencySamples() : 0;
    setLatencySamples(latency);
    lastReportedLatencySamples.store(latency, std::memory_order_release);
    dsp.acknowledgeLatencyChange(latency);
    if (!prepared)
        juce::Logger::writeToLog("AutoTune VST could not prepare its DSP.");
}

void AutoTunePluginProcessor::releaseResources()
{
    dsp.release();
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

    dsp.setParameters(readDspSettings());
    dsp.processBlock(
        buffer.getArrayOfWritePointers(),
        static_cast<unsigned int>(buffer.getNumChannels()),
        static_cast<size_t>(buffer.getNumSamples()));
}

RealtimePluginDspSettings AutoTunePluginProcessor::readDspSettings() const noexcept
{
    const int scaleIndex = static_cast<int>(
        scaleTypeParameter->load(std::memory_order_relaxed));
    return {
        static_cast<int>(
            rootNoteParameter->load(std::memory_order_relaxed)),
        scaleIndex == 0 ? ScaleType::Major : ScaleType::Minor,
        retuneSpeedParameter->load(std::memory_order_relaxed),
        flexTuneParameter->load(std::memory_order_relaxed),
        naturalVibratoParameter->load(std::memory_order_relaxed),
        humanizeParameter->load(std::memory_order_relaxed),
        static_cast<int>(
            transposeParameter->load(std::memory_order_relaxed)),
        processingModeParameter->load(std::memory_order_relaxed) >= 0.5f};
}

void AutoTunePluginProcessor::timerCallback()
{
    const int latency = dsp.getLatencySamples();
    const int lastReported =
        lastReportedLatencySamples.load(std::memory_order_acquire);
    if (latency != lastReported)
    {
        setLatencySamples(latency);
        lastReportedLatencySamples.store(
            latency,
            std::memory_order_release);
    }

    dsp.acknowledgeLatencyChange(latency);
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
