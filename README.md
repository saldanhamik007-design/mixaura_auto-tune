# Mix Xaur AutoTune

Mix Xaur AutoTune is an original monophonic real-time pitch-correction plug-in.
Waves Tune is a quality reference only; this project does not use Waves code,
artwork, branding, or proprietary assets.

> **Development status:** engineering prototype. The DSP, VST3/CLAP adapters,
> editor, factory presets, Auto-Key suggestion, and state hooks are implemented.
> This is not a commercial-release claim: vocal quality, DAW automation/state,
> formant behavior, and click-free operation still require listening and host
> validation.

## Architecture

- `src/dsp/` contains the host-independent pitch detector and correction engine.
- `src/plugin/` contains the DPF VST3/CLAP adapters and NanoVG editor.
- `src/plugin/PresetBank.hpp` defines the 18 factory presets.
- `tests/` contains deterministic offline signal tests.
- `tools/RenderVoice.cpp` renders a 16-bit PCM WAV through the DSP and writes
  latency-aligned dry and processed files for listening comparisons.
- The approved V3 SVG/PNG design references are preserved under
  `design/mockups/`.

The detector uses a decimated YIN-style difference function over a 70–1200 Hz
analysis range. Scale targeting supports chromatic, major, and natural-minor
scales. The output stage uses pitch-synchronous overlap-add (PSOLA). The
optional resampled-grain path changes the spectral envelope, while the
unresampled-grain path aims to retain it; neither is an independent formant
tracker, so the Formant Preserve control needs careful listening validation.
Retune Speed, Correction Amount, Humanize, Vibrato Preserve, Flex Tune, mode,
Reference Tuning, and Voice Range affect DSP behavior independently.

The engine allocates its ring buffers during `prepare`; the audio callback does
not resize vectors or perform file I/O. It reports 60 ms algorithmic latency to
the host. This is a trade-off for the current analysis/resynthesis design and
not a low-latency live-monitoring mode.

Auto-Key analyzes voiced pitch-class evidence and reports a key/scale candidate
with confidence. It does not change the selected scale automatically; the user
must explicitly confirm a candidate, and low confidence is called out in the
editor. A single sustained note is insufficient evidence.

## Parameters and presets

The editor exposes Natural, Modern, and Hard Tune modes; Correction Amount,
Retune Speed, Key, Scale, and Bypass; plus advanced Humanize, Vibrato Preserve,
Flex Tune, Formant Preserve, Reference Tuning, and Voice Range controls.
Parameters are exposed to the host for automation. The 18 factory presets
recall actual parameter values. Four custom slots save parameter values in
host/plugin state; they are not exported as standalone preset files.

Mono and stereo builds are separate plug-ins. Stereo processing uses one shared
pitch estimate for both channels.

## Build and tests

Requirements: CMake 3.24+, a C/C++17 compiler, Git, OpenGL development files,
and X11 development files on Linux. CMake fetches a pinned DPF revision.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The default build creates VST3 and CLAP mono/stereo plug-ins, the DSP tests,
and the offline WAV renderer. To test only the DSP and renderer:

```sh
cmake -S . -B build-dsp -DMIXXAUR_BUILD_PLUGIN=OFF
cmake --build build-dsp --parallel
ctest --test-dir build-dsp --output-on-failure
```

Render an input mono/stereo 16-bit PCM WAV without overwriting it:

```sh
build/mixaura_voice_render input.wav dry-aligned.wav processed.wav
```

The tool uses Natural mode, chromatic scale, 78% correction, 68 ms retune,
62% Humanize, and 78% Vibrato Preserve. Both output files include the same
reported latency padding for aligned listening.

## Windows x64 VST3

The Windows GitHub Actions workflow builds and tests x64 mono/stereo VST3/CLAP,
checks the VST3 bundle layout, and packages the VST3 bundles with `INSTALL.txt`.
The workflow artifact is the portable Windows installation package; the
Visual C++ Redistributable is a separate Microsoft prerequisite. See
`INSTALL.txt` for installation instructions and current validation limits.

## Validation status and known limitations

- Automated DSP tests cover 44.1, 48, 88.2, and 96 kHz, several block sizes,
  frequency-range boundaries, mono/stereo, latency-aligned bypass, finite
  output, modes, vibrato/Humanize separation, Flex Tune, Auto-Key evidence, and
  both resynthesis paths.
- An AddressSanitizer/UndefinedBehaviorSanitizer run is part of the current
  development validation. See `TEST_REPORT.txt` for this run's results and the
  supplied vocal WAV render measurements.
- No FL Studio or other DAW host has been available for load, automation,
  project-state, session-duration, or buffer-underrun testing. The Linux bundles
  compile, but successful compilation does not prove host compatibility.
- Vocal renders have not been auditioned here. The numerical measurements do
  not establish transparency, formant quality, absence of clicks, or
  professional sound quality.
- There is no manual pitch-curve editor, custom scale editor, sidechain
  reference input, or standalone user-preset file import/export.
- The earlier Windows VST3 was supplied without source; this rebuild has new
  DPF-generated identifiers. Existing DAW projects may need plug-in
  replacement, and migration has not been verified.

Do not treat compilation or synthetic measurements as proof that audio
interruptions or artifacts have been eliminated.
