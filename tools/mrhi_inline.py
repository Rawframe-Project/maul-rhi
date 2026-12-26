#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Puts the function calls of chosen entry points of a SPIR-V module in their
# place, for the Vulkan code of a container. SPIR-V compilers leave the calls in
# (naga and glslang do), and a driver may run them as calls: on NVIDIA's, a
# compute kernel of many small functions took six times as long
# (docs/user/shaders.md). A hint on the functions does not help there, so the
# code has to be given without calls.
#
# --entry names an entry point to inline, once for each. There is no way to say
# all of them: other kernels measured there got slower, by up to 28 %, and
# a function that several entry points share is written out in each of them, so
# a module of many may grow tenfold. Measure, and name those that gain.
#
# A cook that wants it hands the output to tools/mrhi_container.py as its
# SPIRV and leaves tools/mrhi_msl.py and tools/mrhi_dxil.py the module as it
# was: Apple's compiler and DXC inline themselves, and SPIRV-Cross reads the
# plainer module. A cook that does not run this tool gets the bytes it got.
#
# The tool makes two modules, of the named entry points and of the rest. In the
# first it runs four passes of spirv-opt (PASSES), in this order: branches never
# taken go, since the next pass refuses a module with them; a function returns
# in one place, since the inlining skips one that returns early from a loop,
# and says so only in a warning; calls are put in their place; functions
# nothing calls any more go. Workgroup and private variables that nothing in a
# half uses go too, since each half began with all of them and Vulkan's validation
# layer counts a module's workgroup memory whole. spirv-link then joins the two.
# Each half has its own copy of the bindings' variables, as modules linked from
# single stages have, and of what both use.
#
# None of the passes does arithmetic, so the module asks for the same bits as
# before where it is marked NoContraction (GLSL's and HLSL's precise). Whether a
# driver gives them, only a test on the card shows: one compiles such code
# wrongly (docs/user/shaders.md). What is not marked may give others by right: a
# driver may fuse a multiply and an add, and now also where they stood on two
# sides of a call. naga marks nothing.
#
# naga gives workgroup arrays a stride, which the pinned SPIRV-Tools refuse.
# tools/spirv_layouts.py takes it off first, in the whole module; every other
# rule is left to spirv-opt and spirv-val.
#
# --drop-loop-counters also takes out the counter naga puts into every loop,
# in the named entry points and what they call, but only where the loop surely
# ends (tools/spirv_loops.py says when). It prints how many of the loops that
# were. A fifth pass then merges each block with the one it alone leads to: the
# inlining leaves many of those, and on NVIDIA's a kernel gained 40 % from both
# together and next to nothing from either alone. The count keeps a driver from
# anything it might do with a loop that never ends, so every other loop keeps its
# own.
#
# It then compares the outcome with the module it was given (problem) and
# refuses it when
# - a call of a named entry point is left;
# - an entry point that was not named makes less or more calls than before;
# - a float operation has no NoContraction that had it before, or an access or
#   an image operation no NonUniform, where the module says either at all;
# - the entry points, what they say of their execution, the capabilities, the
#   bindings, the locations or the specialization constants differ;
# - a buffer's memory is laid out otherwise, in any stride or offset;
# - more workgroup or private variables than before are there for nothing;
# and when spirv-val refuses it. It reads each word by SPIR-V's own grammar
# (tools/spirv_words.py) and refuses an instruction that has none. spirv-opt, spirv-link and spirv-val must be on
# the path, from the SPIRV-Tools this release pins (tools/shader_tools.py).
#
# usage: mrhi_inline.py --entry NAME [--entry NAME]... [--drop-loop-counters]
#                       SPIRV OUTPUT
#        mrhi_inline.py --self-test

import argparse
import os
import struct
import subprocess
import sys
import tempfile
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shader_tools  # noqa: E402
import spirv_layouts  # noqa: E402
import spirv_loops  # noqa: E402
import spirv_words  # noqa: E402

PASSES = ("--eliminate-dead-branches", "--merge-return", "--inline-entry-points-exhaustive",
          "--eliminate-dead-functions")
# Beside them where loops lose their counters.
MERGING = ("--merge-blocks",)
ENVIRONMENT = "vulkan1.3"
MAGIC = 0x07230203
OP_ENTRY_POINT = 15
OP_EXECUTION_MODE = 16
OP_CAPABILITY = 17
OP_TYPES = range(19, 39)
OP_TYPE_IMAGE = 25
OP_TYPE_SAMPLER = 26
OP_TYPE_SAMPLED_IMAGE = 27
OP_CONSTANT = 43
OP_FUNCTION = 54
OP_FUNCTION_END = 56
OP_FUNCTION_CALL = 57
OP_VARIABLE = 59
OP_LOAD = 61
OP_DECORATE = 71
OP_MEMBER_DECORATE = 72
OP_EXECUTION_MODE_ID = 331
DECORATION_SPEC_ID = 1
DECORATION_BUILT_IN = 11
DECORATION_LOCATION = 30
DECORATION_BINDING = 33
DECORATION_SET = 34
DECORATION_NO_CONTRACTION = 42
DECORATION_NON_UNIFORM = 5300
# The decorations a pipeline is made by, which no pass may touch.
INTERFACE = {DECORATION_SPEC_ID: "specialization constants", DECORATION_BUILT_IN: "built-ins",
             DECORATION_LOCATION: "locations", DECORATION_BINDING: "bindings",
             DECORATION_SET: "sets"}
# The float arithmetic NoContraction speaks of.
ARITHMETIC = {127: "OpFNegate", 129: "OpFAdd", 131: "OpFSub", 133: "OpFMul", 136: "OpFDiv",
              140: "OpFRem", 141: "OpFMod", 142: "OpVectorTimesScalar",
              143: "OpMatrixTimesScalar", 144: "OpVectorTimesMatrix", 145: "OpMatrixTimesVector",
              146: "OpMatrixTimesMatrix", 147: "OpOuterProduct", 148: "OpDot"}


# What may carry NonUniform beside a load of an image or a sampler: the inlining
# adds loads of its own, but none of these.
SELECTING = {65: "OpAccessChain", 66: "OpInBoundsAccessChain", 86: "OpSampledImage"}

# Storage of an invocation or a workgroup, which no binding names: Workgroup and
# Private.
UNSHARED = (4, 6)


class Refused(Exception):
    """A module this tool does not take or does not give."""


class Layouts:
    """What a module says of its types, for the layout of its buffers."""

    def __init__(self):
        self.types = {}
        self.values = {}
        self.marks = {}
        self.known = {}

    def note(self, opcode, operands, words):
        if opcode in OP_TYPES and words.result != 0:
            # With the places of the types and constants among them.
            self.types[words.result] = (opcode, operands[1:],
                                        {place - 2 for place, _ in words.uses})
        elif opcode == OP_CONSTANT and len(operands) == 3:
            self.values[operands[1]] = operands[2]
        elif (opcode == OP_DECORATE and operands[1] == spirv_layouts.ARRAY_STRIDE) or (
                opcode == OP_MEMBER_DECORATE and operands[2] in spirv_layouts.MEMBER_LAYOUTS):
            self.marks.setdefault(operands[0], set()).add(operands[1:])

    def of(self, ident, above=()):
        """A type written out without ids: its kind, its numbers, its
        strides and offsets, and the types in it. A type behind an address that
        holds itself is told by how far above it stands."""
        if ident in above:
            return ("above", len(above) - above.index(ident))
        if ident in self.values:
            return ("value", self.values[ident])
        if ident not in self.types:
            return ("other",)
        if ident not in self.known:
            opcode, operands, named = self.types[ident]
            told = (opcode, tuple(sorted(self.marks.get(ident, ()))),
                    tuple(self.of(operand, (*above, ident)) if i in named else operand
                          for i, operand in enumerate(operands)))
            if above:
                return told
            self.known[ident] = told
        return self.known[ident]


class Function:
    """What one function calls, and how many of its instructions, by kind, lack
    a decoration that must not get lost."""

    def __init__(self):
        self.calls = Counter()
        self.loose = Counter()


class Module:
    """What the tool compares of a module."""

    def __init__(self, code):
        self.entries = {}
        self.modes = Counter()
        self.capabilities = set()
        self.interface = {name: set() for name in INTERFACE.values()}
        self.interface["buffers' layouts"] = set()
        self.functions = {}
        self.wholes = {}
        self.marked = marked = {DECORATION_NO_CONTRACTION: set(), DECORATION_NON_UNIFORM: set()}
        opaque = set()
        modes = []
        function = None
        layouts = Layouts()
        reader = spirv_words.Reader()
        for opcode, operands in instructions(code):
            layouts.note(opcode, operands, reader.read([opcode, *operands]))
            if opcode == OP_ENTRY_POINT:
                self.entries[operands[1]] = (operands[0], text(operands[2:]))
            elif opcode in (OP_EXECUTION_MODE, OP_EXECUTION_MODE_ID):
                modes.append((opcode, operands))
            elif opcode == OP_CAPABILITY:
                self.capabilities.add(operands[0])
            elif opcode == OP_DECORATE and operands[1] in marked:
                marked[operands[1]].add(operands[0])
            elif opcode == OP_DECORATE and operands[1] in INTERFACE:
                self.interface[INTERFACE[operands[1]]].add(tuple(operands[2:]))
            elif opcode == OP_VARIABLE and operands[2] in spirv_layouts.LAID_OUT:
                self.interface["buffers' layouts"].add(layouts.of(operands[0]))
            elif opcode == OP_FUNCTION:
                function = self.functions[operands[1]] = Function()
            elif opcode == OP_FUNCTION_END:
                function = None
            elif function is not None and opcode == OP_FUNCTION_CALL:
                function.calls[operands[2]] += 1
            elif opcode in (OP_TYPE_IMAGE, OP_TYPE_SAMPLER, OP_TYPE_SAMPLED_IMAGE):
                opaque.add(operands[0])
            elif function is not None and opcode in ARITHMETIC:
                if operands[1] not in marked[DECORATION_NO_CONTRACTION]:
                    function.loose[DECORATION_NO_CONTRACTION,
                                   f"{ARITHMETIC[opcode]} lost their NoContraction"] += 1
            elif function is not None and (opcode in SELECTING or
                                           (opcode == OP_LOAD and operands[0] in opaque)):
                if operands[1] not in marked[DECORATION_NON_UNIFORM]:
                    function.loose[DECORATION_NON_UNIFORM,
                                   f"{SELECTING.get(opcode, 'OpLoad')} lost their NonUniform"] += 1
        for opcode, operands in modes:
            # An id as an operand may get another number, so only their count.
            said = tuple(operands[1:]) if opcode == OP_EXECUTION_MODE else (operands[1],
                                                                          len(operands))
            self.modes[(self.entries.get(operands[0]), opcode, said)] += 1

    def whole(self, function, above=()):
        """The calls below a function, and its instructions that lack a
        decoration, each as often as with every call in its place."""
        if function in above:
            raise Refused("a function calls itself, which SPIR-V forbids a shader")
        if function not in self.functions:
            raise Refused("a call of a function the module does not hold: link it first")
        if function not in self.wholes:
            calls, loose = 0, Counter(self.functions[function].loose)
            for called, times in self.functions[function].calls.items():
                below, more = self.whole(called, (*above, function))
                calls += times * (1 + below)
                for what, count in more.items():
                    loose[what] += times * count
            self.wholes[function] = calls, loose
        return self.wholes[function]

    def below(self, names):
        """The functions of the named entry points and all they call."""
        reached = set()
        pending = [ident for ident, entry in self.entries.items() if entry[1] in names]
        while pending:
            function = pending.pop()
            if function not in reached:
                reached.add(function)
                pending += self.functions[function].calls
        return reached


def instructions(code):
    """Each instruction's opcode and operands."""
    if len(code) < 20 or len(code) % 4 != 0:
        raise Refused("not a whole SPIR-V module")
    words = struct.unpack(f"<{len(code) // 4}I", code)
    if words[0] != MAGIC:
        raise Refused("not little-endian SPIR-V")
    at = 5
    while at < len(words):
        count = words[at] >> 16
        if count == 0 or at + count > len(words):
            raise Refused("a damaged SPIR-V instruction")
        yield words[at] & 0xFFFF, words[at + 1:at + count]
        at += count


def read(code):
    """The module, or Refused where an instruction does not fit SPIR-V's
    grammar."""
    try:
        return Module(code)
    except spirv_words.Unreadable as refusal:
        raise Refused(str(refusal)) from None
    except (IndexError, struct.error):
        raise Refused("a damaged SPIR-V instruction") from None


def text(words):
    """The string that starts the words."""
    return struct.pack(f"<{len(words)}I", *words).split(b"\0")[0].decode("utf-8", "replace")


def only(code, wanted):
    """The module with those entry points alone whose name is wanted."""
    header, kept, gone = struct.unpack("<5I", code[:20]), [], set()
    for opcode, operands in instructions(code):
        if opcode == OP_ENTRY_POINT and not wanted(text(operands[2:])):
            gone.add(operands[1])
        elif opcode not in (OP_EXECUTION_MODE, OP_EXECUTION_MODE_ID) or operands[0] not in gone:
            kept += [(len(operands) + 1) << 16 | opcode, *operands]
    return struct.pack(f"<{5 + len(kept)}I", *header, *kept)


def idle(code):
    """The workgroup and private variables of a module that nothing uses, by
    their ids: only names and decorations speak of them."""
    found, used, reader = set(), set(), spirv_words.Reader()
    for opcode, operands in instructions(code):
        words = reader.read([opcode, *operands])
        if opcode == OP_VARIABLE and operands[2] in UNSHARED:
            found.add(operands[1])
        if opcode not in spirv_loops.ANNOTATIONS:
            used.update(ident for _, ident in words.uses)
    return found - used


def without_idle(code):
    """The module without those."""
    header, kept, gone = struct.unpack("<5I", code[:20]), [], idle(code)
    for opcode, operands in instructions(code):
        if ((opcode == OP_VARIABLE and operands[1] in gone) or
                (opcode in spirv_loops.ANNOTATIONS and operands[0] in gone)):
            continue
        kept += [(len(operands) + 1) << 16 | opcode, *operands]
    return struct.pack(f"<{5 + len(kept)}I", *header, *kept)


def problem(before, after, names):
    """Why the module after is not the module before with the calls of the
    named entry points in their place, or None."""
    old, new = read(before), read(after)
    if sorted(old.entries.values()) != sorted(new.entries.values()):
        return "the entry points differ"
    if old.modes != new.modes:
        return "an entry point's execution modes differ"
    if old.capabilities != new.capabilities:
        return "the capabilities differ"
    for name, found in old.interface.items():
        if found != new.interface[name]:
            return f"the {name} differ"
    more = len(idle(after)) - len(idle(before))
    if more > 0:
        return f"{more} workgroup or private variables are left that nothing uses"
    ids = {entry: ident for ident, entry in new.entries.items()}
    for ident, entry in old.entries.items():
        had, may = old.whole(ident)
        calls, loose = new.whole(ids[entry])
        named = entry[1] in names
        if named and calls > 0:
            return (f"entry point {entry[1]} has {calls} calls left, which spirv-opt could not "
                    "put in their place")
        if not named and calls != had:
            return f"entry point {entry[1]}, not to be inlined, has {calls} calls and had {had}"
        for what, count in loose.items():
            # The passes may write an instruction twice, which loses nothing
            # where no instruction says it.
            if count > may[what] and old.marked[what[0]]:
                return f"in entry point {entry[1]}, {count - may[what]} {what[1]}"
    return None


def run(*command):
    """Runs a tool; its words are the refusal when it fails."""
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        said = (result.stderr + result.stdout).strip()
        raise Refused(f"{command[0]} failed:\n{said}")


def pinned():
    """Refuses SPIRV-Tools other than the pin's."""
    for tool in ("spirv-opt", "spirv-link", "spirv-val"):
        found = " ".join(shader_tools.output(tool, "--version").split()[:2])
        if found != shader_tools.PINNED["SPIRV-Tools"]:
            raise Refused(f"{tool}: installed {found or 'not found'}, pinned "
                          f"{shader_tools.PINNED['SPIRV-Tools']}")


def optimise(code, passes, path):
    """The module after spirv-opt's passes, without the workgroup and private
    variables that nothing uses, left at the path."""
    with open(path + ".in", "wb") as file:
        file.write(code)
    run("spirv-opt", f"--target-env={ENVIRONMENT}", *passes, path + ".in", "-o", path)
    with open(path, "rb") as file:
        made = without_idle(file.read())
    with open(path, "wb") as file:
        file.write(made)


def inline(source, output, names, counters=True):
    """Writes the source with the calls of the named entry points in their
    place, and without counters where their loops surely end if those are not
    to stay, or raises Refused and writes nothing."""
    pinned()
    with open(source, "rb") as file:
        before = file.read()
    entries = {name for _, name in read(before).entries.values()}
    for name in names:
        if name not in entries:
            raise Refused(f"no entry point {name}, only {', '.join(sorted(entries))}")
    try:
        mended = spirv_layouts.drop_workgroup_layouts(before)
    except spirv_layouts.LayoutError as wrong:
        raise Refused(str(wrong)) from None

    def of_named(code):
        if counters:
            return code
        code, taken, loops = spirv_loops.drop_loop_counters(code, read(code).below(names))
        print(f"{source}: {taken} of {loops} loops lost their counter")
        return code

    passes = PASSES if counters else PASSES + MERGING
    with tempfile.TemporaryDirectory() as work:
        made = os.path.join(work, "inlined.spv")
        if entries == set(names):
            optimise(of_named(mended), passes, made)
        else:
            rest = os.path.join(work, "rest.spv")
            named = os.path.join(work, "named.spv")
            optimise(of_named(only(mended, lambda name: name in names)), passes, named)
            optimise(only(mended, lambda name: name not in names), PASSES[-1:], rest)
            run("spirv-link", "--target-env", ENVIRONMENT, rest, named, "-o", made)
        run("spirv-val", "--target-env", ENVIRONMENT, made)
        with open(made, "rb") as file:
            after = file.read()
    wrong = problem(before, after, names)
    if wrong is not None:
        raise Refused(wrong)
    with open(output, "wb") as file:
        file.write(after)


# A vertex entry point 10 ("a") and a compute one 20 ("b", 8 by 8 by 1), a
# binding, a location and a specialization constant. Function 30 multiplies
# and 31 adds and calls 30 twice. {} holds decorations, then functions.
SELF_TEST = """
    17 1
    15 0 10 97
    15 5 20 98
    16 20 17 8 8 1
    71 40 34 0
    71 40 33 {binding}
    71 41 30 2
    71 42 1 7
    71 45 6 4
    {marks}
    21 43 32 0
    29 45 43
    32 46 12 45
    59 46 40 12
    {functions}
"""
CALLING = """
    54 1 10 0 2
    57 1 50 31
    129 1 51 6 6
    56
    54 1 20 0 2
    56
    54 1 30 0 2
    133 1 52 6 6
    65 8 56 40 7
    56
    54 1 31 0 2
    129 1 53 6 6
    57 1 54 30
    57 1 55 30
    56
"""
INLINED = """
    54 1 10 0 2
    129 1 60 6 6
    133 1 61 6 6
    65 8 63 40 7
    133 1 62 6 6
    65 8 64 40 7
    129 1 51 6 6
    56
    54 1 20 0 2
    56
"""


def self_test():
    from spirv_loads import assemble

    def module(functions, *exact, binding=3, change=("", "")):
        # An access chain among them is not uniform, any other is exact.
        marks = "\n".join(f"71 {ident} {5300 if ident in (56, 63, 64) else 42}"
                          for ident in exact)
        return assemble(SELF_TEST.format(binding=binding, marks=marks,
                                         functions=functions).replace(*change))

    every, made = (51, 52, 53), (51, 60, 61, 62)
    calling = module(CALLING, *every)
    cases = (
        ("calls in their place", calling, module(INLINED, *made), None),
        ("nothing exact before or after", module(CALLING), module(INLINED), None),
        ("more exact than before", module(CALLING), module(INLINED, *made), None),
        ("one function's exact, the other's not", module(CALLING, 52),
         module(INLINED, 61, 62), None),
        ("a branch never taken gone", calling,
         module(INLINED.replace("133 1 62 6 6", ""), 51, 60, 61), None),
        ("a call left", calling, calling, "entry point a has 3 calls left"),
        ("one product no longer exact", calling, module(INLINED, 51, 60, 61),
         "in entry point a, 1 OpFMul lost"),
        ("an access no longer marked as not uniform", module(CALLING, *every, 56),
         module(INLINED, *made, 63), "in entry point a, 1 OpAccessChain lost their NonUniform"),
        ("both accesses marked", module(CALLING, *every, 56),
         module(INLINED, *made, 63, 64), None),
        ("a sum of the entry's own no longer exact", module(CALLING, 51, 53),
         module(INLINED, 60), "in entry point a, 1 OpFAdd lost"),
        ("another binding", calling, module(INLINED, *made, binding=4), "the bindings differ"),
        ("a location gone", calling, module(INLINED, *made, change=("71 41 30 2", "")),
         "the locations differ"),
        ("a buffer's stride gone", calling, module(INLINED, *made, change=("71 45 6 4", "")),
         "the buffers' layouts differ"),
        ("a buffer's stride another", calling,
         module(INLINED, *made, change=("71 45 6 4", "71 45 6 16")), "the buffers' layouts differ"),
        ("a constant gone", calling, module(INLINED, *made, change=("71 42 1 7", "")),
         "the specialization constants differ"),
        ("another workgroup", calling, module(INLINED, *made, change=("17 8 8 1", "17 8 4 1")),
         "an entry point's execution modes differ"),
        ("an entry point's name", calling, module(INLINED, *made, change=("20 98", "20 99")),
         "the entry points differ"),
        ("another capability", calling, module(INLINED, *made, change=("17 1\n", "17 2\n")),
         "the capabilities differ"),
        ("a function that calls itself", module(CALLING.replace("57 1 54 30", "57 1 54 31")),
         module(INLINED), "a function calls itself"),
        ("a function of another module", module(CALLING.replace("57 1 54 30", "57 1 54 39")),
         module(INLINED), "a call of a function the module does not hold"),
        ("a damaged module", calling[:-2], calling, "not a whole SPIR-V module"),
        ("an instruction too short", calling, calling + struct.pack("<I", 1 << 16 | 15),
         "an instruction of opcode 15 that is too short"),
        ("an instruction of no grammar", calling, calling + struct.pack("<I", 1 << 16 | 60000),
         "opcode 60000"),
        ("an instruction past the end", calling, calling + struct.pack("<I", 5 << 16 | 1),
         "a damaged SPIR-V instruction"),
    )
    # Where nothing is marked, an instruction written twice is no loss.
    cases += (("a product written twice, none exact", module(CALLING),
               module(INLINED.replace("133 1 62 6 6", "133 1 62 6 6\n    133 1 71 6 6")), None),)
    # Entry point b, which is not named, calls 30, and still does after.
    second = "54 1 20 0 2\n    56"
    keeps = "54 1 20 0 2\n    57 1 70 30\n    56"
    product = "54 1 30 0 2\n    133 1 52 6 6\n    56\n"
    both = module(CALLING.replace(second, keeps), *every)
    halves = module(INLINED.replace(second, keeps) + product, *made, 52)
    named = (
        ("one entry point inlined, the other as it was", both, halves, None),
        ("the other inlined as well", both,
         module(INLINED.replace(second, keeps.replace("57 1 70 30", "133 1 70 6 6")), *made, 70),
         "entry point b, not to be inlined, has 0 calls and had 1"),
        ("the named one as it was", both, both, "entry point a has 3 calls left"),
        ("the other's product no longer exact", both,
         module(INLINED.replace(second, keeps) + product, *made),
         "in entry point b, 1 OpFMul lost"),
    )
    # Workgroup variable 80, which function 31 loads, and 81, which only a
    # decoration speaks of.
    types = "59 46 40 12\n"
    memory = types + "    32 47 4 43\n    59 47 80 4\n"
    spare = memory + "    59 47 81 4\n"
    loads = CALLING.replace("129 1 53 6 6", "61 43 82 80\n    129 1 53 6 6")
    loaded = INLINED.replace("133 1 61 6 6", "61 43 82 80\n    133 1 61 6 6")
    marks = ("71 45 6 4\n", "71 45 6 4\n    71 81 24\n")

    def holding(functions, variables, *exact):
        text = SELF_TEST.replace(types, variables)
        if variables is spare:
            text = text.replace(*marks)
        return assemble(text.format(binding=3, functions=functions, marks="\n".join(
            f"71 {ident} 42" for ident in exact)))

    cases += (
        ("a workgroup variable that is used", holding(loads, memory, *every),
         holding(loaded, memory, *made), None),
        ("one that nothing uses, before and after", holding(loads, spare, *every),
         holding(loaded, spare, *made), None),
        ("one that nothing uses only after", holding(loads, memory, *every),
         holding(loaded, spare, *made), "1 workgroup or private variables are left"),
    )
    failed = 0
    if (without_idle(holding(loaded, spare, *made)) != holding(loaded, memory, *made) or
            without_idle(calling) != calling):
        print("mrhi_inline: not the variables that nothing uses are gone", file=sys.stderr)
        failed += 1
    for what, before, after, wanted in cases + named:
        try:
            told = problem(before, after, ("a",) if (what, before, after, wanted) in named else ("a", "b"))
        except Refused as refusal:
            told = str(refusal)
        if told is not wanted and (wanted is None or told is None or not told.startswith(wanted)):
            print(f"mrhi_inline: {what}: told {told}, not {wanted}", file=sys.stderr)
            failed += 1
    if Module(both).below(("b",)) != {20, 30} or Module(both).below(("a",)) != {10, 30, 31}:
        print("mrhi_inline: the functions below an entry point are others", file=sys.stderr)
        failed += 1
    one = Module(only(both, lambda name: name == "b"))
    if set(one.entries) != {20} or [mode[0][1] for mode in one.modes] != ["b"]:
        print("mrhi_inline: a module with one entry point alone is not that", file=sys.stderr)
        failed += 1
    print(f"mrhi_inline: {failed} of the self-test's cases failed" if failed else
          "mrhi_inline: self-test passed")
    return 1 if failed else 0


def main():
    if sys.argv[1:] == ["--self-test"]:
        return self_test()
    parser = argparse.ArgumentParser(prog="mrhi_inline.py")
    parser.add_argument("--entry", metavar="NAME", action="append", required=True,
                        help="an entry point to inline, once for each")
    parser.add_argument("--drop-loop-counters", action="store_true",
                        help="take naga's counters out of their loops that surely end")
    parser.add_argument("spirv", metavar="SPIRV")
    parser.add_argument("output", metavar="OUTPUT")
    arguments = parser.parse_args()
    try:
        inline(arguments.spirv, arguments.output, tuple(arguments.entry),
               not arguments.drop_loop_counters)
    except (Refused, OSError) as refusal:
        sys.exit(f"mrhi_inline.py: {arguments.spirv}: {refusal}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
