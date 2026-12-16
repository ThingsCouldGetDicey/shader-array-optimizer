import io
import pathlib
import tempfile
import unittest

from cost_oracle import improves

from scripts.quality_gate import verify_ctest
from scripts.run_controls import Result, identities, verify_result


class QualityControls(unittest.TestCase):
    def test_cost_equal_and_tradeoff_reject(self):
        base = (10, 10, 10, 10, 10, 10, 10)
        self.assertFalse(improves(base, base))
        for i in range(7):
            better = list(base)
            better[i] -= 1
            self.assertTrue(improves(tuple(better), base))
            better[(i + 1) % 7] += 1
            self.assertFalse(improves(tuple(better), base))

    def test_ctest_disabled_and_missing_status_reject(self):
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d) / "tests.xml"
            for attr in ('status="disabled"', "", 'status="notrun"'):
                p.write_text(f'<testsuite><testcase name="a" {attr}/></testsuite>')
                with self.assertRaises(RuntimeError):
                    verify_ctest(p, {"a"})
            p.write_text('<testsuite><testcase name="a" status="run"/></testsuite>')
            self.assertEqual(verify_ctest(p, {"a"}), 1)

    def test_python_skip_and_missing_reject(self):
        class Probe(unittest.TestCase):
            def test_good(self):
                pass

            @unittest.skip("negative control")
            def test_skip(self):
                pass

        suite = unittest.defaultTestLoader.loadTestsFromTestCase(Probe)
        ids = list(identities(suite))
        result = unittest.TextTestRunner(stream=io.StringIO(), resultclass=Result).run(suite)
        self.assertFalse(verify_result(result, ids, set(ids)))
        suite = unittest.TestSuite([Probe("test_good")])
        ids = list(identities(suite))
        result = unittest.TextTestRunner(stream=io.StringIO(), resultclass=Result).run(suite)
        self.assertTrue(verify_result(result, ids, set(ids)))
        self.assertFalse(verify_result(result, ids, {"absent"}))


class MergeArchitectureControls(unittest.TestCase):
    def test_unsafe_automatic_merge_is_blocked(self):
        from scripts.merge_ready import automatic_merge_blockers

        self.assertTrue(automatic_merge_blockers())

    def test_protection_must_enforce_required_policy(self):
        import copy

        from scripts.merge_ready import protection_problems

        protection = {
            "required_status_checks": {
                "strict": True,
                "checks": [
                    {"context": "Linux quality gate", "app_id": 15368},
                    {"context": "SonarCloud Code Analysis", "app_id": 12526},
                    {"context": "CodeRabbit", "app_id": 347564},
                ],
            },
            "required_pull_request_reviews": {
                "dismiss_stale_reviews": True,
                "required_approving_review_count": 1,
            },
            "required_conversation_resolution": {"enabled": True},
            "enforce_admins": {"enabled": True},
        }
        self.assertFalse(protection_problems(protection))
        for section, key in [
            ("required_status_checks", "strict"),
            ("required_pull_request_reviews", "dismiss_stale_reviews"),
            ("required_conversation_resolution", "enabled"),
            ("enforce_admins", "enabled"),
        ]:
            changed = copy.deepcopy(protection)
            changed[section][key] = False
            self.assertTrue(protection_problems(changed))
        protection["required_status_checks"]["checks"].pop()
        self.assertTrue(protection_problems(protection))

    def test_workflow_identity_and_steps_required(self):
        import copy

        from scripts.merge_ready import quality_run_problems

        head = "a" * 40
        pr = {"number": 3, "headRefOid": head}
        check = {"id": 12, "check_suite": {"id": 13}}
        run = {
            "path": ".github/workflows/quality.yml",
            "event": "pull_request",
            "head_sha": head,
            "status": "completed",
            "conclusion": "success",
            "check_suite_id": 13,
            "pull_requests": [{"number": 3, "head": {"sha": head}, "base": {"ref": "main"}}],
        }
        jobs = [
            {
                "id": 12,
                "head_sha": head,
                "status": "completed",
                "conclusion": "success",
                "steps": [
                    {"name": name, "status": "completed", "conclusion": "success"}
                    for name in (
                        "Install native Linux build and lint dependencies",
                        "Checkout",
                        "Trust only this checkout in the container",
                        "Lint, compile, analyse and test",
                    )
                ],
            }
        ]
        self.assertFalse(quality_run_problems(pr, check, run, jobs))
        for field, value in (
            ("path", ".github/workflows/other.yml"),
            ("event", "push"),
            ("head_sha", "b" * 40),
            ("check_suite_id", 99),
        ):
            altered = {**run, field: value}
            self.assertTrue(quality_run_problems(pr, check, altered, jobs))
        bad = copy.deepcopy(run)
        bad["pull_requests"][0]["base"]["ref"] = "other"
        self.assertTrue(quality_run_problems(pr, check, bad, jobs))
        jobs[0]["steps"].pop()
        self.assertTrue(quality_run_problems(pr, check, run, jobs))

    def test_select_pr_run_ignores_verified_manual_not_failed_pr(self):
        from scripts.merge_ready import quality_run_problems, select_pr_quality

        head = "a" * 40
        pr = {"number": 3, "headRefOid": head, "baseRefName": "main"}

        def check(i):
            return {
                "id": i,
                "head_sha": head,
                "name": "Linux quality gate",
                "app": {"slug": "github-actions"},
                "check_suite": {"id": i},
            }

        def run(i, event):
            return {
                "id": i,
                "path": ".github/workflows/quality.yml",
                "head_sha": head,
                "check_suite_id": i,
                "event": event,
                "status": "completed",
                "conclusion": "success",
                "pull_requests": [{"number": 3, "head": {"sha": head}, "base": {"ref": "main"}}],
            }

        runs = {1: run(1, "pull_request"), 2: run(2, "workflow_dispatch")}

        def lookup(c):
            return runs[c["id"]]

        selected, evidence = select_pr_quality(pr, [check(1), check(2)], lookup)
        self.assertEqual(selected["id"], 1)
        self.assertEqual(evidence["event"], "pull_request")
        runs[3] = {**run(3, "pull_request"), "conclusion": "failure"}
        selected, evidence = select_pr_quality(pr, [check(1), check(2), check(3)], lookup)
        self.assertEqual(selected["id"], 3)
        jobs = [
            {
                "id": 3,
                "head_sha": head,
                "status": "completed",
                "conclusion": "success",
                "steps": [
                    {"name": name, "status": "completed", "conclusion": "success"}
                    for name in (
                        "Install native Linux build and lint dependencies",
                        "Checkout",
                        "Trust only this checkout in the container",
                        "Lint, compile, analyse and test",
                    )
                ],
            }
        ]
        self.assertFalse(
            quality_run_problems(pr, selected, {**evidence, "conclusion": "success"}, jobs)
        )
        self.assertTrue(quality_run_problems(pr, selected, evidence, jobs))
        runs[4] = {**run(4, "workflow_dispatch"), "check_suite_id": 999}
        with self.assertRaises(ValueError):
            select_pr_quality(pr, [check(1), check(4)], lookup)
        with self.assertRaises(ValueError):
            select_pr_quality(pr, [check(2)], lookup)

    def test_verified_pr_check_is_used_by_required_evaluator(self):
        from scripts.merge_ready import check_problems, pr_check_inventory

        head = "a" * 40
        linux = {
            "name": "Linux quality gate",
            "app": {"slug": "github-actions"},
            "head_sha": head,
            "status": "completed",
            "conclusion": "success",
            "id": 1,
        }
        newer_manual = {**linux, "id": 4, "conclusion": "failure"}
        sonar = {
            **linux,
            "id": 2,
            "name": "SonarCloud Code Analysis",
            "app": {"slug": "sonarqubecloud"},
        }
        rabbit = {**linux, "id": 3, "name": "CodeRabbit", "app": {"slug": "coderabbitai"}}
        all_checks = [linux, newer_manual, sonar, rabbit]
        self.assertTrue(check_problems(head, all_checks))
        self.assertEqual(check_problems(head, pr_check_inventory(all_checks, linux)), [])
        self.assertTrue(check_problems(head, pr_check_inventory(all_checks, None)))
        self.assertTrue(
            check_problems(
                head,
                pr_check_inventory(
                    [linux, newer_manual, {**sonar, "conclusion": "failure"}, rabbit], linux
                ),
            )
        )

    def test_shared_head_distinguishes_other_pr_from_ambiguous_run(self):
        from scripts.merge_ready import select_pr_quality

        head = "a" * 40
        pr = {"number": 3, "headRefOid": head, "baseRefName": "main"}

        def check(i):
            return {
                "id": i,
                "name": "Linux quality gate",
                "app": {"slug": "github-actions"},
                "head_sha": head,
                "check_suite": {"id": i},
            }

        def association(number, base):
            return {"number": number, "head": {"sha": head}, "base": {"ref": base}}

        def run(i, prs):
            return {
                "id": i,
                "path": ".github/workflows/quality.yml",
                "event": "pull_request",
                "head_sha": head,
                "check_suite_id": i,
                "pull_requests": prs,
            }

        runs = {1: run(1, [association(3, "main")]), 2: run(2, [association(4, "other")])}

        def lookup(c):
            return runs[c["id"]]

        self.assertEqual(select_pr_quality(pr, [check(1), check(2)], lookup)[0]["id"], 1)
        for ambiguous in (
            [],
            [association(3, "other")],
            [{"number": 4, "head": {"sha": head}}],
            [association(3, "main"), association(3, "other")],
        ):
            runs[2] = run(2, ambiguous)
            with self.subTest(ambiguous=ambiguous), self.assertRaises(ValueError):
                select_pr_quality(pr, [check(1), check(2)], lookup)

    def test_suite_scoped_inventory_reaches_older_required_check(self):
        from scripts.merge_ready import read_check_inventory

        head = "a" * 40
        app = {"slug": "github-actions"}
        suites = [
            {"id": i, "head_sha": head, "app": {"slug": "unrelated"}} for i in range(2, 1003)
        ] + [{"id": 1, "head_sha": head, "app": app}]
        run = {
            "id": 10,
            "head_sha": head,
            "check_suite": {"id": 1},
            "app": app,
            "name": "Linux quality gate",
        }

        def fetch(endpoint):
            if "/commits/" in endpoint:
                self.assertIn("/check-suites?", endpoint)
                return [
                    {"total_count": len(suites), "check_suites": suites[i : i + 100]}
                    for i in range(0, len(suites), 100)
                ]
            self.assertIn("/check-suites/1/check-runs?filter=all", endpoint)
            return [{"total_count": 1, "check_runs": [run]}]

        self.assertEqual(read_check_inventory(head, fetch), [run])

        def truncated(endpoint):
            result = fetch(endpoint)
            return result[:-1] if "/commits/" in endpoint else result

        with self.assertRaises(ValueError):
            read_check_inventory(head, truncated)

        def wrong_suite(endpoint):
            if "/commits/" in endpoint:
                return fetch(endpoint)
            return [{"total_count": 1, "check_runs": [{**run, "check_suite": {"id": 2}}]}]

        with self.assertRaises(ValueError):
            read_check_inventory(head, wrong_suite)

    def test_suite_metadata_changes_do_not_hide_required_evidence_changes(self):
        from scripts.merge_ready import read_check_inventory

        head = "a" * 40
        app = {"slug": "github-actions"}
        required = {"id": 1, "head_sha": head, "app": app, "status": "completed"}
        other = {"id": 2, "head_sha": head, "app": {"slug": "unrelated"}, "status": "queued"}
        run = {
            "id": 10,
            "head_sha": head,
            "app": app,
            "check_suite": {"id": 1},
            "name": "Linux quality gate",
            "status": "completed",
            "conclusion": "success",
        }

        def collect(membership_change=False, evidence_change=False):
            count = {"suite": 0, "runs": 0}

            def fetch(endpoint):
                if "/commits/" in endpoint:
                    count["suite"] += 1
                    rows = [required, other]
                    if count["suite"] == 2:
                        rows = [required, {**other, "status": "completed"}]
                        if membership_change:
                            rows.pop()
                    return [{"total_count": len(rows), "check_suites": rows}]
                count["runs"] += 1
                result = run
                if count["runs"] == 2 and evidence_change:
                    result = {**run, "conclusion": "failure"}
                return [{"total_count": 1, "check_runs": [result]}]

            return read_check_inventory(head, fetch)

        self.assertEqual(collect(), [run])
        for kwargs in ({"membership_change": True}, {"evidence_change": True}):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                collect(**kwargs)

    def test_only_proven_unrelated_run_progress_is_ignored(self):
        from scripts.merge_ready import LINUX_GATE, QUALITY_PATH, read_check_inventory

        head = "b" * 40
        pr = {"number": 3, "baseRefName": "main", "headRefOid": head}
        suite = {"id": 7, "head_sha": head, "app": {"slug": "github-actions"}}
        job = {**suite, "id": 8, "check_suite": {"id": 7}, "name": LINUX_GATE, "status": "queued"}
        action = {
            "path": QUALITY_PATH,
            "check_suite_id": 7,
            "head_sha": head,
            "event": "workflow_dispatch",
        }

        def collect(run, **changes):
            reads = iter([job, {**job, "status": "completed", "conclusion": "failure", **changes}])

            def fetch(endpoint):
                if "/commits/" in endpoint:
                    return [{"total_count": 1, "check_suites": [suite]}]
                return [{"total_count": 1, "check_runs": [next(reads)]}]

            return read_check_inventory(head, fetch, pr=pr, lookup=lambda check: run)

        other = {"number": 4, "head": {"sha": head}, "base": {"ref": "main"}}
        for event in ("workflow_dispatch", "push"):
            self.assertEqual(len(collect({**action, "event": event})), 1)
        self.assertEqual(
            len(collect({**action, "event": "pull_request", "pull_requests": [other]})), 1
        )
        for override in (
            {"head_sha": "c" * 40},
            {"check_suite_id": 8},
            {"path": "wrong"},
            {"event": "unknown"},
            {"event": "pull_request"},
            {"event": "pull_request", "pull_requests": [{**other, "number": 3}]},
        ):
            with self.subTest(override=override), self.assertRaises(ValueError):
                collect({**action, **override})
        with self.assertRaises(ValueError):
            collect(action, details_url="changed")

    def test_preflight_tracks_manual_identity_without_its_progress(self):
        from contextlib import redirect_stdout
        from unittest.mock import patch

        from scripts import merge_ready as gate

        head = "e" * 40
        linux = {
            "id": 1,
            "name": gate.LINUX_GATE,
            "head_sha": head,
            "app": {"slug": "github-actions"},
            "check_suite": {"id": 5},
            "status": "completed",
            "conclusion": "success",
        }
        url = f"https://github.com/{gate.REPO}/actions/runs/99/job/2"
        manual = {**linux, "id": 2, "details_url": url, "status": "in_progress"}
        checks = [linux, manual] + [
            {**linux, "id": i, "app": {"slug": gate.REQUIRED[name]}, "name": name}
            for i, name in enumerate(("CodeRabbit", "SonarCloud Code Analysis"), 3)
        ]
        proof = {
            "path": gate.QUALITY_PATH,
            "event": "workflow_dispatch",
            "id": 99,
            "head_sha": head,
            "check_suite_id": 5,
        }
        row = {
            "__typename": "CheckRun",
            "workflowName": "Linux quality",
            "name": gate.LINUX_GATE,
            "detailsUrl": url,
            "status": "IN_PROGRESS",
        }
        done = {**row, "status": "COMPLETED", "conclusion": "FAILURE", "completedAt": "later"}
        pr = {
            "number": 3,
            "headRefOid": head,
            "baseRefName": "main",
            "state": "OPEN",
            "isDraft": False,
            "mergeable": "MERGEABLE",
            "mergeStateStatus": "CLEAN",
            "reviewDecision": "APPROVED",
        }
        review = {
            "id": 8,
            "commit_id": head,
            "user": {"login": gate.RABBIT, "type": "Bot"},
            "state": "APPROVED",
        }

        def preflight(first, last, **changes):
            reads = iter(
                [{**pr, "statusCheckRollup": first}, {**pr, "statusCheckRollup": last, **changes}]
            )

            def reply(*args):
                if args[0] == "pr":
                    return next(reads)
                if args[-1].endswith("/protection"):
                    return {}
                self.assertEqual(args[-1], f"repos/{gate.REPO}/actions/runs/99")
                return proof

            with (
                patch("sys.argv", ["merge_ready.py", "3"]),
                patch.object(gate, "gh", side_effect=reply),
                patch.object(gate, "read_check_inventory", return_value=checks),
                patch.object(gate, "pages", return_value=[[review]]),
                patch.object(gate, "read_threads", return_value=[]),
                patch.object(gate, "hosted_quality_evidence", return_value=(linux, [])),
                patch.object(gate, "protection_problems", return_value=[]),
                redirect_stdout(io.StringIO()),
            ):
                return gate.main()

        import subprocess

        successful = {**done, "conclusion": "SUCCESS"}
        with patch.object(
            gate, "quality_check_run", side_effect=AssertionError("unnecessary read")
        ):
            self.assertEqual(preflight([successful], [successful]), 0)
        for exc in (
            subprocess.TimeoutExpired("gh", 1),
            subprocess.CalledProcessError(1, "gh"),
            ValueError("invalid"),
        ):
            with patch.object(gate, "quality_check_run", side_effect=exc):
                self.assertEqual(preflight([row], [done]), 1)
                self.assertEqual(preflight([done], [done]), 1)
        self.assertEqual(preflight([successful], [done]), 0)
        self.assertEqual(preflight([row], [done]), 0)
        self.assertEqual(preflight([done], [done]), 0)
        self.assertEqual(preflight([row], []), 1)
        self.assertEqual(preflight([row], [done], reviewDecision="CHANGES_REQUESTED"), 1)
        for bad in (
            [row, row],
            [{**row, "detailsUrl": url + "0"}],
            [{**row, "name": "Other"}],
            [row, {"state": "FAILURE", "context": "ci"}],
        ):
            self.assertEqual(preflight(bad, bad), 1)
