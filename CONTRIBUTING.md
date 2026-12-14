# Contribution and merge workflow

This repository is a Linux-only, experimental shader optimiser. Submit
reviewable, tested slices tied to the original roadmap rather than treating
a passing static analysis result as prototype completion.

1. Open a non-draft PR with scope, test evidence and limitations. Request an
   actual CodeRabbit review with `@coderabbitai review` when needed. Configure
   the official GitHub App on this repository; the checked-in configuration
   alone does not install it. Resolve actionable comments, explain incompatible
   suggestions with evidence, and request another review after changing code.
2. Run the same quality gate locally and in GitHub Actions. The gate requires
   clang-format, clang-tidy, Ruff lint/format, ShellCheck where shell code
   exists, actionlint, the official CodeRabbit configuration schema, a strict
   native build, and actual CTest and merge-gate negative controls. The
   generated shader byte array in bench/shaders.h is exempt from formatting,
   not compilation. Optional GPU/GFXReconstruct suites require their own
   separate qualification and must not be represented as CI results.
3. Keep C++17 and the C compiler ABI contract. Release ABI-owned output
   using shader_opt_free_v1; the explicit deallocation function is necessary
   for ownership transfer across the C boundary. C++20 ranges suggestions
   are not applicable to this language baseline.
4. Re-request review on the final head, resolve all review threads, and verify
   the current-head Linux quality gate, SonarCloud and CodeRabbit checks.
   Use the CLI merge gate, never an admin/force merge. CodeRabbit's successful
   status alone is insufficient because a skipped review may also report
   success. A real current-head bot approval is required.
5. Verify the merged state and merge commit, reconcile the research branch
   and ledger, then remove only completed worktrees.

## Local quality gate

Install the native build/test dependencies listed in README, plus clang
(including clang-format and clang-tidy), Ruff, ShellCheck, actionlint, Python
PyYAML and jsonschema. The GitHub Actions workflow lists the Arch Linux package
names. Keep the checkout on a volume with adequate free space. The gate accepts only the dedicated build, build-quality, or build-universal directories in that checkout. It fetches the official schema using HTTPS-only transport.

    python scripts/quality_gate.py --build-dir build-quality

Supply --header-dir if the SPIRV-Headers include directory is nonstandard.
Use the same command in CI and locally; failures are not downgraded to warnings.

## CLI merge

    python scripts/merge_ready.py 3
    python scripts/merge_ready.py 3 --merge

Replace 3 with the actual PR number. The first invocation only reports
readiness. The second uses GitHub CLI's exact-head squash merge, without
administrator bypass. If CodeRabbit has not been authorised, its actual
approval is absent, checks are pending or review threads are unresolved,
the command refuses the merge. Do not manufacture approvals or status checks.

Do not publish private paths, raw game shader captures, private telemetry,
personal identifiers or tokens. Do not enable unqualified runtime substitution.
