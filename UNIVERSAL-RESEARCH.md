# Universal shader optimizer research — 2026-12-13

Experimental research implementation; not suitable for production activation. No game name, hash allowlist, or per-game setting is used by `auto` candidate discovery. Valid input is screened by instruction/array structure, then combinations of the uniform, immutable and mutable passes are evaluated. Candidates must validate and improve a static Pareto cost vector (words, function instruction count, loop count, loads, stores, access chains and local arrays). The original is retained otherwise. Standard interface-preserving DCE, local redundancy elimination and simplification may improve candidates. The vector is a screening heuristic, NOT a GPU performance proof; static counts cannot model dynamic execution, register pressure, memory stalls or compiler backend behavior.

The C ABI in `src/compiler_api.h` provides a native in-process candidate API with caller-owned input, explicit candidate ownership, validation and failure fallback. This is not yet a VKD3D/Proton or driver integration, and no deployment or cache change has been made. Runtime integration needs exact SPIR-V compiler/cache identity (input digest, optimizer revision, target environment, driver/device and relevant pipeline state), audit-only first, plus measured/qualified activation rather than static screening alone. Locally reported (not independently verified from this revision): median CLI wall time ~24 ms on 16 raw captured reference modules; optimize compile overhead before runtime use. Seven of 16 raw captured modules were selected without names/hashes, all validated; nine unchanged. Nine already-optimized intermediate modules were all rejected by the static screen; do not confuse those with raw captures. Private shader binaries are not included in tracked changes.

Verification: 22 structural cases (14 candidates, 8 unchanged), 22 deterministic repeats, ABI results match CLI, invalid arguments/invalid module fallback tested. Strict native build and 2/2 CTest suites pass. Locally reported, not independently verified by the public revision: on RTX 4070 Ti SUPER, 480 exact paired images across two fixtures (120 pairs under validation, 360 timing pairs); 540 additional exact pairs across three other affine fixtures. No validation errors in the dedicated validation runs. Timings are GPU timestamp brackets, not FPS. Discard trial 0, group by mode and draw count. At 12 draws, 162-cell affine plain median paired reductions 67.25–88.76%, wrap 66.79–88.69%; 90-cell plain/wrap and mutable fixture approximately parity. Historical different 90-cell workload regressed significantly: do not infer universal profitability. The underlying CSVs and JSON summaries are not included in this public revision; these figures are historical local observations, not reproducible release evidence. The separately tracked evidence/paired-results.json describes different historical workloads. No proprietary captures are published.

Frame-efficiency target: observed 38.21 median FPS corresponds to 26.17ms reciprocal; 60 FPS implies 16.67ms, about 9.5ms or 36.3% less frame time if comparable. GPU timestamp and critical-path evidence must isolate shader ALU/memory, ray traversal, barriers, dispatch/CPU submission and GPU idle. Use matched replay or scenes and output comparison, P50/P95/P99, no quality changes. Not a guarantee of 60 FPS. No new full-game FPS measurement, real visual equivalence, other GPU qualification or production integration established. Prior V4 appearance difference remains unresolved. This slice is intended for technical review, not production deployment.

## Reusing validated transformations

Automatic search evaluates the seven nonempty subsets of the three passes
in increasing mask order. It retains each distinct validated intermediate
only for the current input. Removing the highest bit gives the prefix to
reuse. A failed prefix has no legal continuation. If two prefixes produce
identical words, applying the same remaining passes gives identical words
again, with the earlier mask winning ties. No cross-input cache is involved.

The structural suite compares module bytes, first masks and transformation
counters against restarting the explicit passes from the input. It also
links three synthetic entry points with spirv-link and requires all seven
distinct candidates. This checks search equivalence. Hardware profitability
and visual correctness still need separate measurements.
