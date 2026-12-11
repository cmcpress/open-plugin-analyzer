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
Choose **Export CSV** after a successful measurement. The export captures the last successful response and its settings at request time, including plugin path/type, analysis mode, sample rate, block and FFT sizes, requested level and tone, and timestamp. Rows use a common nine-column series/name/value schema; filter the series column for magnitude/phase (point), spectrum, harmonic, wave, sweep, curve or envelope. Summary rows contain numeric measurement metrics. Values use the named units and negative numeric values remain numeric. Export includes the display-resolution measurement points returned by workers, not the entire raw FFT or audio capture. The held comparison trace is not exported yet. Metadata records requested settings; actual frequency/latency are supplied in summary rows when available. Session state files are temporary and removed on normal desktop exit; explicit saved preset files remain.

## Release packaging (experimental)
Desktop CI builds portable Windows ZIP, unsigned NSIS installer, Linux tar.gz and AppImage packages from the same tested installation layout. The worker executables stay beside OpenPluginAnalyzer. Windows packages include available MSVC redistributable runtime files; Windows 10 desktop compatibility and signing have not yet been verified. The installer and ZIP are smoke-tested after packaging. Linux AppImage is a relocatable wrapper for the installed binaries, not a fully dependency-bundled image: use a compatible x86-64 Linux distribution with X11/XWayland, ALSA, fontconfig, freetype, and OpenGL/X11 libraries. The Linux tarball and AppImage are smoke-tested under a virtual X11 desktop. AppImage build tools and runtime are version-pinned with published SHA256 checksums. If FUSE is unavailable, run the AppImage with APPIMAGE_EXTRACT_AND_RUN=1. 
Package artifacts appear as opa-packages-windows-2022 and opa-packages-ubuntu-22.04 on successful desktop jobs. SHA256SUMS.txt accompanies each. A maintainer can run Prepare tested draft release on main with the ID of a fully successful main-branch Build and test run. It verifies the exact tested commit and package checksums, creates a draft prerelease, and never overwrites an existing release. Publishing remains a separate review step.

## Diagnostic logs
The Logs button opens the current local session log in the file manager. Logs are written as operations happen (not only at exit), under the OS user application-data directory in OpenPluginAnalyzer/logs. On Windows this normally resolves to %APPDATA%\OpenPluginAnalyzer\logs. Each launch records its version, OS, CPU, timestamps, plugin paths/type, worker arguments and timeout, editor readiness/closure, measurement requests/settings, exit codes, summary output and error text. Failed output is bounded to 65,536 characters per entry; large successful numerical series are omitted. A session log rotates at approximately 4 MiB, with a previous file; older logs are pruned at startup. No automatic upload, preset contents or audio recording is included. Logs may contain usernames, local paths or plugin-generated text; review them before sharing. If a worker crashes before reporting an error, the last request and exit status are still useful, but no native stack trace is captured. If a session is still open when a test fails, the failure is logged from its response immediately. 

## Hammerstein model (experimental)
Select Hammerstein, choose sample rate and peak level, then Measure. The model identifies scaled generalized Hammerstein branches 1-7 using eight signed impulse amplitudes (normalized -1, -0.75, -0.5, -0.25, +0.25, +0.5, +0.75, +1), fits polynomial impulse kernels with a degree-7 Vandermonde inversion, then transforms each kernel into frequency-domain magnitude and phase. A separate +0.625 impulse provides a hold-out relative RMS residual. Each branch magnitude is relative to the chosen input peak, and therefore depends on test level. This is NOT PluginDoctor's swept-sine implementation, nor a direct harmonic spectrum. It assumes a parallel static-polynomial/linear-filter model; dynamics, time variation, noise, arbitrary nonlinear memory and impulse responses longer than capture can invalidate or destabilize the fit. A small hold-out residual does not establish general model validity. The FFT range is 1024-262144, and raw phase includes latency. CSV includes scaled kernels and phase. The analytical fixture checks known linear, quadratic and cubic coefficients.

## Performance
Select Performance and click Measure. The offline benchmark times only the processor adapter's process calls, after at least one second of warmup, using a continuous 1 kHz sine. It reports mean, 95th percentile and maximum block wall-clock duration, prepare time, mean fraction of the block deadline, and throughput relative to real time. It is not OS CPU usage or a real-time scheduling guarantee; host adapter overhead, background activity and clock resolution affect results. Compare like-for-like settings. The plot and CSV include individual measured block times.

## Dual chains (experimental)
Open Chains in the library sidebar. Select a plugin normally, adjust its native UI, and close the editor to capture its state. Select Chain A or B and click Add selected. Each chain supports up to six stages; select a stage to bypass/enable or remove it. Each stage stores a snapshot of the available saved state, otherwise defaults. Generic CLAP overrides must first be captured in opaque state. Measure chains runs independent serial linear response measurements, with A as a held trace and B as the current trace (or the only populated chain). This replaces previously held comparison traces; CSV exports the current chain, not both. The chains use the same measurement settings. Each chain must contain a single format (VST3 or CLAP), although A and B may use different formats. Serial processing uses the current mono measurement adapter, which duplicates input and selects output channel zero at each stage; it does not preserve stereo crossfeed. Chain measurement is offline, not concurrent live editing; stage state snapshots do not update when editing the original plugin later. Chain lists are session-only. Mixed-format stages, drag reorder, per-stage editor controls and stereo-specific routing remain planned.

## Downloads and desktop use
The application opens maximized, with the native title bar and taskbar retained. Empty measurements show a single Unicode em dash created explicitly, and library/status punctuation uses ASCII to avoid Windows code-page corruption. Frequency values are rounded for display and trailing decimal zeros are suppressed; CSV data retains its measurement precision.

Visit Actions > Build and test > successful run > Artifacts. Download the artifact matching your OS and ending in `vst3-ON` for the desktop and both plugin formats. Extract the entire archive and run `bin/OpenPluginAnalyzer.exe` (Windows) or `bin/OpenPluginAnalyzer` (Linux). Keep the probe, discovery and supervisor executables beside the desktop. Linux needs compatible system GUI libraries and an X11/XWayland display. Separate package artifacts include installer and AppImage if CI passes; Windows Server build success does not establish Windows 10 desktop compatibility.

Click Discover to list installed plugins, or Add plugin to browse. Click a plugin in the searchable library to resolve its types automatically and open its native interface. For bundles containing multiple types, choose a type or use Open plugin UI. A measurement starts when the editor is ready and Linear/Harmonic auto refresh is enabled by default; close the editor or select another plugin to switch. If opening the editor fails, the host attempts one offline measurement and displays the failure. Settings reveals the internal self-test, rescan, detailed log, CLAP numeric controls and technical settings. The self-test is clearly labeled as an internal reference, not a plugin measurement. Choose Linear, Harmonic, Scope, Dynamics, Aliasing or Distortion sweep tabs. Sample rate and peak level are readily accessible; block size and FFT size are in Settings. In harmonic mode, switch among spectrum, harmonic bars, oscilloscope and transfer XY. Sweeps ignore the single-level selection and use the fixed -60 to 0 dBFS sequence. In linear mode, select magnitude or wrapped/unwrapped phase, move over the graph for a cursor readout, scroll to zoom, drag to pan, double-click to reset, or hold up to five comparison traces while measuring the next (green). Held traces carry measurement type/sample rate/level labels; they are not saved or exported yet. Compare settings carefully. Native VST3 and CLAP editor sessions are experimental; a searchable preset database and stereo/channel-specific measurements remain outstanding. The worker uses a 30-second direct-child timeout (120 seconds for sweeps, 300 seconds for dynamics); closing the application during a measurement may wait for the worker. Descendant process cleanup is not guaranteed. Only load trusted plugins.

## Roadmap
1. Verify harmonic, linear and desktop CI and broaden third-party compatibility.
2. Verify alias candidate analysis and preset UI, add automatic threshold/ratio/knee fitting.
3. Verify session editing/state round trips, verify persistent native editors, verify full CLAP state, improve IPC and graph interactions.
4. Verify consolidated alpha packaging and test real third-party plugins and operating systems; improve native GUI responsiveness and real-time meter processing.

AU requires macOS; a future macOS host or remote macOS worker is needed.

## License
AGPL-3.0-only. See LICENSE. CLAP SDK is MIT-licensed; see CLAP-LICENSE.txt. JUCE uses its own license; see JUCE-LICENSE.md in JUCE-enabled build artifacts. 
