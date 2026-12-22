#pragma once

#include <JuceHeader.h>

#include "playback/RealtimePlaybackEngine.h"

#include <atomic>
#include <memory>
#include <vector>

class MainComponent final : public juce::AudioAppComponent,
                            private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint(juce::Graphics& graphics) override;
    void resized() override;

private:
    void prepareToPlay(int samplesPerBlockExpected, double sampleRate) override;
    void getNextAudioBlock(
        const juce::AudioSourceChannelInfo& bufferToFill) override;
    void releaseResources() override;
    void timerCallback() override;
    void chooseInputFile();
    void chooseOutputFile();
    void updateWaveformPreview(const juce::File& file);
    void showAudioSettings();
    void startProcessing();
    void setProcessingState(bool isProcessing);
    void finishProcessing(bool succeeded, const juce::String& message);
    void clearPlayback();
    void playProcessedAudio();
    void pauseProcessedAudio();
    void stopProcessedAudio();
    void updatePlaybackControls();
    void updateProcessButton();
    void updatePlaybackSettings();
    void updateBackgroundCache();
    void drawGlassPanel(
        juce::Graphics& graphics,
        juce::Rectangle<int> bounds,
        float cornerRadius) const;
    juce::Label titleLabel;
    juce::Label subtitleLabel;
    juce::Label inputLabel;
    juce::Label outputLabel;
    juce::Label rootNoteLabel;
    juce::Label scaleTypeLabel;
    juce::Label retuneSpeedLabel;
    juce::Label formatLabel;
    juce::Label statusLabel;
    juce::Label pitchRangeLabel;
    juce::Label transposeLabel;
    juce::Label lowLatencyLabel;
    juce::Label flexTuneLabel;
    juce::Label naturalVibratoLabel;
    juce::Label humanizeLabel;
    juce::TextButton inputButton{"Choose input WAV"};
    juce::TextButton outputButton{"Choose output"};
    juce::TextButton processButton{"Process and export"};
    juce::TextButton playButton{"Play"};
    juce::TextButton pauseButton{"Pause"};
    juce::TextButton stopButton{"Stop"};
    juce::TextButton settingsButton{"Settings"};
    juce::ComboBox rootNoteBox;
    juce::ComboBox scaleTypeBox;
    juce::ToggleButton lowLatencyToggle{"Low latency"};

    juce::LookAndFeel_V4 lookAndFeel;
    juce::Image backgroundImage;
    juce::Image blurredBackgroundImage;
    juce::Slider pitchRangeSlider;
    juce::Slider retuneSpeedSlider;
    juce::Slider flexTuneSlider;
    juce::Slider naturalVibratoSlider;
    juce::Slider humanizeSlider;
    juce::Slider transposeSlider;
    RealtimePlaybackEngine playbackEngine;

    std::unique_ptr<juce::FileChooser> activeFileChooser;
    juce::File inputFile;
    juce::File outputFile;
    juce::ThreadPool processingPool{1};
    juce::Rectangle<int> waveformDisplayArea;
    std::vector<float> waveformPeaks;
    std::atomic<float> callbackPeak{0.0f};
    std::atomic<unsigned long long> callbackBlockCount{0};
    unsigned long long lastReportedCallbackBlockCount = 0;
    bool processing = false;
    bool audioDeviceAvailable = false;
    bool playbackStarted = false;
    bool playbackPaused = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
