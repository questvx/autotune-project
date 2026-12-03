#pragma once

#include "AutoTunePluginProcessor.h"

#include <array>
#include <memory>

class AutoTunePluginEditor final : public juce::AudioProcessorEditor
{
public:
    explicit AutoTunePluginEditor(AutoTunePluginProcessor& processor);
    ~AutoTunePluginEditor() override;

    void paint(juce::Graphics& graphics) override;
    void resized() override;

private:
    using SliderAttachment =
        juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment =
        juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    void configureLabel(
        juce::Label& label,
        const juce::String& text,
        juce::Justification justification =
            juce::Justification::centredLeft);
    void configureSlider(
        juce::Slider& slider,
        juce::Colour accent,
        const juce::String& suffix);
    void configureComboBox(juce::ComboBox& comboBox);

    AutoTunePluginProcessor& processor;
    juce::LookAndFeel_V4 lookAndFeel;

    juce::Label titleLabel;
    juce::Label subtitleLabel;
    juce::Label statusLabel;
    juce::Label rootNoteLabel;
    juce::Label scaleTypeLabel;
    juce::Label processingModeLabel;
    juce::Label retuneSpeedLabel;
    juce::Label flexTuneLabel;
    juce::Label naturalVibratoLabel;
    juce::Label humanizeLabel;
    juce::Label transposeLabel;

    juce::ComboBox rootNoteBox;
    juce::ComboBox scaleTypeBox;
    juce::ComboBox processingModeBox;
    juce::Slider retuneSpeedSlider;
    juce::Slider flexTuneSlider;
    juce::Slider naturalVibratoSlider;
    juce::Slider humanizeSlider;
    juce::Slider transposeSlider;

    std::unique_ptr<ComboBoxAttachment> rootNoteAttachment;
    std::unique_ptr<ComboBoxAttachment> scaleTypeAttachment;
    std::unique_ptr<ComboBoxAttachment> processingModeAttachment;
    std::unique_ptr<SliderAttachment> retuneSpeedAttachment;
    std::unique_ptr<SliderAttachment> flexTuneAttachment;
    std::unique_ptr<SliderAttachment> naturalVibratoAttachment;
    std::unique_ptr<SliderAttachment> humanizeAttachment;
    std::unique_ptr<SliderAttachment> transposeAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AutoTunePluginEditor)
};
