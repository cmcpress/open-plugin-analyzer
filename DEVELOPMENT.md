# Development handoff

C++20, JUCE VST3/desktop, native CLAP, isolated workers and atomic editor mailbox. Windows and Linux CI. Keep live refresh opt-in; preserve session lifecycle and background editor isolation. No commercial plugin compatibility or real hardware claims from mathematical fixtures alone.

Baseline: PR #33 (0.1.27) merged following successful four-configuration CI. Feature branch 0.1.28 adds stereo transfer matrix while retaining legacy mono behavior. See ROADMAP.md.

Workflow: branch from main, implement bounded change, add deterministic known-answer and adapter regressions, run CI across all four configurations, inspect artifacts and user-test on Windows before merging. Do not publish untested builds.

Stereo matrix rows represent output, columns input. Index 0 LL, 1 LR (R->L), 2 RL (L->R), 3 RR, 4 MM, 5 MS, 6 SM, 7 SS. M=(L+R)/2, S=(L-R)/2. Signed impulse estimates deterministic linear response; derived M/S paths are valid for linear systems, not independently measured nonlinear behavior. Phase below -240 dB is undefined; CSV includes validity and complex coefficients. Full FFT internally, logarithmically selected actual bins in exported response. Stereo-only mode rejects mono layouts rather than silently duplicating. Stereo null, linked nonlinear tests and hardware stereo matrix remain separate work.

Build locally: cmake -S . -B build -DOPA_WITH_CLAP=OFF -DCMAKE_BUILD_TYPE=Release; cmake --build build --parallel; ctest --test-dir build --output-on-failure. CI also builds plugin adapters and packaged desktop.

0.1.29: user log for CrushStation showed exit 0 and stereo data but desktop rejection. Root cause: 1 MiB offline transport cap. Raised to 16 MiB, reject incomplete reads, log path counts, add end-to-end default FFT stereo desktop smoke test. Await CI and Windows user verification.

0.1.30: paired L/R and M/S views, crosstalk/leakage pairs, direct periodic broadband excitation of four input configurations, per-trace visibility, method metadata, numerical per-path diagnostics. Tests cover distinct Mid/Side filtering and nonlinear direct excitation, desktop paired display and both worker methods. Commercial plugin validation remains pending.

0.1.31: independent 1D harmonic frequency sweep (6–96 pts/oct), direct L/R/M/S, validity masks, full numerical CSV, selectable THD/THD+N/gain/H2–20, mono hold and paired traces. Existing IMD and level sweep remain unchanged. Added cubic Side/linear Mid known-answer regression. CI and commercial plugin validation pending. Next: high-resolution 2D measured chirp spectrogram.

0.1.31 packaging revision: Windows package artifact 16682686995 was flagged by Firefox. Inspection of the portable ZIP found 3,377 entries including JUCE SDK files and juceaide.exe. Exclude dependency install rules with add_subdirectory(EXCLUDE_FROM_ALL); enforce runtime file allowlist in staging and package tests. No measurement changes. The previous detection has not been classified or independently scanned; do not assert malware-free status. Await fresh CI and archive inspection.

0.1.32: measured continuous chirp STFT, bounded lossless float32 cell transport, spectrogram panel with peak-preserving render, adjustable axes/colour/zoom, native PNG and full FFT CSV, analytical cubic foldback and transport tests, actual desktop/worker and live editor regressions. One channel per run; 1.5M cell limit; no raw audio export in this mode yet. Runtime-only distribution and earlier measurements unchanged. CI/user test pending.

0.1.33: new frequency × level distortion map with shared coherent harmonic engine, independently selected mono/L/R/M/S path, configurable frequency/level grid and FFT, THD/THD+N/gain/H2–H20, explicit unavailable cells, measured values and validity CSV. 3000-cell limit; initial synchronous worker computation (no partial recovery). Numerical polynomial, desktop and editor regressions. Existing IMD implementation untouched. CI/user validation pending.

0.1.34: ordered frequency-pair IMD map, 990-pair bound, aggregate ratios and validity, existing incremental worker and partial recovery, cursor and CSV. Quadratic, desktop and editor tests. CI/user validation pending; existing IMD modes and runtime packages retained.

0.1.35: extended band-limited periodic scope and transfer/hysteresis XY, reported latency compensation plus manual display shift, full sample export, mono/L/R/M/S, known-answer delay/filter tests and desktop/live editor regressions. Loop shape is not proof of true hysteresis. Existing measurement modes retained. CI/user testing pending.

0.1.36: continuous dB ramps, configurable steps, per-cycle projections and direct selectable stereo basis, branch overlays and gain/time views; conservative equivalent soft-knee fit with validity criteria, exact CSV cycles. Legacy dynamics unchanged. Tests for linear gain, fitted soft-knee curve, branch disagreement, worker and editor. CI/user verification pending.

0.1.37: dedicated Noise tab with averaged one-sided Hann PSD, silent AC/RMS/DC, coherent driven variance and carrier ratio, seven-level sweep, peak candidates and CSV, one selected stereo basis. Analytical hum, white-noise and deterministic distortion cancellation tests plus desktop/session checks. CI/user testing pending.

0.1.38: single impulse and Schroeder decay, approximate octave band curves, EDT/T20/T30 regression with conservative noise/truncation guards, peak-preserving impulse view, full sample CSV, fit/decay CSV, bounded float32 wire. Analytic exponential, dry impulse, stationary tail, raw transport, desktop and editor regressions. CI/user testing pending. No noise-tab improvements included per user request.

0.1.39: SerialChain stereo forwarding, mixed VST3/CLAP in existing probe (CLAP factory cache lifetime), selected-chain analysis, save-and-measure stage editor, reorder, embedded A/B state configuration, mixed mono null, analytical matrix and mixed fixture CI. Persistent live multi-editor chain and stereo null remain follow-up work. CI/user verification pending. Noise/reverb unchanged.

0.1.40: true stereo null capture and linked gain fit, per-basis metrics/CSV, interleaved float WAV export, persistent VST3 chain worker with multi-editor windows and all-stage save on close. Legacy mono and mixed-format offline workflows retained. Persistent CLAP GUI and live unsaved A/B null deferred. Analytical asymmetric stereo/null/transport/WAV regression. CI/user validation pending.

0.1.41: explicit live-chain exit controls and save-before-hide/null/preset; paired stereo visibility and foreground opacity with extended desktop smoke checks. No changes to DSP. CI/user testing pending.

0.1.42: hardware calibration file persistence, exact route matching, polarity and period repeatability, relative/measured/reference magnitude and phase, selectable sine and duration, optional direct-cable voltage reference. Synthetic profile/voltage and polarity tests added. Physical devices not available in CI; user verification pending.

0.1.43: hardware window bounds constrained to display work area, independent scrollable device settings, graph uses remaining layout bounds, Windows ASIO compile option with official pinned SDK headers, runtime-only packaging preserved. CI and real-driver testing pending.

0.1.43 build fix: removed unsupported JUCE Viewport::setTooltip call (Windows C2039 and Linux equivalent). ASIO and scrollable hardware layout unchanged.

0.1.44: unified external-hardware target, custom fixed-layout settings with explicit routing, calibrated linear main graph, deterministic bounded batch replay through common mono DSP, one-shot arm, cancellation and raw WAV export. Synthetic batch/reference equivalence and safety guards. Real hardware and UI verification pending. No full stereo or long maps yet.

0.1.44 follow-up: explicit settings field labels, verify actual hardware route against requested channel/rate/buffer, prevent stale raw exports after routing changes, and disable unsupported hardware submodes/channel/unsafe level options while preserving plugin availability.

0.1.45: multichannel IR direct/sweep capture, true stereo path ordering, per-path decay selection, WAV float export with linked normalization, optional tail trim and latency restoration; aggregate cap 3M samples and 32 MiB wire. Known matrix, sweep inverse and multichannel WAV tests. Hardware remains mono; CI and user testing pending.

0.1.45 follow-up: explicit selected-path layout, extended CLI/hardware batch swept IR roundtrip, linked-normalization and restored-latency WAV regression. Independent numerical check of the regularized sweep inverse reconstructs known 37-sample delay at the correct sample (CI still required).

0.1.46: stereo batch plan/replay (independent inputs, both returns, deterministic stimulus and safety checks), sequential two-route loopback calibration and profile persistence, main stereo tab plus stereo-capable modes, true stereo IR, stereo raw WAV export. Matrix known-answer replay regression. Physical driver and cross-path calibration validation outstanding; CI pending.

0.1.47: manual two-pass hardware null with frozen stimulus and explicit re-arm, route/latency checks, raw and shared-latency-aligned returns, existing linked stereo comparator/export, synthetic unequal-delay and gain-match known answers, clipping/level guard. Physical interface validation outstanding.

0.1.48: segmented hardware point runner, thread-owned DSP with UI-owned audio callbacks, bounded memory, per-output ceiling, progress and cancellation, existing harmonic/IMD/noise graph and CSV schema. Synthetic reference gain sweep and cancellation checks. Hardware physical tests deferred.

0.1.49: hardware-specific Hammerstein identification through 17 bounded segmented captures, two broadband training sequences at eight signed amplitudes, periodic averaging, polynomial branch separation, regularized complex fitting and independent AC holdout. Full complex grid CSV, existing graph, repeatability and excitation support diagnostics. Left route only; converter effects retained. Synthetic delayed cubic/linear/quadratic kernel regression. Software method unchanged; CI and physical testing pending. Scope correction: OPA measures, captures and validates; external systems develop replicas. Deep Capture next; review Validation Lab after development.

0.1.49 packaging/version-label correction: the first v0.1.49 CI packages contained the new measurement implementation but desktop labels, application version, diagnostics, report name and CLI banner were still hard-coded at 0.1.48. Derive all runtime version strings and JUCE metadata from CMake PROJECT_VERSION; test CLI and actual desktop label/version. No DSP changes. Retain 0.1.49 version for corrected package.

0.1.50: Deep Capture desktop entry and VST3/CLAP worker modes; baseline or up to 16 values of one control, fresh instance per point, raw native mono/stereo training/validation WAVs, manifest, point state/parameters and complete marker. Synthetic gain test and real reference adapter dataset checks. No new runtime binaries, Validation Lab or replica development changes. CI pending.

0.1.50 CI correction: first VST3 sweep point passed but second failed on both OSes because JUCE stopDispatchLoop is terminal. Use one timer-driven message loop across the complete sweep, retaining per-point fresh processor and editor lifetime, eight priming ticks and background-window checks. Existing two-point adapter regression remains unchanged. CLAP and all other tests passed on the original run; new CI pending.

0.1.51: expand Deep Capture with optional second axis and configurable excitation plan. Retain one message loop for VST3, new instance per point, check all swept values before/after each pair, explicit schema 2, nominal and actual audio budget. Reference adapter 2x2/two-level regression plus parser limits. No new runtime executables; CI pending.

0.1.52: reusable bounded analysis presets, 8 core / 24 full tasks; same DSP engine, no additional executables, explicit source records, derived CSVs and IR paths, analysis status index, per-test parameter verification. 512 MiB analysis cap, max 32 core / 8 full setting-level combinations. Synthetic preset parser checks and full adapter regressions. Hardware manual capture next; CI pending.

0.1.53: manual hardware dataset session with per-point arm, 16 raw or four core points, exact full raw captures, route/calibration freeze, source records and CSVs; original dataset input replay with manifest rate/block and reported per-channel delay, replica raw/residual WAVs, state and error CSV. Tests include two synthetic manual points with unequal loopback delays and exact gain comparison, real adapter same-state holdout replay. No additional runtime binaries. CI and physical hardware verification pending. No replica generation or modelling/training implementation.


0.1.58 candidate: address terminal short-block compatibility in coherent harmonics/aliasing, harmonic sweeps/maps, mono/stereo response, IMD, dynamics and noise, retaining the original observation windows with continuous excitation (or zero after the impulse). No blanket adapter padding or change to the verified 0.1.57 VST3 control settling. Fixed-block linear FIR with 111-sample latency and pre-latency tap reproduced 8.70101% THD+N at 512 samples before the change; after, 4.75976e-13 ratio at 512 and 127. Extended and legacy dynamics timing N/A without a measurable held-versus-baseline gain change; positive 20/80 ms compressor fixture remains valid. Driven-noise variance estimator unchanged; new delayed FIR regression verifies deterministic cancellation and silence, existing stochastic/nonlinear regressions pass.

IR record version 2 stores actual samples from stimulus launch, with latency plus requested post-latency duration (same aggregate sample cap); version 1 denotes legacy cropped data. Direct and regularized sweep estimates retain pre-latency signal. Deep Capture schema 3/4 unchanged: new IR metadata CSV and unscaled full float32 path WAV, true stereo order L->L, L->R, R->L, R->R. WAV convolution export defaults to division by excitation peak; optional tail trim/normalization remain, restore-latency only for legacy cropped records. Hardware replay remains calibrated integer-loopback-aligned, not a raw converter-timing capture. EDT excludes exact silent pre-delay from fit. Validation Lab report version now derived from CMake. Standalone g++ core tests (21 existing and new terminal-block suite) and 392/392 Validation Lab checks passed; JUCE/Windows/CLAP CI and short Clariphonic commercial retest required. No release or merge until verified. Other raw waveform paths, scope and spectrogram unchanged.
