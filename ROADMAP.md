# OpenPluginAnalyzer roadmap

Goal: open-source plugin and hardware analysis, behavioural capture and independent DSP replication. Measurements must be mathematically validated and reproducible.

## Phase 1 — Measurement confidence
- [x] Auto refresh opt-in (0.1.26).
- [x] Mathematical Validation Lab (0.1.27, PR #33).
- [ ] True stereo: 0.1.28 starts with native two-channel transfer matrix, L/R and derived M/S response and complex CSV. Remaining: stereo null, independent simultaneous stimuli, correlation/width and stereo chains.
- [ ] Live editable plugin chains, reorder, bypass, without closing editors.

## Phase 2 — Deeper behavioural analysis
- Frequency × frequency IMD; existing frequency/level maps are distinct.
- THD frequency × level and individual harmonic maps.
- Noise, hysteresis, reverb, advanced dynamics.
- Hardware calibration (interface compensation, absolute level, alignment).

## Phase 3 — Deep Capture
Select plugin or hardware, sweep controls and excitation ranges, collect frequency/phase, nonlinear response, dynamics/memory, stereo, raw input/output and reproducibility metadata. Export structured, versioned datasets. Hardware controls can be manually stepped. Validate replicas using held-out stimuli and null/error metrics.

## Phase 4 — Replica development
EQ/filter fitting, saturation/waveshaper fitting, compressor identification, Neural Amp Modeler integration, independent DSP code generation and iterative fitting. Distinguish linear transfer measurement from nonlinear/time-varying identification.

## Plugindoctor parity additions
- 0.1.31: 1D harmonic frequency sweep (CI pending).
- Next: 2D measured chirp/STFT spectrogram, configurable frequency/time resolution and full data export. Keep existing IMD maps and level sweeps.

- 0.1.32: measured 2D harmonic/aliasing spectrogram with native FFT grid CSV/PNG (CI pending); next frequency × level THD and harmonic maps.

- 0.1.33: frequency × input-level THD/THD+N/gain and harmonic maps (CI pending). Next: frequency × frequency IMD (additional mode, retain existing IMD maps), advanced dynamics/noise/hysteresis/reverb.

- 0.1.34: independent frequency-pair IMD map (CI pending); next expanded scope/hysteresis and dynamics.

- 0.1.35: expanded scope and waveform/hysteresis visualization (CI pending); next continuous ascending/descending dynamics ramps.

- 0.1.36: continuous dynamics ramps and independently configurable steps (CI pending); next noise/noise-floor analysis.

- 0.1.37: noise PSD and driven nonrepeatable measurements (CI pending); next reverb and decay analysis.

- 0.1.38: reverb impulse, energy decay and RT estimates (CI pending); next live stereo plugin chains, then hardware calibration. Noise display and wow/flutter enhancements deferred.

- 0.1.39: mixed-format stereo-preserving chains, selected-chain analysis and configuration persistence (CI pending); persistent live multistage editing and true stereo null still open; next hardware calibration.

- 0.1.40: stereo null and persistent VST3 chain sessions (CI pending); persistent CLAP multi-editor and live unsaved A/B null deferred; next hardware calibration.

- 0.1.41: live-chain usability and stereo display follow-up; next hardware calibration.

- 0.1.42: expanded hardware calibration and reusable route profiles (CI pending). Full hardware matrix, nonlinear correction and advanced hardware capture deferred. Next Deep Capture.

- 0.1.43: hardware window and ASIO backend follow-up; Deep Capture next.

- 0.1.44: shared hardware target and settings, initial mono common DSP measurements (CI pending). Follow-up: stereo calibration and capture, hardware null, bounded stepped sweep/map scheduling, hardware modelling; then Deep Capture.

- 0.1.45: dedicated IR capture and convolution WAV export, including true stereo plugin/chain capture and mono hardware (CI pending). Full hardware stereo and remaining hardware modes still outstanding.

- 0.1.46: initial stereo hardware backend and true stereo IR, per-route integer delay calibration. Next bounded hardware null and remaining stepped sweeps/maps, then Deep Capture.

- 0.1.47: hardware A/B and repeatability null testing (CI pending). Next bounded hardware sweeps and maps, then Deep Capture; physical tests deferred.

- 0.1.48: hardware stepped sweeps, THD/IMD maps and noise-vs-level. Remaining Hammerstein hardware and Deep Capture.
