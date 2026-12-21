#include "AutoTunePluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
const juce::Colour backgroundColour(0xff0a1020);
const juce::Colour panelColour(0xff111a2a);
const juce::Colour borderColour(0xff25334a);
const juce::Colour textColour(0xffe6edf7);
const juce::Colour mutedTextColour(0xff8493a8);
const juce::Colour pitchAccentColour(0xff4b8cff);
const juce::Colour correctedPitchColour(0xffff5968);
constexpr int pitchGraphPanelHeight = 345;
constexpr int pitchGraphPanelSpacing = 10;
constexpr int pitchGraphHeaderHeight = 5;
constexpr int pitchGraphTopPadding = 32;
constexpr int pitchGraphBottomPadding = 36;
constexpr int pitchGraphTimeAxisHeight = 18;
constexpr int octaveButtonSize = 28;
constexpr int octaveButtonSpacing = 4;
constexpr int pitchGraphKeyboardWidth = 96;
constexpr int pitchGraphPianoKeyWidth = 66;
constexpr int pitchGraphLayoutHeight =
    pitchGraphPanelHeight + pitchGraphPanelSpacing;

bool isBlackKey(int midiNote)
{
    const int pitchClass = midiNote % 12;
    return pitchClass == 1 || pitchClass == 3 || pitchClass == 6 ||
        pitchClass == 8 || pitchClass == 10;
}

bool isInSelectedScale(int midiNote, int rootNote, bool majorScale)
{
    static constexpr std::array<int, 7> majorScalePitchClasses{
        0, 2, 4, 5, 7, 9, 11};
    static constexpr std::array<int, 7> minorScalePitchClasses{
        0, 2, 3, 5, 7, 8, 10};
    const int pitchClass = (midiNote - rootNote + 12) % 12;
    const auto& scalePitchClasses =
        majorScale ? majorScalePitchClasses : minorScalePitchClasses;
    return std::find(
        scalePitchClasses.begin(),
        scalePitchClasses.end(),
        pitchClass) != scalePitchClasses.end();
}

juce::String noteNameForMidi(int midiNote)
{
    static const std::array<const char*, 12> noteNames{
        "C", "C#", "D", "D#", "E", "F",
        "F#", "G", "G#", "A", "A#", "B"};
    const int pitchClass = (midiNote % 12 + 12) % 12;
    return juce::String(noteNames[static_cast<size_t>(pitchClass)]) +
        juce::String(midiNote / 12 - 1);
}
}

AutoTunePluginEditor::AutoTunePluginEditor(
    AutoTunePluginProcessor& audioProcessor)
    : AudioProcessorEditor(audioProcessor),
      processor(audioProcessor)
{
    setLookAndFeel(&lookAndFeel);
    lookAndFeel.setColour(
        juce::ComboBox::backgroundColourId,
        panelColour);
    lookAndFeel.setColour(
        juce::ComboBox::textColourId,
        textColour);
    lookAndFeel.setColour(
        juce::ComboBox::outlineColourId,
        borderColour);
    lookAndFeel.setColour(
        juce::PopupMenu::backgroundColourId,
        panelColour);
    lookAndFeel.setColour(
        juce::PopupMenu::textColourId,
        textColour);
    lookAndFeel.setColour(
        juce::Slider::textBoxTextColourId,
        textColour);
    lookAndFeel.setColour(
        juce::Slider::textBoxBackgroundColourId,
        panelColour);
    lookAndFeel.setColour(
        juce::Slider::textBoxOutlineColourId,
        borderColour);
    lookAndFeel.setColour(
        juce::Slider::rotarySliderOutlineColourId,
        borderColour);

    configureLabel(
        titleLabel,
        "AutoTune",
        juce::Justification::centredLeft);
    titleLabel.setFont(
        juce::Font(juce::FontOptions(24.0f, juce::Font::bold)));
    configureLabel(
        subtitleLabel,
        "VST3",
        juce::Justification::centredLeft);
    subtitleLabel.setColour(
        juce::Label::textColourId,
        mutedTextColour);

    pitchGraphToggleButton.setClickingTogglesState(true);
    pitchGraphToggleButton.setColour(
        juce::TextButton::buttonColourId,
        panelColour);
    pitchGraphToggleButton.setColour(
        juce::TextButton::textColourOffId,
        textColour);
    pitchGraphToggleButton.setColour(
        juce::TextButton::textColourOnId,
        pitchAccentColour);
    pitchGraphToggleButton.onClick = [this]
    {
        setPitchGraphVisible(pitchGraphToggleButton.getToggleState());
    };
    addAndMakeVisible(pitchGraphToggleButton);

    const auto configurePitchTraceToggle = [this](
                                               juce::TextButton& button,
                                               juce::Colour accent,
                                               const juce::String& tooltip)
    {
        button.setClickingTogglesState(true);
        button.setToggleState(true, juce::dontSendNotification);
        button.setColour(
            juce::TextButton::buttonColourId,
            panelColour);
        button.setColour(
            juce::TextButton::textColourOffId,
            mutedTextColour);
        button.setColour(
            juce::TextButton::textColourOnId,
            accent);
        button.setTooltip(tooltip);
        button.setVisible(false);
        addAndMakeVisible(button);
    };
    configurePitchTraceToggle(
        inputPitchToggleButton,
        pitchAccentColour,
        "Show or hide the input pitch trace.");
    configurePitchTraceToggle(
        correctedPitchToggleButton,
        correctedPitchColour,
        "Show or hide the corrected pitch trace.");
    inputPitchToggleButton.onClick = [this]
    {
        if (inputPitchToggleButton.getToggleState())
            correctedPitchOnTop = false;
        if (pitchGraphVisible)
            repaint(pitchGraphBounds);
    };
    correctedPitchToggleButton.onClick = [this]
    {
        if (correctedPitchToggleButton.getToggleState())
            correctedPitchOnTop = true;
        if (pitchGraphVisible)
            repaint(pitchGraphBounds);
    };

    const auto configureOctaveButton = [this](juce::TextButton& button,
                                               const juce::String& tooltip)
    {
        button.setColour(
            juce::TextButton::buttonColourId,
            panelColour);
        button.setColour(
            juce::TextButton::textColourOffId,
            textColour);
        button.setTooltip(tooltip);
        button.setVisible(false);
        addAndMakeVisible(button);
    };
    configureOctaveButton(
        upperOctaveRemoveButton,
        "Remove the highest visible octave.");
    configureOctaveButton(
        upperOctaveAddButton,
        "Add an octave above the current range.");
    configureOctaveButton(
        lowerOctaveRemoveButton,
        "Remove the lowest visible octave.");
    configureOctaveButton(
        lowerOctaveAddButton,
        "Add an octave below the current range.");
    upperOctaveRemoveButton.onClick =
        [this] { adjustPitchRange(true, false); };
    upperOctaveAddButton.onClick =
        [this] { adjustPitchRange(true, true); };
    lowerOctaveRemoveButton.onClick =
        [this] { adjustPitchRange(false, false); };
    lowerOctaveAddButton.onClick =
        [this] { adjustPitchRange(false, true); };

    configureLabel(rootNoteLabel, "Root note");
    configureLabel(scaleTypeLabel, "Scale");
    configureLabel(pitchRangeLabel, "Range: G1 - B5");
    configureLabel(processingModeLabel, "Mode");
    configureLabel(retuneSpeedLabel, "Retune Speed", juce::Justification::centred);
    configureLabel(flexTuneLabel, "Flex Tune", juce::Justification::centred);
    configureLabel(
        naturalVibratoLabel,
        "Natural Vibrato",
        juce::Justification::centred);
    configureLabel(humanizeLabel, "Humanize", juce::Justification::centred);
    configureLabel(transposeLabel, "Transpose");

    configureComboBox(rootNoteBox);
    configureComboBox(scaleTypeBox);
    rootNoteBox.addItemList(
        juce::StringArray{
            "C", "C#", "D", "D#", "E", "F",
            "F#", "G", "G#", "A", "A#", "B"},
        1);
    scaleTypeBox.addItemList(
        juce::StringArray{"Major", "Minor"},
        1);
    configureComboBox(processingModeBox);
    processingModeBox.addItemList(
        juce::StringArray{"Quality", "Low Latency"},
        1);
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
    pitchRangeSlider.setMinAndMaxValues(
        processor.getMinimumPitchMidiNote(),
        processor.getMaximumPitchMidiNote(),
        juce::dontSendNotification);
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
        int minimumMidiNote = static_cast<int>(
            std::lround(pitchRangeSlider.getMinValue()));
        int maximumMidiNote = static_cast<int>(
            std::lround(pitchRangeSlider.getMaxValue()));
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

        if (!processor.setPitchSearchRange(
                minimumMidiNote,
                maximumMidiNote))
        {
            juce::Logger::writeToLog(
                "The pitch search range update was rejected.");
        }
        pitchRangeLabel.setText(
            "Range: " + noteNameForMidi(minimumMidiNote) + " - " +
                noteNameForMidi(maximumMidiNote),
            juce::dontSendNotification);
    };
    addAndMakeVisible(pitchRangeSlider);

    configureSlider(
        retuneSpeedSlider,
        juce::Colour(0xff4b8cff),
        "%");
    configureSlider(
        flexTuneSlider,
        juce::Colour(0xff27d6a5),
        "%");
    configureSlider(
        naturalVibratoSlider,
        juce::Colour(0xff9278ff),
        "%");
    configureSlider(
        humanizeSlider,
        juce::Colour(0xffffbd48),
        "%");
    transposeSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    transposeSlider.setTextBoxStyle(
        juce::Slider::TextBoxRight,
        false,
        50,
        22);
    transposeSlider.setTextValueSuffix(" st");
    transposeSlider.setColour(
        juce::Slider::trackColourId,
        juce::Colour(0xff4b8cff));
    transposeSlider.setColour(
        juce::Slider::thumbColourId,
        textColour);
    transposeSlider.setColour(
        juce::Slider::textBoxTextColourId,
        textColour);
    transposeSlider.setColour(
        juce::Slider::textBoxBackgroundColourId,
        panelColour);
    transposeSlider.setColour(
        juce::Slider::textBoxOutlineColourId,
        borderColour);
    addAndMakeVisible(transposeSlider);

    rootNoteAttachment =
        std::make_unique<ComboBoxAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::rootNote,
            rootNoteBox);
    scaleTypeAttachment =
        std::make_unique<ComboBoxAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::scaleType,
            scaleTypeBox);
    processingModeAttachment =
        std::make_unique<ComboBoxAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::processingMode,
            processingModeBox);
    retuneSpeedAttachment =
        std::make_unique<SliderAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::retuneSpeed,
            retuneSpeedSlider);
    flexTuneAttachment =
        std::make_unique<SliderAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::flexTune,
            flexTuneSlider);
    naturalVibratoAttachment =
        std::make_unique<SliderAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::naturalVibrato,
            naturalVibratoSlider);
    humanizeAttachment =
        std::make_unique<SliderAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::humanize,
            humanizeSlider);
    transposeAttachment =
        std::make_unique<SliderAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::transpose,
            transposeSlider);

    setResizable(true, true);
    setResizeLimits(700, 470, 1200, 1000);
    setSize(900, 470);
    startTimerHz(40);
}

AutoTunePluginEditor::~AutoTunePluginEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void AutoTunePluginEditor::configureLabel(
    juce::Label& label,
    const juce::String& text,
    juce::Justification justification)
{
    label.setText(text, juce::dontSendNotification);
    label.setColour(juce::Label::textColourId, textColour);
    label.setJustificationType(justification);
    addAndMakeVisible(label);
}

void AutoTunePluginEditor::configureSlider(
    juce::Slider& slider,
    juce::Colour accent,
    const juce::String& suffix)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(
        juce::Slider::TextBoxBelow,
        false,
        64,
        20);
    slider.setTextValueSuffix(suffix);
    slider.setColour(juce::Slider::rotarySliderFillColourId, accent);
    slider.setColour(juce::Slider::thumbColourId, textColour);
    slider.setColour(juce::Slider::textBoxTextColourId, textColour);
    slider.setColour(juce::Slider::textBoxBackgroundColourId, panelColour);
    slider.setColour(juce::Slider::textBoxOutlineColourId, borderColour);
    addAndMakeVisible(slider);
}

void AutoTunePluginEditor::configureComboBox(juce::ComboBox& comboBox)
{
    comboBox.setColour(juce::ComboBox::backgroundColourId, panelColour);
    comboBox.setColour(juce::ComboBox::textColourId, textColour);
    comboBox.setColour(juce::ComboBox::outlineColourId, borderColour);
    comboBox.setColour(juce::ComboBox::arrowColourId, mutedTextColour);
    addAndMakeVisible(comboBox);
}

void AutoTunePluginEditor::paint(juce::Graphics& graphics)
{
    graphics.fillAll(backgroundColour);

    auto area = getLocalBounds().reduced(20);
    const auto header = area.removeFromTop(42);
    area.removeFromTop(18);
    const auto keyPanel = area.removeFromTop(62);
    area.removeFromTop(10);
    juce::Rectangle<int> pitchPanel;
    if (pitchGraphVisible)
    {
        pitchPanel = area.removeFromTop(pitchGraphPanelHeight);
        area.removeFromTop(pitchGraphPanelSpacing);
    }
    const auto knobPanel = area.removeFromTop(188);
    area.removeFromTop(8);
    const auto transposePanel = area.removeFromTop(62);

    graphics.setColour(panelColour);
    graphics.fillRoundedRectangle(header.toFloat(), 10.0f);

    graphics.setColour(panelColour);
    graphics.fillRoundedRectangle(keyPanel.toFloat(), 10.0f);
    graphics.fillRoundedRectangle(knobPanel.toFloat(), 10.0f);
    graphics.fillRoundedRectangle(transposePanel.toFloat(), 10.0f);
    if (pitchGraphVisible)
        graphics.fillRoundedRectangle(pitchPanel.toFloat(), 10.0f);
    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(keyPanel.toFloat(), 10.0f, 1.0f);
    graphics.drawRoundedRectangle(knobPanel.toFloat(), 10.0f, 1.0f);
    graphics.drawRoundedRectangle(transposePanel.toFloat(), 10.0f, 1.0f);
    if (pitchGraphVisible)
        graphics.drawRoundedRectangle(pitchPanel.toFloat(), 10.0f, 1.0f);

    if (pitchGraphVisible)
        drawPitchGraph(graphics, pitchGraphBounds);
}

void AutoTunePluginEditor::timerCallback()
{
    currentTimeSeconds =
        juce::Time::getMillisecondCounterHiRes() / 1000.0;

    int minimumPitchMidiNote =
        processor.getMinimumPitchMidiNote();
    int maximumPitchMidiNote =
        processor.getMaximumPitchMidiNote();
    if (maximumPitchMidiNote <= minimumPitchMidiNote)
    {
        if (minimumPitchMidiNote >= highestSelectablePitchMidiNote)
            minimumPitchMidiNote = highestSelectablePitchMidiNote - 1;
        maximumPitchMidiNote = minimumPitchMidiNote + 1;
    }
    if (static_cast<int>(std::lround(pitchRangeSlider.getMinValue())) !=
            minimumPitchMidiNote ||
        static_cast<int>(std::lround(pitchRangeSlider.getMaxValue())) !=
            maximumPitchMidiNote)
    {
        pitchRangeSlider.setMinAndMaxValues(
            minimumPitchMidiNote,
            maximumPitchMidiNote,
            juce::dontSendNotification);
    }
    const juce::String pitchRangeText =
        "Range: " + noteNameForMidi(minimumPitchMidiNote) + " - " +
        noteNameForMidi(maximumPitchMidiNote);
    if (pitchRangeLabel.getText() != pitchRangeText)
    {
        pitchRangeLabel.setText(
            pitchRangeText,
            juce::dontSendNotification);
    }

    const uint64_t updateCount = processor.getPitchUpdateCount();
    float inputMidiNote = -1.0f;
    float correctedMidiNote = -1.0f;
    if (updateCount != lastPitchUpdateCount)
    {
        lastPitchUpdateCount = updateCount;
        const auto frequencyToMidi = [](float frequency)
        {
            if (!std::isfinite(frequency) || frequency <= 0.0f)
                return -1.0f;
            const float midiNote =
                69.0f + 12.0f * std::log2(frequency / 440.0f);
            return midiNote >= 0.0f && midiNote <= 127.0f
                ? midiNote
                : -1.0f;
        };
        inputMidiNote = frequencyToMidi(
            processor.getLatestPitchFrequency());
        correctedMidiNote = frequencyToMidi(
            processor.getLatestCorrectedPitchFrequency());
    }

    currentPitchMidi = inputMidiNote;
    currentCorrectedPitchMidi = correctedMidiNote;
    pitchHistory[pitchHistoryWriteIndex] = {
        currentTimeSeconds,
        inputMidiNote,
        correctedMidiNote};
    pitchHistoryWriteIndex =
        (pitchHistoryWriteIndex + 1) % pitchHistoryCapacity;
    pitchHistoryCount =
        std::min(pitchHistoryCount + 1, pitchHistoryCapacity);
    if (pitchGraphVisible)
        repaint(pitchGraphBounds.expanded(2));
}

void AutoTunePluginEditor::setPitchGraphVisible(bool visible)
{
    if (pitchGraphVisible == visible)
        return;

    pitchGraphVisible = visible;
    inputPitchToggleButton.setVisible(visible);
    correctedPitchToggleButton.setVisible(visible);
    pitchGraphToggleButton.setButtonText(
        pitchGraphVisible ? "Hide pitch graph" : "Show pitch graph");
    setSize(
        getWidth(),
        getHeight() +
            (pitchGraphVisible
                 ? pitchGraphLayoutHeight
                 : -pitchGraphLayoutHeight));
    repaint();
}

void AutoTunePluginEditor::adjustPitchRange(
    bool upperBoundary,
    bool expand)
{
    constexpr int octaveSemitones = 12;
    constexpr int highestMidiNote = 127;
    constexpr int minimumRangeSemitones = 12;

    if (upperBoundary)
    {
        if (expand)
        {
            if (highestDisplayedMidiNote >
                highestMidiNote - octaveSemitones)
            {
                return;
            }
            highestDisplayedMidiNote += octaveSemitones;
        }
        else
        {
            if (highestDisplayedMidiNote - lowestDisplayedMidiNote -
                    octaveSemitones <
                minimumRangeSemitones)
            {
                return;
            }
            highestDisplayedMidiNote -= octaveSemitones;
        }
    }
    else if (expand)
    {
        if (lowestDisplayedMidiNote < octaveSemitones)
            return;
        lowestDisplayedMidiNote -= octaveSemitones;
    }
    else
    {
        if (highestDisplayedMidiNote - lowestDisplayedMidiNote -
                octaveSemitones <
            minimumRangeSemitones)
        {
            return;
        }
        lowestDisplayedMidiNote += octaveSemitones;
    }

    repaint(pitchGraphBounds.expanded(2));
}

void AutoTunePluginEditor::drawPitchGraph(
    juce::Graphics& graphics,
    juce::Rectangle<int> bounds) const
{
    if (bounds.isEmpty())
        return;

    auto currentPitchArea = bounds.removeFromTop(pitchGraphHeaderHeight);
    const juce::String currentPitchText = currentPitchMidi >= 0.0f
        ? "Input: " +
            noteNameForMidi(static_cast<int>(std::lround(currentPitchMidi)))
        : "Input: --";
    graphics.setFont(juce::Font(juce::FontOptions(20.0f, juce::Font::bold)));
    graphics.setColour(
        currentPitchMidi >= 0.0f ? textColour : mutedTextColour);
    graphics.drawText(
        currentPitchText,
        currentPitchArea.removeFromRight(130),
        juce::Justification::centredRight,
        false);

    auto timeAxis = bounds.removeFromBottom(pitchGraphTimeAxisHeight);
    bounds.removeFromTop(pitchGraphTopPadding);
    bounds.removeFromBottom(pitchGraphBottomPadding);
    auto keyboard = bounds.removeFromLeft(pitchGraphKeyboardWidth);
    auto plot = bounds;
    if (plot.isEmpty())
        return;

    const int rootNote = rootNoteBox.getSelectedId() - 1;
    const bool majorScale = scaleTypeBox.getSelectedId() == 1;
    const int displayedNoteCount =
        highestDisplayedMidiNote - lowestDisplayedMidiNote + 1;
    const float rowHeight =
        static_cast<float>(plot.getHeight()) /
        static_cast<float>(displayedNoteCount);
    const float plotBottom = static_cast<float>(plot.getBottom());
    const float plotLeft = static_cast<float>(plot.getX());
    const float plotRight = static_cast<float>(plot.getRight());

    graphics.setColour(backgroundColour);
    graphics.fillRect(plot);

    for (int midiNote = lowestDisplayedMidiNote;
         midiNote <= highestDisplayedMidiNote;
         ++midiNote)
    {
        const int rowFromBottom = midiNote - lowestDisplayedMidiNote;
        const float rowTop = plotBottom -
            static_cast<float>(rowFromBottom + 1) * rowHeight;
        const juce::Rectangle<float> plotRow(
            plotLeft,
            rowTop,
            static_cast<float>(plot.getWidth()),
            rowHeight + 0.5f);
        const juce::Rectangle<float> keyRow(
            static_cast<float>(keyboard.getX()),
            rowTop,
            static_cast<float>(keyboard.getWidth()),
            rowHeight + 0.5f);
        const bool inScale =
            isInSelectedScale(midiNote, rootNote, majorScale);
        const bool blackKey = isBlackKey(midiNote);

        graphics.setColour(
            inScale
                ? juce::Colour(0xff121d2e)
                : juce::Colour(0xff0c1420));
        graphics.fillRect(plotRow);

        graphics.setColour(
            blackKey
                ? (inScale
                       ? juce::Colour(0xff243148)
                       : juce::Colour(0xff121925))
                : (inScale
                       ? juce::Colour(0xffd4deed)
                       : juce::Colour(0xff657184)));
        const float keyWidth = blackKey
            ? static_cast<float>(pitchGraphPianoKeyWidth) * 0.64f
            : static_cast<float>(pitchGraphPianoKeyWidth);
        graphics.fillRect(
            keyRow.withWidth(keyWidth));
        graphics.setColour(borderColour);
        graphics.drawRect(keyRow.withWidth(keyWidth), 0.5f);
        if (midiNote % 12 == 0)
        {
            const juce::Rectangle<int> octaveLabelBounds(
                keyboard.getX() + pitchGraphPianoKeyWidth + 2,
                juce::roundToInt(rowTop - 3.0f),
                keyboard.getWidth() - pitchGraphPianoKeyWidth - 2,
                10);
            graphics.setFont(juce::Font(juce::FontOptions(8.0f)));
            graphics.setColour(inScale ? textColour : mutedTextColour);
            graphics.drawText(
                "C" + juce::String(midiNote / 12 - 1),
                octaveLabelBounds,
                juce::Justification::centredLeft,
                false);
        }
    }

    for (int midiNote = lowestDisplayedMidiNote;
         midiNote <= highestDisplayedMidiNote + 1;
         ++midiNote)
    {
        const float y = plotBottom -
            static_cast<float>(midiNote - lowestDisplayedMidiNote) *
                rowHeight;
        graphics.setColour(
            midiNote % 12 == 0
                ? juce::Colour(0xff3a4b64)
                : juce::Colour(0xff1d2a3d));
        graphics.drawHorizontalLine(
            juce::roundToInt(y),
            plotLeft,
            plotRight);
    }

    const double historyStart = currentTimeSeconds - 5.0;
    for (int second = 0; second <= 5; ++second)
    {
        const float x = plotLeft +
            static_cast<float>(second) *
                static_cast<float>(plot.getWidth()) / 5.0f;
        graphics.setColour(juce::Colour(0xff26364e));
        graphics.drawVerticalLine(
            juce::roundToInt(x),
            static_cast<float>(plot.getY()),
            plotBottom);

        const juce::String label = second == 5
            ? "now"
            : "-" + juce::String(5 - second) + " s";
        const int labelWidth = 48;
        const int labelX = second == 0
            ? juce::roundToInt(x)
            : (second == 5
                   ? timeAxis.getRight() - labelWidth
                   : juce::roundToInt(x) - labelWidth / 2);
        graphics.setFont(juce::Font(juce::FontOptions(9.0f)));
        graphics.setColour(mutedTextColour);
        graphics.drawText(
            label,
            juce::Rectangle<int>(
                labelX,
                timeAxis.getY(),
                labelWidth,
                timeAxis.getHeight()),
            juce::Justification::centred,
            false);
    }

    juce::Path inputPitchPath;
    juce::Path correctedPitchPath;
    bool hasPreviousInputPoint = false;
    bool hasPreviousCorrectedPoint = false;
    double previousInputTime = 0.0;
    double previousCorrectedTime = 0.0;
    float previousInputX = 0.0f;
    float previousInputY = 0.0f;
    float previousCorrectedX = 0.0f;
    float previousCorrectedY = 0.0f;
    const size_t oldestPoint =
        (pitchHistoryWriteIndex + pitchHistoryCapacity -
         pitchHistoryCount) % pitchHistoryCapacity;
    for (size_t pointIndex = 0;
         pointIndex < pitchHistoryCount;
         ++pointIndex)
    {
        const auto& point = pitchHistory[
            (oldestPoint + pointIndex) % pitchHistoryCapacity];
        if (point.timeSeconds < historyStart)
        {
            hasPreviousInputPoint = false;
            hasPreviousCorrectedPoint = false;
            continue;
        }

        const float x = plotLeft +
            static_cast<float>(
                (point.timeSeconds - historyStart) / 5.0) *
                static_cast<float>(plot.getWidth());
        const auto appendPitchPoint = [plotBottom, rowHeight](
                                          juce::Path& path,
                                          float midiNote,
                                          bool& hasPrevious,
                                          double& previousTime,
                                          float& previousX,
                                          float& previousY,
                                          double timeSeconds,
                                          float pointX,
                                          int lowestNote,
                                          int highestNote)
        {
            if (midiNote < lowestNote || midiNote > highestNote)
            {
                hasPrevious = false;
                return;
            }

            const float pointY = plotBottom -
                (midiNote - static_cast<float>(lowestNote) + 0.5f) *
                    rowHeight;
            if (!hasPrevious || timeSeconds - previousTime > 0.1)
                path.startNewSubPath(pointX, pointY);
            else
                path.lineTo(pointX, pointY);

            hasPrevious = true;
            previousTime = timeSeconds;
            previousX = pointX;
            previousY = pointY;
        };
        appendPitchPoint(
            inputPitchPath,
            point.inputMidiNote,
            hasPreviousInputPoint,
            previousInputTime,
            previousInputX,
            previousInputY,
            point.timeSeconds,
            x,
            lowestDisplayedMidiNote,
            highestDisplayedMidiNote);
        appendPitchPoint(
            correctedPitchPath,
            point.correctedMidiNote,
            hasPreviousCorrectedPoint,
            previousCorrectedTime,
            previousCorrectedX,
            previousCorrectedY,
            point.timeSeconds,
            x,
            lowestDisplayedMidiNote,
            highestDisplayedMidiNote);
    }

    const auto drawInputTrace = [&]
    {
        if (!inputPitchToggleButton.getToggleState())
            return;

        graphics.setColour(pitchAccentColour);
        graphics.strokePath(
            inputPitchPath,
            juce::PathStrokeType(
                1.6f,
                juce::PathStrokeType::curved,
                juce::PathStrokeType::rounded));
        if (currentPitchMidi >= lowestDisplayedMidiNote &&
            currentPitchMidi <= highestDisplayedMidiNote)
        {
            graphics.fillEllipse(
                previousInputX - 2.5f,
                previousInputY - 2.5f,
                5.0f,
                5.0f);
        }
    };
    const auto drawCorrectedTrace = [&]
    {
        if (!correctedPitchToggleButton.getToggleState())
            return;

        graphics.setColour(correctedPitchColour);
        graphics.strokePath(
            correctedPitchPath,
            juce::PathStrokeType(
                2.2f,
                juce::PathStrokeType::curved,
                juce::PathStrokeType::rounded));
        if (currentCorrectedPitchMidi >= lowestDisplayedMidiNote &&
            currentCorrectedPitchMidi <= highestDisplayedMidiNote)
        {
            graphics.fillEllipse(
                previousCorrectedX - 3.0f,
                previousCorrectedY - 3.0f,
                6.0f,
                6.0f);
        }
    };
    if (correctedPitchOnTop)
    {
        drawInputTrace();
        drawCorrectedTrace();
    }
    else
    {
        drawCorrectedTrace();
        drawInputTrace();
    }
}

void AutoTunePluginEditor::resized()
{
    auto area = getLocalBounds().reduced(20);
    auto header = area.removeFromTop(42).reduced(12, 0);
    pitchGraphToggleButton.setBounds(
        header.removeFromRight(150).reduced(0, 5));
    titleLabel.setBounds(header.removeFromLeft(120));
    subtitleLabel.setBounds(header);

    area.removeFromTop(18);

    auto keyPanel = area.removeFromTop(62).reduced(14, 7);
    const int keyColumnWidth = keyPanel.getWidth() / 4;
    auto rootColumn = keyPanel.removeFromLeft(keyColumnWidth);
    auto scaleColumn = keyPanel.removeFromLeft(keyColumnWidth);
    auto modeColumn = keyPanel.removeFromLeft(keyColumnWidth);
    auto pitchRangeColumn = keyPanel;
    rootNoteLabel.setBounds(rootColumn.removeFromTop(18));
    rootNoteBox.setBounds(
        rootColumn.removeFromTop(30).withTrimmedRight(10));
    scaleTypeLabel.setBounds(scaleColumn.removeFromTop(18));
    scaleTypeBox.setBounds(
        scaleColumn.removeFromTop(30).withTrimmedRight(10));
    pitchRangeLabel.setBounds(pitchRangeColumn.removeFromTop(18));
    pitchRangeSlider.setBounds(pitchRangeColumn.removeFromTop(30));
    processingModeLabel.setBounds(modeColumn.removeFromTop(18));
    processingModeBox.setBounds(
        modeColumn.removeFromTop(30).withTrimmedRight(10));

    area.removeFromTop(10);
    if (pitchGraphVisible)
    {
        pitchGraphBounds =
            area.removeFromTop(pitchGraphPanelHeight).reduced(12, 0);
        area.removeFromTop(pitchGraphPanelSpacing);
        const int traceToggleWidth = 96;
        const int correctedToggleWidth = 122;
        constexpr int traceToggleSpacing = 8;
        const int traceToggleTotalWidth =
            traceToggleWidth + traceToggleSpacing + correctedToggleWidth;
        const int traceToggleX = pitchGraphBounds.getX() +
            (pitchGraphBounds.getWidth() - traceToggleTotalWidth) / 2;
        const int traceToggleY = pitchGraphBounds.getY() + 5;
        inputPitchToggleButton.setBounds(
            traceToggleX,
            traceToggleY,
            traceToggleWidth,
            26);
        correctedPitchToggleButton.setBounds(
            traceToggleX + traceToggleWidth + traceToggleSpacing,
            traceToggleY,
            correctedToggleWidth,
            26);
        constexpr int octaveButtonGroupWidth =
            octaveButtonSize * 2 + octaveButtonSpacing;
        const auto buttonX = pitchGraphBounds.getX() +
            (pitchGraphPianoKeyWidth - octaveButtonGroupWidth) / 2;
        const auto topButtonVerticalInset =
            (pitchGraphTopPadding - octaveButtonSize) / 2;
        const auto bottomButtonVerticalInset =
            (pitchGraphBottomPadding - octaveButtonSize) / 2;
        const auto topButtonY = pitchGraphBounds.getY() +
            pitchGraphHeaderHeight + topButtonVerticalInset;
        const auto bottomButtonY = pitchGraphBounds.getBottom() -
            pitchGraphTimeAxisHeight - pitchGraphBottomPadding +
            bottomButtonVerticalInset;
        upperOctaveAddButton.setBounds(
            buttonX,
            topButtonY,
            octaveButtonSize,
            octaveButtonSize);
        upperOctaveRemoveButton.setBounds(
            buttonX + octaveButtonSize + octaveButtonSpacing,
            topButtonY,
            octaveButtonSize,
            octaveButtonSize);
        lowerOctaveAddButton.setBounds(
            buttonX,
            bottomButtonY,
            octaveButtonSize,
            octaveButtonSize);
        lowerOctaveRemoveButton.setBounds(
            buttonX + octaveButtonSize + octaveButtonSpacing,
            bottomButtonY,
            octaveButtonSize,
            octaveButtonSize);
        const bool canExpandDown =
            lowestDisplayedMidiNote >= 12;
        const bool canRemoveOctave =
            highestDisplayedMidiNote - lowestDisplayedMidiNote - 12 >= 12;
        upperOctaveAddButton.setEnabled(
            highestDisplayedMidiNote <= 115);
        upperOctaveRemoveButton.setEnabled(canRemoveOctave);
        lowerOctaveAddButton.setEnabled(canExpandDown);
        lowerOctaveRemoveButton.setEnabled(canRemoveOctave);
        upperOctaveRemoveButton.setVisible(true);
        upperOctaveAddButton.setVisible(true);
        lowerOctaveRemoveButton.setVisible(true);
        lowerOctaveAddButton.setVisible(true);
    }
    else
    {
        pitchGraphBounds = {};
        upperOctaveRemoveButton.setVisible(false);
        upperOctaveAddButton.setVisible(false);
        lowerOctaveRemoveButton.setVisible(false);
        lowerOctaveAddButton.setVisible(false);
    }
    auto knobPanel = area.removeFromTop(188).reduced(8, 6);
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

    const int columnWidth = knobPanel.getWidth() / 4;
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto column = i + 1 == knobs.size()
            ? knobPanel
            : knobPanel.removeFromLeft(columnWidth);
        knobLabels[i]->setBounds(column.removeFromTop(22));
        knobs[i]->setBounds(column.reduced(8, 0));
    }

    area.removeFromTop(8);
    auto transposePanel = area.removeFromTop(62).reduced(14, 5);
    transposeLabel.setBounds(transposePanel.removeFromTop(18));
    transposeSlider.setBounds(transposePanel.removeFromTop(32));
}
