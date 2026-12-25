#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Takes explicit layouts off workgroup memory, before tools/mrhi_inline.py
# hands a module to SPIRV-Tools. A storage buffer's types say where each
# element lies (ArrayStride, Offset, MatrixStride). Workgroup memory has no such
# layout, and Vulkan forbids one there (VUID-StandaloneSpirv-None-10684), but
# naga gives each array type its stride wherever it is used. Drivers ignore it;
# the pinned spirv-val and spirv-opt refuse the module.
#
# drop_workgroup_layouts mends that one thing and leaves every other rule to
# the tools. It first collects each type that memory with a layout reaches: a
# uniform or storage buffer, push constants and memory behind an address, with
# all that lies inside, a runtime array's elements too. Those keep what they
# have. Where workgroup memory reaches one of them, it gets a copy of that type
# without the layout, and of each type of its own that holds it, so that no
# other user of either sees a difference. Workgroup memory's other types lose
# their layout where they stand. A value loaded from or stored to memory of a
# copied type whole is taken apart and put together in the other type, element
# by element, and a null constant becomes one of the other type. No arithmetic
# is added. A module without such layouts comes back as it was.
#
# usage: spirv_layouts.py --self-test

import struct
import sys

OP_TYPE_MATRIX = 24
OP_TYPE_ARRAY = 28
OP_TYPE_RUNTIME_ARRAY = 29
OP_TYPE_STRUCT = 30
OP_TYPE_POINTER = 32
OP_CONSTANT = 43
OP_CONSTANT_NULL = 46
OP_FUNCTION = 54
OP_VARIABLE = 59
OP_LOAD = 61
OP_STORE = 62
OP_COPY_MEMORY = 63
OP_DECORATE = 71
OP_MEMBER_DECORATE = 72
OP_COMPOSITE_CONSTRUCT = 80
OP_COMPOSITE_EXTRACT = 81
STORAGE_WORKGROUP = 4
# The storage classes whose types need their layout: Uniform, PushConstant,
# StorageBuffer and PhysicalStorageBuffer.
LAID_OUT = (2, 9, 12, 5349)
ARRAY_STRIDE = 6
# RowMajor, ColMajor, MatrixStride and Offset, which a struct's members carry.
MEMBER_LAYOUTS = (4, 5, 7, 35)


class LayoutError(Exception):
    """A module whose workgroup memory cannot be mended."""


def split(code):
    """The header's words, and each instruction as [opcode, *operands]."""
    words = struct.unpack(f"<{len(code) // 4}I", code)
    found, at = [], 5
    while at < len(words):
        count = words[at] >> 16
        if count == 0 or at + count > len(words):
            raise LayoutError("a damaged SPIR-V instruction")
        found.append([words[at] & 0xFFFF, *words[at + 1:at + count]])
        at += count
    return list(words[:5]), found


def join(header, found):
    words = list(header)
    for x in found:
        words += [len(x) << 16 | x[0], *x[1:]]
    return struct.pack(f"<{len(words)}I", *words)


class Types:
    """A module's types, and which of them carry a layout."""

    def __init__(self, found):
        self.parts = {}
        self.pointers = {}
        self.constants = {}
        self.arrays = set()
        self.laid_out = set()
        for x in found:
            if x[0] == OP_TYPE_ARRAY:
                self.parts[x[1]] = [x[2]]
                self.arrays.add(x[1])
                self.constants[x[1]] = x[3]
            elif x[0] == OP_TYPE_RUNTIME_ARRAY:
                self.parts[x[1]] = [x[2]]
            elif x[0] == OP_TYPE_STRUCT:
                self.parts[x[1]] = x[2:]
            elif x[0] == OP_TYPE_POINTER:
                self.pointers[x[1]] = (x[2], x[3])
            elif x[0] == OP_CONSTANT and len(x) == 4:
                self.constants[x[2]] = x[3]
            elif is_layout(x):
                self.laid_out.add(x[1])

    def below(self, roots):
        """The types the roots hold, and themselves."""
        reached, pending = set(), list(roots)
        while pending:
            at = pending.pop()
            if at not in reached:
                reached.add(at)
                pending += self.parts.get(at, [])
        return reached

    def length(self, array):
        """How many elements an array has."""
        length = self.constants.get(self.constants[array])
        if length is None:
            raise LayoutError("a workgroup array sized by a specialization constant is loaded or "
                              "stored whole, and a buffer has its type")
        return length


def is_layout(x):
    """Whether an instruction gives a type a layout."""
    return ((x[0] == OP_DECORATE and x[2] == ARRAY_STRIDE) or
            (x[0] == OP_MEMBER_DECORATE and x[3] in MEMBER_LAYOUTS))


class Mend:
    """The module's types with a copy of some for workgroup memory."""

    def __init__(self, bound, types, copied):
        self.bound = bound
        self.types = types
        self.copies = {}
        for ident in sorted(copied):
            self.copies[ident] = self.fresh()
        self.nulls = {}

    def fresh(self):
        self.bound += 1
        return self.bound - 1

    def of(self, ident):
        """The type workgroup memory has in a type's place."""
        return self.copies.get(ident, ident)

    def turned(self, value, kind, there):
        """The instructions that make a value of a type into one of its copy
        (there), or back, and the new value's id."""
        made, parts = [], []
        inner = self.types.parts[kind]
        if kind in self.types.arrays:
            inner = inner * self.types.length(kind)
        for index, part in enumerate(inner):
            source, target = (part, self.of(part)) if there else (self.of(part), part)
            ident = self.fresh()
            made.append([OP_COMPOSITE_EXTRACT, source, ident, value, index])
            if source != target:
                more, ident = self.turned(ident, part, there)
                made += more
            parts.append(ident)
        whole = self.fresh()
        made.append([OP_COMPOSITE_CONSTRUCT, self.of(kind) if there else kind, whole, *parts])
        return made, whole


def drop_workgroup_layouts(code):
    """The module with no explicit layout in workgroup memory."""
    header, found = split(code)
    types = Types(found)
    workgroup = types.below(t for storage, t in types.pointers.values()
                            if storage == STORAGE_WORKGROUP)
    if not workgroup & types.laid_out:
        return code
    buffers = types.below(t for storage, t in types.pointers.values() if storage in LAID_OUT)
    shared = {t for t in workgroup & buffers if types.below([t]) & types.laid_out}
    # With each type of workgroup memory that holds one of them.
    copied = {t for t in workgroup if types.below([t]) & shared}
    bare = workgroup - buffers
    mend = Mend(header[3], types, copied)
    pointees, out, inside = {}, [], False
    for x in found:
        inside = inside or x[0] == OP_FUNCTION
        if is_layout(x) and x[1] in bare:
            continue
        if x[0] == OP_MEMBER_DECORATE and x[1] in copied and x[3] not in MEMBER_LAYOUTS:
            out += [x, [OP_MEMBER_DECORATE, mend.of(x[1]), *x[2:]]]
        elif x[0] in (OP_TYPE_ARRAY, OP_TYPE_STRUCT) and x[1] in copied:
            inner = [mend.of(x[2]), x[3]] if x[0] == OP_TYPE_ARRAY else list(map(mend.of, x[2:]))
            out += [x, [x[0], mend.of(x[1]), *inner]]
        elif x[0] == OP_TYPE_POINTER and x[2] == STORAGE_WORKGROUP:
            out.append([x[0], x[1], x[2], mend.of(x[3])])
        elif x[0] == OP_CONSTANT_NULL and x[1] in copied:
            mend.nulls[x[2]] = mend.fresh()
            out += [x, [x[0], mend.of(x[1]), mend.nulls[x[2]]]]
        else:
            out += used(x, mend, types, pointees)
        # Only these have a type first and the value they make second.
        if inside or x[0] == OP_VARIABLE:
            note_pointer(x, types, pointees)
    header[3] = mend.bound
    return join(header, out)


def note_pointer(x, types, pointees):
    """Notes a value that points into workgroup memory, with what it points
    at."""
    if len(x) > 2 and x[1] in types.pointers and types.pointers[x[1]][0] == STORAGE_WORKGROUP:
        pointees[x[2]] = types.pointers[x[1]][1]


def used(x, mend, types, pointees):
    """An instruction, with what it moves to or from workgroup memory turned
    into the type it has there or here."""
    if x[0] == OP_VARIABLE and len(x) > 4 and x[4] in mend.nulls and x[3] == STORAGE_WORKGROUP:
        return [[*x[:4], mend.nulls[x[4]]]]
    if x[0] == OP_LOAD and len(x) > 3 and pointees.get(x[3]) in mend.copies:
        kind = pointees[x[3]]
        loaded = mend.fresh()
        made, whole = mend.turned(loaded, kind, False)
        # The value keeps its id, which what follows names.
        made[-1][2] = x[2]
        return [[OP_LOAD, mend.of(kind), loaded, *x[3:]], *made]
    if x[0] == OP_STORE and pointees.get(x[1]) in mend.copies:
        if x[2] in mend.nulls:
            return [[OP_STORE, x[1], mend.nulls[x[2]], *x[3:]]]
        made, whole = mend.turned(x[2], pointees[x[1]], True)
        return [*made, [OP_STORE, x[1], whole, *x[3:]]]
    if x[0] == OP_COPY_MEMORY and (pointees.get(x[1]) in mend.copies or
                                   pointees.get(x[2]) in mend.copies):
        raise LayoutError("OpCopyMemory of a type that a buffer and workgroup memory share")
    return [x]


# Array 5 of two floats (2) with a stride is in a storage buffer's struct (6),
# in a variable of the function and, itself, in workgroup memory; array 7 of
# three is in workgroup memory alone. Variables: 20 the buffer, 21 and 22 the
# workgroup's. Function 30 stores null and a value to 21, and loads it whole.
# Ids from 50 are the tool's.
SELF_TEST = """
    71 5 6 4
    71 7 6 4
    72 6 0 35 0
    72 6 0 24
    21 1 32 0
    22 2 32
    43 1 3 2
    43 1 4 3
    28 5 2 3
    28 7 2 4
    30 6 5
    32 8 12 6
    32 9 4 5
    32 10 4 7
    32 11 7 5
    46 5 12
    59 8 20 12
    59 9 21 4
    59 10 22 4
    54 1 30 0 2
    62 21 12
    61 5 40 20
    62 21 40
    61 5 49 21
    62 41 49
    61 7 42 22
    56
"""
MENDED = """
    71 5 6 4
    72 6 0 35 0
    72 6 0 24
    21 1 32 0
    22 2 32
    43 1 3 2
    43 1 4 3
    28 5 2 3
    28 50 2 3
    28 7 2 4
    30 6 5
    32 8 12 6
    32 9 4 50
    32 10 4 7
    32 11 7 5
    46 5 12
    46 50 51
    59 8 20 12
    59 9 21 4
    59 10 22 4
    54 1 30 0 2
    62 21 51
    61 5 40 20
    81 2 52 40 0
    81 2 53 40 1
    80 50 54 52 53
    62 21 54
    61 50 55 21
    81 2 56 55 0
    81 2 57 55 1
    80 5 49 56 57
    62 41 49
    61 7 42 22
    56
"""


NUMBER = """
    71 5 6 4
    72 6 0 35 0
    21 1 32 0
    22 2 32
    43 1 3 2
    28 5 2 3
    30 6 5
    32 8 12 6
    32 9 4 5
    32 11 7 5
    59 9 21 4
    54 1 30 0 2
    59 11 4 7
    61 5 40 21
    62 4 40
    56
"""


def self_test():
    from spirv_loads import assemble
    failed = 0

    def told(what):
        nonlocal failed
        failed += 1
        print(f"spirv layouts: {what}", file=sys.stderr)

    module = assemble(SELF_TEST)
    mended = drop_workgroup_layouts(module)
    if split(mended)[1] != split(assemble(MENDED))[1]:
        told(f"the mended module is not as wanted: {split(mended)[1]}")
    if split(mended)[0][3] != 59:
        told("the bound of the ids does not hold the new ones")
    if drop_workgroup_layouts(mended) != mended:
        told("a module without such layouts changes")
    # Inside a struct in both memories, its member's decorations but for the
    # layout go to the copy, and the inner array is turned as well.
    inner = split(drop_workgroup_layouts(assemble(
        SELF_TEST.replace("32 9 4 5\n", "32 9 4 6\n").replace("46 5 12", "46 6 12")
        .replace("61 5 40 20", "61 6 40 20").replace("61 5 49 21", "61 6 49 21"))))[1]
    copies = [x for x in inner if x[0] == OP_TYPE_STRUCT]
    if len(copies) != 2 or [OP_MEMBER_DECORATE, copies[1][1], 0, 24] not in inner or any(
            is_layout(x) and x[1] == copies[1][1] for x in inner):
        told(f"a struct's copy: {copies}")
    if sum(x[0] == OP_COMPOSITE_CONSTRUCT for x in inner) != 4:
        told("a struct's array is not turned with it")
    # A buffer that holds a struct in a runtime array keeps the struct's layout,
    # though the shader only names its members.
    runtime = SELF_TEST.replace("30 6 5\n", "30 6 5\n    29 13 6\n    30 14 13\n").replace(
        "32 8 12 6", "32 8 12 14\n    32 15 12 1").replace("32 9 4 5\n", "32 9 4 6\n").replace(
        "61 5 40 20", "1 5 40").replace("46 5 12", "46 6 12").replace("61 5 49 21", "61 6 49 21")
    kept = split(drop_workgroup_layouts(assemble(runtime)))[1]
    if [OP_MEMBER_DECORATE, 6, 0, 35, 0] not in kept or [OP_DECORATE, 5, ARRAY_STRIDE, 4] not in kept:
        told("a struct in a buffer's runtime array loses its layout")
    # An array of the shared one in workgroup memory, which a variable of the
    # function has as well: the variable keeps the type and what lies in it.
    held = split(drop_workgroup_layouts(assemble(
        SELF_TEST.replace("28 7 2 4", "28 7 5 4").replace("32 11 7 5", "32 11 7 7"))))[1]
    arrays = [x for x in held if x[0] == OP_TYPE_ARRAY]
    pointers = {x[1]: x[3] for x in held if x[0] == OP_TYPE_POINTER}
    if (len(arrays) != 4 or [OP_TYPE_ARRAY, 7, 5, 4] not in arrays or pointers[11] != 7 or
            [OP_TYPE_ARRAY, pointers[10], pointers[9], 4] not in arrays or
            [OP_DECORATE, 7, ARRAY_STRIDE, 4] in held or
            sum(x[0] == OP_COMPOSITE_CONSTRUCT and x[1] == 7 for x in held) != 1):
        told(f"an array of the shared type in workgroup memory: {arrays}, {pointers}")
    # Value 4 is a variable of the function, and 4 is workgroup memory's number
    # in a pointer's type as well: what is stored to it stays as it is.
    number = split(drop_workgroup_layouts(assemble(NUMBER)))[1]
    if [OP_STORE, 4, 40] not in number:
        told("a storage class's number is taken for a pointer into workgroup memory")
    for what, change in (("sized by a specialization constant", ("43 1 3 2", "50 1 3 2")),
                         ("copied as memory", ("62 21 40", "63 21 20"))):
        try:
            drop_workgroup_layouts(assemble(SELF_TEST.replace(*change)))
            told(f"an array {what} is not refused")
        except LayoutError:
            pass
    print(f"spirv layouts: {failed} of the self-test's checks failed" if failed else
          "spirv layouts: self-test passed")
    return 1 if failed else 0


if __name__ == "__main__":
    if sys.argv[1:] != ["--self-test"]:
        sys.exit("usage: spirv_layouts.py --self-test")
    sys.exit(self_test())
