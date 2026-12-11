# OpenPluginAnalyzer (working name)

Free, open-source audio plugin measurement workstation for Windows 10+ and Linux, written in C++20. This is a pre-alpha desktop and command-line project (0.0.9). The desktop is built when VST3 is enabled.

## What exists
- Experimental isolated native VST3 editor (generic JUCE fallback), session state capture/restore, and generic CLAP parameter discovery/editing in native numeric units.
- Dynamics: 31-point static input/output curve, low/high/low stepped sine envelope, gain-versus-time plot and observed attack/release timing estimates.
- Harmonic spectrum, individual harmonic levels, THD and THD+N, input/output waveform, transfer XY, selectable tone frequency and 13-point distortion versus input-level sweep.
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
On Windows use opa_probe.exe. VST3 commands require the JUCE-enabled build. Quote paths containing spaces. The probe measures the left output from a mono tone duplicated across main input channels. It tries stereo then mono; sidechains and instruments are not supported; VST3 editors and session state are experimental. The VST3 adapter currently processes float32, with float64 measurement math. The requested tone frequency (1 kHz by default) is adjusted to an exact FFT bin; the probe reports the actual frequency. One second of settling plus reported latency is discarded. Slow dynamics or modulation may require a future measurement mode. THD and THD+N are reported separately.

## Harmonics, waveform and distortion sweep
```
opa_probe --vst3 /path/to/effect.vst3 0 48000 512 65536 -18 1000
opa_clap_probe --clap /path/to/effect.clap 0 48000 512 65536 -18 1000
opa_probe --reference 48000 512 65536 -18 1000 sweep
```
The optional fifth setting is requested tone frequency in Hz; append sweep to measure 13 independent input levels from -60 to 0 dBFS in 5 dB steps. A coherent tone is captured after at least one second of settling and reported latency. THD uses all integer harmonics strictly below Nyquist relative to fundamental RMS; at high tone frequencies there may be no observable harmonics. THD+N uses all non-DC, non-fundamental bins through Nyquist, relative to fundamental RMS, without weighting or bandwidth restriction. The residual excludes harmonic bins and includes noise, non-harmonic distortion, modulation and possible aliasing. It is not an isolated aliasing measurement. Spectrum values are peak dBFS per FFT bin; the plotted spectrum uses peak-preserving bin grouping, not a noise density. The harmonic plot is dBc relative to the fundamental and displays up to ten harmonics. The waveform shows up to two periods of captured samples, aligned using reported latency; the transfer XY view shows those same input/output pairs and may form a loop for processors with memory or phase shift. Sweeps reset and prepare the same instance at each level; slowly varying effects may need longer settling. These offline measurements are not a real-time audio monitor.

## Dynamics analysis
```
opa_probe --vst3 /path/to/effect.vst3 0 48000 512 16384 -18 1000 dynamics -36 -6 1 1 2
opa_clap_probe --clap /path/to/effect.clap 0 48000 512 16384 -18 1000 dynamics -36 -6 1 1 2
```
The final five optional arguments are low/high peak dBFS, settling duration, high hold duration and release observation duration (seconds). Defaults are -36/-6 dBFS and 1/1/2 seconds. The dynamics tone uses an integer sample period (reported actual frequency), between 20 Hz and sample rate/8. The static curve resets the same instance at each level from -60 to 0 dBFS in 2 dB steps; after settling, the measured fundamental level is averaged in dB over at least 100 ms. The time response uses a continuous sine, changing amplitude at whole-cycle boundaries. Quadrature demodulation estimates the fundamental per cycle, aligned using reported plugin latency. Gain is output fundamental dBFS minus input dBFS; it includes makeup gain, not necessarily the internal gain reduction meter. Attack/release are first observed 63.2% crossings of the respective dB gain change using the measured final plateaus; -1 or N/A means less than 0.5 dB change or no crossing. These are method-dependent estimates, not guaranteed to equal compressor knob settings. Slow, program-dependent, multistage or modulated dynamics may need longer observation. GUI lets you select high level and 1/2/5-second hold (settling equals hold and release observation is twice hold); low level is fixed at -36 dBFS. FFT size and single-tone level do not affect dynamics mode. Select a 1 kHz tone for about 1 ms cycle resolution. Static knee, threshold and ratio can be inspected visually; automatic parameter fitting and dedicated aliasing identification are not implemented.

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
The native host supports an explicit CLAP file, one matching mono/stereo audio port pair, float32 audio and double-precision analysis. The reference CLAP plugin checks symbolic audio/main thread identity and known gain, distortion and latency. The probe services requested main-thread callbacks between processing blocks, rejects restart requests and hard realtime requirements, and supports inactive parameter value flushes, but has no native CLAP GUI, full CLAP state persistence, transport, sidechains, timer services or general host extension support yet. Real third-party CLAP compatibility remains experimental. The separate supervisor can launch opa_clap_probe in the same way as opa_probe.

## Discovery and supervised probing
```
opa_discover
opa_discover /custom/plugin/folder
opa_supervise 30000 /absolute/path/to/opa_probe --vst3 /path/to/effect.vst3 0
```
Discovery lists VST3 and CLAP file and bundle candidates without loading them, using common Windows or Linux roots or explicit paths. It does not validate binaries or maintain a database. Supervisor runs one child directly without a shell and returns its exit status (124 timeout, 125 launch/wait error, 126 abnormal termination). It terminates a hung direct child; descendant cleanup, structured IPC, automatic restart, GUI integration and security sandboxing are future work. Output is inherited from the child; use trusted plugin binaries only. On Windows use the .exe suffix and quote paths containing spaces.


## Plugin editing (experimental)
After inspecting a plugin type, choose **Edit plugin**. For VST3, a separate worker opens the native plugin editor when available, otherwise a JUCE generic editor. Close the editor to capture plugin state; the next measurement loads it into a new worker. No continuous audio is played while editing, and live meters may not move. The editor has a ten-minute timeout. CLAP currently uses a generic parameter dropdown and native numeric value field; select a parameter, enter a value within the displayed range, and Apply value. Changes are checked in an inactive worker and replayed by ID on the next measurement. Some plugins require restart, dependent changes, or extensions not implemented by this host. Native CLAP GUI embedding and full opaque state persistence remain future work.
State and overrides are keyed by plugin path and type index for the current desktop session. Reset settings discards the stored state or overrides; closing the desktop removes its temporary state directory. This is not a durable preset manager. If a plugin binary changes during the session, reset its settings before measuring. Keep the plugin editor closed while measuring; measurements do not update live while editing.
```
opa_probe --edit-vst3 /path/to/effect.vst3 0 /path/to/session.state
opa_probe --vst3 /path/to/effect.vst3 0 --state /path/to/session.state
opa_clap_probe --params /path/to/effect.clap 0
opa_clap_probe --clap /path/to/effect.clap 0 --param 7 0.25
```
CLAP IDs and values are plugin-specific. Only load trusted plugins; process supervision is not a sandbox.

## Downloads and desktop use
Visit Actions > Build and test > successful run > Artifacts. Download the artifact matching your OS and ending in `vst3-ON` for the desktop and both plugin formats. Extract the entire archive and run `bin/OpenPluginAnalyzer.exe` (Windows) or `bin/OpenPluginAnalyzer` (Linux). Keep the probe, discovery and supervisor executables beside the desktop. Linux needs compatible system GUI libraries and an X11/XWayland display. These are portable development builds, not installers; Windows Server build success does not establish Windows 10 desktop compatibility.

Use Reference test to check the measurement path, or Discover / Add plugin, select a candidate, Inspect types, then Measure. Choose Linear response, Harmonic analysis, Distortion sweep or Dynamics and select sample rate, block size, FFT, peak level and tone frequency. In harmonic mode, switch among spectrum, harmonic bars, oscilloscope and transfer XY. Sweeps ignore the single-level selection and use the fixed -60 to 0 dBFS sequence. In linear mode, select magnitude or wrapped/unwrapped phase, move over the graph for a cursor readout, toggle the fixed zoom range, or hold one comparison trace (orange) while measuring the next (green). Held traces are not saved or automatically labeled; compare settings carefully. Native VST3 editor windows and generic CLAP parameter editing are experimental; arbitrary pan/zoom, native CLAP editors, persistent database and CSV export remain outstanding. The worker uses a 30-second direct-child timeout (120 seconds for sweeps, 300 seconds for dynamics); closing the application during a measurement may wait for the worker. Descendant process cleanup is not guaranteed. Only load trusted plugins.

## Roadmap
1. Verify harmonic, linear and desktop CI and broaden third-party compatibility.
2. Validate dynamics across both native plugin formats; dedicated aliasing characterization and automatic threshold/ratio/knee fitting.
3. Verify session editing/state round trips, implement native CLAP editors and full state, improve IPC and graph interactions.
4. Export and packaging.

AU requires macOS; a future macOS host or remote macOS worker is needed.

## License
AGPL-3.0-only. See LICENSE. CLAP SDK is MIT-licensed; see CLAP-LICENSE.txt. JUCE uses its own license; see JUCE-LICENSE.md in JUCE-enabled build artifacts. 
