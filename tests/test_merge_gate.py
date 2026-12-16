"""Negative controls for the review and merge decision; never invoke GitHub."""

import copy
import unittest

from scripts.merge_ready import evaluate

HEAD = "a" * 40
EXPECTED_CHECKS = {
    "Linux quality gate": "github-actions",
    "SonarCloud Code Analysis": "sonarqubecloud",
    "CodeRabbit": "coderabbitai",
}


class MergeGateTests(unittest.TestCase):
    def setUp(self):
        self.pr = {
            "headRefOid": HEAD,
            "state": "OPEN",
            "isDraft": False,
            "baseRefName": "main",
            "mergeStateStatus": "CLEAN",
            "mergeable": "MERGEABLE",
            "reviewDecision": "APPROVED",
            "statusCheckRollup": [],
        }
        self.checks = [
            {
                "id": i,
                "head_sha": HEAD,
                "name": name,
                "app": {"slug": app},
                "status": "completed",
                "conclusion": "success",
            }
            for i, (name, app) in enumerate(EXPECTED_CHECKS.items(), start=1)
        ]
        self.approval = {
            "id": 1,
            "commit_id": HEAD,
            "user": {"login": "coderabbitai[bot]", "type": "Bot"},
            "state": "APPROVED",
        }

    def gate(self, reviews=None, threads=None):
        return evaluate(
            self.pr,
            self.checks,
            [self.approval] if reviews is None else reviews,
            [] if threads is None else threads,
        )

    def test_clean_current_head_can_merge(self):
        self.assertEqual(self.gate(), [])

    def test_skipped_review_status_cannot_approve(self):
        self.assertTrue(self.gate(reviews=[]))

    def test_stale_approval_cannot_merge(self):
        self.approval["commit_id"] = "b" * 40
        self.assertTrue(self.gate())

    def test_spoofed_review_cannot_merge(self):
        self.approval["user"]["type"] = "User"
        self.assertTrue(self.gate())

    def test_later_changes_requested_blocks_merge(self):
        rejected = {**self.approval, "id": 2, "state": "CHANGES_REQUESTED"}
        self.assertTrue(self.gate(reviews=[self.approval, rejected]))

    def test_unresolved_or_unknown_thread_blocks_merge(self):
        self.assertTrue(self.gate(threads=[{"isResolved": False}]))
        self.assertTrue(self.gate(threads=[{}]))

    def test_stale_quality_check_blocks_merge(self):
        self.checks[0]["head_sha"] = "b" * 40
        self.assertTrue(self.gate())

    def test_new_failed_check_overrides_old_success(self):
        newer = copy.deepcopy(self.checks[0])
        newer.update(id=9, conclusion="failure")
        self.checks.append(newer)
        self.assertTrue(self.gate())

    def test_check_app_must_be_authentic(self):
        self.checks[-1]["app"]["slug"] = "other-app"
        self.assertTrue(self.gate())

    def test_draft_or_conflicted_pr_cannot_merge(self):
        self.pr["isDraft"] = True
        self.assertTrue(self.gate())
        self.pr["isDraft"] = False
        self.pr["mergeStateStatus"] = "DIRTY"
        self.assertTrue(self.gate())

    def test_other_failed_check_blocks_merge(self):
        self.pr["statusCheckRollup"] = [
            {"name": "additional check", "status": "COMPLETED", "conclusion": "FAILURE"}
        ]
        self.assertTrue(self.gate())

    def test_missing_or_skipped_required_check_blocks_merge(self):
        original = copy.deepcopy(self.checks)
        for name in EXPECTED_CHECKS:
            for conclusion in (None, "skipped", "failure"):
                with self.subTest(name=name, conclusion=conclusion):
                    self.checks = copy.deepcopy(original)
                    if conclusion is None:
                        self.checks = [c for c in self.checks if c["name"] != name]
                    else:
                        next(c for c in self.checks if c["name"] == name)["conclusion"] = conclusion
                    self.assertTrue(self.gate())


if __name__ == "__main__":
    unittest.main()
