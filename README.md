# Mix Xaur AutoTune

Mix Xaur AutoTune is an original real-time, monophonic pitch-correction plug-in. It
uses the Waves Tune product page as a quality reference only; it does not reuse
Waves code, artwork, branding, or proprietary assets.

> **Development status:** this is a functional engineering prototype, not a
> commercial-release candidate. It includes a Humanize control and PSOLA
> resynthesis using unresampled source grains. Vocal recordings still need
> listening tests; there is no independent formant-shift control, manual note
> editing, custom scales, automatic key detection, or vibrato control.

## Architecture

- `src/dsp/` contains the host-independent pitch detector and correction engine.
- `src/plugin/` contains the DPF VST3/CLAP adapter and NanoVG editor.
- `tests/` contains deterministic offline signal tests.
- CMake downloads a pinned revision of DISTRHO Plugin Framework (DPF) at
  configure time. Windows builds also retrieve hash-verified Khronos OpenGL
  headers from pinned revisions. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

The detector uses a decimated YIN-style difference function with a 70–1200 Hz
analysis range. Scale targeting supports chromatic, major, and natural-minor
scales. The output stage uses pitch-synchronous overlap-add (PSOLA), scheduling
complete, unresampled source grains ahead of the reported output time. This
avoids the formant displacement associated with simple resampling, but does not
include independent formant tracking or correction. A scale-note hysteresis
reduces target chatter near note boundaries. Retune Speed smooths pitch
movement; Humanize ramps correction in with a 180 ms time constant at maximum,
retaining more of the initial pitch movement.

The engine is prepared before processing, uses fixed-size analysis storage, and
performs no vector resizing or heap allocation in its audio processing loop.

The current algorithmic latency is 60 ms and is reported to the host. This
trade-off allows the analysis and overlap windows to operate on past audio; it
is not a low-latency live-monitoring mode.

## Parameters

| Parameter | Range | Processing |
| --- | --- | --- |
| Correction | 0–100% | Sets the proportion of the move toward the selected note; 0% is delayed dry |
| Retune Speed | 5–200 ms | Smooths movement toward the selected scale note |
| Humanize | 0–100% | Delays full correction after a note transition to retain the onset |
| Key | C–B | Selects the tonic for major/minor scales |
| Scale | Chromatic, Major, Minor | Defines allowed target notes |
| Bypass | On/Off | Crossfades to latency-aligned dry audio |

The editor displays the selected scale note, deviation from its target, and detector
confidence. Its key and scale selectors cycle through the available values.
All exposed controls, including Humanize, are host-automatable.

Both mono and stereo builds are provided as separate plug-ins. Stereo processing
uses a shared pitch estimate for both channels.

## Build and test

Requirements: CMake 3.24+, a C/C++17 compiler, Git, OpenGL development files,
and X11 development files on Linux. CMake fetches the pinned DPF source.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

To run the DSP tests without building plug-in formats:

```sh
cmake -S . -B build-dsp -DMIXXAUR_BUILD_PLUGIN=OFF
cmake --build build-dsp --parallel
ctest --test-dir build-dsp --output-on-failure
```

The default build creates VST3 and CLAP mono/stereo binaries. Windows x64 builds
are configured in `.github/workflows/build.yml`. The Windows CI run builds the
VST3 and CLAP variants, runs the DSP tests, checks the VST3 bundle structure,
and publishes the `mix-xaur-autotune-windows-x64-vst3` artifact. The downloaded
modules were separately verified as PE32+ x86-64; no DAW-host load test has been
performed.

### Installing the Windows VST3

Download and extract the Windows x64 VST3 artifact from the successful
`Build` workflow run. The plug-in binaries dynamically import the Microsoft
Visual C++ runtime. Install the latest **Visual C++ Redistributable 2015–2022
x64** from Microsoft's official
[download page](https://aka.ms/vs/17/release/vc_redist.x64.exe) if it is not
already installed. The redistributable installer is not included in the ZIP.
Then copy the included `.vst3` bundles to:

```text
C:\Program Files\Common Files\VST3
```

Restart FL Studio, open **Options → Manage plugins**, and run **Find plugins**.
Choose the stereo bundle for normal stereo tracks; the mono bundle is available
for mono-only use. There is no installer. The CI build and bundle structure are
validated, but loading and operating the plug-in inside FL Studio or another
VST3 host has not yet been tested.

## Known limitations before release

- PSOLA uses unresampled source grains to help retain the spectral envelope,
  but has no independent formant tracker or correction control; this needs
  evaluation on real voices.
- No manual pitch-curve editor, note locking/custom scales, automatic key
  detection, or vibrato control.
- Current offline tests use synthetic tones, not a representative vocal corpus.
  They do not measure subjective transparency, crackles in DAWs, CPU under
  sustained sessions, or real-host automation behavior.
- The legacy Windows VST3 binary was supplied without source. This rebuild uses
  new DPF-generated VST3 identifiers, so existing DAW sessions may not resolve
  this plug-in as the old binary. Preset/session migration and host compatibility
  need explicit validation before replacing the old installation.
- The 60 ms latency and current PSOLA implementation need further optimization
  and listening evaluation before live-performance or commercial claims.

Do not treat a successful compile or the synthetic tests as proof of
professional sound quality or elimination of clicks/artifacts.
