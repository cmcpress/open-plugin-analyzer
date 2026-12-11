# OpenPluginAnalyzer (working name)

Free, open-source audio plugin measurement workstation for Windows 10+ and Linux, written in C++20. This is a pre-alpha desktop and command-line project (0.1.3). The desktop is built when VST3 is enabled.

## What exists
- Alpha candidate: optional idle native meter signal, mouse-wheel logarithmic zoom and drag pan, up to five held response traces with measurement labels, and release packaging.
- Dedicated coherent-tone foldback candidate measurement, with predicted above-Nyquist harmonic orders 2–20 and collision exclusion.
- Explicit versioned preset save/load files for matching VST3/CLAP plugin paths and types, retained across application restarts.
- Experimental full opaque CLAP state capture and reload across editor/measurement workers, and CSV export of the latest successful measurement with settings and units.
- Experimental persistent native editor sessions for VST3 and CLAP on Windows and X11/XWayland, with repeat measurements on the same instance and optional periodic graph refresh.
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
The native host supports an explicit CLAP file, one matching mono/stereo audio port pair, float32 audio and double-precision analysis. The reference CLAP plugin checks symbolic audio/main thread identity and known gain, distortion and latency. The probe services requested main-thread callbacks between processing blocks, rejects restart requests and hard realtime requirements, and supports inactive parameter value flushes and experimental native GUI in desktop builds, and supports opaque state save/restore within the desktop session, but has no preset database, transport, sidechains, timer services or general host extension support yet. Real third-party CLAP compatibility remains experimental. The separate supervisor can launch opa_clap_probe in the same way as opa_probe.

## Discovery and supervised probing
```
opa_discover
opa_discover /custom/plugin/folder
opa_supervise 30000 /absolute/path/to/opa_probe --vst3 /path/to/effect.vst3 0
```
Discovery lists VST3 and CLAP file and bundle candidates without loading them, using common Windows or Linux roots or explicit paths. It does not validate binaries or maintain a database. Supervisor runs one child directly without a shell and returns its exit status (124 timeout, 125 launch/wait error, 126 abnormal termination). It terminates a hung direct child; descendant cleanup, structured IPC, automatic restart, GUI integration and security sandboxing are future work. Output is inherited from the child; use trusted plugin binaries only. On Windows use the .exe suffix and quote paths containing spaces.


## Plugin editing (experimental)
Click a plugin in the library or choose **Open plugin UI** to open its original interface in a separate supervised worker. VST3 uses JUCE native editor hosting, with a generic editor fallback. CLAP uses the official GUI extension: embedded Win32 or X11 child window inside a floating host window, or a plugin-owned floating window if that is the only supported mode. The same plugin instance stays loaded until the editor closes. Click Measure while the window is open, or enable Auto refresh for periodic linear or harmonic analysis (one request at a time, at least 1.5 seconds between starts). Dynamics and distortion sweeps are manual only. The worker processes requests on its GUI thread; long offline measurements may temporarily freeze the plugin window, but not the main application. Enable Drive meters while the editor is open to feed a silent-to-the-user 1 kHz, -18 dBFS sine through the plugin between measurements. The signal uses the last measurement sample rate/block size (default 48 kHz/512), and bounded timer-driven processing, not a real-time audio thread. No audio hardware or playback is involved. The signal pauses during offline measurements; some native meters may still not animate. The current supervisor imposes a ten-minute total session limit, not a separate per-request watchdog. Close editor to finish the session. VST3 and CLAP opaque state (when the plugin implements its state extension) are saved on normal editor close and reloaded for subsequent measurements in this desktop session. Generic CLAP parameter overrides are applied after loading state and cleared when a successful editor state capture supersedes them. Use CLAP params as a numeric fallback for plugins without a compatible native editor; these overrides persist during the desktop session. Native Wayland embedding, POSIX file-descriptor event services, real-time audio/meter driving and arbitrary editor resizing remain outstanding. Some plugins may require missing host extensions. Only trusted plugins should be loaded.
The local mailbox uses separate request and response files, atomic publication, one in-flight command and an explicit close marker. This is process isolation, not a security sandbox. The session folder is temporary. Reset settings discards saved VST3 state and generic CLAP overrides. CI tests repeated measurements through the same reference processor and actual VST3/CLAP editor workers; the CLAP fixture creates a real native child window.

## Aliasing analysis
Select Aliasing and choose a high test tone (default 10 kHz), sample rate and input level. The coherent capture uses the same FFT as harmonic analysis. For each harmonic order 2–20 whose unfolded frequency is above Nyquist, the host predicts its folded FFT bin and reads its actual measured magnitude. Orders whose bins collide with any other modeled order, DC or Nyquist are excluded and counted as ambiguous. The plot displays candidate levels relative to the fundamental in dBc and annotates folded frequencies in kHz; the summary is the root sum square of unique candidate magnitudes relative to the fundamental. For example, at 48 kHz a 10 kHz tone has its third harmonic near 30 kHz folded near 18 kHz. This is a finite single-tone model, not definitive separation of aliasing from noise or unrelated spurs; orders above 20, intermodulation, time variation and collisions outside the model can affect the result. A zero candidate result does not prove absence of aliasing. CSV exports original/folded frequencies and candidate levels. The reference test checks a cubic processor (third harmonic ratio 1/3), a linear gain and ambiguous frequencies.

## Saved presets
Close the plugin editor normally to capture state, then click Save preset. Select the same plugin and type on a later launch and choose Load preset. The versioned .opa-preset JSON file holds the plugin path, type name/index, opaque state encoded with JUCE MemoryBlock encoding, and CLAP overrides if applicable. Matching is intentionally strict: moving or replacing a plugin may require saving a new preset. The worker validates state on load; an updated plugin may reject old state. Use only trusted preset files; these contain plugin-specific data and may reference local paths internally. The current implementation does not provide a searchable library, plugin-version migration or save while an editor is still open.

## Measurement CSV export
Click Export CSV and choose the data series (or Test settings and summary). Each export has exactly one header row and consistently ordered columns; numbers are numeric with decimal points. Hammerstein pivots all seven orders onto a single frequency grid, with seven magnitude and seven phase columns. Missing values are blank, not zero. Spectrum, harmonics, waveform, dynamics curve/envelope, alias candidates, performance and linear response have separate rectangular tables. Test settings and summary are a separate two-column table. Files are UTF-8 with BOM, comma-delimited, with CRLF line endings. In LibreOffice Calc, select UTF-8, comma, and English (USA) language if required for decimal points. All rows preserve the worker's original numerical text; display-resolution export still does not include raw FFT samples. Chain comparison export currently includes only the current chain.
