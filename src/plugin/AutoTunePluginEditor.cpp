#include "AutoTunePluginEditor.h"

namespace
{
const juce::Colour backgroundColour(0xff0a1020);
const juce::Colour panelColour(0xff111a2a);
const juce::Colour borderColour(0xff25334a);
const juce::Colour textColour(0xffe6edf7);
const juce::Colour mutedTextColour(0xff8493a8);
const juce::Colour warningBackgroundColour(0xff302718);
const juce::Colour warningBorderColour(0xff745822);
const juce::Colour warningTextColour(0xffffd27a);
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
        "VST3  /  PITCH CORRECTION",
        juce::Justification::centredLeft);
    subtitleLabel.setColour(
        juce::Label::textColourId,
        mutedTextColour);
    configureLabel(
        statusLabel,
        "Mode and zero/non-zero transpose changes can briefly mute audio.",
        juce::Justification::centred);
    statusLabel.setColour(
        juce::Label::textColourId,
        warningTextColour);
    statusLabel.setFont(
        juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));

    configureLabel(rootNoteLabel, "Root note");
    configureLabel(scaleTypeLabel, "Scale");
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
    processingModeBox.setTooltip(
        "Mode changes and zero/non-zero transpose changes briefly mute audio "
        "while the host updates latency.");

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
    setResizeLimits(600, 420, 900, 600);
    setSize(700, 460);
}

AutoTunePluginEditor::~AutoTunePluginEditor()
{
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
    area.removeFromTop(8);
    const auto status = area.removeFromTop(30);
    area.removeFromTop(10);
    const auto keyPanel = area.removeFromTop(62);
    area.removeFromTop(10);
    const auto knobPanel = area.removeFromTop(188);
    area.removeFromTop(8);
    const auto transposePanel = area.removeFromTop(62);

    graphics.setColour(panelColour);
    graphics.fillRoundedRectangle(header.toFloat(), 10.0f);
    graphics.setColour(warningBackgroundColour);
    graphics.fillRoundedRectangle(status.toFloat(), 8.0f);
    graphics.setColour(warningBorderColour);
    graphics.drawRoundedRectangle(status.toFloat(), 8.0f, 1.0f);

    graphics.setColour(panelColour);
    graphics.fillRoundedRectangle(keyPanel.toFloat(), 10.0f);
    graphics.fillRoundedRectangle(knobPanel.toFloat(), 10.0f);
    graphics.fillRoundedRectangle(transposePanel.toFloat(), 10.0f);
    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(keyPanel.toFloat(), 10.0f, 1.0f);
    graphics.drawRoundedRectangle(knobPanel.toFloat(), 10.0f, 1.0f);
    graphics.drawRoundedRectangle(transposePanel.toFloat(), 10.0f, 1.0f);
}

void AutoTunePluginEditor::resized()
{
    auto area = getLocalBounds().reduced(20);
    auto header = area.removeFromTop(42).reduced(12, 0);
    titleLabel.setBounds(header.removeFromLeft(120));
    subtitleLabel.setBounds(header);

    area.removeFromTop(8);
    statusLabel.setBounds(area.removeFromTop(30).reduced(8, 0));
    area.removeFromTop(10);

    auto keyPanel = area.removeFromTop(62).reduced(14, 7);
    const int keyColumnWidth = keyPanel.getWidth() / 3;
    auto rootColumn = keyPanel.removeFromLeft(keyColumnWidth);
    auto scaleColumn = keyPanel.removeFromLeft(keyColumnWidth);
    auto modeColumn = keyPanel;
    rootNoteLabel.setBounds(rootColumn.removeFromTop(18));
    rootNoteBox.setBounds(rootColumn.removeFromTop(30));
    scaleTypeLabel.setBounds(scaleColumn.removeFromTop(18));
    scaleTypeBox.setBounds(scaleColumn.removeFromTop(30));
    processingModeLabel.setBounds(modeColumn.removeFromTop(18));
    processingModeBox.setBounds(modeColumn.removeFromTop(30));

    area.removeFromTop(10);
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
