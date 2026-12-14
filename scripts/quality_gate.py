#!/usr/bin/env python3
"""Run the same fail-closed lint, build and regression gate locally and in CI."""

import argparse
import json
import pathlib
import shutil
import subprocess
import xml.etree.ElementTree as ET

import jsonschema
import yaml

ROOT = pathlib.Path(__file__).resolve().parents[1]


def run(*args, capture=False):
    cmd = [str(arg) for arg in args]
    print("+", " ".join(cmd), flush=True)
    result = subprocess.run(cmd, cwd=ROOT, check=True, text=True, capture_output=capture)
    return result.stdout if capture else None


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True, type=pathlib.Path)
    parser.add_argument("--coderabbit-schema", required=True, type=pathlib.Path)
    parser.add_argument("--header-dir", type=pathlib.Path)
    args = parser.parse_args()
    build = args.build_dir.resolve()
    if build == ROOT or ROOT.is_relative_to(build):
        parser.error("use a dedicated out-of-source build directory")
    for tool in (
        "cmake",
        "ctest",
        "git",
        "clang-format",
        "clang-tidy",
        "ruff",
        "shellcheck",
        "actionlint",
    ):
        if shutil.which(tool) is None:
            raise RuntimeError(f"required tool not installed: {tool}")

    config = yaml.safe_load((ROOT / ".coderabbit.yaml").read_text())
    schema = json.loads(args.coderabbit_schema.read_text())
    jsonschema.validate(config, schema)
    print("CodeRabbit configuration schema: passed", flush=True)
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

    options = [
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DBUILD_TESTING=ON",
        "-DBUILD_GPU_BENCHMARK=ON",
    ]
    if "option(BUILD_VULKAN_LAYER " in (ROOT / "CMakeLists.txt").read_text():
        options += ["-DBUILD_VULKAN_LAYER=ON", "-DRUN_GPU_LAYER_TESTS=OFF"]
    if args.header_dir:
        options += [f"-DSPIRV_HEADER_DIR={args.header_dir.resolve()}"]
    run("cmake", "-S", ROOT, "-B", build, *options)
    run("cmake", "--build", build, "--parallel", "2")
    entries = json.loads((build / "compile_commands.json").read_text())
    units = set()
    for entry in entries:
        path = (pathlib.Path(entry["directory"]) / entry["file"]).resolve()
        if path.is_relative_to(ROOT) and path in cpp:
            units.add(path)
    if not units or ROOT / "src/compiler_api.cpp" not in units:
        raise RuntimeError("missing compiler translation units")
    run("clang-tidy", "-p", build, *sorted(units))

    expected = {"structural_regression", "compiler_api"}
    if "option(BUILD_VULKAN_LAYER " in (ROOT / "CMakeLists.txt").read_text():
        expected |= {"pipeline_smoke_cpu", "installed_audit_cpu"}
    report = build / "quality-tests.xml"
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
    cases = ET.parse(report).getroot().findall(".//testcase")
    names = [case.get("name") for case in cases]
    if not expected.issubset(names) or len(names) != len(set(names)):
        raise RuntimeError(f"missing/duplicate required CTest results: {names}")
    if any(case.find(tag) is not None for case in cases for tag in ("failure", "error", "skipped")):
        raise RuntimeError("failed or skipped CTest result")
    run("python", "-m", "unittest", "discover", "-s", "tests", "-p", "test_*.py")
    run("git", "diff", "--check", "HEAD")
    print(f"Quality gate passed: {len(units)} C++ translation units, {len(cases)} CTest suites")


if __name__ == "__main__":
    main()
