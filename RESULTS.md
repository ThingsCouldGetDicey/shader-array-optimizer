# Reproducible measurements (experimental v0.1)

## Controlled synthetic fixture

Environment: Linux, NVIDIA RTX 4070 Ti SUPER, driver 620.85.02, SPIRV-Tools v2026.4.rc2 ef96ed763; Vulkan 1.3, 960x540 RGBA32F render target. Fixture has a complete fixed-trip uniform-buffer copy (162 scalar cells), packed indexing and 12 Function-storage arrays. Both original and standard -O retain 12 arrays; the uniform/affine prototype removes all 12. All modules pass spirv-val. Independent validation-layer run: 120 dispatch/draw batches, 60 bit-exact image pairs, no reported VUID. Three paired timing runs per baseline (original and standard -O): 720 additional batches, 360 exact image pairs. Alternating order, five trials, first trial excluded from timing summary, 1/4/12 draws. Different access modes; the harness varies uniform values per trial. These are shader-heavy synthetic workloads, not a prediction of game speedup.

| Comparator | Mode | Draws | Baseline median ms | Candidate median ms | Median paired time reduction |
|---|---:|---:|---:|---:|---:|
| original | 0 | 12 | 3.787920 | 0.428976 | 88.63% |
| original | 1 | 12 | 3.559632 | 0.429216 | 87.90% |
| original | 2 | 12 | 3.563312 | 0.429200 | 87.95% |
| original | 3 | 12 | 4.666736 | 1.518672 | 67.52% |
| standard_O | 0 | 12 | 4.034304 | 0.428960 | 89.33% |
| standard_O | 1 | 12 | 3.728432 | 0.429344 | 88.43% |
| standard_O | 2 | 12 | 3.760480 | 0.429440 | 88.46% |
| standard_O | 3 | 12 | 4.889440 | 1.487968 | 69.22% |

All timing samples and per-mode/draw results are in evidence/. Reproduce using the README build and tests, then run the candidate against the original or the standard optimizer output.

## Private real-shader compile-only results

Nine eligible fragment modules captured from a DirectX 12 title were used privately, not redistributed. The full V4 transformation removed 16 Function arrays per module, with median 43.01% smaller NVIDIA machine-code binaries (33.71–47.08% range) in a compatible fragment-library superset harness. Actual linked game pipelines were not replayed; register usage and local-memory statistics were mixed after the final scalar promotion. The final scalar-promotion stage alone showed near-parity execution time in the isolated update fixture. The full standalone tool reproduced all nine V4 module outputs byte-for-byte.

## Observational game telemetry

Phantom Blade Zero, 1440p, RTX 4070 Ti SUPER, Ryzen 9 5950X. Game graphics configuration unchanged. V4 session completed normally, duration 2393.754s, all nine exact-match fragment replacements confirmed (14 applications), zero logged substitution fallbacks or device loss/removal messages. Controller responsiveness improved subjectively and the user completed the game. The user also noticed a change in apparent contrast/clarity: this is an unresolved visual-equivalence concern, not evidence that output quality improved objectively.

| Metric | Original session | V4 completed session |
|---|---:|---:|
| Logged session duration (s) | 243.912 | 2393.754 |
| Valid sampled observations | 1938 | 23418 |
| Median FPS | 35.65 | 38.21 |
| P95 frame time (ms) | 48.20 | 52.31 |
| P99 frame time (ms) | 97.39 | 57.47 |
| Samples >100ms | 17 / 1938 (0.877%) | 7 / 23418 (0.0299%) |
| Maximum observed frame time (ms) | 149.16 | 447.28 |
| Median aggregate CPU load | 24.00% | 14.95% |
| Median kernel-event-to-XInput matched latency (ms) | 14.25 | 11.21 |

Filter: samples after 50 seconds, positive FPS and positive frame times below 10,000ms. These are periodic MangoHud samples, not a census of frames. Different scenes, session lengths, and background load; cannot establish causal FPS/CPU or input-latency gains. Input metric is not switch-to-photon latency. No raw game logs, shader captures, user configuration or personal data published. GPU-bound subset V4: 22,160 samples, median 37.58 FPS, P99 57.55ms, 5 samples >100ms. Original GPU-bound subset: 1,887 samples, median 35.65 FPS, P99 97.94ms, 17 samples >100ms.

## Status

AI-assisted experimental prototype for human technical review. No automatic driver integration, semantic-equivalence certification or universal profitability claim. Further correctness testing, pipeline replay, cross-vendor tests and production IR integration needed. Licensing/CLA approval remains for the author; publication is for review, not a grant of an additional open-source licence.
