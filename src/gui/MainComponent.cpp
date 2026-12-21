#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include "MainComponent.h"

#include <BinaryData.h>

#include "dsp/pitchCorrection/AutoPitchCorrector.h"
#include "dsp/pitchShifter/FullBandPitchShifter.h"
#include "scale/Scale.h"
#include "wavReader/WavReader.h"
#include "wavWriter/WavWriter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <iterator>
#include <iostream>
#include <sstream>
#include <vector>

namespace
{
const juce::Colour backgroundColour(0xff70cbd5);
const juce::Colour borderColour(juce::Colours::white);
const juce::Colour textColour(juce::Colours::white);
const juce::Colour mutedTextColour(juce::Colours::white);
const juce::Colour pitchAccentColour(0xff00ff00);
const juce::Colour correctedPitchColour(0xffff08e6);
const juce::Colour controlBackgroundColour(
    juce::Colours::white.withAlpha(0.20f));
const juce::Colour knobFaceColour(juce::Colours::white.withAlpha(0.45f));

juce::Typeface::Ptr loadEmbeddedTypeface(
    const char* data,
    int dataSize,
    const juce::String& name)
{
    auto typeface = juce::Typeface::createSystemTypefaceFor(
        data,
        static_cast<size_t>(dataSize));
    if (typeface == nullptr)
        juce::Logger::writeToLog("Failed to load embedded font: " + name);
    return typeface;
}

const juce::Typeface::Ptr& audiowideTypeface()
{
    static const auto typeface = loadEmbeddedTypeface(
        BinaryData::AudiowideRegular_ttf,
        BinaryData::AudiowideRegular_ttfSize,
        "Audiowide");
    return typeface;
}

const juce::Typeface::Ptr& oxaniumTypeface()
{
    static const auto typeface = loadEmbeddedTypeface(
        BinaryData::OxaniumSemiBold_ttf,
        BinaryData::OxaniumSemiBold_ttfSize,
        "Oxanium");
    return typeface;
}

juce::Font makeAudiowideFont(float height)
{
    const auto& typeface = audiowideTypeface();
    return typeface != nullptr
        ? juce::Font(juce::FontOptions(typeface).withHeight(height))
        : juce::Font(juce::FontOptions(height));
}

juce::Font makeOxaniumFont(float height)
{
    const auto& typeface = oxaniumTypeface();
    return typeface != nullptr
        ? juce::Font(juce::FontOptions(typeface).withHeight(height))
        : juce::Font(juce::FontOptions(height));
}

void printPlaybackMetrics(const RealtimePlaybackEngine& engine)
{
    const double averageLoad =
        engine.getAverageProcessingLoadPercent();
    const double correctionLoad =
        engine.getCorrectionProcessingLoadPercent();
    const double transposeLoad =
        engine.getTransposeProcessingLoadPercent();
    const double resamplingLoad =
        engine.getResamplingProcessingLoadPercent();
    const double otherLoad = std::max(
        0.0,
        averageLoad - correctionLoad - transposeLoad - resamplingLoad);

    std::ostringstream output;
    output << "Realtime playback finished\n"
           << "DSP avg/max: "
           << std::fixed << std::setprecision(1)
           << averageLoad
           << "/"
           << engine.getMaximumBlockProcessingLoadPercent()
           << "%\n"
           << "Stage avg load: correction " << correctionLoad
           << "%, transpose " << transposeLoad
           << "%, resampling " << resamplingLoad
           << "%, other block work " << otherLoad << "%\n"
           << "Gaps: " << engine.getUnderrunFrames() << " frames ("
           << engine.getUnderrunCount() << " callbacks)\n"
           << "Minimum queue: " << engine.getMinimumQueuedFrames()
           << " frames\n";
    const std::string metrics = output.str();

#if defined(_WIN32)
    if (GetConsoleWindow() == nullptr &&
        !AttachConsole(ATTACH_PARENT_PROCESS) &&
        GetLastError() != ERROR_ACCESS_DENIED &&
        !AllocConsole())
    {
        OutputDebugStringA(metrics.c_str());
        return;
    }

#if defined(_MSC_VER)
    FILE* consoleOutput = nullptr;
    if (freopen_s(&consoleOutput, "CONOUT$", "w", stdout) != 0 ||
        consoleOutput == nullptr)
    {
        OutputDebugStringA(metrics.c_str());
        return;
    }
    FILE* consoleError = nullptr;
    if (freopen_s(&consoleError, "CONOUT$", "w", stderr) != 0 ||
        consoleError == nullptr)
    {
        OutputDebugStringA(metrics.c_str());
        return;
    }
#else
    if (std::freopen("CONOUT$", "w", stdout) == nullptr ||
        std::freopen("CONOUT$", "w", stderr) == nullptr)
    {
        OutputDebugStringA(metrics.c_str());
        return;
    }
#endif
#endif

    std::cout << metrics << std::flush;
}

std::vector<float> calculateWaveformPeaks(
    WavStreamReader& reader,
    bool& succeeded)
{
    constexpr size_t barCount = 72;
    std::vector<float> peaks(barCount, 0.0f);
    succeeded = false;
    const unsigned int channelCount = reader.getChannels();
    const size_t totalFrames = reader.getTotalFrames();
    if (!reader.isOpen() ||
        (channelCount != 1 && channelCount != 2))
    {
        return peaks;
    }

    constexpr size_t blockCapacity = 2048;
    std::vector<float> block(blockCapacity * channelCount, 0.0f);
    size_t processedFrames = 0;
    while (processedFrames < totalFrames)
    {
        const size_t requestedFrames = std::min(
            blockCapacity,
            totalFrames - processedFrames);
        size_t framesRead = 0;
        if (!reader.readFrames(
                block.data(),
                requestedFrames,
                framesRead) ||
            framesRead != requestedFrames)
        {
            return peaks;
        }

        for (size_t frame = 0; frame < framesRead; ++frame)
        {
            const size_t absoluteFrame = processedFrames + frame;
            const size_t bar = std::min(
                barCount - 1,
                static_cast<size_t>(
                    static_cast<long double>(absoluteFrame) *
                    static_cast<long double>(barCount) /
                    static_cast<long double>(totalFrames)));
            for (unsigned int channel = 0; channel < channelCount; ++channel)
            {
                peaks[bar] = std::max(
                    peaks[bar],
                    std::abs(block[frame * channelCount + channel]));
            }
        }
        processedFrames += framesRead;
    }

    succeeded = true;
    return peaks;
}

void appendCorrectionResult(
    AutoPitchCorrectionResult& destination,
    AutoPitchCorrectionResult&& source)
{
    destination.samples.insert(
        destination.samples.end(),
        std::make_move_iterator(source.samples.begin()),
        std::make_move_iterator(source.samples.end()));
    destination.frameAnalysis.insert(
        destination.frameAnalysis.end(),
        std::make_move_iterator(source.frameAnalysis.begin()),
        std::make_move_iterator(source.frameAnalysis.end()));
    destination.frameDiagnostics.insert(
        destination.frameDiagnostics.end(),
        std::make_move_iterator(source.frameDiagnostics.begin()),
        std::make_move_iterator(source.frameDiagnostics.end()));
}

}

MainComponent::MainComponent()
{
    setLookAndFeel(&lookAndFeel);
    lookAndFeel.setColour(
        juce::ComboBox::backgroundColourId,
        controlBackgroundColour);
    lookAndFeel.setColour(
        juce::ComboBox::textColourId,
        textColour);
    lookAndFeel.setColour(
        juce::ComboBox::outlineColourId,
        borderColour);
    lookAndFeel.setColour(
        juce::ComboBox::arrowColourId,
        mutedTextColour);
    lookAndFeel.setColour(
        juce::PopupMenu::backgroundColourId,
        juce::Colours::white);
    lookAndFeel.setColour(
        juce::PopupMenu::textColourId,
        juce::Colour(0xff202020));
    lookAndFeel.setColour(
        juce::PopupMenu::highlightedBackgroundColourId,
        juce::Colour(0xff3b6e9a));
    lookAndFeel.setColour(
        juce::PopupMenu::highlightedTextColourId,
        juce::Colours::white);
    lookAndFeel.setColour(
        juce::Slider::textBoxTextColourId,
        textColour);
    lookAndFeel.setColour(
        juce::Slider::textBoxBackgroundColourId,
        controlBackgroundColour);
    lookAndFeel.setColour(
        juce::Slider::textBoxOutlineColourId,
        borderColour);
    lookAndFeel.setColour(
        juce::Slider::rotarySliderOutlineColourId,
        borderColour);

    backgroundImage = juce::ImageCache::getFromMemory(
        BinaryData::autotunebackground2_png,
        BinaryData::autotunebackground2_pngSize);
    if (!backgroundImage.isValid())
    {
        juce::Logger::writeToLog(
            "The embedded AutoTune background image could not be loaded.");
    }

    titleLabel.setText("AutoTune", juce::dontSendNotification);
    titleLabel.setFont(makeAudiowideFont(24.0f));
    titleLabel.setColour(
        juce::Label::textColourId,
        textColour);

    subtitleLabel.setText(
        "STANDALONE",
        juce::dontSendNotification);
    subtitleLabel.setColour(
        juce::Label::textColourId,
        mutedTextColour);

    inputLabel.setText("No input selected", juce::dontSendNotification);
    outputLabel.setText("No output selected", juce::dontSendNotification);
    formatLabel.setText(
        "MONO / STEREO WAV  |  STREAMED PLAYBACK",
        juce::dontSendNotification);
    statusLabel.setText("Choose a file to begin.", juce::dontSendNotification);

    for (juce::Label* label :
         {&inputLabel, &outputLabel, &rootNoteLabel, &scaleTypeLabel,
          &retuneSpeedLabel, &formatLabel, &statusLabel,
          &pitchRangeLabel, &transposeLabel,
          &lowLatencyLabel, &flexTuneLabel, &naturalVibratoLabel,
          &humanizeLabel})
    {
        label->setFont(makeOxaniumFont(label->getFont().getHeight()));
        label->setColour(
            juce::Label::textColourId,
            textColour);
    }

    rootNoteLabel.setText("Root note", juce::dontSendNotification);
    scaleTypeLabel.setText("Scale", juce::dontSendNotification);
    retuneSpeedLabel.setText("Retune Speed", juce::dontSendNotification);
    flexTuneLabel.setText("Flex Tune", juce::dontSendNotification);
    naturalVibratoLabel.setText(
        "Natural Vibrato",
        juce::dontSendNotification);
    humanizeLabel.setText("Humanize", juce::dontSendNotification);
    pitchRangeLabel.setText("Range: G1 - B5", juce::dontSendNotification);
    transposeLabel.setText("Transpose", juce::dontSendNotification);
    lowLatencyLabel.setText("WIP", juce::dontSendNotification);
    formatLabel.setColour(
        juce::Label::textColourId,
        mutedTextColour);
    statusLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xffaebbd0));
    lowLatencyLabel.setColour(
        juce::Label::textColourId,
        mutedTextColour);

    static constexpr std::array<const char*, 12> noteNames{
        "C", "C#", "D", "D#", "E", "F",
        "F#", "G", "G#", "A", "A#", "B"};
    for (int i = 0; i < static_cast<int>(noteNames.size()); ++i)
        rootNoteBox.addItem(noteNames[static_cast<size_t>(i)], i + 1);
    rootNoteBox.setSelectedId(1);
    rootNoteBox.onChange = [this] { updatePlaybackSettings(); };

    scaleTypeBox.addItem("Major", 1);
    scaleTypeBox.addItem("Minor", 2);
    scaleTypeBox.setSelectedId(1);
    scaleTypeBox.onChange = [this] { updatePlaybackSettings(); };

    pitchRangeSlider.setSliderStyle(juce::Slider::TwoValueHorizontal);
    pitchRangeSlider.setTextBoxStyle(
        juce::Slider::NoTextBox,
        false,
        0,
        0);
    pitchRangeSlider.setRange(
        lowestSelectablePitchMidiNote,
        highestSelectablePitchMidiNote,
        1);
    pitchRangeSlider.setMinAndMaxValues(31, 83, juce::dontSendNotification);
    pitchRangeSlider.setColour(
        juce::Slider::trackColourId,
        pitchAccentColour);
    pitchRangeSlider.setColour(
        juce::Slider::thumbColourId,
        textColour);
    pitchRangeSlider.setColour(
        juce::Slider::backgroundColourId,
        borderColour);
    pitchRangeSlider.setTooltip(
        "Drag either handle to set the lowest and highest detected notes.");
    pitchRangeSlider.onValueChange = [this]
    {
        int minimumMidiNote =
            static_cast<int>(std::lround(pitchRangeSlider.getMinValue()));
        int maximumMidiNote =
            static_cast<int>(std::lround(pitchRangeSlider.getMaxValue()));
        if (minimumMidiNote >= maximumMidiNote)
        {
            if (pitchRangeSlider.getThumbBeingDragged() == 1)
            {
                minimumMidiNote = maximumMidiNote - 1;
                pitchRangeSlider.setMinValue(
                    minimumMidiNote,
                    juce::dontSendNotification);
            }
            else
            {
                maximumMidiNote = minimumMidiNote + 1;
                pitchRangeSlider.setMaxValue(
                    maximumMidiNote,
                    juce::dontSendNotification);
            }
        }

        pitchRangeLabel.setText(
            "Range: " + pitchNameForMidiNote(minimumMidiNote) + " - " +
                pitchNameForMidiNote(maximumMidiNote),
            juce::dontSendNotification);
        updatePlaybackSettings();
    };

    transposeSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    transposeSlider.setTextBoxStyle(
        juce::Slider::TextBoxRight,
        false,
        54,
        22);
    transposeSlider.setRange(-12, 12, 1);
    transposeSlider.setValue(0);
    transposeSlider.setTextValueSuffix(" st");
    transposeSlider.setColour(
        juce::Slider::trackColourId,
        pitchAccentColour);
    transposeSlider.setColour(
        juce::Slider::thumbColourId,
        textColour);
    transposeSlider.setColour(
        juce::Slider::textBoxTextColourId,
        textColour);
    transposeSlider.setColour(
        juce::Slider::textBoxBackgroundColourId,
        controlBackgroundColour);
    transposeSlider.setColour(
        juce::Slider::textBoxOutlineColourId,
        borderColour);
    transposeSlider.setTooltip(
        "Shift the corrected pitch by whole semitones.");
    transposeSlider.onValueChange =
        [this] { updatePlaybackSettings(); };
    lowLatencyToggle.setEnabled(false);

    auto configureRotary = [this](juce::Slider& slider, juce::Colour accent)
    {
        slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setNumDecimalPlacesToDisplay(0);
        slider.setTextBoxStyle(
            juce::Slider::TextBoxBelow,
            false,
            64,
            20);
        slider.setTextValueSuffix("%");
        slider.setColour(
            juce::Slider::rotarySliderFillColourId,
            accent);
        slider.setColour(
            juce::Slider::thumbColourId,
            textColour);
        slider.setColour(
            juce::Slider::textBoxTextColourId,
            textColour);
        slider.setColour(
            juce::Slider::textBoxBackgroundColourId,
            controlBackgroundColour);
        slider.setColour(
            juce::Slider::textBoxOutlineColourId,
            borderColour);
    };

    configureRotary(
        retuneSpeedSlider,
        pitchAccentColour.withAlpha(0.50f));
    retuneSpeedSlider.setRange(1.0, 100.0, 1.0);
    retuneSpeedSlider.setValue(100.0);
    retuneSpeedSlider.onValueChange = [this] { updatePlaybackSettings(); };

    configureRotary(
        flexTuneSlider,
        juce::Colour(0xffff0000).withAlpha(0.40f));
    flexTuneSlider.setRange(0.0, 100.0, 1.0);
    flexTuneSlider.setValue(50.0);
    flexTuneSlider.setTooltip(
        "0%: full correction. At 100%, corrections fade in between 30 and 60 cents.");
    flexTuneSlider.onValueChange = [this] { updatePlaybackSettings(); };

    configureRotary(
        naturalVibratoSlider,
        correctedPitchColour.withAlpha(0.40f));
    naturalVibratoSlider.setRange(0.0, 100.0, 1.0);
    naturalVibratoSlider.setValue(30.0);
    naturalVibratoSlider.setTooltip(
        "0%: flatten natural vibrato. 100%: preserve input vibrato.");
    naturalVibratoSlider.onValueChange =
        [this] { updatePlaybackSettings(); };

    configureRotary(
        humanizeSlider,
        juce::Colour(0xffffc34f).withAlpha(0.60f));
    humanizeSlider.setRange(0.0, 100.0, 1.0);
    humanizeSlider.setValue(20.0);
    humanizeSlider.setTooltip(
        "Gradually slows correction on sustained notes; note changes retain the selected Retune Speed.");
    humanizeSlider.onValueChange = [this] { updatePlaybackSettings(); };
    updatePlaybackSettings();

    processButton.setColour(
        juce::TextButton::buttonColourId,
        pitchAccentColour.withAlpha(0.60f));
    processButton.setColour(
        juce::TextButton::textColourOffId,
        juce::Colour(0xffffffff));
    inputButton.setColour(
        juce::TextButton::buttonColourId,
        controlBackgroundColour);
    outputButton.setColour(
        juce::TextButton::buttonColourId,
        controlBackgroundColour);
    settingsButton.setColour(
        juce::TextButton::buttonColourId,
        controlBackgroundColour);
    settingsButton.setTooltip("Select or test the audio output device.");

    inputButton.onClick = [this] { chooseInputFile(); };
    outputButton.onClick = [this] { chooseOutputFile(); };
    processButton.onClick = [this] { startProcessing(); };
    playButton.onClick = [this] { playProcessedAudio(); };
    pauseButton.onClick = [this] { pauseProcessedAudio(); };
    stopButton.onClick = [this] { stopProcessedAudio(); };
    settingsButton.onClick = [this] { showAudioSettings(); };

    const std::array<juce::Component*, 31> components{
        &titleLabel,
        &subtitleLabel,
        &inputLabel,
        &outputLabel,
        &rootNoteLabel,
        &scaleTypeLabel,
        &retuneSpeedLabel,
        &formatLabel,
        &statusLabel,
        &pitchRangeLabel,
        &transposeLabel,
        &lowLatencyLabel,
        &flexTuneLabel,
        &naturalVibratoLabel,
        &humanizeLabel,
        &inputButton,
        &outputButton,
        &processButton,
        &playButton,
        &pauseButton,
        &stopButton,
        &settingsButton,
        &rootNoteBox,
        &scaleTypeBox,
        &pitchRangeSlider,
        &lowLatencyToggle,
        &retuneSpeedSlider,
        &flexTuneSlider,
        &naturalVibratoSlider,
        &humanizeSlider,
        &transposeSlider};
    for (juce::Component* component : components)
        addAndMakeVisible(component);

    setSize(980, 660);
    setAudioChannels(0, 2);
    audioDeviceAvailable =
        deviceManager.getCurrentAudioDevice() != nullptr;
    startTimerHz(10);
    if (!audioDeviceAvailable)
    {
        statusLabel.setText(
            "Audio output unavailable. Processing and export still work.",
            juce::dontSendNotification);
    }
    updateProcessButton();
    updatePlaybackControls();
}

MainComponent::~MainComponent()
{
    setLookAndFeel(nullptr);
    stopTimer();
    playbackEngine.setOutputEnabled(false);
    shutdownAudio();
    playbackEngine.stop();
}

void MainComponent::prepareToPlay(
    int samplesPerBlockExpected,
    double sampleRate)
{
    juce::ignoreUnused(samplesPerBlockExpected);
    playbackEngine.setOutputSampleRate(sampleRate);
}

void MainComponent::getNextAudioBlock(
    const juce::AudioSourceChannelInfo& bufferToFill)
{
    if (bufferToFill.buffer == nullptr)
        return;

    bufferToFill.clearActiveBufferRegion();
    std::array<float*, 2> outputChannels{};
    const int channelCount = std::min(
        bufferToFill.buffer->getNumChannels(),
        static_cast<int>(outputChannels.size()));
    for (int channel = 0; channel < channelCount; ++channel)
    {
        outputChannels[static_cast<size_t>(channel)] =
            bufferToFill.buffer->getWritePointer(channel) +
            bufferToFill.startSample;
    }
    playbackEngine.read(
        outputChannels.data(),
        static_cast<size_t>(channelCount),
        static_cast<size_t>(bufferToFill.numSamples));

    float peak = 0.0f;
    if (bufferToFill.buffer != nullptr)
    {
        for (int channel = 0;
             channel < bufferToFill.buffer->getNumChannels();
             ++channel)
        {
            const float* samples =
                bufferToFill.buffer->getReadPointer(channel) +
                bufferToFill.startSample;
            for (int sample = 0; sample < bufferToFill.numSamples; ++sample)
                peak = std::max(peak, std::abs(samples[sample]));
        }
    }

    callbackPeak.store(peak, std::memory_order_relaxed);
    callbackBlockCount.fetch_add(1, std::memory_order_relaxed);
}

void MainComponent::releaseResources()
{
    playbackEngine.setOutputEnabled(false);
}

void MainComponent::timerCallback()
{
    juce::AudioIODevice* device =
        deviceManager.getCurrentAudioDevice();
    audioDeviceAvailable =
        device != nullptr &&
        device->getActiveOutputChannels().countNumberOfSetBits() > 0 &&
        device->isPlaying();

    if (playbackStarted && playbackEngine.hasError())
    {
        playbackEngine.setOutputEnabled(false);
        const juce::String error =
            playbackEngine.getErrorMessage();
        playbackEngine.stop();
        playbackStarted = false;
        playbackPaused = false;
        statusLabel.setText(
            error,
            juce::dontSendNotification);
    }
    else if (playbackStarted && playbackEngine.isDrained())
    {
        printPlaybackMetrics(playbackEngine);
        playbackEngine.stop();
        playbackStarted = false;
        playbackPaused = false;
        statusLabel.setText(
            "Realtime playback finished.",
            juce::dontSendNotification);
    }
    else if (playbackStarted && playbackPaused)
    {
        playbackEngine.setOutputEnabled(false);
    }
    else if (playbackStarted && !audioDeviceAvailable)
    {
        playbackEngine.stop();
        playbackStarted = false;
        playbackPaused = false;
        statusLabel.setText(
            "Audio output unavailable. Select a device, then press Play.",
            juce::dontSendNotification);
    }
    else if (playbackStarted && !playbackEngine.isReadyToPlay())
    {
        statusLabel.setText(
            "Preparing realtime playback...",
            juce::dontSendNotification);
    }
    else if (playbackStarted)
    {
        playbackEngine.setOutputEnabled(true);
        const unsigned long long callbackCount =
            callbackBlockCount.load(std::memory_order_relaxed);
        if (callbackCount != lastReportedCallbackBlockCount)
        {
            lastReportedCallbackBlockCount = callbackCount;
            const float peak =
                callbackPeak.load(std::memory_order_relaxed);
            const juce::String deviceName = device != nullptr
                ? device->getName()
                : juce::String("no output device");
            const juce::String playbackMetrics =
                "DSP avg/max " +
                juce::String(
                    playbackEngine.getAverageProcessingLoadPercent(),
                    1) +
                "/" +
                juce::String(
                    playbackEngine.getMaximumBlockProcessingLoadPercent(),
                    1) +
                "% | gaps " +
                juce::String(static_cast<int>(
                    playbackEngine.getUnderrunFrames())) +
                "f | min queue " +
                juce::String(static_cast<int>(
                    playbackEngine.getMinimumQueuedFrames())) +
                "f";
            statusLabel.setText(
                playbackMetrics,
                juce::dontSendNotification);
            statusLabel.setTooltip(
                "Playing via " + deviceName + " | " +
                playbackMetrics + " | output peak " +
                juce::String(peak, 3) + " | short callbacks " +
                juce::String(static_cast<int>(
                    playbackEngine.getUnderrunCount())));
        }
        else
        {
            statusLabel.setText(
                "Playback started, but the audio callback is not running. "
                "Check Settings for the output device.",
                juce::dontSendNotification);
        }
    }
    else if (inputFile.existsAsFile() &&
             !audioDeviceAvailable &&
             !processing)
    {
        statusLabel.setText(
            "No active audio output device. Open Settings to select one.",
            juce::dontSendNotification);
    }

    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(backgroundColour);
    if (backgroundImage.isValid())
        graphics.drawImageAt(backgroundImage, 0, 0);

    const auto header =
        getLocalBounds().reduced(20).removeFromTop(44);
    auto panels = getLocalBounds().reduced(20);
    panels.removeFromTop(56);
    auto topPanel = panels.removeFromTop(328);
    auto settingsPanel = topPanel.removeFromRight(248);
    topPanel.removeFromRight(12);
    panels.removeFromTop(14);
    const auto knobPanel = panels;

    drawGlassPanel(graphics, header, 16.0f);
    drawGlassPanel(graphics, topPanel, 16.0f);
    drawGlassPanel(graphics, settingsPanel, 16.0f);
    drawGlassPanel(graphics, knobPanel, 18.0f);

    if (waveformDisplayArea.isEmpty())
        return;

    const float centreY =
        static_cast<float>(waveformDisplayArea.getCentreY());
    const float centreX =
        static_cast<float>(waveformDisplayArea.getCentreX());
    const float maxHeight =
        static_cast<float>(waveformDisplayArea.getHeight()) * 0.42f;

    graphics.setColour(borderColour);
    graphics.drawLine(
        static_cast<float>(waveformDisplayArea.getX() + 8),
        centreY,
        static_cast<float>(waveformDisplayArea.getRight() - 8),
        centreY,
        1.0f);

    for (size_t i = 0; i < waveformPeaks.size(); ++i)
    {
        const float fraction = waveformPeaks.size() > 1
            ? static_cast<float>(i) /
                static_cast<float>(waveformPeaks.size() - 1)
            : 0.5f;
        const float x = static_cast<float>(waveformDisplayArea.getX() + 8) +
            fraction *
                static_cast<float>(waveformDisplayArea.getWidth() - 16);
        if (std::abs(x - centreX) < 82.0f)
            continue;

        const float amplitude = juce::jmax(
            3.0f,
            waveformPeaks[i] * maxHeight);
        graphics.setColour(
            pitchAccentColour.withAlpha(juce::jlimit(
                0.35f,
                1.0f,
                0.35f + 0.65f * waveformPeaks[i])));
        graphics.drawLine(
            x,
            centreY - amplitude,
            x,
            centreY + amplitude,
            2.0f);
    }
}

void MainComponent::drawGlassPanel(
    juce::Graphics& graphics,
    juce::Rectangle<int> bounds,
    float cornerRadius) const
{
    if (bounds.isEmpty() ||
        !graphics.getClipBounds().intersects(bounds))
        return;

    graphics.saveState();
    juce::Path clip;
    clip.addRoundedRectangle(bounds.toFloat(), cornerRadius);
    graphics.reduceClipRegion(clip);
    if (blurredBackgroundImage.isValid())
        graphics.drawImageAt(blurredBackgroundImage, 0, 0);
    graphics.restoreState();

    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(
        bounds.toFloat().reduced(0.5f),
        cornerRadius,
        1.0f);
}

void MainComponent::updateBackgroundCache()
{
    if (!backgroundImage.isValid() || blurredBackgroundImage.isValid())
        return;

    const auto blurSource = backgroundImage.rescaled(
        std::max(1, backgroundImage.getWidth() / 2),
        std::max(1, backgroundImage.getHeight() / 2),
        juce::Graphics::highResamplingQuality);
    auto blurredSource = blurSource.createCopy();
    juce::ImageConvolutionKernel blurKernel(7);
    blurKernel.createGaussianBlur(1.5f);
    blurKernel.applyToImage(
        blurredSource,
        blurSource,
        blurredSource.getBounds());
    blurredBackgroundImage = blurredSource.rescaled(
        backgroundImage.getWidth(),
        backgroundImage.getHeight(),
        juce::Graphics::highResamplingQuality);
}

void MainComponent::resized()
{
    updateBackgroundCache();

    auto area = getLocalBounds().reduced(20);
    auto header = area.removeFromTop(44);
    settingsButton.setBounds(header.removeFromRight(38).reduced(0, 2));
    titleLabel.setBounds(header.removeFromLeft(145));
    subtitleLabel.setBounds(header);
    area.removeFromTop(12);

    auto topPanel = area.removeFromTop(328);
    auto settingsArea = topPanel.removeFromRight(248).reduced(16, 14);
    topPanel.removeFromRight(12);
    auto mainArea = topPanel.reduced(18, 14);

    auto inputRow = mainArea.removeFromTop(34);
    inputButton.setBounds(inputRow.removeFromLeft(126).reduced(0, 2));
    inputLabel.setBounds(inputRow.reduced(8, 3));
    mainArea.removeFromTop(4);

    waveformDisplayArea = mainArea.removeFromTop(100).reduced(0, 4);
    mainArea.removeFromTop(4);

    auto outputRow = mainArea.removeFromTop(32);
    outputButton.setBounds(outputRow.removeFromRight(126).reduced(0, 2));
    outputLabel.setBounds(outputRow.reduced(8, 3));
    mainArea.removeFromTop(4);
    processButton.setBounds(mainArea.removeFromTop(36));
    mainArea.removeFromTop(4);
    auto playbackRow = mainArea.removeFromTop(28);
    playButton.setBounds(playbackRow.removeFromLeft(76).reduced(1, 1));
    playbackRow.removeFromLeft(4);
    pauseButton.setBounds(playbackRow.removeFromLeft(76).reduced(1, 1));
    playbackRow.removeFromLeft(4);
    stopButton.setBounds(playbackRow.removeFromLeft(76).reduced(1, 1));
    mainArea.removeFromTop(4);
    formatLabel.setBounds(mainArea.removeFromTop(18));
    statusLabel.setBounds(mainArea.removeFromTop(24));

    pitchRangeLabel.setBounds(settingsArea.removeFromTop(20));
    pitchRangeSlider.setBounds(settingsArea.removeFromTop(28));
    settingsArea.removeFromTop(8);

    auto noteScaleRow = settingsArea.removeFromTop(57);
    const int noteScaleGap = 10;
    auto rootNoteColumn = noteScaleRow.removeFromLeft(
        (noteScaleRow.getWidth() - noteScaleGap) / 2);
    noteScaleRow.removeFromLeft(noteScaleGap);
    auto scaleColumn = noteScaleRow;
    rootNoteLabel.setBounds(rootNoteColumn.removeFromTop(21));
    rootNoteBox.setBounds(rootNoteColumn.removeFromTop(30));
    scaleTypeLabel.setBounds(scaleColumn.removeFromTop(21));
    scaleTypeBox.setBounds(scaleColumn.removeFromTop(30));
    settingsArea.removeFromTop(7);

    auto lowLatencyRow = settingsArea.removeFromTop(31);
    lowLatencyToggle.setBounds(lowLatencyRow.removeFromLeft(132));
    lowLatencyLabel.setBounds(lowLatencyRow);
    settingsArea.removeFromTop(4);
    transposeLabel.setBounds(settingsArea.removeFromTop(20));
    transposeSlider.setBounds(settingsArea.removeFromTop(34));

    area.removeFromTop(14);
    auto knobArea = area.reduced(8, 8);
    std::array<juce::Label*, 4> knobLabels{
        &retuneSpeedLabel,
        &flexTuneLabel,
        &naturalVibratoLabel,
        &humanizeLabel};
    std::array<juce::Slider*, 4> knobs{
        &retuneSpeedSlider,
        &flexTuneSlider,
        &naturalVibratoSlider,
        &humanizeSlider};
    const int columnWidth = knobArea.getWidth() / 4;
    for (size_t i = 0; i < knobLabels.size(); ++i)
    {
        auto column = i + 1 == knobLabels.size()
            ? knobArea
            : knobArea.removeFromLeft(columnWidth);
        knobLabels[i]->setBounds(column.removeFromTop(22));
        knobs[i]->setBounds(column.removeFromTop(144).reduced(8, 0));
    }
}

void MainComponent::chooseInputFile()
{
    auto safeThis = juce::Component::SafePointer<MainComponent>(this);
    activeFileChooser = std::make_unique<juce::FileChooser>(
        "Choose a mono or stereo WAV file",
        juce::File::getSpecialLocation(
            juce::File::userDocumentsDirectory),
        "*.wav",
        true,
        false,
        this);

    activeFileChooser->launchAsync(
        juce::FileBrowserComponent::openMode |
            juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& chooser)
        {
            if (safeThis == nullptr)
                return;

            const juce::File selected = chooser.getResult();
            if (!selected.existsAsFile())
                return;

            safeThis->clearPlayback();
            safeThis->inputFile = selected;
            safeThis->outputFile = juce::File();
            safeThis->inputLabel.setText(
                selected.getFileName(),
                juce::dontSendNotification);
            safeThis->outputLabel.setText(
                "No output selected",
                juce::dontSendNotification);
            safeThis->statusLabel.setText(
                "Ready for realtime playback or export.",
                juce::dontSendNotification);
            safeThis->waveformPeaks.clear();
            safeThis->repaint();
            safeThis->updateProcessButton();
            safeThis->updateWaveformPreview(selected);
        });
}

void MainComponent::showAudioSettings()
{
    if (playbackStarted)
    {
        stopProcessedAudio();
        statusLabel.setText(
            "Playback stopped. Press Play again after changing the output.",
            juce::dontSendNotification);
    }

    auto selector = new juce::AudioDeviceSelectorComponent(
        deviceManager,
        0,
        0,
        1,
        2,
        false,
        false,
        true,
        true);
    selector->setSize(520, 360);

    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Audio output settings";
    options.dialogBackgroundColour = juce::Colour(0xff111a2a);
    options.content.setOwned(selector);
    options.componentToCentreAround = this;
    options.resizable = true;
    options.launchAsync();
}

void MainComponent::updateWaveformPreview(const juce::File& file)
{
    const std::filesystem::path path(file.getFullPathName().toStdString());
    auto safeThis = juce::Component::SafePointer<MainComponent>(this);

    processingPool.addJob([safeThis, path]
    {
        WavStreamReader reader;
        bool loaded = reader.open(path);
        std::vector<float> peaks;
        if (loaded)
        {
            peaks = calculateWaveformPeaks(reader, loaded);
        }

        juce::MessageManager::callAsync(
            [safeThis, loaded, peaks = std::move(peaks)]() mutable
            {
                if (safeThis == nullptr)
                    return;

                safeThis->waveformPeaks = std::move(peaks);
                safeThis->repaint();
                if (!loaded && !safeThis->processing)
                {
                    safeThis->statusLabel.setText(
                        "Preview unavailable. Mono or stereo WAV is required.",
                        juce::dontSendNotification);
                }
            });
    });
}

void MainComponent::chooseOutputFile()
{
    if (!inputFile.existsAsFile())
    {
        statusLabel.setText(
            "Choose an input WAV first.",
            juce::dontSendNotification);
        return;
    }

    const juce::File suggestedOutput = inputFile.getSiblingFile(
        inputFile.getFileNameWithoutExtension() + "_corrected.wav");
    auto safeThis = juce::Component::SafePointer<MainComponent>(this);
    activeFileChooser = std::make_unique<juce::FileChooser>(
        "Choose where to save the corrected WAV",
        suggestedOutput,
        "*.wav",
        true,
        false,
        this);

    activeFileChooser->launchAsync(
        juce::FileBrowserComponent::saveMode |
            juce::FileBrowserComponent::canSelectFiles |
            juce::FileBrowserComponent::warnAboutOverwriting,
        [safeThis](const juce::FileChooser& chooser)
        {
            if (safeThis == nullptr)
                return;

            juce::File selected = chooser.getResult();
            if (selected == juce::File())
                return;

            if (selected.getFileExtension().compareIgnoreCase(".wav") != 0)
            {
                selected = selected.getSiblingFile(
                    selected.getFileNameWithoutExtension() + ".wav");
            }

            safeThis->outputFile = selected;
            safeThis->outputLabel.setText(
                selected.getFileName(),
                juce::dontSendNotification);
            safeThis->statusLabel.setText(
                "Ready to process.",
                juce::dontSendNotification);
            safeThis->updateProcessButton();
        });
}

void MainComponent::startProcessing()
{
    if (processing)
        return;

    if (!inputFile.existsAsFile())
    {
        statusLabel.setText(
            "Choose a valid input WAV first.",
            juce::dontSendNotification);
        return;
    }

    if (outputFile == juce::File())
    {
        statusLabel.setText(
            "Choose an output file first.",
            juce::dontSendNotification);
        return;
    }

    if (inputFile == outputFile)
    {
        statusLabel.setText(
            "Input and output files must be different.",
            juce::dontSendNotification);
        return;
    }

    const std::filesystem::path inputPath =
        std::filesystem::path(inputFile.getFullPathName().toStdString());
    const std::filesystem::path outputPath =
        std::filesystem::path(outputFile.getFullPathName().toStdString());
    const juce::String outputName = outputFile.getFileName();
    const int rootMidi = 60 + rootNoteBox.getSelectedId() - 1;
    const ScaleType scaleType = scaleTypeBox.getSelectedId() == 2
        ? ScaleType::Minor
        : ScaleType::Major;
    const float retuneSpeed =
        static_cast<float>(retuneSpeedSlider.getValue() / 100.0);
    const float flexTune =
        static_cast<float>(flexTuneSlider.getValue() / 100.0);
    const float naturalVibrato =
        static_cast<float>(naturalVibratoSlider.getValue() / 100.0);
    const float humanize =
        static_cast<float>(humanizeSlider.getValue() / 100.0);
    const int transposeSemitones =
        static_cast<int>(transposeSlider.getValue());
    PitchSearchRange pitchRange;
    const int minimumPitchMidiNote =
        static_cast<int>(std::lround(pitchRangeSlider.getMinValue()));
    const int maximumPitchMidiNote =
        static_cast<int>(std::lround(pitchRangeSlider.getMaxValue()));
    if (!tryGetPitchSearchRange(
            minimumPitchMidiNote,
            maximumPitchMidiNote,
            pitchRange))
    {
        statusLabel.setText(
            "Choose a valid pitch range before processing.",
            juce::dontSendNotification);
        return;
    }
    auto safeThis = juce::Component::SafePointer<MainComponent>(this);

    setProcessingState(true);
    statusLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xffaebbd0));
    statusLabel.setText(
        "Processing audio...",
        juce::dontSendNotification);
    clearPlayback();

    processingPool.addJob(
        [safeThis,
         inputPath,
         outputPath,
         outputName,
         rootMidi,
         scaleType,
         retuneSpeed,
         flexTune,
         naturalVibrato,
         humanize,
         transposeSemitones,
         pitchRange]
        {
            bool succeeded = false;
            juce::String message;
            std::vector<float> processedSamples;
            WavReader reader;

            if (!reader.load(inputPath))
            {
                message =
                    "Could not read the file. Check that it is a valid mono or stereo WAV.";
            }
            else
            {
                const unsigned int channelCount = reader.getChannels();
                const float sourceSampleRate =
                    static_cast<float>(reader.getSampleRate());
                const Scale scale(rootMidi, scaleType);
                double channelEnergies[2]{0.0, 0.0};
                const std::vector<float>& inputSamples =
                    reader.getSamples();
                const size_t inputFrameCount =
                    inputSamples.size() / channelCount;
                for (size_t frame = 0; frame < inputFrameCount; ++frame)
                {
                    for (unsigned int channel = 0;
                         channel < channelCount;
                         ++channel)
                    {
                        const double sample =
                            inputSamples[frame * channelCount + channel];
                        channelEnergies[channel] += sample * sample;
                    }
                }
                const unsigned int referenceChannel =
                    channelCount == 2 &&
                            channelEnergies[1] > channelEnergies[0]
                    ? 1u
                    : 0u;

                AutoPitchCorrectionResult correction;
                AutoPitchCorrectorStream corrector(
                    channelCount,
                    referenceChannel,
                    sourceSampleRate,
                    scale,
                    2048,
                    512,
                    pitchRange.minimumFrequency,
                    pitchRange.maximumFrequency,
                    retuneSpeed,
                    true,
                    true,
                    flexTune,
                    naturalVibrato,
                    humanize);
                bool correctionSucceeded = corrector.isValid();
                constexpr size_t inputBlockFrames = 4096;
                for (size_t firstFrame = 0;
                     correctionSucceeded && firstFrame < inputFrameCount;
                     firstFrame += inputBlockFrames)
                {
                    const size_t frameCount = std::min(
                        inputBlockFrames,
                        inputFrameCount - firstFrame);
                    const size_t firstSample = firstFrame * channelCount;
                    const size_t endSample =
                        firstSample + frameCount * channelCount;
                    const std::vector<float> inputBlock(
                        inputSamples.begin() +
                            static_cast<std::ptrdiff_t>(firstSample),
                        inputSamples.begin() +
                            static_cast<std::ptrdiff_t>(endSample));
                    AutoPitchCorrectionResult blockResult;
                    correctionSucceeded = corrector.processBlock(
                        inputBlock,
                        blockResult);
                    if (correctionSucceeded)
                    {
                        appendCorrectionResult(
                            correction,
                            std::move(blockResult));
                    }
                }

                if (correctionSucceeded)
                {
                    AutoPitchCorrectionResult finalResult;
                    correctionSucceeded =
                        corrector.finish(finalResult);
                    if (correctionSucceeded)
                    {
                        appendCorrectionResult(
                            correction,
                            std::move(finalResult));
                    }
                }

                if (!correctionSucceeded ||
                    correction.samples.size() != inputSamples.size() ||
                    correction.frameAnalysis.empty() ||
                    correction.frameDiagnostics.size() !=
                        correction.frameAnalysis.size())
                {
                    message = "Block-based pitch correction failed.";
                }
                else
                {
                    bool transposeSucceeded = true;
                    if (transposeSemitones == 0)
                    {
                        processedSamples =
                            std::move(correction.samples);
                    }
                    else
                    {
                        FullBandPitchShifterStream transposer(
                            channelCount,
                            transposeSemitones);
                        transposeSucceeded = transposer.isValid();
                        const size_t correctedFrameCount =
                            correction.samples.size() / channelCount;
                        constexpr size_t transposeBlockFrames = 4096;
                        for (size_t firstFrame = 0;
                             transposeSucceeded &&
                             firstFrame < correctedFrameCount;
                             firstFrame += transposeBlockFrames)
                        {
                            const size_t frameCount = std::min(
                                transposeBlockFrames,
                                correctedFrameCount - firstFrame);
                            const size_t firstSample =
                                firstFrame * channelCount;
                            const size_t endSample =
                                firstSample + frameCount * channelCount;
                            const std::vector<float> inputBlock(
                                correction.samples.begin() +
                                    static_cast<std::ptrdiff_t>(firstSample),
                                correction.samples.begin() +
                                    static_cast<std::ptrdiff_t>(endSample));
                            std::vector<float> ignoredOutput;
                            transposeSucceeded = transposer.processBlock(
                                inputBlock,
                                ignoredOutput);
                        }

                        if (transposeSucceeded)
                        {
                            transposeSucceeded =
                                transposer.finish(processedSamples);
                        }
                    }

                    if (!transposeSucceeded ||
                        processedSamples.size() != inputSamples.size())
                    {
                        processedSamples.clear();
                        message = "Could not transpose the output audio.";
                    }
                    else if (!WavWriter::writeFloatWav(
                                 outputPath,
                                 reader.getSampleRate(),
                                 processedSamples,
                                 channelCount))
                    {
                        processedSamples.clear();
                        message = "Could not write the output WAV file.";
                    }
                    else
                    {
                        succeeded = true;
                        message = "Finished: " + outputName +
                            " (export complete).";
                    }
                }
            }

            juce::MessageManager::callAsync(
                [safeThis,
                 succeeded,
                 message]() mutable
                {
                    if (safeThis != nullptr)
                    {
                        safeThis->finishProcessing(
                            succeeded,
                            message);
                    }
                });
        });
}

void MainComponent::setProcessingState(bool isProcessing)
{
    processing = isProcessing;
    processButton.setButtonText(
        processing ? "Processing..." : "Process and export");
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::finishProcessing(
    bool succeeded,
    const juce::String& message)
{
    setProcessingState(false);
    statusLabel.setText(
        message,
        juce::dontSendNotification);
    statusLabel.setColour(
        juce::Label::textColourId,
        succeeded
            ? juce::Colour(0xff74d99f)
            : juce::Colour(0xffff8c8c));
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::clearPlayback()
{
    playbackEngine.stop();
    playbackStarted = false;
    playbackPaused = false;
    updatePlaybackControls();
}

void MainComponent::playProcessedAudio()
{
    if (!inputFile.existsAsFile() || processing)
        return;

    juce::AudioIODevice* device =
        deviceManager.getCurrentAudioDevice();
    audioDeviceAvailable =
        device != nullptr &&
        device->getActiveOutputChannels().countNumberOfSetBits() > 0 &&
        device->isPlaying();
    if (!audioDeviceAvailable)
    {
        statusLabel.setText(
            "No active audio output device. Open Settings to select one.",
            juce::dontSendNotification);
        updatePlaybackControls();
        return;
    }

    if (playbackStarted)
    {
        playbackPaused = false;
        playbackEngine.setOutputEnabled(true);
    }
    else
    {
        const std::filesystem::path inputPath(
            inputFile.getFullPathName().toStdString());
        const int minimumPitchMidiNote =
            static_cast<int>(std::lround(pitchRangeSlider.getMinValue()));
        const int maximumPitchMidiNote =
            static_cast<int>(std::lround(pitchRangeSlider.getMaxValue()));
        PitchSearchRange pitchRange;
        if (!tryGetPitchSearchRange(
                minimumPitchMidiNote,
                maximumPitchMidiNote,
                pitchRange))
        {
            statusLabel.setText(
                "Choose a valid pitch range before playback.",
                juce::dontSendNotification);
            return;
        }
        updatePlaybackSettings();
        if (!playbackEngine.start(
                inputPath,
                RealtimePlaybackSettings{
                    60 + rootNoteBox.getSelectedId() - 1,
                    scaleTypeBox.getSelectedId() == 2
                        ? ScaleType::Minor
                        : ScaleType::Major,
                    static_cast<float>(
                        retuneSpeedSlider.getValue() / 100.0),
                    static_cast<float>(flexTuneSlider.getValue() / 100.0),
                    static_cast<float>(
                        naturalVibratoSlider.getValue() / 100.0),
                    static_cast<float>(humanizeSlider.getValue() / 100.0),
                    static_cast<int>(transposeSlider.getValue()),
                    minimumPitchMidiNote,
                    maximumPitchMidiNote}))
        {
            statusLabel.setText(
                playbackEngine.getErrorMessage(),
                juce::dontSendNotification);
            return;
        }
        playbackStarted = true;
        playbackPaused = false;
    }

    lastReportedCallbackBlockCount =
        callbackBlockCount.load(std::memory_order_relaxed);
    callbackPeak.store(0.0f, std::memory_order_relaxed);
    statusLabel.setText(
        playbackEngine.isReadyToPlay()
            ? "Playing realtime-processed input."
            : "Preparing realtime playback...",
        juce::dontSendNotification);
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::pauseProcessedAudio()
{
    if (!playbackStarted || playbackPaused)
        return;

    playbackPaused = true;
    playbackEngine.setOutputEnabled(false);
    statusLabel.setText(
        "Playback paused.",
        juce::dontSendNotification);
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::stopProcessedAudio()
{
    if (!playbackStarted)
        return;

    clearPlayback();
    statusLabel.setText(
        "Playback stopped.",
        juce::dontSendNotification);
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::updatePlaybackControls()
{
    const bool isPlaying = playbackStarted && !playbackPaused;
    const bool canSelectFiles = !processing && !playbackStarted;
    inputButton.setEnabled(canSelectFiles);
    outputButton.setEnabled(canSelectFiles);
    const bool canEditSettings = !processing;
    rootNoteBox.setEnabled(canEditSettings);
    scaleTypeBox.setEnabled(canEditSettings);
    pitchRangeSlider.setEnabled(canEditSettings);
    retuneSpeedSlider.setEnabled(canEditSettings);
    flexTuneSlider.setEnabled(canEditSettings);
    naturalVibratoSlider.setEnabled(canEditSettings);
    humanizeSlider.setEnabled(canEditSettings);
    transposeSlider.setEnabled(canEditSettings);

    const bool canPlay =
        inputFile.existsAsFile() && audioDeviceAvailable && !processing;
    playButton.setEnabled(canPlay && !isPlaying);
    pauseButton.setEnabled(canPlay && isPlaying);
    stopButton.setEnabled(canPlay && playbackStarted);
}

void MainComponent::updateProcessButton()
{
    processButton.setEnabled(
        !processing &&
        !playbackStarted &&
        inputFile.existsAsFile() &&
        outputFile != juce::File());
}

void MainComponent::updatePlaybackSettings()
{
    const int minimumPitchMidiNote =
        static_cast<int>(std::lround(pitchRangeSlider.getMinValue()));
    const int maximumPitchMidiNote =
        static_cast<int>(std::lround(pitchRangeSlider.getMaxValue()));
    PitchSearchRange pitchRange;
    if (!tryGetPitchSearchRange(
            minimumPitchMidiNote,
            maximumPitchMidiNote,
            pitchRange))
    {
        juce::Logger::writeToLog(
            "The selected pitch search range is invalid.");
        return;
    }

    playbackEngine.setSettings(RealtimePlaybackSettings{
        60 + rootNoteBox.getSelectedId() - 1,
        scaleTypeBox.getSelectedId() == 2
            ? ScaleType::Minor
            : ScaleType::Major,
        static_cast<float>(retuneSpeedSlider.getValue() / 100.0),
        static_cast<float>(flexTuneSlider.getValue() / 100.0),
        static_cast<float>(naturalVibratoSlider.getValue() / 100.0),
        static_cast<float>(humanizeSlider.getValue() / 100.0),
        static_cast<int>(transposeSlider.getValue()),
        minimumPitchMidiNote,
        maximumPitchMidiNote});
}
