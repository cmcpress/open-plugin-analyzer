# OpenPluginAnalyzer (working name)

Free, open-source audio plugin measurement workstation for Windows 10+ and Linux, written in C++20. This is a pre-alpha desktop and command-line project (0.0.6). The desktop is built when VST3 is enabled.

## What exists
- Actual bipolar impulse-response FFT magnitude and wrapped/unwrapped phase, adjustable test level/sample rate/block/FFT size, logarithmic plot, cursor, two zoom ranges and one held comparison trace.
- First JUCE desktop interface: dark resizable window, discovered plugin list, manual file/bundle picker, plugin type inspection, supervised reference and plugin measurements, real gain/THD/latency/frequency cards and raw worker diagnostics.
- Double-precision radix-2 FFT, coherent sine generation, calibrated peak amplitude and band-limited harmonic THD.
- Framework-independent processor interface and continuous-tone measurements of gain, harmonic distortion and reported latency, using configurable sample rate, block size and FFT size internally.
- Separate command-line probe process with a built-in reference gain processor. An optional JUCE 8.0.8 adapter scans an explicitly supplied VST3 binary or bundle and attempts to load and process the selected effect offline. VST3 compatibility remains experimental. CI now builds an actual reference VST3 gain effect and checks scanning, gain, THD and latency.
- Native CLAP probe using official CLAP SDK 1.2.5, with descriptor scanning, lifecycle management, offline render negotiation and a reference CLAP effect in CI.
- Tests for DSP accuracy, block-size independence and reference probe output.
- GitHub Actions builds Windows and Linux binaries and runs tests.

## Build locally (optional)
```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
```
CLAP is enabled by default; use `-DOPA_WITH_CLAP=OFF` for a dependency-free core build. Set `-DOPA_WITH_VST3=ON` when configuring to fetch JUCE and enable VST3. This needs internet at build time and JUCE system dependencies, not at measurement time. See https://github.com/juce-framework/JUCE/tree/8.0.8.

## Probe
```
opa_probe --reference
opa_probe --scan /path/to/effect.vst3
opa_probe --vst3 /path/to/effect.vst3 0
```
On Windows use opa_probe.exe. VST3 commands require the JUCE-enabled build. Quote paths containing spaces. The probe measures the left output from a mono tone duplicated across main input channels. It tries stereo then mono; sidechains, instruments, plugin editors and parameter control are not supported. The VST3 adapter currently processes float32, with float64 measurement math. The 1 kHz tone request is adjusted to an exact FFT bin; the probe reports the actual frequency. One second of settling plus reported latency is discarded. Slow dynamics or modulation may require a future measurement mode. THD excludes noise and is not THD+N.

## Linear response
```
opa_probe --linear-reference 48000 512 65536 -18
opa_probe --linear-vst3 /path/to/effect.vst3 0 48000 512 65536 -18
opa_clap_probe --linear-clap /path/to/effect.clap 0 48000 512 65536 -18
```
Optional measurement arguments are sample rate, block size, FFT length and peak dBFS. Both tone and linear modes use these. The linear measurement sends positive and negative single-sample impulses after identical silence warmups, subtracts responses and divides by twice the input amplitude, then FFTs the captured impulse response. This measures deterministic linear time-invariant effects accurately when the capture covers their response. Nonlinear, time-varying, noisy or long-tail effects may give level-dependent or incomplete results. Raw phase includes plugin latency, and phase at very low magnitude is unreliable; unwrapping can be ambiguous for long delays. The plot shows a logarithmic subset of actual FFT bins, up to 20 kHz or Nyquist. The resolution is sample rate divided by FFT size. Tests include an analytical one-pole filter, delay and gain, plus both actual reference plugin formats.

## Native CLAP probe
```
opa_clap_probe --scan /path/to/effect.clap
opa_clap_probe --clap /path/to/effect.clap 0
```
The native host supports an explicit CLAP file, one matching mono/stereo audio port pair, float32 audio and double-precision analysis. The reference CLAP plugin checks symbolic audio/main thread identity and known gain, distortion and latency. The probe services requested main-thread callbacks between processing blocks, rejects restart requests and hard realtime requirements, and has no GUI, state persistence, transport, parameter events, sidechains, timer services or general host extension support yet. Real third-party CLAP compatibility remains experimental. The separate supervisor can launch opa_clap_probe in the same way as opa_probe.

## Discovery and supervised probing
```
opa_discover
opa_discover /custom/plugin/folder
opa_supervise 30000 /absolute/path/to/opa_probe --vst3 /path/to/effect.vst3 0
```
Discovery lists VST3 and CLAP file and bundle candidates without loading them, using common Windows or Linux roots or explicit paths. It does not validate binaries or maintain a database. Supervisor runs one child directly without a shell and returns its exit status (124 timeout, 125 launch/wait error, 126 abnormal termination). It terminates a hung direct child; descendant cleanup, structured IPC, automatic restart, GUI integration and security sandboxing are future work. Output is inherited from the child; use trusted plugin binaries only. On Windows use the .exe suffix and quote paths containing spaces.


## Downloads and desktop use
Visit Actions > Build and test > successful run > Artifacts. Download the artifact matching your OS and ending in `vst3-ON` for the desktop and both plugin formats. Extract the entire archive and run `bin/OpenPluginAnalyzer.exe` (Windows) or `bin/OpenPluginAnalyzer` (Linux). Keep the probe, discovery and supervisor executables beside the desktop. Linux needs compatible system GUI libraries and an X11/XWayland display. These are portable development builds, not installers; Windows Server build success does not establish Windows 10 desktop compatibility.

Use Reference test to check the measurement path, or Discover / Add plugin, select a candidate, Inspect types, then Measure. Choose Linear response or Tone / THD and select sample rate, block size, FFT and peak level. In linear mode, select magnitude or wrapped/unwrapped phase, move over the graph for a cursor readout, toggle the fixed zoom range, or hold one comparison trace (orange) while measuring the next (green). Held traces are not saved or automatically labeled; compare settings carefully. There are no plugin editors, arbitrary pan/zoom, persistent database, or CSV export yet. The worker uses a 30-second direct-child timeout; closing the application during a measurement may wait for the worker. Descendant process cleanup is not guaranteed. Only load trusted plugins.

## Roadmap
1. Verify linear response and desktop CI, broaden third-party compatibility and improve worker IPC.
2. Add harmonic spectrum and oscilloscope views.
3. Plugin parameters, editor windows and more graph interactions.
4. Dynamics, aliasing, export and packaging.

AU requires macOS; a future macOS host or remote macOS worker is needed.

## License
AGPL-3.0-only. See LICENSE. CLAP SDK is MIT-licensed; see CLAP-LICENSE.txt. JUCE uses its own license; see JUCE-LICENSE.md in JUCE-enabled build artifacts. 
