#!/usr/bin/env python3
"""Run the same fail-closed lint, build and regression gate locally and in CI."""

import argparse
import json
import pathlib
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

import jsonschema
import yaml

ROOT = pathlib.Path(__file__).resolve().parents[1]
BUILD_DIRECTORIES = {
    "build": ROOT / "build",
    "build-quality": ROOT / "build-quality",
    "build-universal": ROOT / "build-universal",
}
SCHEMA_URL = "https://coderabbit.ai/integrations/schema.v2.json"
CORE_TESTS = {"structural_regression", "compiler_api"}
RUNTIME_TESTS = {
    "alternatives",
    "compare_qualified",
    "device_policy",
    "drm_telemetry",
    "installed_audit_cpu",
    "pipeline_smoke_cpu",
    "profitability_policy",
    "replay_coverage",
}


def run(*args, capture=False):
    cmd = [str(arg) for arg in args]
    print("+", " ".join(cmd), flush=True)
    result = subprocess.run(cmd, cwd=ROOT, check=False, text=True, capture_output=capture)
    if result.returncode:
        if capture:
            print(result.stderr, file=sys.stderr)
        raise subprocess.CalledProcessError(result.returncode, cmd)
    return result.stdout if capture else None


def build_directory(name):
    """Use only named, direct, non-symlink build directories in this checkout."""
    if name not in BUILD_DIRECTORIES:
        raise ValueError("unknown build directory")
    build = BUILD_DIRECTORIES[name]
    if build.is_symlink() or build.resolve() != build or build.parent != ROOT:
        raise ValueError("build directory must be a direct non-symlink checkout child")
    build.mkdir(exist_ok=True)
    return build


def output_file(build, name):
    if name not in {"coderabbit-schema.json", "compile_commands.json", "quality-tests.xml"}:
        raise ValueError("unexpected quality gate file")
    target = build / name
    if target.is_symlink() or target.resolve().parent != build:
        raise ValueError("unexpected quality gate file location")
    return target


def read_json(path):
    if not path.is_file() or path.stat().st_size > 16 * 1024 * 1024:
        raise ValueError("missing or oversized generated JSON")
    try:
        return json.loads(path.read_text())
    except (UnicodeError, json.JSONDecodeError):
        raise ValueError("invalid generated JSON") from None


def validate_config(build):
    schema_file = output_file(build, "coderabbit-schema.json")
    run(
        "curl",
        "--fail",
        "--silent",
        "--show-error",
        "--location",
        "--proto",
        "=https",
        "--proto-redir",
        "=https",
        "--retry",
        "2",
        "--max-time",
        "30",
        "--max-filesize",
        "16777216",
        SCHEMA_URL,
        "-o",
        schema_file,
    )
    config = yaml.safe_load((ROOT / ".coderabbit.yaml").read_text())
    jsonschema.validate(config, read_json(schema_file))
    print("CodeRabbit configuration schema: passed", flush=True)


def tracked_files():
    return [
        ROOT / name
        for name in run("git", "ls-files", "-z", capture=True).split("\0")
        if name and (ROOT / name).is_file()
    ]


def shell_source(path):
    if path.suffix == ".sh":
        return True
    if path.parent.name == "scripts" and not path.suffix:
        with path.open("rb") as stream:
            return stream.readline(256).startswith((b"#!/bin/bash", b"#!/usr/bin/env bash"))
    return False


def lint_sources():
    files = tracked_files()
    cpp = [
        p
        for p in files
        if p.suffix in (".cpp", ".hpp", ".h", ".cc", ".cxx")
        and p.relative_to(ROOT).as_posix() != "bench/shaders.h"
    ]
    py = [p for p in files if p.suffix == ".py"]
    shell = [p for p in files if shell_source(p)]
    if not cpp or not py:
        raise RuntimeError("required source inventory is empty")
    run("clang-format", "--dry-run", "--Werror", *cpp)
    run("ruff", "check", *py)
    run("ruff", "format", "--check", *py)
    if shell:
        run("shellcheck", *shell)
    run("actionlint")
    return cpp


def configure_and_build(build, header_dir, runtime):
    options = [
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DBUILD_TESTING=ON",
        "-DBUILD_GPU_BENCHMARK=ON",
    ]
    if runtime:
        options += ["-DBUILD_VULKAN_LAYER=ON", "-DRUN_GPU_LAYER_TESTS=OFF"]
    if header_dir:
        if not (header_dir / "spirv.hpp").is_file():
            raise ValueError("invalid SPIRV-Headers include directory")
        options += [f"-DSPIRV_HEADER_DIR={header_dir.resolve()}"]
    run("cmake", "-S", ROOT, "-B", build, *options)
    run("cmake", "--build", build, "--parallel", "2")


def analyse_cpp(build, cpp):
    entries = read_json(output_file(build, "compile_commands.json"))
    units = set()
    for entry in entries:
        path = (pathlib.Path(entry["directory"]) / entry["file"]).resolve()
        if path.is_relative_to(ROOT) and path in cpp:
            units.add(path)
    if not units or ROOT / "src/compiler_api.cpp" not in units:
        raise RuntimeError("missing compiler translation units")
    run("clang-tidy", "-p", build, *sorted(units))
    return len(units)


def verify_ctest(report, expected):
    cases = ET.parse(report).getroot().findall(".//testcase")
    names = [case.get("name") for case in cases]
    if not expected.issubset(names) or len(names) != len(set(names)):
        raise RuntimeError("missing or duplicate required CTest results")
    if any(case.get("status") != "run" for case in cases):
        raise RuntimeError("CTest case did not execute")
    if any(case.find(tag) is not None for case in cases for tag in ("failure", "error", "skipped")):
        raise RuntimeError("failed or skipped CTest result")
    return len(cases)


def regressions(build, runtime):
    expected = CORE_TESTS | RUNTIME_TESTS if runtime else CORE_TESTS
    report = output_file(build, "quality-tests.xml")
    report.unlink(missing_ok=True)
    run(
        "ctest",
        "--test-dir",
        build,
        "--output-on-failure",
        "--no-tests=error",
        "--output-junit",
        report,
    )
    cases = verify_ctest(report, expected)
    run(sys.executable, "-m", "scripts.run_controls")
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True, choices=BUILD_DIRECTORIES)
    parser.add_argument("--header-dir", type=pathlib.Path)
    args = parser.parse_args()
    build = build_directory(args.build_dir)
    for tool in (
        "cmake",
        "ctest",
        "git",
        "clang-format",
        "clang-tidy",
        "ruff",
        "shellcheck",
        "actionlint",
        "curl",
    ):
        if shutil.which(tool) is None:
            raise RuntimeError(f"required tool not installed: {tool}")
    validate_config(build)
    cpp = lint_sources()
    runtime = "option(BUILD_VULKAN_LAYER " in (ROOT / "CMakeLists.txt").read_text()
    configure_and_build(build, args.header_dir, runtime)
    units = analyse_cpp(build, cpp)
    cases = regressions(build, runtime)
    run("git", "diff", "--check", "HEAD")
    print(f"Quality gate passed: {units} C++ translation units, {cases} CTest suites")


if __name__ == "__main__":
    main()
