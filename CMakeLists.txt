cmake_minimum_required(VERSION 3.22)

project(AutoTuneEngineering)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(AUTO_TUNE_CORE_SOURCES
    src/WavReader/WavReader.cpp
    src/wavWriter/WavWriter.cpp
    src/dsp/frameGenerator/FrameGenerator.cpp
    src/dsp/pitchAnalysis/pitchAnalyzer/PitchAnalyzer.cpp
    src/dsp/pitchAnalysis/pitchDetector/PitchDetector.cpp
    src/dsp/pitchAnalysis/pitchToNote/PitchToNote.cpp
    src/dsp/pitchAnalysis/pitchToNote/TargetNote.cpp
    src/dsp/pitchAnalysis/cents/Cents.cpp
    src/dsp/pitchCorrection/AutoPitchCorrector.cpp
    src/dsp/pitchCorrection/PitchCorrection.cpp
    src/dsp/pitchCorrection/PitchFrameStabilizer.cpp
    src/dsp/retuneSpeed/RetuneSpeed.cpp
    src/scale/Scale.cpp
    src/dsp/pitchShifter/PitchMarks.cpp
    src/dsp/pitchShifter/PSOLAGrain.cpp
    src/dsp/pitchShifter/PSOLAProcessor.cpp
)

add_executable(AutoTuneEngineering src/main.cpp ${AUTO_TUNE_CORE_SOURCES})

include(FetchContent)

set(JUCE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(JUCE_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.14
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(JUCE)

target_sources(
    AutoTuneEngineering
    PRIVATE
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
)
target_link_libraries(AutoTuneEngineering PRIVATE juce::juce_dsp)

juce_add_gui_app(
    AutoTuneStandalone
    PRODUCT_NAME "AutoTune"
    VERSION "0.1.0"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
)

juce_generate_juce_header(AutoTuneStandalone)

juce_add_binary_data(
    AutoTuneGuiAssets
    SOURCES
        resources/autotune-background-2.png
        resources/fonts/Audiowide-Regular.ttf
        resources/fonts/Oxanium-SemiBold.ttf
)

target_sources(
    AutoTuneStandalone
    PRIVATE
        src/gui/Main.cpp
        src/gui/MainComponent.cpp
        src/playback/BoundedAudioFrameQueue.cpp
        src/playback/RealtimePlaybackEngine.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
        ${AUTO_TUNE_CORE_SOURCES}
)

target_include_directories(AutoTuneStandalone PRIVATE src)

target_compile_definitions(
    AutoTuneStandalone
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:AutoTuneStandalone,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:AutoTuneStandalone,JUCE_VERSION>"
)

target_link_libraries(
    AutoTuneStandalone
    PRIVATE
        juce::juce_audio_utils
        juce::juce_gui_extra
        juce::juce_dsp
        AutoTuneGuiAssets
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

add_custom_command(
    TARGET AutoTuneStandalone
    POST_BUILD
    COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/OFL-Audiowide.txt"
        "$<TARGET_FILE_DIR:AutoTuneStandalone>/OFL-Audiowide.txt"
    COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/OFL-Oxanium.txt"
        "$<TARGET_FILE_DIR:AutoTuneStandalone>/OFL-Oxanium.txt"
    VERBATIM
)

juce_add_plugin(
    AutoTuneVST3
    COMPANY_NAME "AutoTune Project"
    BUNDLE_ID "com.questvx.autotune"
    PLUGIN_MANUFACTURER_CODE QTVX
    PLUGIN_CODE ATUN
    FORMATS VST3
    PRODUCT_NAME "AutoTune"
    VERSION "0.1.0"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx
)

target_sources(
    AutoTuneVST3
    PRIVATE
        src/plugin/AutoTunePluginEditor.cpp
        src/plugin/AutoTunePluginEditor.h
        src/plugin/RealtimePluginDsp.cpp
        src/plugin/RealtimePluginDsp.h
        src/plugin/AutoTunePluginProcessor.cpp
        src/plugin/AutoTunePluginProcessor.h
        src/playback/BoundedAudioFrameQueue.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
        ${AUTO_TUNE_CORE_SOURCES}
)

target_link_libraries(
    AutoTuneVST3
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        AutoTuneGuiAssets
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

target_compile_definitions(
    AutoTuneVST3
    PUBLIC
        JUCE_VST3_CAN_REPLACE_VST2=0
)

add_custom_command(
    TARGET AutoTuneVST3_VST3
    POST_BUILD
    COMMAND
        ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:AutoTuneVST3_VST3>/../Resources"
    COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/OFL-Audiowide.txt"
        "$<TARGET_FILE_DIR:AutoTuneVST3_VST3>/../Resources/OFL-Audiowide.txt"
    COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/OFL-Oxanium.txt"
        "$<TARGET_FILE_DIR:AutoTuneVST3_VST3>/../Resources/OFL-Oxanium.txt"
    VERBATIM
)

include(CTest)

if(BUILD_TESTING)
    add_executable(
        PSOLADiagnostics
        tests/PSOLADiagnostics.cpp
        src/wavReader/WavReader.cpp
        src/dsp/pitchShifter/PitchMarks.cpp
        src/dsp/pitchShifter/PSOLAGrain.cpp
        src/dsp/pitchShifter/PSOLAProcessor.cpp
    )

    target_include_directories(PSOLADiagnostics PRIVATE src)
    add_test(NAME PSOLADiagnostics COMMAND PSOLADiagnostics)
    set_tests_properties(
        PSOLADiagnostics
        PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )

    add_executable(
        PitchAnalysisDiagnostics
        tests/PitchAnalysisDiagnostics.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
        src/wavReader/WavReader.cpp
        src/wavWriter/WavWriter.cpp
        src/dsp/frameGenerator/FrameGenerator.cpp
        src/dsp/pitchAnalysis/pitchAnalyzer/PitchAnalyzer.cpp
        src/dsp/pitchAnalysis/pitchDetector/PitchDetector.cpp
        src/dsp/pitchAnalysis/pitchToNote/PitchToNote.cpp
        src/dsp/pitchAnalysis/pitchToNote/TargetNote.cpp
        src/dsp/pitchAnalysis/cents/Cents.cpp
        src/dsp/pitchCorrection/AutoPitchCorrector.cpp
        src/dsp/pitchCorrection/PitchCorrection.cpp
        src/dsp/pitchCorrection/PitchFrameStabilizer.cpp
        src/dsp/retuneSpeed/RetuneSpeed.cpp
        src/dsp/pitchShifter/PitchMarks.cpp
        src/dsp/pitchShifter/PSOLAGrain.cpp
        src/dsp/pitchShifter/PSOLAProcessor.cpp
        src/scale/Scale.cpp
    )

    target_include_directories(PitchAnalysisDiagnostics PRIVATE src)
    target_link_libraries(PitchAnalysisDiagnostics PRIVATE juce::juce_dsp)
    add_test(NAME PitchAnalysisDiagnostics COMMAND PitchAnalysisDiagnostics)
    set_tests_properties(
        PitchAnalysisDiagnostics
        PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )

    add_executable(
        AudioBlockDiagnostics
        tests/AudioBlockDiagnostics.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
    )
    target_include_directories(AudioBlockDiagnostics PRIVATE src)
    target_link_libraries(AudioBlockDiagnostics PRIVATE juce::juce_dsp)
    add_test(NAME AudioBlockDiagnostics COMMAND AudioBlockDiagnostics)

    add_executable(
        StatefulCorrectionDiagnostics
        tests/StatefulCorrectionDiagnostics.cpp
        ${AUTO_TUNE_CORE_SOURCES}
    )
    target_include_directories(StatefulCorrectionDiagnostics PRIVATE src)
    add_test(
        NAME StatefulCorrectionDiagnostics
        COMMAND StatefulCorrectionDiagnostics
    )

    add_executable(
        StatefulTransposeDiagnostics
        tests/StatefulTransposeDiagnostics.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
    )
    target_include_directories(StatefulTransposeDiagnostics PRIVATE src)
    target_link_libraries(StatefulTransposeDiagnostics PRIVATE juce::juce_dsp)
    add_test(
        NAME StatefulTransposeDiagnostics
        COMMAND StatefulTransposeDiagnostics
    )

    add_executable(
        RealtimePlaybackDiagnostics
        tests/RealtimePlaybackDiagnostics.cpp
        src/playback/BoundedAudioFrameQueue.cpp
        src/playback/RealtimePlaybackEngine.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
        src/plugin/RealtimePluginDsp.cpp
        ${AUTO_TUNE_CORE_SOURCES}
    )
    target_include_directories(RealtimePlaybackDiagnostics PRIVATE src)
    target_link_libraries(
        RealtimePlaybackDiagnostics
        PRIVATE juce::juce_dsp
    )
    add_test(
        NAME RealtimePlaybackDiagnostics
        COMMAND RealtimePlaybackDiagnostics
    )

    add_executable(
        RealtimePluginDspDiagnostics
        tests/RealtimePluginDspDiagnostics.cpp
        src/plugin/RealtimePluginDsp.cpp
        src/playback/BoundedAudioFrameQueue.cpp
        src/dsp/pitchShifter/FullBandPitchShifter.cpp
        ${AUTO_TUNE_CORE_SOURCES}
    )
    target_include_directories(RealtimePluginDspDiagnostics PRIVATE src)
    target_link_libraries(
        RealtimePluginDspDiagnostics
        PRIVATE juce::juce_dsp
    )
    add_test(
        NAME RealtimePluginDspDiagnostics
        COMMAND RealtimePluginDspDiagnostics
    )
endif()