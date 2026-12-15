# OpenPluginAnalyzer — User Manual Roadmap

**Planning baseline:** development version 0.1.53 | **Status:** proposed documentation plan, pending application verification  
**Final deliverable:** illustrated, searchable PDF user and measurement reference manual.  
**Working source:** Markdown, with separately stored screenshots, diagrams and example exports.

## 1. Purpose and audience

The manual will explain both how to operate OpenPluginAnalyzer (OPA) and how to understand the measurements it produces. It should serve audio engineers, plugin developers, hardware users and DSP researchers, from first-time users to people collecting behavioural datasets for independently developed replicas.

OPA is a measurement, capture and validation application. Replica design, DSP implementation, model training and creation of VST plugins take place in external systems. The manual must keep that boundary clear throughout.

The reader should be able to choose an appropriate measurement, configure it, recognise a valid result, interpret the graph and numerical data, export a reproducible record, and understand what cannot be inferred from that measurement alone.

## 2. Proposed contents

### Part I — Getting started and measurement fundamentals

| Chapter | Subject and learning outcomes | Planned figures/screenshots |
|---|---|---|
| 1 | What OPA does; plugin analysis, external hardware, capture and replica validation; supported formats/platforms and scope | Application overview; original → capture → external development → validation diagram |
| 2 | Installation, runtime files, version identification, opening OPA, plugin scanning and troubleshooting installation warnings safely | Installer/portable folder; first launch; library; version display |
| 3 | Main interface: library, target selection, analysis tabs, Measure, status, plots, hold/zoom, exports, Logs, Settings and opt-in auto refresh | Annotated full window; enlarged common controls; export menu |
| 4 | Measurement setup: sample rate, block size, FFT size, input level and frequency; mono vs stereo; selecting appropriate settings, understanding runtime and resolution tradeoffs | Common settings; FFT resolution illustration; dBFS and Nyquist diagrams |
| 5 | Plugin state: VST3 and CLAP, selecting a plugin variant, editor, state/preset saving, generic parameter editing, live vs saved measurements, recovery after a failed worker | Plugin discovery, editor and parameter controls; saved state workflow |
| 6 | Chains: A/B targets, ordering, bypass, adding/removing stages, saved chain configurations, live VST3 chain editors and CLAP limitations | Chain A and B; stage editing; measured chain comparison |

### Part II — Measurement reference

Every measurement receives its own chapter, following the standard chapter template in section 3. Related modes share a chapter but receive distinct sub-sections and screenshots. In each case, document applicable channels, plugin/hardware support, calibration treatment and export details.

| Chapter | Measurement and options to cover | Information obtained and practical example |
|---|---|---|
| 7 | **Linear:** live broadband, stepped sine, signed impulse; magnitude, wrapped/unwrapped phase, latency and held curves | Frequency-dependent gain and phase, filters, resonances, passband/stopband and level-dependent response. Compare a known EQ/filter at two settings. Explain that nonlinear/time-varying behaviour can invalidate a single linear description. |
| 8 | **Harmonic:** spectrum, harmonics, tone frequency and input level, THD, THD+N, fundamental gain, DC, waveform and legacy XY | Harmonic distribution, nonlinear distortion and onset of saturation. Compare clean gain, soft clipping and asymmetric clipping. Distinguish dBFS, dBc, ratio and percentage. |
| 9 | **Scope:** waveform scope and transfer/hysteresis, waveform shape, cycles, mono/L/R/M/S, display-only output shift, zoom and reset | Transfer asymmetry, clipping shape, memory effects and timing. Compare static waveshaping with a stateful processor; explain why a loop in XY is not by itself proof of a particular circuit mechanism. |
| 10 | **Sweep:** level sweep; 1D frequency sweep; frequency × level map; 2D measured spectrogram; THD, THD+N, gain and individual H2–H20; frequency bounds, density, level range and step; STFT size/overlap, duration, sweep curve, display axes and colour range | Find frequency- and level-dependent distortion, harmonics that enter/leave the measurable band, changing alias products and saturation thresholds. Distinguish a stepped grid from a continuous chirp/STFT. |
| 11 | **Dynamics:** legacy static curve and envelope, continuous ramp and configurable step; low/high levels, settling, rise/hold and fall/release, channel, curve/time/gain views | Threshold, gain reduction, knee, ratio, attack/release and history dependence. Demonstrate a compressor and explain measured timing definitions, programme dependence and when fits are unavailable. |
| 12 | **Aliasing:** carrier, harmonics, folded candidates and ambiguity; input frequency, level, sample rate, oversampling settings in the measured plugin | Identify candidate foldback components and compare sample rates or oversampling modes. Explain limitations: spectral coincidence does not establish an alias origin. |
| 13 | **Hammerstein:** software signed-amplitude impulse identification versus hardware broadband identification; orders 1–7, gain and phase, input peak, FFT size, residual and repeatability, complex kernel export where available | Parallel polynomial branch behaviour and frequency-dependent nonlinear response; assess model fit on independent excitation. Explain normalization, limitations for feedback/time-varying/dynamic processors, and why OPA identifies rather than creates replicas. |
| 14 | **Performance:** preparation time, mean/p95/max block duration, deadline percentage, realtime factor, block size/sample rate and reported latency | Relative processing cost and real-time margin. Compare identical conditions across settings. Not a DAW CPU benchmark; no hardware performance equivalent. |
| 15 | **IMD:** SMPTE, DIN, CCIF and custom tones; amplitude ratio, single pair, level sweep, frequency sweep, frequency × level and frequency × frequency maps; sweep strategies, spacing, octave resolution, spectrum/products, total/second/third-order maps and invalid cells | Detect intermodulation products that single-tone THD misses. Demonstrate a nonlinear effect with two tones. Explain FFT bin resolution, combined peak, ambiguity and skipped cells. |
| 16 | **Stereo:** direct broadband vs signed impulse; LL, LR, RL, RR and MM, MS, SM, SS; L/R response, M/S response, crosstalk/leakage, phase and overlay controls | Channel matching, crossfeed, phase/polarity differences, stereo transfer and M/S behaviour. Use a known routing matrix, then a stereo effect. Explain directly measured versus derived paths, and limitations of separate excitation for nonlinear stereo effects. |
| 17 | **Noise:** silent input, driven noise, noise vs level; PSD vs power per bin; averaging, FFT, settle time, channels, floor, carrier-to-noise ratio | Noise floor, hum/spurs and nonrepeatable driven output. Distinguish random or time-varying components from deterministic distortion; explain noise bandwidth and why driven noise is not necessarily circuit noise. |
| 18 | **Reverb/IR:** direct impulse vs 2/5 s log sweep; capture and settling duration, mono/L/R/M/S, stereo and true stereo four-path capture; IR, energy decay, octave bands and RT estimates; WAV export, normalization, tail trim and restored latency | Impulse response, pre-delay, decay, EDT/T20/T30, frequency-dependent tails and convolution-ready IRs. Explain finite capture/truncated tails, fit validity, nonlinear and modulated reverbs, and channel order. |
| 19 | **Null Test:** chains A/B, repeatability, mono/stereo and L/R/M/S views, sine/sweep/multitone/white/pink/impulse/imported WAV, duration, raw/aligned and optional constant gain fit, residual spectrum and audio export | Quantify differences and repeatability. Compare identical targets, then deliberately change gain or delay. Explain what a deep null means, how alignment can change interpretation, and why noise/randomness limits null depth. |

### Part III — External hardware laboratory

| Chapter | Coverage | Planned visual material |
|---|---|---|
| 20 | Safe physical connection: audio interface line out → DUT line in → DUT line out → interface line in; mono and stereo, balanced routing where applicable, avoiding feedback, monitoring, phantom power and speaker/amplifier outputs | Original wiring diagrams for mono and stereo; safety checklist; annotated interface setup |
| 21 | Hardware Settings: audio driver (including ASIO on Windows where available), device selection, sample rate/block size, input/output routing, apply route, calibration and arming | Settings window, routing selections and calibration status |
| 22 | Calibration: direct loopback, delay, polarity, gain, correlation, noise, repeatability, calibration profiles and optional measured RMS voltage reference; dBFS versus dBu; checking that a stored profile still applies | Loopback wiring; before/after response plot; calibration report; voltage-reference example |
| 23 | Running measurements on hardware: eligible analysis modes, safety ceiling (−12 dBFS), manual arming, clipping/interruptions, physical settling, stepped real-time captures and cancellation; raw WAV and CSV export | Armed target, in-progress sweep, clipping stop and export; hardware-specific method comparison |
| 24 | Hardware A/B and repeatability, stereo measurements, IR, hardware-specific Hammerstein, limitations of converter compensation | A/B measurement procedure; hardware loopback and DUT comparison; residual and kernel plots |

Distinguish loopback-relative linear response, integer-delay-adjusted measurements and untouched raw audio. The interface's gain, noise, distortion and frequency response remain in measurements unless the selected method explicitly corrects them. Hardware cannot be assumed to reset like a plugin. The −12 dBFS ceiling is a digital limit, not a guarantee of safe analogue voltage.

### Part IV — Deep Capture and behavioural datasets

| Chapter | Coverage | Planned visual material |
|---|---|---|
| 25 | Purpose: collecting enough evidence for an external implementation; design a capture plan based on the processor type; training vs independent held-out data; repeatability and adequate coverage | Capture workflow diagram; example plans for EQ, saturation and compressor |
| 26 | Plugin Deep Capture: baseline, one control, two-control Cartesian grid, VST3 normalized and CLAP native parameter values, saved state, input levels, stimulus selection, duration, fresh instance/readback and plan limits | Complete Deep Capture dialog, annotated parameter choices, example grid, progress and output folder |
| 27 | Measurement profiles: raw only, Core (8 tasks) and Comprehensive (24 tasks), fixed preset resolution/level ranges, unavailable tests, time/storage tradeoffs and interruption handling | Profile comparison table; analysis folder; example settings CSV and original result record |
| 28 | Hardware Deep Capture: calibration/routing, actual manual control notes, per-point arm, fixed sweep/multitone/pink stimuli, raw and optional core profiles, point-by-point recording and completion checks | Manual settings dialog, completed point, repeated manual point and calibration record |
| 29 | Dataset format and handoff: manifest.csv, captures.csv, parameter-plan.csv, excitation-plan.csv, analyses.csv, per-point parameters/state, WAVs, raw records, CSVs, COMPLETE; schema 1–4 differences, hardware-specific calibration and per-channel delay | Annotated folder tree, sample records with units and links to example dataset |

Explain that the current plugin plan permits up to two axes and bounded combinations, while hardware uses fixed stimuli and manual settings. Capture coverage is not proof that the dataset suffices to reproduce every behaviour. Document pre-roll, active frames, tail, latency, raw amplitude, channel order, unsupported/invalid statuses, and how to reject incomplete datasets. Include a versioned data dictionary with field names, types, units, meaning and a sample value, and identify which fields differ by target/schema.

### Part V — Replica validation and worked examples

| Chapter | Coverage | Planned visual material |
|---|---|---|
| 30 | Replica test: select replica plugin, match controls manually, select indexed captured input from a completed dataset, replay at original sample rate/block size, raw and reported-delay-aligned comparisons, RMS/peak/relative error and residual WAV | Original dataset, selected replica, input-file selection, report and residual waveform |
| 31 | Validation strategy: compare original and replica frequency/phase, distortion, dynamics, stereo, noise and IR using equivalent measurement conditions. Prefer held-out stimuli; compare more than one setting/level; estimate original repeatability and distinguish implementation error from noise/converter effects | Side-by-side measurement examples; discrepancy matrix and example acceptance criteria with stated tolerances |
| 32 | Worked end-to-end exercises: clean gain/filter; saturation; compressor; stereo effect; reverb; analogue EQ/compressor; hardware or plugin to dataset to external replica to OPA validation | Step-by-step annotated screenshots, graphs and sample exports from tested targets |

Current Replica test compares a selected captured pair at a time. Do not imply automatic parameter mapping, whole-dataset scoring, gain fitting or generation of a replica. Existing measurement tabs can be used for the broader comparisons. Acceptance thresholds depend on the target and intended use; there is no universal RMS/null-depth pass criterion.

### Part VI — Reference and troubleshooting

33. **Choosing the right measurement:** symptom/question → suggested test → settings → interpretation → next test. Include a quick reference for hardware/mono/stereo availability and comparison of similar modes.
34. **Troubleshooting:** missing plugins, editor/state failures, unsupported modes, slow or failed sweeps, cancellation, invalid settings, clipping, unavailable IMD cells, empty results, nonrepeatable plugins, interface loopback, stale calibration, incomplete datasets, log locations and useful bug report information.
35. **Export reference:** CSV schemas and graph-export options, WAV conventions, original vs processed IR, reproducibility metadata, command-line examples for advanced users (verify actual syntax in the final build).
36. **Validation Lab:** purpose, known-answer checks, what pass/fail means, what it does not establish. Review whether it belongs in the main manual or technical appendix after application testing.
37. **Glossary, formulas and index:** dB, dBFS, dBc, dBu, RMS, peak, FFT, STFT, Nyquist, THD, THD+N, IMD, PSD, phase, latency, impulse response, M/S, hysteresis, Hammerstein, decay estimates, null residual and repeatability.

## 3. Standard template for every measurement chapter

1. **What it measures** — concise plain-English description, then the measurement principle and relevant equations/units in an optional technical box.
2. **When to use it** — questions it answers; examples of appropriate targets; alternative or complementary measurements.
3. **Setup and prerequisites** — target, state, sample rate, block/FFT size, signal, level, channel, routing, calibration, settling and any unavailable modes.
4. **Controls and options** — table of actual UI label, available values/range, default, what changing it does, tradeoff, restrictions. Separate settings that affect acquisition from display-only settings. Explain every mode, plot selector, toggle and export option.
5. **How to run it** — numbered procedure with actual button labels, an annotated screenshot beside the relevant instruction and expected status messages. Include cancellation/recovery if relevant.
6. **How to read the results** — annotated real graph, axes, scales, units, legends, metrics, flags, representative normal/abnormal results and limitations of interpretation. Avoid claiming a mechanism from a graph alone.
7. **Worked example** — documented target/version, settings and repeatable procedure, expected result or measured result with tolerance, interpretation and follow-up tests.
8. **What to export** — available CSV/WAV/other outputs, field meaning, units, filenames and how to retain the conditions/state for another measurement.
9. **Limitations and troubleshooting** — plugin vs hardware behaviour, sampling/noise/latency effects, invalid or unobservable values, repeatability, and common errors.
10. **At a glance** — short summary: what was learned, what is still unknown and which test to run next.

Suggested layout: use one or more facing-page spreads per measurement. Put overview and instructions on one side and readable annotated controls/results on the other. For detailed maps and graphs, use full-width figures rather than shrinking them to fit. Use consistent figure numbering, units and captions.

## 4. Example measurement-chapter storyboard: Harmonic analysis

| Spread | Text and explanation | Image to capture after testing |
|---|---|---|
| A | Why a sine input reveals harmonics; distinguish the fundamental and H2/H3; THD vs THD+N; when to choose Harmonic instead of IMD | HARM-01: clean reference spectrum with fundamental labelled; HARM-02: distorted spectrum showing H2/H3 and noise |
| B | Select plugin/state, choose rate/FFT/frequency/peak, click Measure; all Harmonic view and shared settings controls | HARM-03: annotated control bar and full measurement window; HARM-04: harmonics view |
| C | Compare clean gain with known soft clipper at two input levels. Read numerical values, distinguish relative dBc from absolute dBFS; consider in-band limitations | HARM-05/06: real low/high drive comparison using same axes; HARM-07: waveform |
| D | Export harmonic/spectrum CSV, interpret columns and units; pitfalls: clipping, frequency bins, silence, noise, nonrepeatability; when to move to frequency/level map or scope | HARM-08: export menu; cropped sample data; cross-reference to Sweep and Scope |

This is a storyboard, not a measurement result; numerical values and images are to be populated only from the verified application.

## 5. Screenshot and illustration production plan

Capture actual UI from the final verified Windows build (primary illustrated platform), with Linux-specific screenshots where operation differs. Use lossless PNG, a consistent desktop theme, scale and resolution, and a repeatable reference-plugin configuration. Preserve originals separately from annotated copies. Crop sensitive plugin paths, user names, serial numbers and unrelated desktop content. Do not include invented UI screenshots or use placeholder plots as empirical results.

Maintain a screenshot register with: figure ID, chapter, required screen/mode, target, app version/commit, OS, sample rate, block/FFT, level/frequency, plugin state or hardware control notes, calibration ID, data/export location, caption, raw and annotated filenames, review status. Capture every selectable measurement view, meaningful option and workflow state; not every arbitrary combination of settings. Include examples of invalid/unsupported modes, clipping/cancel states and completed export folders. Produce wiring, signal-flow, FFT and dataset diagrams separately; distinguish conceptual figures from measured graphs.

Representative known-answer fixtures: unity and fixed gain, delay, low/high-pass or shelving filter, symmetric/asymmetric nonlinearity, compressor with known parameters, stereo gain/crossfeed matrix, noise source, finite impulse/decay. Use existing reference targets when appropriate and verify actual behaviour. Add real third-party plugin and physical hardware examples only after testing; do not substitute fixtures for hardware verification.

## 6. Documentation workflow and milestones

| Milestone | Deliverables | Exit criteria |
|---|---|---|
| M1 — Feature inventory | Freeze the tested release, enumerate tabs, controls, methods, platform/target support and export schemas; update roadmap | Every actual mode and control has a chapter or reference entry; known limitations recorded |
| M2 — Text foundation | Parts I–II; common terminology, formulas and chapter template; first worked reference examples | Measurement maths, units and interpretations reviewed against code and reference tests |
| M3 — Hardware and capture | Parts III–V; safety guidance, calibration, dataset dictionary, capture plans and validation exercises | Each procedure successfully reproduced on the tested target; physical tests recorded; no overclaims |
| M4 — Screenshot capture | Versioned originals, annotations, graph exports, wiring/conceptual diagrams and caption register | All mandatory figure slots populated with verified evidence; images legible at intended printed size |
| M5 — Technical and editorial QA | Cross-check control names, values, defaults, screenshots, export data, supported modes, known bugs, example results and links; independent follow-through by a reader if possible | Reader can reproduce each workflow; no unverified claims or unexplained options; Validation Lab placement agreed |
| M6 — PDF publication | Final layout, contents, bookmarks, hyperlinks, cross-references, glossary, index, page numbers, version history and companion examples | PDF text searchable, figures/labels readable, no clipped content, navigation works; release version and dataset schema coverage explicit |
| M7 — Maintenance | Keep editable source, image originals, example data and change log under version control; document changes with each release | Updated chapters and screenshot register checked before publishing a new manual revision |

## 7. Final PDF design specification

- A4 portrait, with landscape pages only where large matrices or graphs require them. Use a consistent professional, technical reference style; suitable for screen and print.
- Clearly differentiated chapters, subsections, numbered steps, figure captions, accessible colours and readable units/axes. Screenshots should not rely solely on colour for annotation.
- Screenshots next to the explanation they support, at readable size; full-width images for dense charts. Include descriptive captions and searchable text rather than embedding essential instructions only in images.
- Hyperlinked table of contents, PDF bookmarks and cross-references, page numbers, glossary and index. Include release number, build/commit and manual revision.
- Include concise safety callouts in hardware chapters, clearly labelled experimental features and limitations, a data dictionary and a quick-reference measurement-selection chart.
- Provide optional example datasets and CSVs as separate companion downloads rather than embedding large raw WAVs in the PDF. Keep reproducible, open editable sources for subsequent revisions.

**Provisional size:** a substantial reference manual, approximately 100–160 pages depending on final screenshot count, worked examples and layout. This is an editorial planning estimate, not a fixed page target.

## 8. Completion checklist

- [ ] All application modes and actual options documented, including software/hardware differences.
- [ ] Every measurement explains purpose, acquisition, settings, units, results, export and limitations.
- [ ] Hardware connection, calibration and safe operation verified on physical equipment.
- [ ] Capture and replica validation exercises completed with reproducible datasets.
- [ ] Screenshots/graphs from the tested release; captions and examples match real results.
- [ ] Data dictionary checked against actual exported schema versions.
- [ ] Technical accuracy, accessibility, navigation and PDF layout reviewed.
- [ ] Editable source and illustrations preserved for future releases.

## 9. Baseline and sources for authoring

Use the development branch at commit `efeb599bd3d8c1529a6cf22a4bb729dc7e17c09f` as the initial inventory, not as evidence of a fully tested release. Review `README.md`, `ROADMAP.md`, `DEVELOPMENT.md`, `src/desktop.cpp`, `src/hardware_view.hpp`, `include/opa/probe_measurement.hpp`, `include/opa/measurement_csv.hpp`, Deep Capture/validation headers and the reference tests. Refresh this inventory after end-to-end testing, before fixing final defaults, screenshots, sample results and support claims.

Repository: https://github.com/cmcpress/open-plugin-analyzer
