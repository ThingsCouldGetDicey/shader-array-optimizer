#!/usr/bin/env python3
"""Report review readiness; refuse unsafe unattended merge transitions."""

import argparse
import json
import re
import subprocess
import sys

REPO = "ThingsCouldGetDicey/shader-array-optimizer"
LINUX_GATE = "Linux quality gate"
REQUIRED = {
    LINUX_GATE: "github-actions",
    "SonarCloud Code Analysis": "sonarqubecloud",
    "CodeRabbit": "coderabbitai",
}
RABBIT = "coderabbitai[bot]"


def gh(*args):
    result = subprocess.run(["gh", *args], check=True, text=True, capture_output=True, timeout=60)
    return json.loads(result.stdout)


def pages(endpoint):
    return gh("api", "--paginate", "--slurp", endpoint)


def complete_inventory(endpoint, key, fetch_pages):
    """Reject pagination gaps, inconsistent totals and duplicated identities."""
    expected = None
    inventory = {}
    for page in fetch_pages(endpoint):
        total = page.get("total_count")
        rows = page.get(key)
        if type(total) is not int or total < 0 or not isinstance(rows, list):
            raise ValueError("Invalid GitHub check inventory")
        if expected is not None and expected != total:
            raise ValueError("GitHub check inventory changed during pagination")
        expected = total
        for row in rows:
            ident = row.get("id")
            if type(ident) is not int or ident <= 0 or ident in inventory:
                raise ValueError("Duplicate or invalid GitHub check identity")
            inventory[ident] = row
    if expected is None or len(inventory) != expected:
        raise ValueError("Incomplete GitHub check inventory; readiness cannot be established")
    return list(inventory.values())


def read_suite_runs(head, suites, fetch_pages):
    inventory = {}
    for suite in suites:
        if suite.get("head_sha") != head:
            raise ValueError("Check suite head mismatch")
        app = (suite.get("app") or {}).get("slug")
        if app not in REQUIRED.values():
            continue
        ident = suite["id"]
        runs = complete_inventory(
            f"repos/{REPO}/check-suites/{ident}/check-runs?filter=all&per_page=100",
            "check_runs",
            fetch_pages,
        )
        for run in runs:
            if (
                run.get("head_sha") != head
                or (run.get("check_suite") or {}).get("id") != ident
                or (run.get("app") or {}).get("slug") != app
                or run["id"] in inventory
            ):
                raise ValueError("Check run provenance mismatch")
            inventory[run["id"]] = run
    return inventory


def run_identity(run):
    return (
        run.get("head_sha"),
        (run.get("app") or {}).get("slug"),
        (run.get("check_suite") or {}).get("id"),
        run.get("name"),
        run.get("details_url"),
    )


def unrelated_quality_job(head, pr, lookup, run):
    # Missing provenance cannot excuse a status change.
    return (
        pr is not None
        and pr.get("headRefOid") == head
        and lookup is not None
        and (run.get("app") or {}).get("slug") == "github-actions"
        and run.get("name") == LINUX_GATE
        and not quality_applies(pr, run, lookup(run))
    )


def read_check_inventory(head, fetch_pages=pages, *, pr=None, lookup=None):
    """Enumerate suites first, avoiding the commit check-run suite limit."""
    if not re.fullmatch(r"[a-f0-9]{40}", head):
        raise ValueError("Invalid commit identity")
    endpoint = f"repos/{REPO}/commits/{head}/check-suites?per_page=100"
    suites = complete_inventory(endpoint, "check_suites", fetch_pages)
    inventory = read_suite_runs(head, suites, fetch_pages)
    # Detect suites added or removed while their runs were being read.
    again = complete_inventory(endpoint, "check_suites", fetch_pages)

    def suite_identities(rows):
        return {
            row["id"]: (row.get("head_sha"), (row.get("app") or {}).get("slug")) for row in rows
        }

    if suite_identities(suites) != suite_identities(again):
        raise ValueError("GitHub check suites changed during inspection")
    latest = read_suite_runs(head, again, fetch_pages)
    if inventory.keys() != latest.keys():
        raise ValueError("Check run inventory changed during inspection")
    for key, run in latest.items():
        previous = inventory[key]
        if run_identity(previous) != run_identity(run):
            raise ValueError("Required check identity changed during inspection")
        changed = any(run.get(field) != previous.get(field) for field in ("status", "conclusion"))
        if changed and not unrelated_quality_job(head, pr, lookup, run):
            raise ValueError("Required check evidence changed during inspection")
    return list(latest.values())


def pr_problems(pr):
    problems = []
    if not pr.get("headRefOid") or pr.get("state") != "OPEN" or pr.get("isDraft") is not False:
        problems.append("PR must be open, non-draft and identify its head")
    if pr.get("baseRefName") != "main":
        problems.append("PR must target main")
    if pr.get("mergeStateStatus") != "CLEAN" or pr.get("mergeable") != "MERGEABLE":
        problems.append("GitHub does not report a clean merge")
    if pr.get("reviewDecision") in ("CHANGES_REQUESTED", "REVIEW_REQUIRED"):
        problems.append("GitHub review requirements are outstanding")
    return problems


def check_problems(head, checks):
    problems = []
    for name, app in REQUIRED.items():
        matches = [
            check
            for check in checks
            if check.get("head_sha") == head
            and check.get("name") == name
            and (check.get("app") or {}).get("slug") == app
        ]
        latest = max(matches, key=lambda check: check["id"], default=None)
        if (
            latest is None
            or latest.get("status") != "completed"
            or latest.get("conclusion") != "success"
        ):
            problems.append(f"Missing or unsuccessful current-head check: {name}")
    return problems


def review_problems(head, reviews, threads):
    problems = []
    # Skipped or rate-limited reviews can report successful checks.
    rabbit = [
        review
        for review in reviews
        if review.get("commit_id") == head
        and (review.get("user") or {}).get("login") == RABBIT
        and (review.get("user") or {}).get("type") == "Bot"
        and review.get("state") in ("APPROVED", "CHANGES_REQUESTED", "DISMISSED")
    ]
    latest = max(rabbit, key=lambda review: review["id"], default=None)
    if latest is None or latest.get("state") != "APPROVED":
        problems.append("No current-head CodeRabbit approval")
    if any(thread.get("isResolved") is not True for thread in threads):
        problems.append("Unresolved review threads")
    return problems


def rollup_problems(rollup):
    problems = []
    for check in rollup:
        state = check.get("state")
        if state is not None:
            if state != "SUCCESS":
                problems.append(f"Outstanding status: {check.get('context', 'unknown')}")
        elif check.get("status") != "COMPLETED" or check.get("conclusion") not in (
            "SUCCESS",
            "SKIPPED",
            "NEUTRAL",
        ):
            problems.append(f"Outstanding check: {check.get('name', 'unknown')}")
    return problems


def evaluate(pr, checks, reviews, threads):
    """Return blocking reasons. Missing/stale/skipped evidence is not success."""
    head = pr.get("headRefOid")
    return (
        pr_problems(pr)
        + check_problems(head, checks)
        + review_problems(head, reviews, threads)
        + rollup_problems(pr.get("statusCheckRollup", []))
    )


def read_threads(number, head):
    owner, name = REPO.split("/")
    cursor = None
    result = []
    while True:
        query = (
            f"query {{ repository(owner: {json.dumps(owner)}, name: {json.dumps(name)}) {{"
            f" pullRequest(number: {number}) {{ headRefOid"
            f" reviewThreads(first: 100, after: {json.dumps(cursor)}) {{"
            " nodes { isResolved } pageInfo { hasNextPage endCursor } } } } }"
        )
        data = gh("api", "graphql", "-f", "query=" + query)
        pr = data["data"]["repository"]["pullRequest"]
        if pr["headRefOid"] != head:
            raise RuntimeError("PR head changed during review-thread verification")
        threads = pr["reviewThreads"]
        result.extend(threads["nodes"])
        if not threads["pageInfo"]["hasNextPage"]:
            return result
        next_cursor = threads["pageInfo"]["endCursor"]
        if not next_cursor or next_cursor == cursor:
            raise RuntimeError("Invalid review-thread pagination")
        cursor = next_cursor


PROTECTED_CHECKS = {
    (LINUX_GATE, 15368),
    ("SonarCloud Code Analysis", 12526),
    ("CodeRabbit", 347564),
}
QUALITY_PATH = ".github/workflows/quality.yml"
QUALITY_STEPS = {
    "Install native Linux build and lint dependencies",
    "Checkout",
    "Trust only this checkout in the container",
    "Lint, compile, analyse and test",
}


def protection_problems(protection):
    status = protection.get("required_status_checks") or {}
    checks = {(c.get("context"), c.get("app_id")) for c in status.get("checks", [])}
    review = protection.get("required_pull_request_reviews") or {}
    if (
        not PROTECTED_CHECKS.issubset(checks)
        or status.get("strict") is not True
        or review.get("dismiss_stale_reviews") is not True
        or review.get("required_approving_review_count", 0) < 1
        or (protection.get("required_conversation_resolution") or {}).get("enabled") is not True
        or (protection.get("enforce_admins") or {}).get("enabled") is not True
    ):
        return ["Required GitHub branch protection is missing or weakened"]
    return []


def quality_run_problems(pr, check, run, jobs):
    """Bind hosted evidence to its actual workflow and run; not independent policy."""
    head = pr["headRefOid"]
    matching_pr = any(
        p.get("number") == pr["number"]
        and (p.get("head") or {}).get("sha") == head
        and (p.get("base") or {}).get("ref") == "main"
        for p in run.get("pull_requests", [])
    )
    if (
        run.get("path") != QUALITY_PATH
        or run.get("event") != "pull_request"
        or run.get("head_sha") != head
        or run.get("status") != "completed"
        or run.get("conclusion") != "success"
        or run.get("check_suite_id") != (check.get("check_suite") or {}).get("id")
        or not matching_pr
    ):
        return ["Hosted quality run does not match the expected PR, workflow and head"]
    matching = [j for j in jobs if j.get("id") == check.get("id")]
    if len(matching) != 1:
        return ["Missing or ambiguous quality job"]
    job = matching[0]
    steps = {
        step.get("name")
        for step in job.get("steps", [])
        if step.get("status") == "completed" and step.get("conclusion") == "success"
    }
    if (
        job.get("head_sha") != head
        or job.get("status") != "completed"
        or job.get("conclusion") != "success"
        or not QUALITY_STEPS.issubset(steps)
    ):
        return ["Expected hosted quality job steps did not complete successfully"]
    return []


def quality_check_run(check):
    # Parse only the exact repository's normal GitHub Actions URL.
    match = re.fullmatch(
        rf"https://github\.com/{re.escape(REPO)}/actions/runs/([0-9]+)/job/([0-9]+)",
        check.get("details_url") or "",
    )
    if not match or int(match[2]) != check["id"]:
        raise ValueError("Quality check lacks matching Actions run provenance")
    run_id = int(match[1])
    run = gh("api", f"repos/{REPO}/actions/runs/{run_id}")
    if run.get("id") != run_id:
        raise ValueError("Unexpected Actions run identity")
    return run


def associated_pr_identities(pr, associated):
    identities = set()
    for item in associated:
        if not isinstance(item, dict):
            raise ValueError("Invalid PR-run association")
        number = item.get("number")
        base = item.get("base") or {}
        head = item.get("head") or {}
        if (
            type(number) is not int
            or number <= 0
            or not isinstance(base, dict)
            or not isinstance(base.get("ref"), str)
            or not base["ref"]
            or not isinstance(head, dict)
            or head.get("sha") != pr["headRefOid"]
        ):
            raise ValueError("Ambiguous PR-run association")
        identities.add((number, base["ref"]))
    return identities


def quality_applies(pr, check, run):
    """False only for a verified non-PR event or a different PR."""
    if (
        run.get("path") != QUALITY_PATH
        or run.get("head_sha") != pr["headRefOid"]
        or run.get("check_suite_id") != (check.get("check_suite") or {}).get("id")
    ):
        raise ValueError("Unexpected quality check provenance")
    if run.get("event") in ("workflow_dispatch", "push"):
        return False
    if run.get("event") != "pull_request":
        raise ValueError("Unexpected quality run event")
    # Skip only conclusively identified other PRs. Unknown or inconsistent
    # associations, including a retargeted copy of this PR, fail closed.
    associated = run.get("pull_requests")
    if not isinstance(associated, list) or not associated:
        raise ValueError("Missing PR-run association")
    identities = associated_pr_identities(pr, associated)
    current = (pr["number"], pr["baseRefName"])
    if current not in identities:
        if any(number == pr["number"] for number, _ in identities):
            raise ValueError("Quality run records a different base for this PR")
        return False
    if any(number == pr["number"] and base != pr["baseRefName"] for number, base in identities):
        raise ValueError("Conflicting base identity for this PR")
    return True


def select_pr_quality(pr, checks, lookup):
    """Select the newest verified PR-run identity, never fall back after failure."""
    matching = [
        c
        for c in checks
        if c.get("name") == LINUX_GATE
        and (c.get("app") or {}).get("slug") == "github-actions"
        and c.get("head_sha") == pr["headRefOid"]
    ]
    for check in sorted(matching, key=lambda c: c["id"], reverse=True):
        run = lookup(check)
        if not quality_applies(pr, check, run):
            continue
        return check, run
    raise ValueError("Missing verified PR-triggered hosted quality check")


def hosted_quality_evidence(pr, checks):
    try:
        check, run = select_pr_quality(pr, checks, quality_check_run)
    except ValueError as exc:
        return None, [str(exc)]
    jobs = [
        j
        for page in pages(f"repos/{REPO}/actions/runs/{run['id']}/jobs?per_page=100")
        for j in page["jobs"]
    ]
    problems = quality_run_problems(pr, check, run, jobs)
    return (None if problems else check), problems


def pr_check_inventory(checks, verified_linux_check):
    """Keep other required checks intact and use only PR-specific Linux evidence."""
    result = [
        c
        for c in checks
        if not (
            c.get("name") == LINUX_GATE and (c.get("app") or {}).get("slug") == "github-actions"
        )
    ]
    if verified_linux_check is not None:
        result.append(verified_linux_check)
    return result


def unique_urls(rows, field):
    """Match only unambiguous rows in each independently collected inventory."""
    found = {}
    for row in rows:
        url = row.get(field)
        if url:
            found[url] = None if url in found else row
    return found


def is_linux_rollup(row):
    return (
        row.get("__typename") == "CheckRun"
        and row.get("name") == LINUX_GATE
        and row.get("workflowName") == "Linux quality"
        and "state" not in row
    )


def optional_exclusion(pr, check):
    """A failed optional lookup leaves the original check fully in scope."""
    try:
        return unrelated_quality_job(pr["headRefOid"], pr, quality_check_run, check)
    except (ValueError, subprocess.SubprocessError):
        return False


def unrelated_urls(pr, current, checks):
    # Stable successful rows already pass the ordinary roll-up test. Only
    # consider exceptions for a blocking row or a change between snapshots.
    before = unique_urls(pr.get("statusCheckRollup", []), "detailsUrl")
    after = unique_urls(current.get("statusCheckRollup", []), "detailsUrl")
    excluded = set()
    for url, check in unique_urls(checks, "details_url").items():
        first, last = before.get(url), after.get(url)
        if not (check and first and last and is_linux_rollup(first) and is_linux_rollup(last)):
            continue
        if first == last and not rollup_problems([first]):
            continue
        if optional_exclusion(pr, check):
            excluded.add(url)
    return excluded


def scoped_rollup(pr, excluded):
    """Retain the identity of unrelated jobs while ignoring only their progress."""
    considered, unrelated = [], []
    for row in pr.get("statusCheckRollup", []):
        if row.get("detailsUrl") in excluded:
            progress = {"startedAt", "completedAt", "status", "conclusion"}
            unrelated.append({k: v for k, v in row.items() if k not in progress})
        else:
            considered.append(row)
    return {**pr, "statusCheckRollup": considered}, unrelated


def automatic_merge_blockers():
    # GitHub's head-match merge API has no atomic expected-base or
    # required-specific-reviewer parameter. A PR can also edit its own CI.
    # Do not present a local snapshot as server-enforced independent policy.
    return [
        "Unattended merge disabled: independently governed quality execution "
        "and atomic destination/specific-review enforcement are not established."
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("number", type=int)
    parser.add_argument(
        "--merge",
        action="store_true",
        help="Check whether unattended merge is supported (currently fail closed)",
    )
    args = parser.parse_args()
    if args.number <= 0:
        parser.error("PR number must be positive")
    fields = (
        "number,state,isDraft,headRefOid,baseRefName,mergeable,"
        "mergeStateStatus,reviewDecision,statusCheckRollup"
    )
    pr = gh("pr", "view", str(args.number), "-R", REPO, "--json", fields)
    head = pr["headRefOid"]
    try:
        checks = read_check_inventory(head, pr=pr, lookup=quality_check_run)
    except (ValueError, subprocess.CalledProcessError, subprocess.TimeoutExpired) as exc:
        print("BLOCKED: Complete check inventory could not be established:", type(exc).__name__)
        return 1
    reviews = [
        review
        for page in pages(f"repos/{REPO}/pulls/{args.number}/reviews?per_page=100")
        for review in page
    ]
    threads = read_threads(args.number, head)
    verified_linux_check, hosted_problems = hosted_quality_evidence(pr, checks)
    problems = list(hosted_problems)
    try:
        protection = gh("api", f"repos/{REPO}/branches/main/protection")
    except subprocess.CalledProcessError:
        problems.append(
            "Branch protection could not be read; authorised administrator verification required"
        )
    else:
        problems += protection_problems(protection)
    # Re-read identity and review state after the multi-request preflight.
    current = gh("pr", "view", str(args.number), "-R", REPO, "--json", fields)
    excluded = unrelated_urls(pr, current, checks)
    before = scoped_rollup(pr, excluded)
    problems += evaluate(
        before[0], pr_check_inventory(checks, verified_linux_check), reviews, threads
    )
    if current.get("headRefOid") != head or scoped_rollup(current, excluded) != before:
        problems.append("PR state changed during readiness inspection; recheck")
    print(f"PR #{args.number}: {head}")
    if args.merge:
        problems += automatic_merge_blockers()
    if problems:
        for problem in problems:
            print("BLOCKED:", problem)
        return 1
    print("Observed review, hosted workflow and branch protection checks passed.")
    print("Advisory only: independent quality-policy and native merge constraints require review.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
