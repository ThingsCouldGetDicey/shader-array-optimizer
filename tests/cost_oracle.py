"""Independent SPIR-V static cost oracle using the binary instruction encoding."""

import struct

# SPIR-V core opcodes and Function storage class, from the SPIR-V specification.
TYPE_ARRAY, TYPE_POINTER = 28, 32
FUNCTION, FUNCTION_END, VARIABLE = 54, 56, 59
LOAD, STORE, ACCESS_CHAIN, IN_BOUNDS_ACCESS_CHAIN, LOOP_MERGE = 61, 62, 65, 66, 246
FUNCTION_STORAGE = 7


def cost(raw):
    if len(raw) < 20 or len(raw) % 4:
        raise ValueError("invalid SPIR-V word length")
    words = struct.unpack("<" + "I" * (len(raw) // 4), raw)
    if words[0] != 0x07230203:
        raise ValueError("invalid SPIR-V magic")
    counts = [len(words), 0, 0, 0, 0, 0, 0]
    arrays, pointers, local_types = set(), {}, []
    inside = False
    pos = 5
    while pos < len(words):
        size, op = words[pos] >> 16, words[pos] & 0xFFFF
        if not size or pos + size > len(words):
            raise ValueError("invalid instruction extent")
        args = words[pos + 1 : pos + size]
        if op == FUNCTION:
            inside = True
        counts[1] += inside
        if op == FUNCTION_END:
            inside = False
        if op == LOOP_MERGE:
            counts[2] += 1
        elif op == LOAD:
            counts[3] += 1
        elif op == STORE:
            counts[4] += 1
        elif op in (ACCESS_CHAIN, IN_BOUNDS_ACCESS_CHAIN):
            counts[5] += 1
        elif op == TYPE_ARRAY:
            arrays.add(args[0])
        elif op == TYPE_POINTER:
            pointers[args[0]] = args[2]
        elif op == VARIABLE and args[2] == FUNCTION_STORAGE:
            local_types.append(args[0])
        pos += size
    if inside:
        raise ValueError("unterminated function")
    counts[6] = sum(pointers.get(t) in arrays for t in local_types)
    return tuple(counts)


def improves(candidate, original):
    return (
        len(candidate) == len(original) == 7
        and all(a <= b for a, b in zip(candidate, original, strict=True))
        and candidate != original
    )
