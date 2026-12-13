# Shader array optimizer — experimental review snapshot 0.1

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
