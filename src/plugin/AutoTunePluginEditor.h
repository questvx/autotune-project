#pragma once

#include "AutoTunePluginProcessor.h"

#include <array>
#include <cstdint>
#include <memory>

class AutoTunePluginEditor final : public juce::AudioProcessorEditor,
                                   private juce::Timer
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

    struct PitchHistoryPoint
    {
        double timeSeconds = 0.0;
        float inputMidiNote = -1.0f;
        float correctedMidiNote = -1.0f;
    };

    static constexpr size_t pitchHistoryCapacity = 256;

    void timerCallback() override;
    void setPitchGraphVisible(bool visible);
    void adjustPitchRange(bool upperBoundary, bool expand);
    void drawPitchGraph(
        juce::Graphics& graphics,
        juce::Rectangle<int> bounds) const;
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
    std::array<PitchHistoryPoint, pitchHistoryCapacity> pitchHistory{};
    size_t pitchHistoryWriteIndex = 0;
    size_t pitchHistoryCount = 0;
    uint64_t lastPitchUpdateCount = 0;
    float currentPitchMidi = -1.0f;
    float currentCorrectedPitchMidi = -1.0f;
    double currentTimeSeconds = 0.0;
    int lowestDisplayedMidiNote = 35;
    int highestDisplayedMidiNote = 83;
    bool pitchGraphVisible = false;
    bool correctedPitchOnTop = true;
    juce::Rectangle<int> pitchGraphBounds;

    juce::Label titleLabel;
    juce::Label subtitleLabel;
    juce::Label rootNoteLabel;
    juce::Label scaleTypeLabel;
    juce::Label pitchRangeLabel;
    juce::Label processingModeLabel;
    juce::Label retuneSpeedLabel;
    juce::Label flexTuneLabel;
    juce::Label naturalVibratoLabel;
    juce::Label humanizeLabel;
    juce::Label transposeLabel;
    juce::TextButton pitchGraphToggleButton{"Show pitch graph"};
    juce::TextButton inputPitchToggleButton{"INPUT"};
    juce::TextButton correctedPitchToggleButton{"CORRECTED"};
    juce::TextButton upperOctaveRemoveButton{"-"};
    juce::TextButton upperOctaveAddButton{"+"};
    juce::TextButton lowerOctaveRemoveButton{"-"};
    juce::TextButton lowerOctaveAddButton{"+"};

    juce::ComboBox rootNoteBox;
    juce::ComboBox scaleTypeBox;
    juce::ComboBox processingModeBox;
    juce::Slider pitchRangeSlider;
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
