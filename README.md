# Universal Shader Optimiser

**Linux-only · Game-independent shader mathematics · Hardware-adaptive optimisation**

A research project aiming to make Linux gaming more efficient through one common shader optimisation engine. The intended integration is native Vulkan and Direct3D 8–11 via DXVK and Direct3D 12 via VKD3D-Proton. OpenGL/Zink is a follow-on Linux target. Windows and macOS ports are out of scope.

**Status: experimental source snapshot, not yet a system-wide installable release.** Track the [prototype and Linux distribution roadmap](ROADMAP.md) and [live milestone ledger](https://github.com/ThingsCouldGetDicey/shader-array-optimizer/issues/1).

## Initial gaming evidence — Phantom Blade Zero

The original game-specific V4 experiment motivated the universal research. It is not a demonstration of universal activation.

| Recorded metric | Original | V4 session |
|---|---:|---:|
| Median FPS | 35.65 | 38.21 |
| 99th-percentile frame time | 97.39 ms | 57.47 ms |
| 95th-percentile frame time | 48.20 ms | 52.31 ms |
| Samples over 100 ms | 0.877% | 0.0299% |
| Median aggregate CPU load | 24.00% | 14.95% |
| Maximum sampled frame time | 149.16 ms | 447.28 ms |

![Recorded median FPS and P99 frame time, observational sessions](docs/initial-gaming-telemetry.svg)

**Test system:** AMD Ryzen 9 5950X · NVIDIA GeForce RTX 4070 Ti SUPER (16 GB) · 64 GB RAM · Linux (CachyOS) · 2560 × 1440.

These are unmatched observational sessions (1,938 versus 23,418 periodic samples), not a controlled A/B benchmark or proof of causation. P95 and maximum sampled frame time worsened. The original experiment used nine fixed shader replacements. Reported contrast changes remain unresolved. See [recorded results and limitations](RESULTS.md).

Authentic gameplay screenshots will be added after verification of capture provenance and publication rights. No simulated gameplay image is presented as evidence.

## Linux distribution strategy

Start with a portable, reversible user-level Vulkan integration, then provide tested Arch/CachyOS/Manjaro packaging (eventual AUR), Debian/Ubuntu/Mint packages, and separate Fedora/openSUSE RPM builds. Explore immutable distributions, Nix and Flatpak/Steam runtime support. No distribution or package availability is claimed before testing. Package publication requires license and repository compliance.

## Current public source snapshot

A standalone, offline SPIR-V research implementation for removing redundant Function-storage arrays from validated Vulkan 1.3 modules. It does not install a driver, patch games, modify a shader cache, or automatically choose shaders for runtime substitution.

The snapshot reproduces the V4 experimental transformation chain. Later raster and ray-tracing research is deliberately excluded.

## Build

Dependencies: C++17 compiler, CMake 3.18+, compatible SPIRV-Headers and SPIRV-Tools libraries (including optimizer development package), Python 3, spirv-as, spirv-val, glslangValidator. The optional graphics benchmark additionally needs Vulkan headers/loader and a Vulkan 1.3 device.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_GPU_BENCHMARK=ON
    cmake --build build
    ctest --test-dir build --output-on-failure

If the headers are not installed in a standard location, pass -DSPIRV_HEADER_DIR=/path/to/SPIRV-Headers/include/spirv/unified1. Tested with SPIRV-Tools v2026.4.rc2 (ef96ed763) and GCC 16.2.1 on Linux. Other library versions and architectures are not yet qualified.

## Offline operation

    build/shader-array-opt all input.spv candidate.spv

The destination must not already exist. Use trusted local modules only. Validation failures produce an error rather than a candidate. Unsupported shapes are conservatively left unchanged by the relevant pass. The input is not modified. A successful validation is not a semantic-equivalence proof or a performance guarantee.

Selectable stages: uniform, immutable, mutable, uniform-immutable, all. These allow differential testing of individual transformations. The all sequence is uniform-copy/affine index elimination, immutable select-tree promotion, mutable two-cell scalar promotion, standard SSA rewriting and dead-code elimination after mutable promotion.

## Synthetic comparisons

After the structural test, use the generated fixture pair, e.g.:

    build/shader-array-bench build/fixtures/affine-affine-16-plain.spv build/fixtures/affine-affine-16-plain.uniform.candidate.spv 0

The final optional argument is the enumerated Vulkan device index (default 0). Use only the included compatible fragment fixtures with this harness. It compares complete RGBA32F output images bit-for-bit, alternates execution order, varies table data, and records timestamp measurements for four access modes and three draw counts. It is not a game replay. For mutable-array tests use the mutable-updates pair. Close GPU-heavy programs before testing. See TESTING.md.

## Limitations and release status

This is a review snapshot, not a production-ready general optimizer or distributable Proton release. Structural tests and synthetic exact-output comparisons are encouraging, but no universal correctness or performance claim is made. Real-game visual equivalence, workload-specific profitability, production SPIRV-Tools IR integration, robust cache identity, and wider hardware coverage remain outstanding. Do not automatically enable these transformations for all shaders. No proprietary shader modules or game assets are included.

The user reported improved responsiveness and apparent contrast in a V4 game session. The colour change has not been objectively explained and must be investigated before default activation.

Licensing for the standalone snapshot must be selected before public distribution. External dependencies remain under their respective licenses. This source snapshot is published for technical review, not as an upstream-integrated implementation. For contributions to DXIL-SPIRV or VKD3D-Proton, the author must follow the repository's human-submission and disclosure requirements. For SPIRV-Tools, follow the current contributor agreement and contribution guidance.

## Recorded measurements

See [RESULTS.md](RESULTS.md) and the synthetic benchmark CSVs in evidence/.

## Local universal-selection research

The `auto` mode and native candidate API are described in [UNIVERSAL-RESEARCH.md](UNIVERSAL-RESEARCH.md). They perform offline static screening, not automatic runtime deployment or performance certification.
