#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Finds the slots each entry point of a SPIR-V module uses, for
# tools/mrhi_container.py: the library shows a binding to the stages the
# reflection names, and a driver may do anything with an entry point that
# uses one its stage is not shown. NVIDIA's Vulkan driver ends the process.
#
# An entry point uses what its function and those it calls name, whether or
# not a branch around it is ever taken, as Vulkan and WebGPU count it. What
# only another entry point uses, or the entry point's interface lists, does
# not count.
#
# usage: shader_stages.py --self-test

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from shader_pairs import (DECORATION_BINDING, DECORATION_SET, OP_DECORATE,  # noqa: E402
                          OP_ENTRY_POINT, OP_FUNCTION, OP_FUNCTION_CALL, OP_PHI, instructions)

# The operands that name a variable, by opcode: of an image's texel and of a
# load, both pointers of a copy, the base of an access chain, of an array's
# length and of a copied id, the choices of a select, and the pointer of an
# atomic. Every other operand is a value, or a number that is no id.
POINTERS = {
    60: (2,), 61: (2,), 62: (0,), 63: (0, 1), 64: (0, 1),
    65: (2,), 66: (2,), 67: (2,), 68: (2,), 69: (2,), 70: (2,), 83: (2,),
    169: (3, 4), 228: (0,), 319: (0,),
    **{opcode: (2,) for opcode in (227, *range(229, 243), 318, 5614, 5615, 6035)},
}


def named(opcode, operands):
    """The ids an instruction names where a variable can stand."""
    if opcode == OP_FUNCTION_CALL:
        return operands[3:]
    if opcode == OP_PHI:
        return operands[2::2]
    return [operands[i] for i in POINTERS.get(opcode, ()) if i < len(operands)]


def spirv_uses(code):
    """Each entry point's slots (table, slot)."""
    sets, slots, entries = {}, {}, {}
    names, calls = {}, {}
    function = None
    for opcode, operands in instructions(code):
        if opcode == OP_ENTRY_POINT:
            raw = b"".join(word.to_bytes(4, "little") for word in operands[2:])
            entries[raw.split(b"\0", 1)[0].decode("utf-8", "replace")] = operands[1]
        elif opcode == OP_DECORATE and operands[1] == DECORATION_SET:
            sets[operands[0]] = operands[2]
        elif opcode == OP_DECORATE and operands[1] == DECORATION_BINDING:
            slots[operands[0]] = operands[2]
        elif opcode == OP_FUNCTION:
            function = operands[1]
            names[function], calls[function] = set(), set()
        elif function is not None:
            names[function].update(named(opcode, operands))
            if opcode == OP_FUNCTION_CALL:
                calls[function].add(operands[2])
    found = {}
    for name, start in entries.items():
        seen, pending, used = set(), [start], set()
        while pending:
            at = pending.pop()
            if at not in seen:
                seen.add(at)
                used |= names.get(at, set())
                pending += calls.get(at, ())
        found[name] = {(sets.get(i, 0), slots[i]) for i in used if i in slots}
    return found


def problem(uses, entries, bindings):
    """What is wrong with the stages of a reflection's bindings, or None:
    the first entry point that uses a binding its stage is not named for."""
    for entry in entries:
        for key in sorted(uses.get(entry["name"], ())):
            stages = bindings.get(key, {}).get("stages")
            if stages is not None and entry["stage"] not in stages:
                return (f"entry {entry['name']} uses binding {key[0]}.{key[1]}, whose stages are "
                        f"{', '.join(stages)}. Name \"{entry['stage']}\" there too: a driver may "
                        "crash on a pipeline that uses a binding its stage is not shown")
    return None


# The self-test: modules in the words spirv_loads.assemble reads, an opcode
# and its operands a line. Variables 40 to 43 are at slots 0.0 to 0.3; "a"
# is function 10, "b" is function 20, and 30 is one they may call.
HEAD = ("15 0 10 97 40 41 42 43\n15 4 20 98\n" +
        "\n".join(f"71 {40 + i} 34 0\n71 {40 + i} 33 {i}" for i in range(4)) + "\n")


def cases():
    def module(first, second="", called=""):
        return HEAD + "".join(f"54 1 {ident} 0 2\n{body}56\n" for ident, body in
                              ((10, first), (20, second), (30, called)))
    return (
        ("nothing used, though the interface lists it", module(""), set(), set()),
        ("a load in one entry point", module("61 1 60 40\n"), {0}, set()),
        ("one of the other's", module("", "61 1 60 41\n"), set(), {1}),
        ("an access chain and an array's length",
         module("65 1 60 40 5\n68 1 61 41 0\n"), {0, 1}, set()),
        ("a store and a copy", module("62 40 60\n63 41 42\n"), {0, 1, 2}, set()),
        ("an atomic, and an image's texel", module("234 1 60 40 2 3 4\n60 1 61 41 5 6\n"),
         {0, 1}, set()),
        ("by a call", module("57 1 60 30\n", "", "61 1 62 42\n"), {2}, set()),
        ("handed to a call", module("57 1 60 30 43\n"), {3}, set()),
        ("a function no one calls", module("", "", "61 1 62 42\n"), set(), set()),
        ("a function that calls itself", module("57 1 60 10\n61 1 61 40\n"), {0}, set()),
        ("chosen by a select or a phi", module("169 1 60 2 40 41\n245 1 61 42 7 43 8\n"),
         {0, 1, 2, 3}, set()),
        ("numbers that are no ids", module("81 1 60 50 40\n79 1 61 50 50 41 42\n"), set(), set()),
        ("an unused result of the same number as none", module("128 1 60 50 51\n"), set(), set()),
    )


def self_test():
    from spirv_loads import assemble
    failed = 0
    for what, text, first, second in cases():
        uses = spirv_uses(assemble(text))
        wanted = {"a": {(0, i) for i in first}, "b": {(0, i) for i in second}}
        if uses != wanted:
            print(f"shader stages: {what}: {uses}, not {wanted}", file=sys.stderr)
            failed += 1
    entries = [{"name": "a", "stage": "vertex"}, {"name": "b", "stage": "fragment"}]
    bindings = {(0, 0): {"stages": ["fragment"]}, (0, 1): {"stages": ["vertex", "fragment"]}}
    told = problem({"a": {(0, 0)}, "b": {(0, 0)}}, entries, bindings)
    if told is None or not told.startswith("entry a uses binding 0.0, whose stages are fragment."):
        print(f"shader stages: a stage left out is told as {told}", file=sys.stderr)
        failed += 1
    if problem({"a": {(0, 1), (4, 0)}, "b": {(0, 0), (0, 1)}}, entries, bindings) is not None:
        print("shader stages: stages that are named, and a heap, are refused", file=sys.stderr)
        failed += 1
    print(f"shader stages: {failed} of the self-test's cases failed" if failed else
          "shader stages: self-test passed")
    return 1 if failed else 0


if __name__ == "__main__":
    if sys.argv[1:] != ["--self-test"]:
        sys.exit("usage: shader_stages.py --self-test")
    sys.exit(self_test())
