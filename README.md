# OpenPluginAnalyzer (working name)

Free, open-source audio plugin measurement workstation for Windows 10+ and Linux, targeting C++20 and JUCE. This is a pre-alpha DSP and CI foundation (0.0.1), not the desktop plugin host yet.

## What exists
- Dependency-free radix-2 FFT in double precision, coherent sine generation, calibrated peak amplitude and band-limited harmonic THD.
- Command-line demonstration using a built-in soft clipper. No VST3, CLAP, AU, GUI, crash isolation or external plugin loading is implemented yet.
- Accuracy tests against analytic sine, cubic and impulse results, DC/Nyquist normalization and invalid FFT length.
- CI workflow builds on Ubuntu 22.04 and Windows Server 2022 and uploads staged command-line programs after tests pass. Windows 10 and Linux desktop compatibility remain to be verified.

## Build locally (optional)
```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
```
Run `dist/bin/opa` on Linux or `dist/bin/opa.exe` on Windows. In GitHub, visit Actions > Build and test > successful run > Artifacts to obtain the build output. This workflow does not automatically publish GitHub Releases.

## Roadmap
1. Introduce plugin worker IPC and crash-aware lifecycle with a reference test plugin.
2. Integrate pinned JUCE dependency and VST3 hosting, then native CLAP adapter; implement scanning and editor windows.
3. Add offline linear/phase response, harmonic and oscilloscope views; account for plugin latency, settling, block size and level.
4. Add dynamics, aliasing and export; validate with real plugins and package desktop builds.

AU requires macOS; a future macOS host or remote macOS worker is needed. Native Windows and Linux plugin binaries must match the target OS and architecture.

## License
AGPL-3.0-only. See LICENSE. Third-party dependencies will have their own notices.
