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
   Use the CLI readiness check; never an admin/force merge. CodeRabbit's successful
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
A PR can change its own source, build scripts and tests; run its gate only in
an isolated unprivileged build environment without GitHub credentials or
unrelated private data. Do not use a privileged maintainer environment to
execute code from an untrusted PR.

## CLI readiness and merge

**Trust boundary:** never run PR-controlled repository code under a privileged
GitHub credential. Perform the readiness read from a separate, trusted copy of
the verifier at a specific maintainer-reviewed revision, outside the PR
checkout, using only the necessary read permissions. Until the first verifier
revision has been independently reviewed and admitted as trusted, have the
authorised administrator inspect the required GitHub checks and protection
directly in GitHub rather than running the PR's verifier. Inspect changes to
the verifier independently before updating that trusted copy. Do not use
the PR's own configuration or a credential stored in its worktree.

From the trusted verifier directory:

    python scripts/merge_ready.py 3

Replace 3 with the actual PR number. The CLI checks review and check provenance,
the exact Actions workflow/run and completed job steps, and live branch protection.
Branch protection verification requires an existing credential with repository Administration read access. If a maintainer lacks that access, an authorised repository administrator must perform this prerequisite; do not grant broader permissions just to run the checker.
This is advisory: a PR may modify its own workflow or gate, so the check is not
independent proof of policy execution. Policy changes must be independently
reviewed, including the actual test and lint invocation. GitHub enforces its
configured branch rules at merge time, but its head-match merge API does not bind
the expected destination or require a particular bot's approval atomically.
Consequently the --merge option fails closed; it never submits a merge.
Use the native GitHub PR interface only after a maintainer verifies the intended
base, policy, current approval, and checks. Do not bypass branch protection.
Unattended merge needs an independently governed quality workflow and a native
merge mechanism enforcing the required base and review identity at decision time.

Do not publish private paths, raw game shader captures, private telemetry,
personal identifiers or tokens. Do not enable unqualified runtime substitution.
