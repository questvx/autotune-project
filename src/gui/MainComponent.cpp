#include "MainComponent.h"

#include "dsp/pitchCorrection/AutoPitchCorrector.h"
#include "dsp/pitchShifter/FullBandPitchShifter.h"
#include "scale/Scale.h"
#include "wavReader/WavReader.h"
#include "wavWriter/WavWriter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <limits>
#include <vector>

namespace
{
std::vector<float> calculateWaveformPeaks(
    const std::vector<float>& samples,
    unsigned int channelCount)
{
    constexpr size_t barCount = 72;
    std::vector<float> peaks(barCount, 0.0f);
    if (samples.empty() ||
        (channelCount != 1 && channelCount != 2) ||
        samples.size() % channelCount != 0)
    {
        return peaks;
    }

    const size_t frameCount = samples.size() / channelCount;

    for (size_t bar = 0; bar < barCount; ++bar)
    {
        const size_t start = bar * frameCount / barCount;
        const size_t end = (bar + 1) * frameCount / barCount;
        for (size_t frame = start; frame < end; ++frame)
        {
            for (unsigned int channel = 0;
                 channel < channelCount;
                 ++channel)
            {
                peaks[bar] = std::max(
                    peaks[bar],
                    std::abs(samples[frame * channelCount + channel]));
            }
        }
    }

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

void AutoTuneLookAndFeel::drawRotarySlider(
    juce::Graphics& graphics,
    int x,
    int y,
    int width,
    int height,
    float sliderPosition,
    float rotaryStartAngle,
    float rotaryEndAngle,
    juce::Slider& slider)
{
    const float radius = static_cast<float>(std::min(width, height)) * 0.39f;
    const float centreX = static_cast<float>(x) +
        static_cast<float>(width) * 0.5f;
    const float centreY = static_cast<float>(y) +
        static_cast<float>(height) * 0.5f;
    const float angle = rotaryStartAngle +
        juce::jlimit(0.0f, 1.0f, sliderPosition) *
            (rotaryEndAngle - rotaryStartAngle);
    const juce::PathStrokeType arcStroke(
        4.0f,
        juce::PathStrokeType::curved,
        juce::PathStrokeType::rounded);

    juce::Path backgroundArc;
    backgroundArc.addCentredArc(
        centreX,
        centreY,
        radius,
        radius,
        0.0f,
        rotaryStartAngle,
        rotaryEndAngle,
        true);
    graphics.setColour(juce::Colour(0xff29364a));
    graphics.strokePath(backgroundArc, arcStroke);

    juce::Path valueArc;
    valueArc.addCentredArc(
        centreX,
        centreY,
        radius,
        radius,
        0.0f,
        rotaryStartAngle,
        angle,
        true);
    graphics.setColour(
        slider.isEnabled()
            ? slider.findColour(juce::Slider::rotarySliderFillColourId)
            : juce::Colour(0xff596579));
    graphics.strokePath(valueArc, arcStroke);

    const float dialRadius = radius * 0.76f;
    graphics.setColour(juce::Colour(0xff152033));
    graphics.fillEllipse(
        centreX - dialRadius,
        centreY - dialRadius,
        dialRadius * 2.0f,
        dialRadius * 2.0f);

    graphics.setColour(juce::Colour(0xff9aa9be));
    graphics.drawEllipse(
        centreX - dialRadius,
        centreY - dialRadius,
        dialRadius * 2.0f,
        dialRadius * 2.0f,
        1.0f);

    const float pointerLength = dialRadius * 0.66f;
    graphics.setColour(juce::Colour(0xffe6edf7));
    graphics.drawLine(
        centreX,
        centreY,
        centreX + std::sin(angle) * pointerLength,
        centreY - std::cos(angle) * pointerLength,
        2.0f);
    graphics.fillEllipse(centreX - 2.5f, centreY - 2.5f, 5.0f, 5.0f);
}

MainComponent::MainComponent()
{
    titleLabel.setText("AutoTune", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(25.0f, juce::Font::bold)));
    titleLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xfff3f4f6));

    subtitleLabel.setText(
        "PITCH CORRECTION  /  MONO + STEREO WAV",
        juce::dontSendNotification);
    subtitleLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xff8292aa));

    inputLabel.setText("No input selected", juce::dontSendNotification);
    outputLabel.setText("No output selected", juce::dontSendNotification);
    formatLabel.setText(
        "MONO / STEREO WAV  |  PRE-RENDER PLAYBACK",
        juce::dontSendNotification);
    statusLabel.setText("Choose a file to begin.", juce::dontSendNotification);

    for (juce::Label* label :
         {&inputLabel, &outputLabel, &rootNoteLabel, &scaleTypeLabel,
          &retuneSpeedLabel, &formatLabel, &statusLabel,
          &inputTypeLabel, &transposeLabel,
          &lowLatencyLabel, &flexTuneLabel, &naturalVibratoLabel,
          &humanizeLabel, &retuneSpeedValueLabel, &flexTuneValueLabel,
          &naturalVibratoValueLabel, &humanizeValueLabel})
    {
        label->setColour(
            juce::Label::textColourId,
            juce::Colour(0xffc7d2e2));
    }

    rootNoteLabel.setText("Root note", juce::dontSendNotification);
    scaleTypeLabel.setText("Scale", juce::dontSendNotification);
    retuneSpeedLabel.setText("Retune speed", juce::dontSendNotification);
    flexTuneLabel.setText("Flex Tune", juce::dontSendNotification);
    naturalVibratoLabel.setText(
        "Natural Vibrato",
        juce::dontSendNotification);
    humanizeLabel.setText("Humanize", juce::dontSendNotification);
    inputTypeLabel.setText("Input Type  |  WIP", juce::dontSendNotification);
    transposeLabel.setText("Transpose", juce::dontSendNotification);
    lowLatencyLabel.setText("WIP", juce::dontSendNotification);
    formatLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xff8493a8));
    statusLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xffaebbd0));
    lowLatencyLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xff8190a6));

    static constexpr std::array<const char*, 12> noteNames{
        "C", "C#", "D", "D#", "E", "F",
        "F#", "G", "G#", "A", "A#", "B"};
    for (int i = 0; i < static_cast<int>(noteNames.size()); ++i)
        rootNoteBox.addItem(noteNames[static_cast<size_t>(i)], i + 1);
    rootNoteBox.setSelectedId(1);

    scaleTypeBox.addItem("Major", 1);
    scaleTypeBox.addItem("Minor", 2);
    scaleTypeBox.setSelectedId(1);

    inputTypeBox.addItem("Low Male", 1);
    inputTypeBox.addItem("High Male", 2);
    inputTypeBox.addItem("Low Female", 3);
    inputTypeBox.addItem("High Female", 4);
    inputTypeBox.setSelectedId(1);
    inputTypeBox.setEnabled(false);

    transposeSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    transposeSlider.setTextBoxStyle(
        juce::Slider::TextBoxRight,
        false,
        54,
        22);
    transposeSlider.setRange(-12, 12, 1);
    transposeSlider.setValue(0);
    transposeSlider.setTextValueSuffix(" st");
    transposeSlider.setTooltip(
        "Shift the corrected pitch by whole semitones.");
    lowLatencyToggle.setEnabled(false);

    auto configureRotary = [this](juce::Slider& slider, juce::Colour accent)
    {
        slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters(
            juce::MathConstants<float>::pi * 1.2f,
            juce::MathConstants<float>::pi * 2.8f,
            true);
        slider.setColour(
            juce::Slider::rotarySliderFillColourId,
            accent);
        slider.setLookAndFeel(&knobLookAndFeel);
    };

    configureRotary(retuneSpeedSlider, juce::Colour(0xff4b8cff));
    retuneSpeedSlider.setRange(1.0, 100.0, 1.0);
    retuneSpeedSlider.setValue(100.0);
    retuneSpeedSlider.onValueChange = [this] { updateRetuneSpeedValue(); };

    configureRotary(flexTuneSlider, juce::Colour(0xff27d6a5));
    flexTuneSlider.setRange(0.0, 100.0, 1.0);
    flexTuneSlider.setValue(50.0);
    flexTuneSlider.setTooltip(
        "0%: full correction. At 100%, corrections fade in between 30 and 60 cents.");
    flexTuneSlider.onValueChange = [this] { updateFlexTuneValue(); };

    configureRotary(naturalVibratoSlider, juce::Colour(0xff9278ff));
    naturalVibratoSlider.setRange(0.0, 100.0, 1.0);
    naturalVibratoSlider.setValue(30.0);
    naturalVibratoSlider.setTooltip(
        "0%: flatten natural vibrato. 100%: preserve input vibrato.");
    naturalVibratoSlider.onValueChange =
        [this] { updateNaturalVibratoValue(); };

    configureRotary(humanizeSlider, juce::Colour(0xffffbd48));
    humanizeSlider.setRange(0.0, 100.0, 1.0);
    humanizeSlider.setValue(20.0);
    humanizeSlider.setTooltip(
        "Gradually slows correction on sustained notes; note changes retain the selected Retune Speed.");
    humanizeSlider.onValueChange = [this] { updateHumanizeValue(); };

    updateRetuneSpeedValue();
    updateFlexTuneValue();
    updateNaturalVibratoValue();
    updateHumanizeValue();
    for (juce::Label* valueLabel :
         {&retuneSpeedValueLabel, &flexTuneValueLabel,
          &naturalVibratoValueLabel, &humanizeValueLabel})
    {
        valueLabel->setJustificationType(juce::Justification::centred);
    }

    processButton.setColour(
        juce::TextButton::buttonColourId,
        juce::Colour(0xff3979e8));
    processButton.setColour(
        juce::TextButton::textColourOffId,
        juce::Colour(0xffffffff));
    inputButton.setColour(
        juce::TextButton::buttonColourId,
        juce::Colour(0xff202c40));
    outputButton.setColour(
        juce::TextButton::buttonColourId,
        juce::Colour(0xff202c40));
    settingsButton.setColour(
        juce::TextButton::buttonColourId,
        juce::Colour(0xff182336));
    settingsButton.setTooltip("Select or test the audio output device.");

    inputButton.onClick = [this] { chooseInputFile(); };
    outputButton.onClick = [this] { chooseOutputFile(); };
    processButton.onClick = [this] { startProcessing(); };
    playButton.onClick = [this] { playProcessedAudio(); };
    pauseButton.onClick = [this] { pauseProcessedAudio(); };
    stopButton.onClick = [this] { stopProcessedAudio(); };
    settingsButton.onClick = [this] { showAudioSettings(); };

    const std::array<juce::Component*, 35> components{
        &titleLabel,
        &subtitleLabel,
        &inputLabel,
        &outputLabel,
        &rootNoteLabel,
        &scaleTypeLabel,
        &retuneSpeedLabel,
        &formatLabel,
        &statusLabel,
        &inputTypeLabel,
        &transposeLabel,
        &lowLatencyLabel,
        &flexTuneLabel,
        &naturalVibratoLabel,
        &humanizeLabel,
        &retuneSpeedValueLabel,
        &flexTuneValueLabel,
        &naturalVibratoValueLabel,
        &humanizeValueLabel,
        &inputButton,
        &outputButton,
        &processButton,
        &playButton,
        &pauseButton,
        &stopButton,
        &settingsButton,
        &rootNoteBox,
        &scaleTypeBox,
        &inputTypeBox,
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
    stopTimer();
    shutdownAudio();
    transportSource.stop();
    transportSource.setSource(nullptr);
    memoryAudioSource.reset();
}

void MainComponent::prepareToPlay(
    int samplesPerBlockExpected,
    double sampleRate)
{
    transportSource.prepareToPlay(samplesPerBlockExpected, sampleRate);
}

void MainComponent::getNextAudioBlock(
    const juce::AudioSourceChannelInfo& bufferToFill)
{
    transportSource.getNextAudioBlock(bufferToFill);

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
    transportSource.releaseResources();
}

void MainComponent::timerCallback()
{
    juce::AudioIODevice* device =
        deviceManager.getCurrentAudioDevice();
    audioDeviceAvailable =
        device != nullptr &&
        device->getActiveOutputChannels().countNumberOfSetBits() > 0 &&
        device->isPlaying();

    if (playbackStarted &&
        !transportSource.isPlaying() &&
        transportSource.hasStreamFinished())
    {
        playbackStarted = false;
        statusLabel.setText(
            "Playback finished.",
            juce::dontSendNotification);
    }
    else if (playbackStarted && transportSource.isPlaying())
    {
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
            statusLabel.setText(
                "Playing via " + deviceName +
                    " | output peak " + juce::String(peak, 3),
                juce::dontSendNotification);
        }
        else
        {
            statusLabel.setText(
                "Playback started, but the audio callback is not running. "
                "Check Settings for the output device.",
                juce::dontSendNotification);
        }
    }
    else if (hasProcessedAudio && !audioDeviceAvailable && !processing)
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
    graphics.fillAll(juce::Colour(0xff0a1020));

    auto panels = getLocalBounds().reduced(22);
    panels.removeFromTop(56);
    auto topPanel = panels.removeFromTop(328);
    auto settingsPanel = topPanel.removeFromRight(248);
    topPanel.removeFromRight(12);
    panels.removeFromTop(14);
    const auto knobPanel = panels;

    graphics.setColour(juce::Colour(0xff111a2a));
    graphics.fillRoundedRectangle(topPanel.toFloat(), 16.0f);
    graphics.setColour(juce::Colour(0xff101a2b));
    graphics.fillRoundedRectangle(settingsPanel.toFloat(), 16.0f);
    graphics.setColour(juce::Colour(0xff111a2a));
    graphics.fillRoundedRectangle(knobPanel.toFloat(), 16.0f);
    graphics.setColour(juce::Colour(0xff25334a));
    graphics.drawRoundedRectangle(topPanel.toFloat(), 16.0f, 1.0f);
    graphics.drawRoundedRectangle(settingsPanel.toFloat(), 16.0f, 1.0f);
    graphics.drawRoundedRectangle(knobPanel.toFloat(), 16.0f, 1.0f);

    if (waveformDisplayArea.isEmpty())
        return;

    const float centreY =
        static_cast<float>(waveformDisplayArea.getCentreY());
    const float centreX =
        static_cast<float>(waveformDisplayArea.getCentreX());
    const float maxHeight =
        static_cast<float>(waveformDisplayArea.getHeight()) * 0.42f;

    graphics.setColour(juce::Colour(0xff26364e));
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
            juce::Colour(0xff4b82f1).withAlpha(juce::jlimit(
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

void MainComponent::resized()
{
    auto area = getLocalBounds().reduced(22);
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

    rootNoteLabel.setBounds(settingsArea.removeFromTop(20));
    rootNoteBox.setBounds(settingsArea.removeFromTop(30));
    settingsArea.removeFromTop(7);
    scaleTypeLabel.setBounds(settingsArea.removeFromTop(20));
    scaleTypeBox.setBounds(settingsArea.removeFromTop(30));
    settingsArea.removeFromTop(7);
    inputTypeLabel.setBounds(settingsArea.removeFromTop(20));
    inputTypeBox.setBounds(settingsArea.removeFromTop(30));
    settingsArea.removeFromTop(7);
    transposeLabel.setBounds(settingsArea.removeFromTop(20));
    transposeSlider.setBounds(settingsArea.removeFromTop(34));
    settingsArea.removeFromTop(5);
    auto latencyRow = settingsArea.removeFromTop(28);
    lowLatencyToggle.setBounds(latencyRow.removeFromLeft(138));
    lowLatencyLabel.setBounds(latencyRow);

    area.removeFromTop(14);
    auto knobArea = area.reduced(14, 10);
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
    std::array<juce::Label*, 4> knobValues{
        &retuneSpeedValueLabel,
        &flexTuneValueLabel,
        &naturalVibratoValueLabel,
        &humanizeValueLabel};

    const int columnWidth = knobArea.getWidth() / 4;
    for (size_t i = 0; i < knobLabels.size(); ++i)
    {
        auto column = i + 1 == knobLabels.size()
            ? knobArea
            : knobArea.removeFromLeft(columnWidth);
        knobLabels[i]->setBounds(column.removeFromTop(24));
        knobs[i]->setBounds(column.removeFromTop(122).reduced(22, 0));
        knobValues[i]->setBounds(column.removeFromTop(22));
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

            safeThis->clearProcessedAudio();
            safeThis->inputFile = selected;
            safeThis->outputFile = juce::File();
            safeThis->inputLabel.setText(
                selected.getFileName(),
                juce::dontSendNotification);
            safeThis->outputLabel.setText(
                "No output selected",
                juce::dontSendNotification);
            safeThis->statusLabel.setText(
                "Choose where to save the corrected WAV.",
                juce::dontSendNotification);
            safeThis->waveformPeaks.clear();
            safeThis->repaint();
            safeThis->updateProcessButton();
            safeThis->updateWaveformPreview(selected);
        });
}

void MainComponent::showAudioSettings()
{
    if (transportSource.isPlaying())
        pauseProcessedAudio();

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
        WavReader reader;
        const bool loaded = reader.load(path);
        std::vector<float> peaks;
        if (loaded)
        {
            peaks = calculateWaveformPeaks(
                reader.getSamples(),
                reader.getChannels());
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
    auto safeThis = juce::Component::SafePointer<MainComponent>(this);

    setProcessingState(true);
    statusLabel.setColour(
        juce::Label::textColourId,
        juce::Colour(0xffaebbd0));
    statusLabel.setText(
        "Processing audio...",
        juce::dontSendNotification);
    transportSource.stop();
    transportSource.setPosition(0.0);
    playbackStarted = false;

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
         transposeSemitones]
        {
            bool succeeded = false;
            juce::String message;
            std::vector<float> processedSamples;
            unsigned int processedSampleRate = 0;
            unsigned int processedChannelCount = 0;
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
                    50.0f,
                    1000.0f,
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
                        processedSampleRate = reader.getSampleRate();
                        processedChannelCount = channelCount;
                        message = "Finished: " + outputName +
                            " (ready to play).";
                    }
                }
            }

            juce::MessageManager::callAsync(
                [safeThis,
                 succeeded,
                 message,
                 processedSamples = std::move(processedSamples),
                 processedSampleRate,
                 processedChannelCount]() mutable
                {
                    if (safeThis != nullptr)
                    {
                        safeThis->finishProcessing(
                            succeeded,
                            message,
                            std::move(processedSamples),
                            processedSampleRate,
                            processedChannelCount);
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
    const juce::String& message,
    std::vector<float> processedSamples,
    unsigned int sampleRate,
    unsigned int channelCount)
{
    setProcessingState(false);
    juce::String resultMessage = message;
    if (succeeded)
    {
        if (!setProcessedAudio(
                std::move(processedSamples),
                sampleRate,
                channelCount))
        {
            resultMessage =
                message + " Playback audio could not be prepared.";
        }
        else if (!audioDeviceAvailable)
        {
            resultMessage =
                message + " No audio output device is available.";
        }
    }

    statusLabel.setText(
        resultMessage,
        juce::dontSendNotification);
    statusLabel.setColour(
        juce::Label::textColourId,
        succeeded
            ? juce::Colour(0xff74d99f)
            : juce::Colour(0xffff8c8c));
    updatePlaybackControls();
    updateProcessButton();
}

bool MainComponent::setProcessedAudio(
    std::vector<float> interleavedSamples,
    unsigned int sampleRate,
    unsigned int channelCount)
{
    clearProcessedAudio();
    if (interleavedSamples.empty() ||
        sampleRate == 0 ||
        (channelCount != 1 && channelCount != 2) ||
        interleavedSamples.size() % channelCount != 0)
    {
        return false;
    }

    const size_t frameCount =
        interleavedSamples.size() / channelCount;
    if (frameCount > static_cast<size_t>(
            std::numeric_limits<int>::max()))
    {
        return false;
    }

    playbackBuffer.setSize(
        static_cast<int>(channelCount),
        static_cast<int>(frameCount),
        false,
        true,
        true);
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        for (unsigned int channel = 0; channel < channelCount; ++channel)
        {
            playbackBuffer.setSample(
                static_cast<int>(channel),
                static_cast<int>(frame),
                interleavedSamples[frame * channelCount + channel]);
        }
    }

    memoryAudioSource = std::make_unique<juce::MemoryAudioSource>(
        playbackBuffer,
        false,
        false);
    transportSource.setSource(
        memoryAudioSource.get(),
        0,
        nullptr,
        static_cast<double>(sampleRate),
        2);
    hasProcessedAudio = true;
    audioDeviceAvailable =
        deviceManager.getCurrentAudioDevice() != nullptr;
    updatePlaybackControls();
    return true;
}

void MainComponent::clearProcessedAudio()
{
    transportSource.stop();
    transportSource.setSource(nullptr);
    memoryAudioSource.reset();
    playbackBuffer.setSize(0, 0);
    hasProcessedAudio = false;
    playbackStarted = false;
    updatePlaybackControls();
}

void MainComponent::playProcessedAudio()
{
    if (!hasProcessedAudio || processing)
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

    if (transportSource.hasStreamFinished() ||
        transportSource.getCurrentPosition() >=
            transportSource.getLengthInSeconds())
    {
        transportSource.setPosition(0.0);
    }
    lastReportedCallbackBlockCount =
        callbackBlockCount.load(std::memory_order_relaxed);
    callbackPeak.store(0.0f, std::memory_order_relaxed);
    transportSource.start();
    playbackStarted = true;
    statusLabel.setText(
        "Playing processed audio.",
        juce::dontSendNotification);
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::pauseProcessedAudio()
{
    if (!transportSource.isPlaying())
        return;

    transportSource.stop();
    playbackStarted = false;
    statusLabel.setText(
        "Playback paused.",
        juce::dontSendNotification);
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::stopProcessedAudio()
{
    if (!hasProcessedAudio)
        return;

    transportSource.stop();
    transportSource.setPosition(0.0);
    playbackStarted = false;
    statusLabel.setText(
        "Playback stopped.",
        juce::dontSendNotification);
    updatePlaybackControls();
    updateProcessButton();
}

void MainComponent::updatePlaybackControls()
{
    const bool isPlaying = transportSource.isPlaying();
    const bool canEdit = !processing && !isPlaying;
    inputButton.setEnabled(canEdit);
    outputButton.setEnabled(canEdit);
    rootNoteBox.setEnabled(canEdit);
    scaleTypeBox.setEnabled(canEdit);
    retuneSpeedSlider.setEnabled(canEdit);
    flexTuneSlider.setEnabled(canEdit);
    naturalVibratoSlider.setEnabled(canEdit);
    humanizeSlider.setEnabled(canEdit);
    transposeSlider.setEnabled(canEdit);

    const bool canPlay =
        hasProcessedAudio && audioDeviceAvailable && !processing;
    playButton.setEnabled(canPlay && !isPlaying);
    pauseButton.setEnabled(canPlay && isPlaying);
    stopButton.setEnabled(
        canPlay &&
        (isPlaying || transportSource.getCurrentPosition() > 0.0));
}

void MainComponent::updateProcessButton()
{
    processButton.setEnabled(
        !processing &&
        !transportSource.isPlaying() &&
        inputFile.existsAsFile() &&
        outputFile != juce::File());
}

void MainComponent::updateRetuneSpeedValue()
{
    retuneSpeedValueLabel.setText(
        juce::String(
            static_cast<int>(retuneSpeedSlider.getValue())) + "%",
        juce::dontSendNotification);
}

void MainComponent::updateFlexTuneValue()
{
    flexTuneValueLabel.setText(
        juce::String(static_cast<int>(flexTuneSlider.getValue())) + "%",
        juce::dontSendNotification);
}

void MainComponent::updateNaturalVibratoValue()
{
    naturalVibratoValueLabel.setText(
        juce::String(
            static_cast<int>(naturalVibratoSlider.getValue())) + "%",
        juce::dontSendNotification);
}

void MainComponent::updateHumanizeValue()
{
    humanizeValueLabel.setText(
        juce::String(static_cast<int>(humanizeSlider.getValue())) + "%",
        juce::dontSendNotification);
}
