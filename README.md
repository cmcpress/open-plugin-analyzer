# OpenPluginAnalyzer (working name)

Free, open-source audio plugin measurement workstation for Windows 10+ and Linux, written in C++20. This is a pre-alpha command-line project (0.0.2), not a desktop application yet.

## What exists
- Double-precision radix-2 FFT, coherent sine generation, calibrated peak amplitude and band-limited harmonic THD.
- Framework-independent processor interface and continuous-tone measurements of gain, harmonic distortion and reported latency, using configurable sample rate, block size and FFT size internally.
- Separate command-line probe process with a built-in reference gain processor. An optional JUCE 8.0.8 adapter scans an explicitly supplied VST3 binary or bundle and attempts to load and process the selected effect offline. VST3 compatibility is experimental until exercised with real plugins.
- Tests for DSP accuracy, block-size independence and reference probe output.
- GitHub Actions builds Windows and Linux binaries and runs tests.

## Build locally (optional)
```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
```
Set `-DOPA_WITH_VST3=ON` when configuring to fetch JUCE and enable VST3. This needs internet at build time and JUCE system dependencies, not at measurement time. See https://github.com/juce-framework/JUCE/tree/8.0.8.

## Probe
```
opa_probe --reference
opa_probe --scan /path/to/effect.vst3
opa_probe --vst3 /path/to/effect.vst3 0
```
On Windows use opa_probe.exe. VST3 commands require the JUCE-enabled build. Quote paths containing spaces. The probe measures the left output from a mono tone duplicated across main input channels. It tries stereo then mono; sidechains, instruments, plugin editors and parameter control are not supported. The VST3 adapter currently processes float32, with float64 measurement math. The fixed 1 kHz request is adjusted to an exact FFT bin; the probe reports the actual frequency. One second of settling plus reported latency is discarded. Slow dynamics or modulation may require a future measurement mode. THD excludes noise and is not THD+N.

The separate probe can be launched as a child process by a future GUI. Supervision, timeout, crash recovery, IPC and sandboxing are not implemented yet. Only load trusted plugin binaries; a separate process is not a security sandbox.

## Downloads
Visit Actions > Build and test > successful run > Artifacts. These are command-line builds, not installers. Windows Server build success does not establish Windows 10 desktop compatibility.

## Roadmap
1. Verify VST3 build and test with a bundled reference VST3; add supervised worker lifecycle and filesystem discovery.
2. Native CLAP adapter; add scanning, parameters and editor windows.
3. Desktop linear/phase response, harmonic and oscilloscope views.
4. Dynamics, aliasing, export and packaging.

AU requires macOS; a future macOS host or remote macOS worker is needed.

## License
AGPL-3.0-only. See LICENSE. JUCE uses its own license; see JUCE-LICENSE.md in JUCE-enabled build artifacts. 
