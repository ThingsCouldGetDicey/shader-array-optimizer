"""Fail closed if any discovered regression control is skipped or missing."""

import sys
import unittest

# Independent baseline: removing the implementation or a test must not pass.
REQUIRED_IDS = {
    "test_merge_gate.MergeGateTests." + name
    for name in (
        "test_clean_current_head_can_merge",
        "test_skipped_review_status_cannot_approve",
        "test_stale_approval_cannot_merge",
        "test_spoofed_review_cannot_merge",
        "test_later_changes_requested_blocks_merge",
        "test_unresolved_or_unknown_thread_blocks_merge",
        "test_stale_quality_check_blocks_merge",
        "test_new_failed_check_overrides_old_success",
        "test_check_app_must_be_authentic",
        "test_draft_or_conflicted_pr_cannot_merge",
        "test_other_failed_check_blocks_merge",
        "test_missing_or_skipped_required_check_blocks_merge",
    )
}
REQUIRED_IDS |= {
    "test_quality_controls.QualityControls." + name
    for name in (
        "test_cost_equal_and_tradeoff_reject",
        "test_ctest_disabled_and_missing_status_reject",
        "test_python_skip_and_missing_reject",
    )
}
REQUIRED_IDS |= {
    "test_quality_controls.MergeArchitectureControls." + name
    for name in (
        "test_unsafe_automatic_merge_is_blocked",
        "test_protection_must_enforce_required_policy",
        "test_workflow_identity_and_steps_required",
        "test_select_pr_run_ignores_verified_manual_not_failed_pr",
        "test_verified_pr_check_is_used_by_required_evaluator",
        "test_shared_head_distinguishes_other_pr_from_ambiguous_run",
        "test_suite_scoped_inventory_reaches_older_required_check",
        "test_suite_metadata_changes_do_not_hide_required_evidence_changes",
        "test_only_proven_unrelated_run_progress_is_ignored",
        "test_preflight_tracks_manual_identity_without_its_progress",
    )
}


def identities(suite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from identities(item)
        else:
            yield item.id()


class Result(unittest.TextTestResult):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.passed_ids = []

    def addSuccess(self, test):
        super().addSuccess(test)
        self.passed_ids.append(test.id())


def verify_result(result, discovered, required):
    return (
        len(discovered) == len(set(discovered))
        and required.issubset(discovered)
        and result.wasSuccessful()
        and not result.skipped
        and not result.expectedFailures
        and not result.unexpectedSuccesses
        and sorted(result.passed_ids) == sorted(discovered)
    )


def main():
    suite = unittest.defaultTestLoader.discover("tests", pattern="test_*.py")
    discovered = list(identities(suite))
    result = unittest.TextTestRunner(resultclass=Result, verbosity=2).run(suite)
    if not verify_result(result, discovered, REQUIRED_IDS):
        print("Required Python controls missing, skipped, duplicated or failed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
