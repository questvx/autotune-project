#include "AutoTunePluginEditor.h"

#include <BinaryData.h>

#include <algorithm>
#include <cmath>

namespace
{
const juce::Colour backgroundColour(0xff70cbd5);
const juce::Colour borderColour(juce::Colours::white);
const juce::Colour textColour(juce::Colours::white);
const juce::Colour mutedTextColour(juce::Colours::white);
const juce::Colour graphTextColour(juce::Colours::white);
const juce::Colour graphMutedTextColour(juce::Colours::white);
const juce::Colour pitchAccentColour(0xff00ff00);
const juce::Colour correctedPitchColour(0xffff08e6);
const juce::Colour controlBackgroundColour(
    juce::Colours::white.withAlpha(0.20f));
const juce::Colour knobFaceColour(juce::Colours::white.withAlpha(0.45f));
constexpr float inputOutlineThickness = 0.6f;
constexpr double pitchReadoutHoldSeconds = 0.15;
constexpr double pitchReadoutFadeSeconds = 0.65;
constexpr int headerHeight = 48;
constexpr int topPanelsHeight = 208;
constexpr int topPanelsGap = 10;
constexpr int pitchGraphPanelHeight = 345;
constexpr int pitchGraphPanelSpacing = 10;
constexpr int pitchGraphHeaderHeight = 5;
constexpr int pitchGraphTopPadding = 32;
constexpr int pitchGraphBottomPadding = 36;
constexpr int pitchGraphTimeAxisHeight = 24;
constexpr int octaveButtonSize = 28;
constexpr int octaveButtonSpacing = 4;
constexpr int pitchGraphKeyboardWidth = 96;
constexpr int pitchGraphPianoKeyWidth = 66;
constexpr int pitchGraphLayoutHeight =
    pitchGraphPanelHeight + pitchGraphPanelSpacing;

juce::Rectangle<int> rightAlignedSquareBounds(juce::Rectangle<int> bounds)
{
    const int diameter = std::min(bounds.getWidth(), bounds.getHeight());
    constexpr int rightInsetFromContent = 60;
    return juce::Rectangle<int>(
        bounds.getRight() - rightInsetFromContent - diameter,
        bounds.getCentreY() - diameter / 2,
        diameter,
        diameter);
}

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

void drawFittedTextWithShadow(
    juce::Graphics& graphics,
    const juce::String& text,
    juce::Rectangle<int> bounds,
    juce::Justification justification,
    int maximumLines,
    float minimumHorizontalScale,
    const juce::Font& font,
    juce::Colour colour,
    bool drawShadow = true)
{
    if (text.isEmpty() || bounds.isEmpty())
        return;

    juce::GlyphArrangement glyphs;
    glyphs.addFittedText(
        font,
        text,
        static_cast<float>(bounds.getX()),
        static_cast<float>(bounds.getY()),
        static_cast<float>(bounds.getWidth()),
        static_cast<float>(bounds.getHeight()),
        justification,
        maximumLines,
        minimumHorizontalScale);

    juce::Path glyphPath;
    glyphs.createPath(glyphPath);
    if (drawShadow)
    {
        juce::DropShadow(
            juce::Colour(0x88000000).withMultipliedAlpha(
                colour.getFloatAlpha()),
            2,
            juce::Point<int>(0, 1))
            .drawForPath(graphics, glyphPath);
    }

    graphics.setColour(colour);
    glyphs.draw(graphics);
}
}

void AutoTuneLookAndFeel::drawButtonBackground(
    juce::Graphics& graphics,
    juce::Button& button,
    const juce::Colour&,
    bool highlighted,
    bool down)
{
    const auto bounds = button.getLocalBounds().toFloat().reduced(1.0f);
    if (bounds.isEmpty())
        return;

    const auto activeColour =
        button.findColour(juce::TextButton::buttonOnColourId);
    const bool hasActiveGlow =
        button.getToggleState() && activeColour.getAlpha() > 0;
    auto fill = hasActiveGlow
        ? activeColour.withAlpha(0.60f)
        : controlBackgroundColour;
    if (!button.isEnabled())
        fill = fill.withMultipliedAlpha(0.60f);
    if (highlighted)
        fill = fill.brighter(0.12f);
    if (down)
        fill = fill.brighter(0.10f);

    const float radius = std::min(12.0f, bounds.getHeight() * 0.34f);
    graphics.setGradientFill(juce::ColourGradient(
        fill.brighter(highlighted ? 0.18f : 0.08f),
        bounds.getX(),
        bounds.getY(),
        fill.brighter(down ? 0.18f : 0.04f),
        bounds.getX(),
        bounds.getBottom(),
        false));
    graphics.fillRoundedRectangle(bounds, radius);
    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(bounds, radius, inputOutlineThickness);
    if (!down)
    {
        graphics.setColour(controlBackgroundColour);
        graphics.drawLine(
            bounds.getX() + radius,
            bounds.getY() + 1.0f,
            bounds.getRight() - radius,
            bounds.getY() + 1.0f,
            1.0f);
    }
}

void AutoTuneLookAndFeel::drawButtonText(
    juce::Graphics& graphics,
    juce::TextButton& button,
    bool,
    bool)
{
    const auto font = makeOxaniumFont(
        getTextButtonFont(button, button.getHeight()).getHeight());
    const int yIndent = std::min(4, button.proportionOfHeight(0.3f));
    const int cornerSize =
        std::min(button.getHeight(), button.getWidth()) / 2;
    const int fontHeight =
        juce::roundToInt(font.getHeight() * 0.6f);
    const int leftIndent = std::min(
        fontHeight,
        2 + cornerSize / (button.isConnectedOnLeft() ? 4 : 2));
    const int rightIndent = std::min(
        fontHeight,
        2 + cornerSize / (button.isConnectedOnRight() ? 4 : 2));
    const int textWidth = button.getWidth() - leftIndent - rightIndent;
    if (textWidth <= 0)
        return;

    const auto buttonText = button.getButtonText();
    const bool isPitchTraceButton =
        buttonText == "INPUT" || buttonText == "CORRECTED";
    const auto colour = button.findColour(
        button.getToggleState()
            ? juce::TextButton::textColourOnId
            : juce::TextButton::textColourOffId)
                            .withMultipliedAlpha(
                                button.isEnabled() ? 1.0f : 0.5f);
    drawFittedTextWithShadow(
        graphics,
        buttonText,
        juce::Rectangle<int>(
            leftIndent,
            yIndent,
            textWidth,
            button.getHeight() - yIndent * 2),
        juce::Justification::centred,
        2,
        0.0f,
        font,
        colour,
        !isPitchTraceButton);
}

void AutoTuneLookAndFeel::drawToggleButton(
    juce::Graphics& graphics,
    juce::ToggleButton& button,
    bool highlighted,
    bool down)
{
    const auto bounds = button.getLocalBounds().toFloat();
    const float boxSize = std::min(23.0f, bounds.getHeight() - 4.0f);
    if (boxSize <= 0.0f)
        return;

    const auto font = makeOxaniumFont(13.0f);
    const float textWidth = juce::GlyphArrangement::getStringWidth(
        font,
        button.getButtonText());
    const auto box = juce::Rectangle<float>(
        bounds.getX() + textWidth + 10.0f,
        bounds.getCentreY() - boxSize * 0.5f,
        boxSize,
        boxSize);
    auto fill = controlBackgroundColour;
    if (button.getToggleState())
        fill = knobFaceColour;
    if (highlighted)
        fill = fill.brighter(0.12f);
    if (down)
        fill = fill.brighter(0.10f);

    graphics.setColour(
        fill.withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.55f));
    graphics.fillRoundedRectangle(box, 3.0f);
    graphics.setColour(
        borderColour.withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.55f));
    graphics.drawRoundedRectangle(box, 3.0f, inputOutlineThickness);

    if (button.getToggleState())
    {
        juce::Path checkmark;
        checkmark.startNewSubPath(
            box.getX() + boxSize * 0.2f,
            box.getY() + boxSize * 0.52f);
        checkmark.lineTo(
            box.getX() + boxSize * 0.43f,
            box.getY() + boxSize * 0.74f);
        checkmark.lineTo(
            box.getX() + boxSize * 0.82f,
            box.getY() + boxSize * 0.25f);
        graphics.setColour(
            textColour.withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.55f));
        graphics.strokePath(
            checkmark,
            juce::PathStrokeType(
                1.8f,
                juce::PathStrokeType::curved,
                juce::PathStrokeType::rounded));
    }

    const auto textBounds = juce::Rectangle<int>(
        2,
        0,
        juce::roundToInt(textWidth + 4.0f),
        button.getHeight());
    drawFittedTextWithShadow(
        graphics,
        button.getButtonText(),
        textBounds,
        juce::Justification::centredLeft,
        1,
        0.0f,
        font,
        (button.isEnabled() ? textColour : mutedTextColour));
}

void AutoTuneLookAndFeel::drawLabel(
    juce::Graphics& graphics,
    juce::Label& label)
{
    const auto bounds = label.getLocalBounds().toFloat().reduced(0.5f);
    const float radius = std::min(6.0f, bounds.getHeight() * 0.28f);
    const auto background = label.findColour(juce::Label::backgroundColourId);
    if (background.getAlpha() > 0)
    {
        graphics.setColour(background);
        graphics.fillRoundedRectangle(bounds, radius);
    }

    const float alpha = label.isEnabled() ? 1.0f : 0.5f;
    if (!label.isBeingEdited())
    {
        const auto font = label.getFont();
        const auto textArea =
            label.getBorderSize().subtractedFrom(label.getLocalBounds());
        drawFittedTextWithShadow(
            graphics,
            label.getText(),
            textArea,
            label.getJustificationType(),
            std::max(
                1,
                static_cast<int>(
                    static_cast<float>(textArea.getHeight()) /
                    font.getHeight())),
            label.getMinimumHorizontalScale(),
            font,
            label.findColour(juce::Label::textColourId)
                .withMultipliedAlpha(alpha));
    }

    const auto outline =
        label.findColour(juce::Label::outlineColourId)
            .withMultipliedAlpha(alpha);
    if (outline.getAlpha() > 0)
    {
        graphics.setColour(outline);
        graphics.drawRoundedRectangle(bounds, radius, inputOutlineThickness);
    }
}

void AutoTuneLookAndFeel::drawComboBox(
    juce::Graphics& graphics,
    int width,
    int height,
    bool buttonDown,
    int,
    int,
    int,
    int,
    juce::ComboBox& comboBox)
{
    const auto bounds =
        juce::Rectangle<float>(0.5f, 0.5f, width - 1.0f, height - 1.0f);
    const float radius = std::min(9.0f, bounds.getHeight() * 0.32f);
    auto fill = comboBox.findColour(juce::ComboBox::backgroundColourId);
    if (!comboBox.isEnabled())
        fill = fill.withMultipliedAlpha(0.55f);
    else if (buttonDown || comboBox.isMouseOver())
        fill = fill.brighter(0.12f);

    graphics.setGradientFill(juce::ColourGradient(
        fill.brighter(0.14f),
        bounds.getX(),
        bounds.getY(),
        fill.brighter(0.04f),
        bounds.getX(),
        bounds.getBottom(),
        false));
    graphics.fillRoundedRectangle(bounds, radius);
    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(bounds, radius, inputOutlineThickness);

    const float centreX = static_cast<float>(width) - 17.0f;
    const float centreY = static_cast<float>(height) * 0.5f;
    juce::Path arrow;
    arrow.startNewSubPath(centreX - 3.5f, centreY - 1.5f);
    arrow.lineTo(centreX, centreY + 2.0f);
    arrow.lineTo(centreX + 3.5f, centreY - 1.5f);
    graphics.setColour(
        (comboBox.isEnabled() ? textColour : mutedTextColour)
            .withAlpha(0.84f));
    graphics.strokePath(
        arrow,
        juce::PathStrokeType(
            1.5f,
            juce::PathStrokeType::curved,
            juce::PathStrokeType::rounded));
}

void AutoTuneLookAndFeel::drawLinearSlider(
    juce::Graphics& graphics,
    int x,
    int y,
    int width,
    int height,
    float sliderPosition,
    float minimumSliderPosition,
    float maximumSliderPosition,
    juce::Slider::SliderStyle style,
    juce::Slider& slider)
{
    const float trackLeft = static_cast<float>(x) + 8.0f;
    const float trackRight = static_cast<float>(x + width) - 8.0f;
    const float trackY = static_cast<float>(y) +
        static_cast<float>(height) * 0.5f;
    if (trackRight <= trackLeft)
        return;

    const juce::Rectangle<float> track(
        trackLeft,
        trackY - 2.5f,
        trackRight - trackLeft,
        5.0f);
    graphics.setColour(
        slider.findColour(juce::Slider::backgroundColourId)
            .withMultipliedAlpha(slider.isEnabled() ? 1.0f : 0.55f));
    graphics.fillRoundedRectangle(track, 2.5f);

    const auto accent = slider.findColour(juce::Slider::trackColourId)
                            .withAlpha(slider.isEnabled() ? 0.88f : 0.38f);
    const bool isTwoValue =
        style == juce::Slider::TwoValueHorizontal ||
        style == juce::Slider::ThreeValueHorizontal;
    const float start = isTwoValue
        ? juce::jlimit(trackLeft, trackRight, minimumSliderPosition)
        : trackLeft;
    const float end = juce::jlimit(
        trackLeft,
        trackRight,
        isTwoValue ? maximumSliderPosition : sliderPosition);
    if (end > start)
    {
        graphics.setColour(accent);
        graphics.fillRoundedRectangle(
            juce::Rectangle<float>(
                start,
                trackY - 2.5f,
                end - start,
                5.0f),
            2.5f);
    }

    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(track, 2.5f, inputOutlineThickness);

    const auto drawThumb = [&graphics, &slider, y, height](
                               float position,
                               float size)
    {
        const float centreY = static_cast<float>(y) +
            static_cast<float>(height) * 0.5f;
        const auto thumbBounds = juce::Rectangle<float>(
            position - size * 0.5f,
            centreY - size * 0.5f,
            size,
            size);
        graphics.setColour(
            slider.findColour(juce::Slider::thumbColourId)
                .withAlpha(slider.isEnabled() ? 0.96f : 0.50f));
        graphics.fillEllipse(thumbBounds);
        graphics.setColour(borderColour);
        graphics.drawEllipse(thumbBounds, inputOutlineThickness);
        graphics.setColour(controlBackgroundColour);
        graphics.fillEllipse(
            thumbBounds.reduced(size * 0.34f).translated(0.0f, -size * 0.08f));
    };

    if (isTwoValue)
    {
        drawThumb(start, 13.0f);
        drawThumb(end, 13.0f);
    }
    else
    {
        drawThumb(juce::jlimit(trackLeft, trackRight, sliderPosition), 15.0f);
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
    const float diameter = std::min(
        static_cast<float>(width) * 0.78f,
        static_cast<float>(height) * 0.76f);
    if (diameter <= 0.0f)
        return;

    const float centreX = static_cast<float>(x) +
        static_cast<float>(width) * 0.5f;
    const float centreY = static_cast<float>(y) + diameter * 0.56f;
    const float radius = diameter * 0.5f;
    const float arcRadius = radius * 0.84f;
    const float arcStrokeWidth = std::max(3.0f, diameter * 0.065f);
    const float angle = rotaryStartAngle +
        sliderPosition * (rotaryEndAngle - rotaryStartAngle);
    juce::Path backgroundArc;
    backgroundArc.addCentredArc(
        centreX,
        centreY,
        arcRadius,
        arcRadius,
        0.0f,
        rotaryStartAngle,
        rotaryEndAngle,
        true);
    graphics.setColour(
        slider.findColour(juce::Slider::backgroundColourId)
            .withMultipliedAlpha(slider.isEnabled() ? 1.0f : 0.50f));
    graphics.strokePath(
        backgroundArc,
        juce::PathStrokeType(
            arcStrokeWidth,
            juce::PathStrokeType::curved,
            juce::PathStrokeType::rounded));

    juce::Path valueArc;
    valueArc.addCentredArc(
        centreX,
        centreY,
        arcRadius,
        arcRadius,
        0.0f,
        rotaryStartAngle,
        angle,
        true);
    const auto valueColour =
        slider.findColour(juce::Slider::rotarySliderFillColourId);
    graphics.setColour(
        slider.isEnabled() ? valueColour : valueColour.withAlpha(0.42f));
    graphics.strokePath(
        valueArc,
        juce::PathStrokeType(
            arcStrokeWidth,
            juce::PathStrokeType::curved,
            juce::PathStrokeType::rounded));

    const auto knob = juce::Rectangle<float>(
        centreX - radius * 0.66f,
        centreY - radius * 0.66f,
        radius * 1.32f,
        radius * 1.32f);
    graphics.setColour(knobFaceColour);
    graphics.fillEllipse(knob);

    const float pointerLength = radius * 0.48f;
    const float pointerX = centreX + std::sin(angle) * pointerLength;
    const float pointerY = centreY - std::cos(angle) * pointerLength;
    graphics.setColour(
        slider.isEnabled()
            ? juce::Colour(0xff1a586a)
                : mutedTextColour.withAlpha(0.55f));
    graphics.drawLine(
        centreX,
        centreY,
        pointerX,
        pointerY,
        std::max(1.5f, diameter * 0.035f));
    graphics.setColour(juce::Colours::white);
    graphics.fillEllipse(centreX - 2.2f, centreY - 2.2f, 4.4f, 4.4f);
}

void AutoTuneLookAndFeel::drawPopupMenuBackground(
    juce::Graphics& graphics,
    int width,
    int height)
{
    const auto bounds =
        juce::Rectangle<float>(0.5f, 0.5f, width - 1.0f, height - 1.0f);
    graphics.setColour(juce::Colours::white);
    graphics.fillRoundedRectangle(bounds, 10.0f);
    graphics.setColour(borderColour);
    graphics.drawRoundedRectangle(bounds, 10.0f, 1.0f);
}

void AutoTuneLookAndFeel::fillTextEditorBackground(
    juce::Graphics& graphics,
    int width,
    int height,
    juce::TextEditor& textEditor)
{
    const auto bounds =
        juce::Rectangle<float>(0.5f, 0.5f, width - 1.0f, height - 1.0f);
    graphics.setColour(
        textEditor.findColour(juce::TextEditor::backgroundColourId));
    graphics.fillRoundedRectangle(
        bounds,
        std::min(6.0f, bounds.getHeight() * 0.28f));
}

void AutoTuneLookAndFeel::drawTextEditorOutline(
    juce::Graphics& graphics,
    int width,
    int height,
    juce::TextEditor& textEditor)
{
    if (!textEditor.isEnabled())
        return;

    const bool focused =
        textEditor.hasKeyboardFocus(true) && !textEditor.isReadOnly();
    const auto outline = textEditor.findColour(
        focused
            ? juce::TextEditor::focusedOutlineColourId
            : juce::TextEditor::outlineColourId);
    const auto bounds =
        juce::Rectangle<float>(0.5f, 0.5f, width - 1.0f, height - 1.0f);
    graphics.setColour(outline);
    graphics.drawRoundedRectangle(
        bounds,
        std::min(6.0f, bounds.getHeight() * 0.28f),
        inputOutlineThickness);
}

AutoTunePluginEditor::AutoTunePluginEditor(
    AutoTunePluginProcessor& audioProcessor)
    : AudioProcessorEditor(audioProcessor),
      processor(audioProcessor)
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

    configureLabel(
        titleLabel,
        "AutoTune",
        juce::Justification::centredLeft);
    titleLabel.setFont(makeAudiowideFont(24.0f));
    configureLabel(
        subtitleLabel,
        "VST3",
        juce::Justification::centredLeft);
    subtitleLabel.setColour(
        juce::Label::textColourId,
        mutedTextColour);

    pitchGraphToggleButton.setClickingTogglesState(true);
    pitchGraphToggleButton.setOpaque(false);
    pitchGraphToggleButton.setColour(
        juce::TextButton::buttonColourId,
        controlBackgroundColour);
    pitchGraphToggleButton.setColour(
        juce::TextButton::buttonOnColourId,
        juce::Colours::transparentBlack);
    pitchGraphToggleButton.setColour(
        juce::TextButton::textColourOffId,
        textColour);
    pitchGraphToggleButton.setColour(
        juce::TextButton::textColourOnId,
        textColour);
    pitchGraphToggleButton.onClick = [this]
    {
        setPitchGraphVisible(pitchGraphToggleButton.getToggleState());
    };
    addAndMakeVisible(pitchGraphToggleButton);

    const auto configurePitchTraceToggle = [this](
                                               juce::TextButton& button,
                                               const juce::String& tooltip,
                                               juce::Colour activeColour)
    {
        button.setClickingTogglesState(true);
        button.setOpaque(false);
        button.setToggleState(true, juce::dontSendNotification);
        button.setColour(
            juce::TextButton::buttonColourId,
            controlBackgroundColour);
        button.setColour(
            juce::TextButton::textColourOffId,
            graphMutedTextColour);
        button.setColour(
            juce::TextButton::textColourOnId,
            textColour);
        button.setColour(
            juce::TextButton::buttonOnColourId,
            activeColour);
        button.setTooltip(tooltip);
        button.setVisible(false);
        addAndMakeVisible(button);
    };
    configurePitchTraceToggle(
        inputPitchToggleButton,
        "Show or hide the input pitch trace.",
        pitchAccentColour);
    configurePitchTraceToggle(
        correctedPitchToggleButton,
        "Show or hide the corrected pitch trace.",
        correctedPitchColour);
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
        button.setOpaque(false);
        button.setColour(
            juce::TextButton::buttonColourId,
            controlBackgroundColour);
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
    lowLatencyToggleButton.setOpaque(false);
    lowLatencyToggleButton.setTooltip(
        "Enable Low Latency mode; when off, Quality mode is used.");
    addAndMakeVisible(lowLatencyToggleButton);
    pitchRangeSlider.setSliderStyle(juce::Slider::TwoValueHorizontal);
    pitchRangeSlider.setOpaque(false);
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
        controlBackgroundColour);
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
        pitchAccentColour,
        "%",
        0.50f);
    configureSlider(
        flexTuneSlider,
        juce::Colour(0xffff0000),
        "%");
    configureSlider(
        naturalVibratoSlider,
        juce::Colour(0xffff08e6),
        "%");
    configureSlider(
        humanizeSlider,
        juce::Colour(0xffffc34f),
        "%",
        0.60f);
    transposeSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    transposeSlider.setOpaque(false);
    transposeSlider.setTextBoxStyle(
        juce::Slider::TextBoxRight,
        false,
        50,
        22);
    transposeSlider.setTextValueSuffix(" st");
    transposeSlider.setColour(
        juce::Slider::trackColourId,
        pitchAccentColour);
    transposeSlider.setColour(
        juce::Slider::backgroundColourId,
        controlBackgroundColour);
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
        std::make_unique<ButtonAttachment>(
            processor.parameters,
            AutoTuneParameterIDs::processingMode,
            lowLatencyToggleButton);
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
    setResizeLimits(
        740,
        590,
        std::max(1200, backgroundImage.getWidth()),
        std::max(1100, backgroundImage.getHeight()));
    setSize(760, 590);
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
    label.setOpaque(false);
    label.setColour(juce::Label::textColourId, textColour);
    label.setJustificationType(justification);
    label.setFont(makeOxaniumFont(label.getFont().getHeight()));
    addAndMakeVisible(label);
}

void AutoTunePluginEditor::configureSlider(
    juce::Slider& slider,
    juce::Colour accent,
    const juce::String& suffix,
    float accentOpacity)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setOpaque(false);
    slider.setTextBoxStyle(
        juce::Slider::TextBoxBelow,
        false,
        64,
        20);
    slider.setTextValueSuffix(suffix);
    slider.setColour(
        juce::Slider::rotarySliderFillColourId,
        accent.withAlpha(accentOpacity));
    slider.setColour(juce::Slider::thumbColourId, textColour);
    slider.setColour(juce::Slider::textBoxTextColourId, textColour);
    slider.setColour(
        juce::Slider::backgroundColourId,
        knobFaceColour);
    slider.setColour(
        juce::Slider::textBoxBackgroundColourId,
        controlBackgroundColour);
    slider.setColour(juce::Slider::textBoxOutlineColourId, borderColour);
    addAndMakeVisible(slider);
}

void AutoTunePluginEditor::configureComboBox(juce::ComboBox& comboBox)
{
    comboBox.setOpaque(false);
    comboBox.setColour(
        juce::ComboBox::backgroundColourId,
        controlBackgroundColour);
    comboBox.setColour(juce::ComboBox::textColourId, textColour);
    comboBox.setColour(juce::ComboBox::outlineColourId, borderColour);
    comboBox.setColour(juce::ComboBox::arrowColourId, mutedTextColour);
    addAndMakeVisible(comboBox);
}

void AutoTunePluginEditor::paint(juce::Graphics& graphics)
{
    graphics.fillAll(backgroundColour);
    if (backgroundImage.isValid())
        graphics.drawImageAt(backgroundImage, 0, 0);

    auto area = getLocalBounds().reduced(20);
    const auto header = area.removeFromTop(headerHeight);
    area.removeFromTop(10);
    auto topPanels = area.removeFromTop(topPanelsHeight);
    const int settingsPanelWidth =
        (topPanels.getWidth() - topPanelsGap) * 2 / 5;
    const auto keyPanel = topPanels.removeFromLeft(settingsPanelWidth);
    topPanels.removeFromLeft(topPanelsGap);
    const auto pitchReadoutPanel = rightAlignedSquareBounds(topPanels);
    area.removeFromTop(10);
    juce::Rectangle<int> pitchPanel;
    if (pitchGraphVisible)
    {
        pitchPanel = area.removeFromTop(pitchGraphPanelHeight);
        area.removeFromTop(pitchGraphPanelSpacing);
    }
    const auto knobPanel = area.removeFromTop(188);
    area.removeFromTop(8);
    const auto transposePanel = area.removeFromTop(64);

    drawGlassPanel(graphics, header, 16.0f);
    drawGlassPanel(graphics, keyPanel, 16.0f);
    drawGlassPanel(
        graphics,
        pitchReadoutPanel,
        static_cast<float>(
            std::min(
                pitchReadoutPanel.getWidth(),
                pitchReadoutPanel.getHeight())) *
            0.5f);
    drawGlassPanel(graphics, knobPanel, 18.0f);
    drawGlassPanel(graphics, transposePanel, 16.0f);
    if (pitchGraphVisible)
        drawGlassPanel(graphics, pitchPanel, 18.0f);

    drawPitchReadout(graphics, pitchReadoutBounds);
    if (pitchGraphVisible)
        drawPitchGraph(graphics, pitchGraphBounds);
}

void AutoTunePluginEditor::drawGlassPanel(
    juce::Graphics& graphics,
    juce::Rectangle<int> bounds,
    float cornerRadius) const
{
    if (bounds.isEmpty())
        return;

    if (!graphics.getClipBounds().intersects(bounds))
        return;

    juce::Image panelImage(
        juce::Image::ARGB,
        bounds.getWidth(),
        bounds.getHeight(),
        true);
    juce::Graphics panelGraphics(panelImage);
    const auto panelBounds = panelImage.getBounds().toFloat();
    juce::Path clip;
    clip.addRoundedRectangle(panelBounds, cornerRadius);
    panelGraphics.saveState();
    panelGraphics.reduceClipRegion(clip);
    if (blurredBackgroundImage.isValid())
    {
        const auto blurBounds =
            bounds.getIntersection(blurredBackgroundImage.getBounds());
        if (!blurBounds.isEmpty())
        {
            const auto panelBlur =
                blurredBackgroundImage.getClippedImage(blurBounds);
            if (panelBlur.isValid())
            {
                panelGraphics.drawImageAt(
                    panelBlur,
                    blurBounds.getX() - bounds.getX(),
                    blurBounds.getY() - bounds.getY());
            }
        }
    }

    panelGraphics.restoreState();

    panelGraphics.setColour(borderColour);
    panelGraphics.drawRoundedRectangle(panelBounds, cornerRadius, 1.0f);
    graphics.drawImageAt(panelImage, bounds.getX(), bounds.getY());
}

void AutoTunePluginEditor::drawPitchReadout(
    juce::Graphics& graphics,
    juce::Rectangle<int> bounds) const
{
    if (bounds.isEmpty())
        return;

    auto content = bounds.reduced(24, 12);
    constexpr int titleHeight = 18;
    constexpr int noteHeight = 52;
    constexpr int frequencyHeight = 20;
    const int textBlockHeight =
        titleHeight + noteHeight + frequencyHeight;
    content.removeFromTop(
        std::max(0, (content.getHeight() - textBlockHeight) / 2));

    const auto titleFont = makeOxaniumFont(10.0f);
    drawFittedTextWithShadow(
        graphics,
        "DETECTED PITCH",
        content.removeFromTop(titleHeight),
        juce::Justification::centred,
        1,
        0.0f,
        titleFont,
        mutedTextColour);

    const bool hasDisplayedPitch = readoutPitchMidi >= 0.0f;
    const juce::String noteText = hasDisplayedPitch
        ? noteNameForMidi(static_cast<int>(std::lround(readoutPitchMidi)))
        : "--";
    const auto noteFont = makeOxaniumFont(43.0f);
    drawFittedTextWithShadow(
        graphics,
        noteText,
        content.removeFromTop(noteHeight),
        juce::Justification::centred,
        1,
        0.0f,
        noteFont,
        hasDisplayedPitch
            ? textColour.withMultipliedAlpha(readoutPitchAlpha)
            : mutedTextColour);
    const juce::String frequencyText = hasDisplayedPitch &&
            std::isfinite(readoutPitchFrequency) &&
            readoutPitchFrequency > 0.0f
        ? juce::String(readoutPitchFrequency, 1) + " Hz"
        : "Waiting for audio input";
    const auto frequencyFont = makeOxaniumFont(13.0f);
    drawFittedTextWithShadow(
        graphics,
        frequencyText,
        content.removeFromTop(frequencyHeight),
        juce::Justification::centred,
        1,
        0.0f,
        frequencyFont,
        hasDisplayedPitch
            ? textColour.withMultipliedAlpha(readoutPitchAlpha)
            : textColour);
}

void AutoTunePluginEditor::updateBackgroundCache()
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
    const bool hasNewPitchUpdate = updateCount != lastPitchUpdateCount;
    float inputMidiNote = currentPitchMidi;
    float correctedMidiNote = currentCorrectedPitchMidi;
    float inputFrequency = currentPitchFrequency;
    if (hasNewPitchUpdate)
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
        inputFrequency = processor.getLatestPitchFrequency();
        inputMidiNote = frequencyToMidi(inputFrequency);
        correctedMidiNote = frequencyToMidi(
            processor.getLatestCorrectedPitchFrequency());
        if (inputMidiNote >= 0.0f &&
            std::isfinite(inputFrequency) &&
            inputFrequency > 0.0f)
        {
            readoutPitchMidi = inputMidiNote;
            readoutPitchFrequency = inputFrequency;
            lastValidReadoutPitchTimeSeconds = currentTimeSeconds;
        }
    }

    currentPitchMidi = inputMidiNote;
    currentCorrectedPitchMidi = correctedMidiNote;
    currentPitchFrequency = inputFrequency;
    pitchHistory[pitchHistoryWriteIndex] = {
        currentTimeSeconds,
        inputMidiNote,
        correctedMidiNote};
    pitchHistoryWriteIndex =
        (pitchHistoryWriteIndex + 1) % pitchHistoryCapacity;
    pitchHistoryCount =
        std::min(pitchHistoryCount + 1, pitchHistoryCapacity);

    const float previousReadoutAlpha = readoutPitchAlpha;
    if (readoutPitchMidi >= 0.0f)
    {
        const double timeSinceValidPitch =
            currentTimeSeconds - lastValidReadoutPitchTimeSeconds;
        if (timeSinceValidPitch <= pitchReadoutHoldSeconds)
        {
            readoutPitchAlpha = 1.0f;
        }
        else
        {
            const double fadeProgress =
                (timeSinceValidPitch - pitchReadoutHoldSeconds) /
                pitchReadoutFadeSeconds;
            readoutPitchAlpha = static_cast<float>(
                std::max(0.0, 1.0 - fadeProgress));
        }
    }

    if (std::abs(readoutPitchAlpha - previousReadoutAlpha) > 0.001f ||
        (hasNewPitchUpdate && inputMidiNote >= 0.0f))
    {
        repaint(pitchReadoutBounds);
    }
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

    bounds.removeFromTop(pitchGraphHeaderHeight);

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
                ? juce::Colour(0xff3b6e9a)
                : juce::Colours::black);
        graphics.fillRect(plotRow);

        graphics.setColour(
            inScale
                ? (blackKey
                       ? juce::Colour(0xff243148)
                       : juce::Colour(0xffd4deed))
                : juce::Colours::black);
        const float keyWidth = blackKey
            ? static_cast<float>(pitchGraphPianoKeyWidth) * 0.64f
            : static_cast<float>(pitchGraphPianoKeyWidth);
        graphics.fillRect(
            keyRow.withWidth(keyWidth));
        graphics.setColour(borderColour);
        graphics.drawRect(keyRow.withWidth(keyWidth), 1.0f);
        if (midiNote % 12 == 0)
        {
            const juce::Rectangle<int> octaveLabelBounds(
                keyboard.getX() + pitchGraphPianoKeyWidth + 2,
                juce::roundToInt(rowTop - 9.0f),
                keyboard.getWidth() - pitchGraphPianoKeyWidth - 2,
                18);
            const auto octaveFont = makeOxaniumFont(14.0f);
            drawFittedTextWithShadow(
                graphics,
                "C" + juce::String(midiNote / 12 - 1),
                octaveLabelBounds,
                juce::Justification::centredLeft,
                1,
                0.0f,
                octaveFont,
                inScale ? graphTextColour : graphMutedTextColour);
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
        const auto timeFont = makeOxaniumFont(15.0f);
        drawFittedTextWithShadow(
            graphics,
            label,
            juce::Rectangle<int>(
                labelX,
                timeAxis.getY(),
                labelWidth,
                timeAxis.getHeight()),
            juce::Justification::centred,
            1,
            0.0f,
            timeFont,
            graphMutedTextColour);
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
    updateBackgroundCache();

    auto area = getLocalBounds().reduced(20);
    auto header = area.removeFromTop(headerHeight).reduced(12, 0);
    pitchGraphToggleButton.setBounds(
        header.removeFromRight(150).reduced(0, 5));
    titleLabel.setBounds(header.removeFromLeft(120));
    subtitleLabel.setBounds(header);

    area.removeFromTop(10);

    auto topPanels = area.removeFromTop(topPanelsHeight);
    const int settingsPanelWidth =
        (topPanels.getWidth() - topPanelsGap) * 2 / 5;
    auto settingsPanel = topPanels.removeFromLeft(settingsPanelWidth);
    topPanels.removeFromLeft(topPanelsGap);
    pitchReadoutBounds = rightAlignedSquareBounds(topPanels);

    auto keyPanel = settingsPanel.reduced(14, 7);
    constexpr int settingsInputGap = 15;
    const int settingsInputWidth = std::min(
        100,
        (keyPanel.getWidth() - settingsInputGap) / 2);
    const int settingsRowHeight = keyPanel.getHeight() / 3;
    auto rootRow = keyPanel.removeFromTop(settingsRowHeight);
    pitchRangeLabel.setBounds(rootRow.removeFromTop(18));
    pitchRangeSlider.setBounds(rootRow.removeFromTop(30));
    auto rootScaleRow = keyPanel.removeFromTop(settingsRowHeight);
    auto rootColumn = rootScaleRow.removeFromLeft(settingsInputWidth);
    rootScaleRow.removeFromLeft(settingsInputGap);
    auto scaleColumn = rootScaleRow.removeFromLeft(settingsInputWidth);
    rootNoteLabel.setBounds(rootColumn.removeFromTop(18));
    auto rootNoteBounds = rootColumn.removeFromTop(30);
    rootNoteBounds.setWidth(settingsInputWidth);
    rootNoteBox.setBounds(rootNoteBounds);
    scaleTypeLabel.setBounds(scaleColumn.removeFromTop(18));
    auto scaleTypeBounds = scaleColumn.removeFromTop(30);
    scaleTypeBounds.setWidth(settingsInputWidth);
    scaleTypeBox.setBounds(scaleTypeBounds);
    auto modeRow = keyPanel.removeFromTop(settingsRowHeight);
    processingModeLabel.setBounds(modeRow.removeFromTop(18));
    lowLatencyToggleButton.setBounds(modeRow.removeFromTop(31));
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
    auto transposePanel = area.removeFromTop(64).reduced(14, 5);
    transposeLabel.setBounds(transposePanel.removeFromTop(18));
    transposeSlider.setBounds(transposePanel.removeFromTop(32));
}
