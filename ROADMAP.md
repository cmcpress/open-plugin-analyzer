# OpenPluginAnalyzer roadmap

**Feature requests:** [Living feature request log](FEATURE_REQUESTS.md) — accepted requests and proposed improvements, separate from implementation history.

Goal: open-source plugin and hardware analysis, behavioural capture and validation of independently developed replicas. Measurements must be mathematically validated and reproducible. Replica development, DSP code generation, neural training and VST creation are outside OPA's scope.

## Authoritative objectives (owner, 2026-12-16)

1. Full PluginDoctor functional analysis parity, with OPA's own interface and implementation.
2. Capture plugin effect behaviour for independent recreation.
3. Capture hardware effect behaviour for recreation in software.
4. Analyse plugins, including DSP implementation diagnostics when useful.
5. Automate effect characterisation through Deep Capture.
6. Verify behaviour through null tests and complementary measurements.

Standalone diagnostic analysis is not restricted to replication essentials. Deep Capture runs selectable, processor-relevant tests, consolidating redundant acquisitions without dropping distinct behavioural information. The effect, not the proprietary implementation, is the target; OPA is not a model-training or plugin-generation tool. Prioritise accuracy and offline performance, then coverage/presets, hardware and verification; defer further inspector expansion until these priorities are addressed.

### Current consolidation work
- v0.1.69: shared coherent acquisition for matching harmonic and alias reports; no standalone test removed; leaner built-in Dynamics, Saturation and Hybrid checklists. Next: benchmark real commercial-plugin timings, audit identical grid-cell acquisitions across sweep/map engines (different preparation/reset policies must be respected), then improve level-dependent and dynamic coverage. Preserve exhaustive opt-in diagnostics and user presets.
- v0.1.70: share exact fixed mono sweep/map FFT-bin observations at a matching map-row level, retain each original report and independent repeat opt-out. No interpolation; -18 dBFS default does not match standard map levels. Next audit IMD point overlap and actual commercial capture timing.
- v0.1.71: share exact IMD observations across the five reports with first-valid spectrum, skip reason and per-point provenance preserved. Independent pair-map information remains distinct. Next commercial timing evidence and scalar harmonic/level-sweep audit.
- v0.1.72: level sweep computes scalar metrics without unused spectrum/waveform; shares exact matching drive with harmonic/alias observations; separate prepare/reset timing and call counts. Next obtain representative commercial timing before more aggressive render/lifecycle changes.
- v0.1.73: unify the software Deep Capture configuration and measurement selector. Drum Toaster v0.1.72 commercial evidence (5 settings, 50 completed analyses): 275 resets / 1956.17 s out of 2288.88 s individually timed tasks; prepare effectively zero. Next isolate VST3 reset/flush lifecycle overhead, with strict state/measurement equivalence before changing reset semantics.
- v0.1.74: VST3-specific split reset timings, opt-in qualified lightweight stop/start with fallback, strict mode unchanged. Next compare identical Drum Toaster settings, full/light reset breakdown and raw/analysis outputs; reject optimisation for any mismatch or state instability. No unconditional reset removal.
- v0.1.75: fix Deep Capture clipping via dedicated work-area-bounded resizable dialog with scroll fallback; commercial Drum Toaster one-setting fast reset 5.82x faster with all raw WAVs and analysis files byte-identical. Retain default strict mode until more plugin evidence.
- v0.1.76: repair Windows SDK macro collision in compact-dialog smoke test; preserve v0.1.75 sizing fix and reset evidence.
- Audit actual PluginDoctor parity and hardware/verification coverage separately. No claim that parity or all effect recreation is complete.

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

## Replica validation workflow (part of Deep Capture)
Reuse the existing measurement tools for original-versus-replica comparisons. Add direct hardware-to-plugin comparison, repeatable identical stimuli, held-out captures and machine-readable discrepancy reports. Review the usefulness of Validation Lab after development; retain it as an internal measurement-regression tool.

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

- 0.1.49: hardware-specific broadband Hammerstein kernel identification, independent holdout and full complex kernel export (CI and physical verification pending). Completes the planned Phase 2 measurement implementation; next Deep Capture, including replica validation workflow using existing measurements.

- 0.1.50: Deep Capture initial plugin dataset schema 1; raw float WAV pairs, two training and one held-out signal, saved state/parameter snapshots and explicit single-control sweeps (CI pending). Next configurable stimulus/level plans, multi-control sweeps, existing analysis-suite capture, hardware manual settings and replica comparison.

- 0.1.51: bounded two-control Cartesian sweeps, selectable training stimuli/duration, multiple drive levels and dataset schema 2 plan/readback metadata. Independent seeded pink validation, 32 combinations/192 pairs/2 GiB audio caps. CI pending; next analysis-suite export and hardware manual settings.

- 0.1.52: optional core/comprehensive analysis suite per captured setting and level; schema 3 analysis index, original measurement records, CSVs, full STFT and IR path WAV exports. Explicit unavailable statuses and bounded preset resolution, time and disk budget. CI pending. Next manual hardware control capture and integrated replica validation.

- 0.1.53: manual hardware setting datasets (schema 4), fixed training/validation stimuli, optional core hardware measurement export, calibration/route metadata, and direct captured-original versus VST3/CLAP replay with raw/aligned discrepancy reports. Initial Phase 3 workflows implemented; verification outstanding. Hardware comprehensive/configurable plans and batch replica comparison remain optional follow-ups, not replica development. Review Validation Lab after testing.
- v0.1.77: transient-history behavioural probe with raw audio and cycle-resolved gain. Next: automated sample-rate/oversampling capture matrix and rate-aware nonlinear bandwidth; qualify on real effects.
- v0.1.78: selectable actual sample-rate/oversampling-value matrix; extended bandwidth/FFT foldback candidates, reference-condition supplement, root progress/checkpoint resume and Drum Toaster 2 presets. Next: qualify on real hybrid effects and address any remaining behavioural coverage gaps.
- v0.1.79: full-setup vs test-only capture presets, fixed visible preflight error, eliminate redundant final full reset in successful opt-in qualification; commercial performance comparison pending.
