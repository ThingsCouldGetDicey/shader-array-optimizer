#!/usr/bin/env python3
"""Check an exact PR head, require genuine CodeRabbit approval, and optionally merge."""

import argparse
import json
import subprocess
import sys

REPO = "ThingsCouldGetDicey/shader-array-optimizer"
REQUIRED = {
    "Linux quality gate": "github-actions",
    "SonarCloud Code Analysis": "sonarqubecloud",
    "CodeRabbit": "coderabbitai",
}
RABBIT = "coderabbitai[bot]"


def gh(*args):
    result = subprocess.run(["gh", *args], check=True, text=True, capture_output=True, timeout=60)
    return json.loads(result.stdout)


def pages(endpoint):
    return gh("api", "--paginate", "--slurp", endpoint)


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("number", type=int)
    parser.add_argument("--merge", action="store_true", help="Merge only if all gates pass")
    args = parser.parse_args()
    if args.number <= 0:
        parser.error("PR number must be positive")
    fields = (
        "number,state,isDraft,headRefOid,baseRefName,mergeable,"
        "mergeStateStatus,reviewDecision,statusCheckRollup"
    )
    pr = gh("pr", "view", str(args.number), "-R", REPO, "--json", fields)
    head = pr["headRefOid"]
    checks = [
        check
        for page in pages(f"repos/{REPO}/commits/{head}/check-runs?per_page=100")
        for check in page["check_runs"]
    ]
    reviews = [
        review
        for page in pages(f"repos/{REPO}/pulls/{args.number}/reviews?per_page=100")
        for review in page
    ]
    threads = read_threads(args.number, head)
    problems = evaluate(pr, checks, reviews, threads)
    print(f"PR #{args.number}: {head}")
    if problems:
        for problem in problems:
            print("BLOCKED:", problem)
        return 1
    print("All required checks, current-head CodeRabbit approval and review threads verified.")
    if args.merge:
        # No admin bypass; GitHub must atomically accept this exact head.
        subprocess.run(
            [
                "gh",
                "pr",
                "merge",
                str(args.number),
                "-R",
                REPO,
                "--squash",
                "--match-head-commit",
                head,
            ],
            check=True,
            timeout=60,
        )
        merged = gh(
            "pr", "view", str(args.number), "-R", REPO, "--json", "state,mergedAt,mergeCommit"
        )
        if merged["state"] != "MERGED" or not merged.get("mergeCommit"):
            raise RuntimeError("Merge not yet verified; reconcile before retry")
        print(json.dumps(merged, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
