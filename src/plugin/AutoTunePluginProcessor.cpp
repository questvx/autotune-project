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
    minimumPitchMidiNoteParameter =
        parameters.getRawParameterValue(
            AutoTuneParameterIDs::minimumPitchMidiNote);
    maximumPitchMidiNoteParameter =
        parameters.getRawParameterValue(
            AutoTuneParameterIDs::maximumPitchMidiNote);
    jassert(
        rootNoteParameter != nullptr &&
        scaleTypeParameter != nullptr &&
        retuneSpeedParameter != nullptr &&
        flexTuneParameter != nullptr &&
        naturalVibratoParameter != nullptr &&
        humanizeParameter != nullptr &&
        transposeParameter != nullptr &&
        processingModeParameter != nullptr &&
        minimumPitchMidiNoteParameter != nullptr &&
        maximumPitchMidiNoteParameter != nullptr);
    parameters.addParameterListener(
        AutoTuneParameterIDs::processingMode,
        this);
    startTimerHz(60);
}

AutoTunePluginProcessor::~AutoTunePluginProcessor()
{
    stopTimer();
    parameters.removeParameterListener(
        AutoTuneParameterIDs::processingMode,
        this);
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
    layout.add(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{AutoTuneParameterIDs::minimumPitchMidiNote, 1},
        "Lowest Pitch",
        lowestSelectablePitchMidiNote,
        highestSelectablePitchMidiNote,
        lowestSelectablePitchMidiNote));
    layout.add(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{AutoTuneParameterIDs::maximumPitchMidiNote, 1},
        "Highest Pitch",
        lowestSelectablePitchMidiNote,
        highestSelectablePitchMidiNote,
        83));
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
    if (prepared)
        dsp.setActiveMode(settings.lowLatencyMode);
    const int latency = prepared ? dsp.getLatencySamples() : 0;
    setLatencySamples(latency);
    transportPlaying.store(false, std::memory_order_release);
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

    bool isPlaying = true;
    if (auto* hostPlayHead = getPlayHead())
    {
        if (const auto position = hostPlayHead->getPosition())
            isPlaying = position->getIsPlaying();
    }
    transportPlaying.store(isPlaying, std::memory_order_release);

    dsp.setParameters(readDspSettings());
    dsp.processBlock(
        buffer.getArrayOfWritePointers(),
        static_cast<unsigned int>(buffer.getNumChannels()),
        static_cast<size_t>(buffer.getNumSamples()));
}

void AutoTunePluginProcessor::timerCallback()
{
    applyPendingProcessingModeChange();
}

void AutoTunePluginProcessor::parameterChanged(
    const juce::String& parameterID,
    float)
{
    if (parameterID != AutoTuneParameterIDs::processingMode)
        return;

    if (auto* messageManager =
            juce::MessageManager::getInstanceWithoutCreating();
        messageManager != nullptr &&
        messageManager->isThisTheMessageThread())
    {
        applyPendingProcessingModeChange();
    }
}

void AutoTunePluginProcessor::applyPendingProcessingModeChange()
{
    if (transportPlaying.load(std::memory_order_acquire))
        return;

    const bool requestedLowLatencyMode =
        processingModeParameter->load(std::memory_order_relaxed) >= 0.5f;
    if (requestedLowLatencyMode != dsp.isLowLatencyModeActive())
    {
        dsp.setActiveMode(requestedLowLatencyMode);
        setLatencySamples(dsp.getLatencySamples());
    }
}

float AutoTunePluginProcessor::getLatestPitchFrequency() const noexcept
{
    return dsp.getLatestPitchFrequency();
}

float AutoTunePluginProcessor::getLatestCorrectedPitchFrequency() const noexcept
{
    return dsp.getLatestCorrectedPitchFrequency();
}

uint64_t AutoTunePluginProcessor::getPitchUpdateCount() const noexcept
{
    return dsp.getPitchUpdateCount();
}

int AutoTunePluginProcessor::getMinimumPitchMidiNote() const noexcept
{
    return static_cast<int>(
        minimumPitchMidiNoteParameter->load(std::memory_order_relaxed));
}

int AutoTunePluginProcessor::getMaximumPitchMidiNote() const noexcept
{
    return static_cast<int>(
        maximumPitchMidiNoteParameter->load(std::memory_order_relaxed));
}

bool AutoTunePluginProcessor::setPitchSearchRange(
    int minimumMidiNote,
    int maximumMidiNote)
{
    PitchSearchRange range;
    if (!tryGetPitchSearchRange(
            minimumMidiNote,
            maximumMidiNote,
            range))
    {
        return false;
    }

    auto* minimumParameter =
        parameters.getParameter(AutoTuneParameterIDs::minimumPitchMidiNote);
    auto* maximumParameter =
        parameters.getParameter(AutoTuneParameterIDs::maximumPitchMidiNote);
    if (minimumParameter == nullptr || maximumParameter == nullptr)
        return false;

    const int currentMinimum = getMinimumPitchMidiNote();
    const int currentMaximum = getMaximumPitchMidiNote();
    const auto setParameterValue = [](
                                       juce::RangedAudioParameter* parameter,
                                       int value)
    {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(
            parameter->convertTo0to1(static_cast<float>(value)));
        parameter->endChangeGesture();
    };

    if (minimumMidiNote > currentMaximum)
    {
        if (maximumMidiNote != currentMaximum)
            setParameterValue(maximumParameter, maximumMidiNote);
        if (minimumMidiNote != currentMinimum)
            setParameterValue(minimumParameter, minimumMidiNote);
    }
    else if (maximumMidiNote < currentMinimum)
    {
        if (minimumMidiNote != currentMinimum)
            setParameterValue(minimumParameter, minimumMidiNote);
        if (maximumMidiNote != currentMaximum)
            setParameterValue(maximumParameter, maximumMidiNote);
    }
    else
    {
        if (minimumMidiNote != currentMinimum)
            setParameterValue(minimumParameter, minimumMidiNote);
        if (maximumMidiNote != currentMaximum)
            setParameterValue(maximumParameter, maximumMidiNote);
    }

    return true;
}

RealtimePluginDspSettings AutoTunePluginProcessor::readDspSettings() const noexcept
{
    const int scaleIndex = static_cast<int>(
        scaleTypeParameter->load(std::memory_order_relaxed));
    int minimumPitchMidiNote = getMinimumPitchMidiNote();
    int maximumPitchMidiNote = getMaximumPitchMidiNote();
    if (maximumPitchMidiNote <= minimumPitchMidiNote)
    {
        if (minimumPitchMidiNote >= highestSelectablePitchMidiNote)
            minimumPitchMidiNote = highestSelectablePitchMidiNote - 1;
        maximumPitchMidiNote = minimumPitchMidiNote + 1;
    }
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
        processingModeParameter->load(std::memory_order_relaxed) >= 0.5f,
        minimumPitchMidiNote,
        maximumPitchMidiNote};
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
    const double sampleRate = getSampleRate();
    return sampleRate > 0.0
        ? static_cast<double>(dsp.getLatencySamples()) / sampleRate
        : 0.0;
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
