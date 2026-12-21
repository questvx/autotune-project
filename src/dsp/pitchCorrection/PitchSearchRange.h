#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <string>

inline constexpr int lowestSelectablePitchMidiNote = 31;
inline constexpr int highestSelectablePitchMidiNote = 96;

struct PitchSearchRange
{
    float minimumFrequency = 0.0f;
    float maximumFrequency = 0.0f;
};

inline bool tryGetPitchSearchRange(
    int minimumMidiNote,
    int maximumMidiNote,
    PitchSearchRange& range) noexcept
{
    if (minimumMidiNote < lowestSelectablePitchMidiNote ||
        maximumMidiNote > highestSelectablePitchMidiNote ||
        maximumMidiNote <= minimumMidiNote)
    {
        return false;
    }

    range.minimumFrequency = static_cast<float>(
        440.0 * std::pow(
            2.0,
            static_cast<double>(minimumMidiNote - 69) / 12.0));
    range.maximumFrequency = static_cast<float>(
        440.0 * std::pow(
            2.0,
            static_cast<double>(maximumMidiNote - 69) / 12.0));
    return std::isfinite(range.minimumFrequency) &&
        std::isfinite(range.maximumFrequency) &&
        range.minimumFrequency > 0.0f &&
        range.maximumFrequency > range.minimumFrequency;
}

inline std::string pitchNameForMidiNote(int midiNote)
{
    static constexpr std::array<const char*, 12> noteNames{
        "C", "C#", "D", "D#", "E", "F",
        "F#", "G", "G#", "A", "A#", "B"};
    const int pitchClass = (midiNote % 12 + 12) % 12;
    return std::string(noteNames[static_cast<size_t>(pitchClass)]) +
        std::to_string(midiNote / 12 - 1);
}
