# AutoTune

**An experimental C++20 audio processor** developed as an engineering project. Its goal is to analyze audio pitch and correct intonation by matching detected notes to a selected musical scale.

The project demonstrates practical digital signal processing (DSP), audio data handling, and a modular C++ application structure. It includes a command-line example and a JUCE standalone interface; it is not a real-time replacement for commercial autotune software.

## Features

- Reads mono or stereo WAV files and converts audio samples to floating-point values.
- Splits audio into overlapping frames.
- Estimates fundamental frequency using normalized autocorrelation.
- Converts frequencies to MIDI notes and finds the nearest allowed note in a major or minor scale.
- Calculates the deviation between detected and target pitches in cents.
- Experiments with pitch-period marking and pitch shifting using PSOLA (Pitch-Synchronous Overlap-Add) with a Hann window.
- Automatically corrects voiced audio frame by frame toward the selected scale, with smoothed retuning and overlap-add.
- Writes the processed signal to a WAV file while preserving the input channel count and stereo image.
- Streams the selected mono or stereo WAV through pitch correction during playback, with Play, Pause, and Stop controls.

## Tech stack

- **C++20** — application and DSP algorithm implementation.
- **CMake 3.20+** — project configuration and builds.
- **dr_wav 0.14.6** — bundled single-header library for WAV reading and writing; no separate installation is required.
- **Visual Studio 2022** — the example project configuration on Windows. Other compilers with C++20 support can also be used.

## Requirements

- CMake 3.22 or later.
- A C++ compiler with C++20 support.
- An input mono or stereo WAV file for processing.

## Build and run

The JUCE standalone interface is built with CMake. The first configure downloads the pinned JUCE 8.0.14 source with `FetchContent`, so it requires an internet connection.

```powershell
cmake -S . -B build
cmake --build build --config Debug --target AutoTuneStandalone
.\build\AutoTuneStandalone_artefacts\Debug\AutoTune.exe
```

The standalone interface uses a compact tuner-style layout. It lets you choose a mono or stereo input WAV and output path, set the root note and major/minor scale, and adjust Retune Speed, Flex Tune, Natural Vibrato, Humanize, and Transpose. Play streams the selected input through the stateful correction and transpose processors on a worker thread; it does not require exporting first. Source WAVs are decoded in blocks and resampled to the active output-device rate on the worker. Audio is passed through a bounded queue, and the audio callback only copies queued samples to the output device. During playback, the status line shows average and maximum block-processing load, missing output frames, and the minimum observed queue depth; its tooltip also includes the output device and callback peak. Scale and processing controls remain enabled during playback, with updates applied between worker blocks. Pause holds playback while the worker queue fills; Stop resets playback to the start. Processing and export remain available separately. Settings opens JUCE's audio-device selector, where the output can be selected and tested. Seeking and microphone input are not supported. The Transpose slider applies full-band pitch shift from -12 to +12 semitones, with 0 as the default. It runs after automatic pitch correction and does not depend on pitch detection, so it also shifts unvoiced material and other sound in the file; timbre and transients may change. Stereo channels use a shared phase trajectory. Stereo files retain both channels: the channel with greater total energy supplies the shared pitch analysis, and both channels use the same pitch marks, correction ratio, and phase shift to avoid stereo image drift. Flex Tune scales a no-correction region around each active scale note: 0% retains normal correction, intermediate values widen the region proportionally to the distance to neighboring active scale notes, and 100% bypasses pitch correction completely. Correction fades in smoothly beyond the no-correction region. Natural Vibrato preserves a percentage of the detected input vibrato, where 0% flattens it and 100% preserves it fully. Humanize follows the sustained-note approach used by Antares: short notes retain the selected Retune Speed, while correction gradually slows on sustained notes after 250 ms and reaches its maximum effect after one second. At 0%, Humanize does not change Retune Speed; it adds no random pitch variation. A waveform preview is shown for the selected audio. WAV files with more than two channels are not supported.

The standalone and VST3 interfaces use a two-handle slider to choose the lowest and highest notes used by pitch detection. The selectable span is G1-C7, with G1-B5 as the default. Notes outside the chosen bounds are excluded from pitch detection; the range does not classify the singer or change the audio spectrum directly.

The original `AutoTuneEngineering` command-line target remains available. It reads `assets/rainbow.wav`, applies pitch correction and then full-band transposition, and writes `output_3.wav`. Transposition defaults to 0 semitones; pass `--transpose N` to shift by -12 to +12 semitones, for example `.\build\Release\AutoTuneEngineering.exe --transpose 3`.

The experimental VST3 target provides an editor and host-automatable controls for root note, scale, lowest/highest pitch-search notes, Retune Speed, Flex Tune, Natural Vibrato, Humanize, Transpose, and Processing Mode. Quality mode uses 2048-sample correction frames with a 512-sample hop and the formant-preserving FFT shifter. Low Latency mode uses a single, synchronous, preallocated PSOLA stage with 1024-sample frames and a 256-sample hop; voiced correction and transpose happen in that stage, while unvoiced material is not full-band shifted. Quality processing remains on a worker thread, and the inactive Low Latency engine is not run in the audio callback. Cross-frame phase alignment is accepted only when its correlation is at least 0.85; Low Latency omits the phase search but advances phase from the measured pitch ratio to keep neighboring frames coherent. Both modes report their own fixed plugin delay compensation: at 48 kHz, Quality is 6144 samples (128 ms) and Low Latency is 1024 samples (21.33 ms). The Low Latency stream emits causally without waiting for a following analysis frame; its reported delay is fixed regardless of the host block size. Mode changes are applied, and host PDC is updated, only while transport is stopped; a requested change during playback remains pending.

DSP runs on a worker thread. Preallocated, sequence-tagged queues keep output aligned to the input sample timeline regardless of the host block size. The audio callback does not wait for DSP: if a wet frame is not ready it uses the equally delayed dry frame instead of inserting silence, and queued frames that are already late cannot shift later audio. Input gaps trigger stream recovery rather than permanently muting the plugin. The output is checked for non-finite values and softly limited above the safety knee.

## Tests

The `PSOLADiagnostics` CTest target checks pitch shifting on the included 220 Hz, 440 Hz, and 880 Hz sine WAV files, along with overlap-add coverage on a constant signal. `PitchAnalysisDiagnostics` checks pitch detection across the frames of the 220 Hz and 880 Hz WAV files, verifies scale-target selection from measured pitch, checks C#4-to-C4 correction and transparent pass-through, verifies Flex Tune behavior for small, transitional, and large pitch deviations, checks natural vibrato preservation and no-vibrato pass-through, verifies Humanize preserves the configured Retune Speed at 0% and responds more slowly to pitch modulation on sustained notes, exercises frame stabilization, tests full-band transpose on stereo tones both inside and above the pitch detector's frequency range, and diagnoses phase alignment on a steady sine and a changing-pitch signal with a short gap. `AudioBlockDiagnostics` checks that already-rendered mono and stereo audio is delivered intact across fixed and irregular playback block sizes. `StatefulCorrectionDiagnostics` compares stateful correction against the full-buffer renderer across block sizes, including pitch changes, a short unvoiced gap, and a partial final frame. `StatefulTransposeDiagnostics` verifies that mono and stereo transpose results remain identical to the full-buffer renderer across fixed and irregular input block sizes. `RealtimePlaybackDiagnostics` checks bounded queue capacity and channel conversion, streamed WAV reading and seeking, 44.1-to-48 kHz playback resampling, worker playback frame counts, and live pitch-setting changes. `RealtimePluginDspDiagnostics` verifies mode-specific impulse latency at 48 kHz with 64- and 2048-sample host blocks, PDC updates, mode-switch continuity, mono/stereo pitch correction and finite non-clipping output, Low Latency tracking of a harmonic-rich low note, plus zero Low Latency audio-thread allocations and callbacks within the block deadline. In VS Code, configure the project with CMake Tools, build the desired diagnostics target, then run its test from the Testing view.

`FullBandPitchShifterStream` processes input incrementally and emits available output blocks; its final tail is produced by `finish()`. It remains worker-thread DSP and must not run inside the audio callback.

To render a mono vocal twice with identical pitch analysis and correction settings, once with phase alignment and once without it, run from the repository root:

```powershell
.\build\Debug\PitchAnalysisDiagnostics.exe assets\rainbow2.wav build\phase-comparison
```

The command creates the output directory if needed and writes `<input>_phase_alignment_on.wav` and `<input>_phase_alignment_off.wav`; choose a new output directory if those files already exist. It also reports phase-correlation, search-boundary, unwrapped-shift, and render-difference metrics. These diagnostics do not replace subjective listening or measure real-time performance.

An optional final `natural-vibrato` argument accepts a value from `0.0` to `1.0` and defaults to `0.0`, allowing the same input to be rendered with different vibrato-preservation settings.
Optional `frame-size` and `hop-size` arguments can follow it to compare analysis-window settings; both default to 2048 and 512 samples.

To compare normal per-frame correction with a fixed median F0 and pitch ratio on a cropped mono segment, run `.\build\Debug\PitchAnalysisDiagnostics.exe --fixed-f0-ab input.wav output-directory target-midi`. The diagnostic disables phase alignment for both renders and writes `<input>_adaptive_f0.wav` and `<input>_fixed_f0.wav`.

To isolate PSOLA reconstruction on a cropped mono segment, run `.\build\Debug\PitchAnalysisDiagnostics.exe --psola-isolation input.wav output-directory target-midi`. It writes the dry input, a frame-only overlap-add round-trip, nearest-peak and strongest-peak per-frame identity-ratio PSOLA renders, continuous identity-ratio PSOLA, and fixed-ratio PSOLA. It also reports frame round-trip error, pitch-mark interval deviations, and render differences.

## Current implementation

`main.cpp` loads the WAV path configured in `getAssetPath`, splits it into frames of 2048 samples with a hop size of 512 samples, and analyzes pitch in the 50–1000 Hz range. It targets C major, stabilizes isolated frame-level pitch/target glitches, requires a new target to be at least 20 cents closer for four frames before switching to a nearby note, immediately accepts clear large pitch changes, and bridges one-frame voiced gaps. Pitch marks select the nearest positive local peak around the predicted cycle position. Each frame is pitch-shifted with PSOLA and Hann overlap-add; the retune speed controls how quickly the correction reaches the selected scale pitch. The per-frame report includes raw and tracked F0, confidence, stable target MIDI, requested and smoothed correction, applied pitch ratio, and phase alignment.

The example's input path, scale, analysis range, and retune speed are configured in the source code. The program does not yet accept an input path or settings as command-line arguments.

## Project structure

```text
src/
  main.cpp                         Entry point and example processing flow
  wavReader/                       WAV sample reading
  dsp/
    frameGenerator/                Audio framing
    pitchAnalysis/                 Pitch, note, and deviation analysis
    pitchShifter/                  Full-band phase-vocoder shift and PSOLA
    pitchCorrection/               Pitch correction module
    retuneSpeed/                   Correction speed module
  scale/                           Musical scale definitions
assets/                            Example WAV recordings
external/dr_wav.h                  Bundled WAV library
```

## Limitations and next steps

- The standalone app and command-line example support mono and stereo WAV files. The command-line example uses a hard-coded input file from the `assets` folder.
- Analysis settings, scale, and test pitch-shifting values are configured in the source code.
- PSOLA and per-frame correction are experimental; vocal quality and transitions between changing pitches have not yet been validated.
- Realtime playback applies to selected WAV files, not microphone input. Seeking is not supported.
- Streaming playback uses a bounded output queue; decoding and DSP run on a worker and may allocate. The audio callback only drains queued frames and fills underrun gaps with silence. Export remains an offline render and can hold file-sized buffers.
- The standalone Low Latency control remains a disabled placeholder.
- PSOLA and per-frame correction are experimental; vocal quality and transitions between changing pitches have not yet been validated across complete recordings.

Potential next steps include adding CLI configuration, expanding audio input support, and adding diagnostics for variable-pitch and vocal signals.
