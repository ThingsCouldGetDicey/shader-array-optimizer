"""Independent offline regression tests; no proprietary shaders or GPU required."""

import json
import pathlib
import subprocess
import sys

from cost_oracle import cost, improves

exe, folder, assembler, validator, glslang, variant_test, linker = sys.argv[1:]
root = pathlib.Path(__file__).resolve().parent / "fixtures"
out = pathlib.Path(folder)
out.mkdir(parents=True, exist_ok=True)


def run(args, **kw):
    return subprocess.run(args, check=True, timeout=30, **kw)


def transform(src, mode):
    dst = out / (src.stem + "." + mode + ".candidate.spv")
    if dst.exists():
        dst.unlink()
    report = json.loads(run([exe, mode, str(src), str(dst)], capture_output=True, text=True).stdout)
    run([validator, "--target-env", "vulkan1.3", str(dst)])
    assert report["changed"] == (src.read_bytes() != dst.read_bytes())
    return report, dst


results = []
for group in ["uniform", "immutable", "affine"]:
    for f in sorted((root / group).glob("*.spvasm")):
        src = out / (group + "-" + f.stem + ".spv")
        run([assembler, "--target-env", "vulkan1.3", str(f), "-o", str(src)])
        run([validator, "--target-env", "vulkan1.3", str(src)])
        mode = "immutable" if group == "immutable" else "uniform"
        r, dst = transform(src, mode)
        negative = any(
            k in f.stem
            for k in ["partial", "mutable", "mutate", "escape", "cross-block", "pointer-writing"]
        )
        assert r["changed"] != negative, (f, r)
        if negative:
            assert src.read_bytes() == dst.read_bytes()
        else:
            assert r["immutable_arrays"] == 2 if group == "immutable" else r["uniform_loops"] == 1
        results.append({"fixture": f.name, "mode": mode, "result": r})
for name, flags in [("mutable-updates", []), ("mutable-partial", ["-DPARTIAL"])]:
    src = out / (name + ".spv")
    run(
        [
            glslang,
            "-V",
            "--target-env",
            "vulkan1.3",
            *flags,
            "-o",
            str(src),
            str(root / "mutable/fixture.frag"),
        ]
    )
    r, dst = transform(src, "mutable")
    assert r["mutable_arrays"] == 2, (name, r)
    results.append({"fixture": name, "mode": "mutable", "result": r})
# Automatic selection is shader-content driven; negative cases remain unchanged.
auto_fixtures = []
for entry in results:
    if entry["mode"] == "mutable":
        src = out / (entry["fixture"] + ".spv")
    else:
        group = next(
            g for g in ["uniform", "immutable", "affine"] if (root / g / entry["fixture"]).exists()
        )
        src = out / (group + "-" + pathlib.Path(entry["fixture"]).stem + ".spv")
    run([variant_test, str(src)])
    auto, dst = transform(src, "auto")
    assert auto["changed"] == entry["result"]["changed"], (entry, auto)
    if auto["changed"]:
        assert improves(cost(dst.read_bytes()), cost(src.read_bytes())), (entry, auto)
    else:
        assert dst.read_bytes() == src.read_bytes()
    first = dst.read_bytes()
    _, again = transform(src, "auto")
    assert again.read_bytes() == first
    auto_fixtures.append(
        {"source": src.name, "candidate": dst.name, "changed": entry["result"]["changed"]}
    )
print(len(results), "automatic selection and determinism cases passed")
# One linked module exercises all seven distinct pass combinations.
parts = [out / "mutable-updates.spv"]
for group, stem in [("uniform", "n2-p0-s1"), ("immutable", "n2")]:
    assembly = (root / group / (stem + ".spvasm")).read_text()
    part = out / (group + "-entry.spv")
    run(
        [assembler, "--target-env", "vulkan1.3", "-o", str(part), "-"],
        input=assembly.replace('"main"', f'"{group}"'),
        text=True,
    )
    parts.append(part)
combined = out / "three-entry.spv"
run([linker, "--target-env", "vulkan1.3", *map(str, parts), "-o", str(combined)])
run([validator, "--target-env", "vulkan1.3", str(combined)])
run([variant_test, str(combined), "--require-all"])
# Non-destructive output contract.
src = out / "mutable-updates.spv"
original = src.read_bytes()
r = subprocess.run([exe, "all", str(src), str(src)], capture_output=True, timeout=30)
assert r.returncode != 0 and src.read_bytes() == original
print(
    len(results),
    "synthetic positive/negative structural regression cases passed; overwrite rejection passed",
)
(out / "results.json").write_text(json.dumps(results, indent=2) + "\n")
(out / "auto-fixtures.json").write_text(json.dumps(auto_fixtures, indent=2) + "\n")
