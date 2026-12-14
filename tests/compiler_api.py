import ctypes as c
import json
import pathlib
import subprocess
import sys
import tempfile

from cost_oracle import cost, improves

lib = c.CDLL(sys.argv[1])
folder = pathlib.Path(sys.argv[2])
validator = sys.argv[3]
u = c.c_uint32
ptr = c.POINTER(u)
lib.shader_opt_candidate_v1.argtypes = [ptr, c.c_size_t, c.POINTER(ptr), c.POINTER(c.c_size_t)]
lib.shader_opt_candidate_v1.restype = c.c_int
lib.shader_opt_free_v1.argtypes = [ptr]
lib.shader_opt_free_v1.restype = None
fixtures = json.loads((folder / "auto-fixtures.json").read_text())
assert (
    fixtures
    and any(row["changed"] for row in fixtures)
    and any(not row["changed"] for row in fixtures)
), "missing positive or negative automatic fixtures"
assert len({row["source"] for row in fixtures}) == len(fixtures), "duplicate automatic fixture"
for row in fixtures:
    src = folder / row["source"]
    f = folder / row["candidate"]
    data = src.read_bytes()
    expected = f.read_bytes()
    assert len(data) % 4 == len(expected) % 4 == 0 and len(data) >= 20 and len(expected) >= 20, src
    assert (expected != data) == row["changed"], src
    buf = (u * (len(data) // 4)).from_buffer_copy(data)
    out = ptr()
    n = c.c_size_t(99)
    status = lib.shader_opt_candidate_v1(buf, len(buf), c.byref(out), c.byref(n))
    try:
        if row["changed"]:
            assert status == 1 and bool(out) and 5 <= n.value <= 4 * 1024 * 1024, src
            actual = c.string_at(out, n.value * 4)
            assert actual != data and improves(cost(actual), cost(data)), src
            with tempfile.TemporaryDirectory(dir=folder) as d:
                path = pathlib.Path(d) / "abi.spv"
                path.write_bytes(actual)
                subprocess.run(
                    [validator, "--target-env", "vulkan1.3", str(path)],
                    check=True,
                    capture_output=True,
                    timeout=30,
                )
            assert actual == expected, "additional CLI/ABI consistency check"
        else:
            assert status == 0 and not out and n.value == 0, src
        assert bytes(buf) == data
    finally:
        if out:
            lib.shader_opt_free_v1(out)
invalid = (u * 5)(0, 0, 0, 0, 0)
out = ptr()
n = c.c_size_t(99)
assert (
    lib.shader_opt_candidate_v1(invalid, 5, c.byref(out), c.byref(n)) == 0
    and not out
    and not n.value
)
for buf, count in ((invalid, 4), (None, 5), (invalid, 4 * 1024 * 1024 + 1)):
    n.value = 99
    assert (
        lib.shader_opt_candidate_v1(buf, count, c.byref(out), c.byref(n)) == -1
        and not out
        and not n.value
    )
assert lib.shader_opt_candidate_v1(invalid, 5, None, c.byref(n)) == -1
assert lib.shader_opt_candidate_v1(invalid, 5, c.byref(out), None) == -1
lib.shader_opt_free_v1(None)
print(
    f"Compiler ABI matches CLI on {len(fixtures)} automatic fixtures; invalid input fallback and ownership passed"
)
