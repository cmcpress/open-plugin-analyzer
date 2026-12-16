# OPA feature request log

Last updated: 16 December 2026

This is a living backlog for OpenPluginAnalyzer (OPA), separate from ROADMAP.md (development history and direction) and DEVELOPMENT.md (implementation and verification evidence). It tracks requested work, not released features. OPA is a general-purpose measurement, behavioural capture and validation workstation; it does not create or clone commercial plugins.

## Status and priority

- **Accepted:** explicitly requested or approved, not yet implemented.
- **Proposed:** suggested for discussion; no implementation or release commitment.
- **In progress / implemented / verified:** update when work starts, code lands, and acceptance evidence is available, respectively.
- **P1:** improves measurement accuracy, interpretation or reproducibility; **P2:** workflow or coverage improvement; **P3:** longer-term expansion.
- Never delete completed or declined requests; append the decision, version/commit and verification evidence.

## Index

| ID | Feature | Priority | Status |
|---|---|---|---|
| FR-001 | Effective compression ratio versus input level | P1 | Implemented (v0.1.66; local tests passed, commercial verification pending) |
| FR-002 | Configurable and adaptive dynamics observation | P1 | Implemented in software Deep Capture (v0.1.67; static adaptive, fixed step/ramp; verification pending) |
| FR-003 | Deep Capture dataset inspector and comparison | P1 | Accepted |
| FR-004 | Repeatability, uncertainty and measurement validity | P1 | Accepted |
| FR-005 | Dedicated dynamic excitation and memory measurements | P1 | Accepted |
| FR-006 | Sample-rate-aware extended measurement bandwidth | P2 | Accepted |
| FR-007 | Stereo dynamics and sidechain testing | P2 | Accepted |
| FR-008 | Capture presets, preflight and recoverable capture plans | P2 | Accepted |
| FR-009 | Advanced hardware capture and calibrated matching | P3 | Accepted |

## FR-001 — Effective compression ratio versus input level

- Requested by project owner: 16 December 2026.
- Motivation: v0.1.59 accurately measures the settled bidirectional transfer curve, but a global equivalent soft-knee fit can obscure local slope. A verified commercial compressor at its maximum normalized ratio had effective output/input slope corresponding to approximately 27.7:1 across -20 to 0 dBFS, 70.8:1 across -10 to 0 dBFS and 96.6:1 across -5 to 0 dBFS. These are observed range-based ratios, not plugin control readbacks.
- Scope: derive a local slope from measured settled output fundamental level versus input peak level in dB. Use a documented local regression window; report actual bounds, slope, effective ratio (1/slope), fit quality and branch agreement. Do not invent a finite ratio for near-zero slope (limiter), invalid or unsettled samples; distinguish expansion, non-monotonic response and invalid measurements. Retain ascending/descending curves separately and do not treat the equivalent global ratio as the nominal control value.
- Deliverables: versioned machine-readable CSV within the existing Comprehensive dynamics analysis, measurement summary and optional plot in the dynamics view; preserve backward compatibility and existing capture data. Clearly distinguish local, interval and global equivalent ratios.
- Acceptance: 1:1 gain, hard-knee fixed ratio, soft-knee, level-dependent ratio, limiting and unsettled synthetic fixtures; verify edge windows and noise robustness; reproduce independently calculated slopes from a real user-provided capture. No commercial product profiling requirement.

## FR-002 — Configurable and adaptive dynamics observation

- Proposed from v0.1.59's bounded settling policy (about 0.5–3 seconds per plateau; fixed Deep Capture step input levels and observation duration).
- Allow configurable input range, plateau margin/dwell limits, gain-stability tolerance and attack/release observation windows. Optional adaptive time extension within a validated budget, and export all actual times and termination reasons. Avoid implying that slow/automatic devices have failed when their behaviour is merely unresolved.
- Acceptance: known fast and slow compressors, auto/program-dependent memory cases and constant gain; preserve original raw time series; show progress, cancellation and bounded runtime.

## FR-003 — Deep Capture dataset inspector and comparison

- Open a saved capture without the target plugin. Display its manifest, parameter/level grid, settled and transient curves, phase/IR, distortion, noise, stereo crosstalk and independent validation pairs.
- Compare two captures point by point across version, control, level, block-size or sample-rate changes; warn when settings differ, do not silently interpolate or align, support searchable/filterable results and export a comparison summary with units.
- Acceptance: read schema 3/4 and older supported capture records, distinguish unavailable from failed or incomplete, verify identical capture and intentionally altered fixtures; no plugin executable or proprietary state upload.

## FR-004 — Repeatability, uncertainty and measurement validity

- Optional repeat measurements across resets and independent seeds; report repeat-to-repeat spread, measurement floor, confidence/validity flags, deterministic versus nonrepeatable residuals and comparisons against known-answer fixtures.
- Distinguish truly stochastic behaviour from initialization, drift, block-size, insufficient settling and numerical artefacts; expose unavailable reasons and actual analysis settings in both GUI and exports.
- Acceptance: deterministic linear fixture, noisy fixture with known variance, stateful and time-varying fixtures, and user input/output validation. Do not label a nonrepeatable residual as physical noise without evidence.

## FR-005 — Dedicated dynamic excitation and memory measurements

- Optional Deep Capture stimuli: stepped-level tones with variable hold/release, tone bursts of multiple durations, repeated transient trains, multilevel envelopes and varied conditioning histories. Preserve raw input/output WAVs and per-event stimulus metadata as well as fitted values.
- Include level/frequency-dependent attack/release, overshoot, hold, recovery and program-dependent memory; design held-out stimuli independently from training signals.
- Acceptance: known compressor/gate/limiter envelope fixtures, slow recovery and hysteresis cases; explicit finite budgets, reproducible seeds and validation pairs. No assumption that one time constant describes all processors.

## FR-006 — Sample-rate-aware extended measurement bandwidth

- Add explicit requested frequency ceiling and measurement/plot/export bandwidth controls, validated against Nyquist and analysis-specific observable harmonic limits; retain the audio-band default. Preserve the full causal IR.
- Allow e.g. 40 kHz measurements at 96/192 kHz when suitable, without claiming meaningful ultrasonic response at 48 kHz. Compare sample-rate-dependent filters and distinguish band limits of excitation, analysis, hardware and plot.
- Acceptance: known low/high-frequency filter and aliasing fixtures across rates, reject out-of-band requests, consistent labels and CSV metadata.

## FR-007 — Stereo dynamics and sidechain testing

- Extend Deep Capture beyond ordinary stereo response to unequal L/R excitation, independent burst/level sequences, stereo-link behaviour, cross-channel gain modulation and DAW-style external sidechain routing where supported.
- Export channel routing, detector stimulus and simultaneous channel responses; distinguish linear crosstalk from nonlinear control coupling.
- Acceptance: linked and unlinked two-channel compressor fixtures, mid/side and sidechain-trigger fixtures, capability checks for formats/targets that do not expose extra input buses.

## FR-008 — Capture presets, preflight and recoverable capture plans

- Save named reusable capture plans with exact parameter identities and values, stimulus roles, analysis profile, time/budget estimates and sample rate. Preview workload and output/headroom risk; show per-stage progress and actual elapsed time.
- Explore explicit, integrity-checked resume of incomplete datasets only when plugin identity, saved state, full settings and completed records match; preserve the original incomplete folder and never silently overwrite.
- Acceptance: plan round-trip, mismatch rejection, interrupted/resumed capture without duplicate or missing records, compatibility with old capture plans.

## FR-009 — Advanced hardware capture and calibrated matching

- Extend hardware Deep Capture with configurable stimulus/level plans, comprehensive analyses where physically feasible, repeatability, interface loopback compensation, safe calibrated levels, channel routing and systematic hardware-to-plugin discrepancy reports.
- Acceptance: simulated calibrated interface tests followed by real interface/route verification; explicit calibration uncertainty, latency and physical safety limits.

## Decision log

- 2026-12-16: FR-001 accepted by project owner; FR-002 through FR-009 initially proposed. Keep 0.1.59 as the verified compression-capture baseline; no version bump for this backlog.

- 2026-12-16: Project owner explicitly accepted all proposals FR-002 through FR-009. All nine feature requests are now accepted and awaiting implementation; priorities remain recommendations, not release commitments. No application version change.

- 2026-12-16: FR-008 partially implemented in candidate 0.1.61: software Deep Capture live progress, current phase, elapsed time and observed-pace ETA. Presets, integrity-checked resume and other FR-008 work remain pending; FR-001 is still pending. No release or merge.

- 2026-12-16: Owner accepted individual selection, editable processor presets, offline profiling/optimisation, redundant-test reduction, adaptive density, recoverable capture and separate behavioural/diagnostic plans; reusable deterministic stimulus library and six-hour watchdog also accepted. Candidate 0.1.62 implements checklist/persistent preset libraries, selection metadata, distinct static/ramp measurements, hybrid vs comprehensive presets, six-hour watchdog and exact test counts. Profiling, stimulus cache, wider redundancy reduction, adaptive density and resume remain planned; FR-001 still pending. No merge or release.

- 2026-12-16: Stage 2 candidate v0.1.63 adds actual per-task timing breakdown, persistent raw stimulus library and scoped coherent-tone cache, buffered byte-identical WAV export and coherent-period reuse; local synthetic component benchmarks and numerical regressions passed. Commercial-plugin timing, wider redundant-measurement reduction, adaptive density and resumption remain pending. FR-001 remains pending. No merge/release.

- 2026-12-16: Candidate 0.1.64 implements compact/standard/fine grid density, bounded adaptive mono frequency sweep, fixed-range job deduplication across raw levels (repeat option), exact analysis-plan metadata, and per-cell frequency/distortion/IMD progress. Resume remains the next major milestone; commercial-plugin timing and FR-001 also pending. No release/merge.

### v0.1.65 — setting-level recovery (2026-12-16)
New VST3/CLAP Deep Captures save exact request arguments, target/OPA version and execution mode fingerprint and a snapshot of any supplied base state. Completed setting folders contain independent capture/analysis row checkpoints, counts and a POINT_COMPLETE marker published after all outputs are closed. Desktop Resume (select the same plug-in and the incomplete dataset's resume-request.txt) creates a unique sibling folder, verifies matching plan/identity/state and contiguous completed setting fingerprints, copies and rechecks complete settings, reconstructs CSV indexes, and repeats the interrupted setting. Source untouched; no completion marker until every setting is saved. CLI: repeat the same positional arguments and measurement flags with a NEW sibling destination, --resume ORIGINAL and, if the original had saved state, --state ORIGINAL/resume-base.state. Copy time excluded from fresh-setting ETA; reused settings visible. Only checkpointed captures from the same application version/target and mode are supported. FNV-1a64 detects accidental corruption, not malicious tampering; no crash/power-loss fsync guarantee, external plug-in resources/random defaults may vary, symlink-containing plug-in bundles cannot currently be checkpointed; hardware/chain and within-setting resume not supported. Fresh capture can continue if identity fingerprint unavailable, with warning. Local recovery regression passed; actual CLAP/VST3 adapter resume integration checks added for CI. v0.1.64 Linux ON/OFF passed, both Windows failed Deep Capture accuracy; CRLF progress journal parsing corrected (likely cause; CI confirmation pending). No merge/release. FR-001 and real commercial-plugin timings remain pending.

### v0.1.66 — FR-001 effective compression ratio vs input (2026-12-16)
Deep Capture Static compression curve (including legacy Comprehensive combined ramp/static task) now produces two independently identified derived tables from the same 122 settled ascending/descending fundamental plateaus (-60 to 0 dBFS, 1 dB steps); no additional plugin rendering, independent of global fit validity. effective_compression_ratio.csv: 60 adjacent 1 dB interval secants, identified by midpoint and actual endpoints; effective_compression_regression.csv: 61 local least-squares estimates, five points centered on measured input (truncated to three/four at edges), actual window bounds/count and per-branch fit RMSE. Both retain ascending/descending slopes, arithmetic mean slope, branch agreement diagnostics, and ratio = reciprocal mean slope (not average of ratios). Constant gain 1:1, compression >1:1, expansion positive <1:1; a valid slope can be finite but zero/negative and not support a positive finite ratio. Both require all involved plateaus settled, all outputs above -299 dBFS numerical guard, branch level disagreement <=0.15 dB and branch slope disagreement <=0.10 dB/dB; both slopes must exceed 0.02 dB/dB for finite ratio. Near-flat/limiting results (including ratios potentially >=50:1) conservatively unresolved, not invented as finite or infinity. Columns slope_valid, ratio_valid and status_code: 0 valid, 1 unsettled, 2 numerical output floor, 3 endpoint/window branch mismatch, 4 slope disagreement, 5 near-flat, 6 non-monotonic. effective_ratio_or_zero=0 is a missing-value sentinel, not a ratio. RMSE indicates local curvature/noise, not a statistical confidence guarantee or independent detector SNR check. No global fitted parameter is used; raw settled curve, transient ramp and fit preserved. Numeric policy/row counts and versioned method/status legend in measurement.txt. Fundamental only at measured tone/sample rate, channel policy unchanged; not a nominal knob ratio or universal model. Existing measurement plans/progress unchanged. Local dynamics (measured 4:1 hard knee, gain, analytical soft knee/expansion, regression edge windows, symmetric noise, invalid/slow/non-monotonic/flat cases), Deep Capture incl resume and selected/legacy export, and CSV validation passed; CLAP/VST3 full-suite CI assertions added. FR-001 implemented, pending user commercial verification; optional plot deferred. v0.1.65 Windows/Linux OFF passed, ON builds pending at submission; v0.1.66 full build required. v0.1.65 incomplete checkpoints must be resumed with v0.1.65, not v0.1.66. No merge/release.

### v0.1.67 — FR-002 configurable dynamics observation (2026-12-16)
Software Deep Capture measurement checklist has Dynamics settings: configure Static compression range (low/high dBFS, step in dB; exact divisible grid, >=3 levels, maximum 201), requested minimum/maximum dwell (0.3–30 s), stability tolerance (0.001–1 dB), adaptive or fixed; configure Attack/release step low/high, baseline/high hold/release seconds, endpoint tolerance (0.001–1 dB); configure Transient dynamics ramp low/high, baseline/up/down durations. Range -100..0 dBFS; static step 0.5..10 dB; step/ramp span >=3 dB, duration 0.1..30 s each (step recovery up to 60 s), existing 80000 coherent-tone cycle output cap. Defaults preserve prior numerical behavior: static -60..0 by 1 dB, .5–3 s adaptive .02 dB; step -36/-6, .5/1/3 s .1 dB; ramp -60/0, .25/1/1 s. Static adaptive extends whole processing windows until last three measured gains span <=tolerance after minimum dwell or bounded cap; fixed runs full cap then tests stability. Reported latency windows excluded from stability, included in total dwell; actual durations round up to whole blocks and at least three windows (may exceed requested maximum by rounding). New static_compressor_observation.csv reports requested grid row, total/post-latency dwell, observation windows, measured drift, settled, termination codes 0 adaptive settled, 1 adaptive cap unresolved, 2 fixed settled, 3 fixed unresolved. Static record v2 includes all settings and window bounds. Local effective ratio exports follow actual chosen interval/window, preserve existing validity policy. Step retains fixed configured observation duration, reports actual cycle-rounded times, endpoint drift and stability tolerance, attack/release status codes 0 valid, 1 baseline unresolved, 2 high unresolved, 3 insufficient excitation, 4 no valid crossing, 5 recovery unresolved, 6 not returned to baseline; existing recovery tolerance .15 dB and 0.5 dB excursion preserved. Ramp remains fixed and transient, no static fit inferred. Adaptive extension applies to static, not step/ramp; no claim of equilibrium or support for all program-dependent dynamics. GUI preflight displays plateau counts and maximum rendered static audio duration excluding unknown latency (not wall ETA); plateau progress during analysis. CLI --static-observation LOW HIGH STEP MIN MAX TOL adaptive|fixed; --step-observation LOW HIGH BASE HOLD RELEASE TOL; --ramp-observation LOW HIGH BASE UP DOWN; require corresponding test (legacy combined full accepts static), reject invalid values before creating dataset, exact plan saved for recovery. User presets still checklists, not stored duration settings. Separate standalone dynamics tab unchanged except engine accepts longer bounded durations; hardware/chain controls not added. Local dynamics and Deep Capture tests passed incl default regressions, custom grid/latency, adaptive vs fixed and cap termination, slower reference extension, step timing, range/cycle validation, progress, CSVs, resume plan round-trip. Real CLAP custom configuration and Windows desktop workflow validation extended for CI. v0.1.66 Windows ON/OFF and Linux OFF passed, Linux ON still building at submission; v0.1.67 CI pending. FR-002 implemented for software Deep Capture (adaptive step extension/advanced program-dependent tests optional future), user validation pending. v0.1.66 checkpoints require original version. No merge/release.
