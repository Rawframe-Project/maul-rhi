#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Takes naga's loop counters out where a loop surely ends, for
# tools/mrhi_inline.py --drop-loop-counters. naga counts the turns of every
# loop in a pair of 32-bit words and leaves it after 2^64 of them, since a
# driver may do anything with a loop that never ends. The count costs time in
# each turn, and it keeps a driver from seeing how often a short loop runs.
#
# A loop ends for sure, and loses its counter, when all of this holds:
# - each turn begins, before any other branch, with a test that leaves the loop;
# - the test compares a variable of the function with a bound;
# - the loop writes that variable once, where every turn passes: it adds a
#   constant to it or takes one off in the continue block. Nothing else can
#   reach the variable: it is given to no call and no pointer is made of it;
# - the bound stays the same in every turn: a constant, a value from before the
#   loop, a variable the loop does not write, a uniform or push constant, a
#   buffer's length, or a sum of such;
# - among the values the variable takes, wrapping around, there is one for which
#   the test leaves, whatever the bound is. So `i < n` with a step of 1 ends for
#   each n, but with a step of 256 only where n is known to be no more than
#   2^32 - 256, as a constant or `min(n, constant)` is, and `i <= n` only where n
#   is known to be below the largest number.
# How soon it ends is not asked: it may take almost 2^32 turns, where naga's
# counter lets 2^64 pass. Any other loop keeps its counter, a counter in any
# other shape stays as well, and nothing is refused. A function's inner loops are looked at one by one, so
# a turn itself ends.
#
# usage: spirv_loops.py --self-test

import sys

from spirv_layouts import join, split
from spirv_words import Reader

OP_EXT_INST = 12
OP_TYPE_INT = 21
OP_CONSTANT = 43
OP_CONSTANT_COMPOSITE = 44
OP_CONSTANT_NULL = 46
OP_FUNCTION = 54
OP_FUNCTION_END = 56
OP_VARIABLE = 59
OP_LOAD = 61
OP_STORE = 62
OP_ACCESS_CHAIN = (65, 66)
OP_ARRAY_LENGTH = 68
OP_COMPOSITE_CONSTRUCT = 80
OP_COMPOSITE_EXTRACT = 81
OP_IADD = 128
OP_ISUB = 130
OP_ALL = 155
OP_SELECT = 169
OP_IEQUAL = 170
OP_PHI = 245
OP_LOOP_MERGE = 246
OP_SELECTION_MERGE = 247
OP_LABEL = 248
OP_BRANCH = 249
OP_BRANCH_CONDITIONAL = 250
OP_SWITCH = 251
# Names and decorations, whose first word is the id they are about.
ANNOTATIONS = (5, 6, 71, 72, 332, 5632, 5633)
# A source line, and its end.
LINES = (8, 317)
STORAGE_FUNCTION = 7
# Storage no shader writes while it runs: Input, Uniform and PushConstant.
# (A buffer that a shader only reads may be written through another binding.
# SPIR-V older than 1.3 may call a buffer that shaders write a Uniform too, by
# BufferBlock; naga, whose counters alone are taken, never does.)
UNWRITTEN = (1, 2, 9)
# What gives the same value for the same operands: pointers and lengths of
# buffers, of GLSL's functions the few below, conversions, vectors taken
# apart and put together, integer and float arithmetic, comparisons and bits.
STEADY = frozenset([OP_EXT_INST, *OP_ACCESS_CHAIN, OP_ARRAY_LENGTH, *range(109, 125), *range(79, 83), *range(126, 142), *range(164, 192),
                  *range(194, 201)])
# GLSL's min, max and clamp, each for three kinds of numbers.
LEAST_OR_MOST = range(37, 46)
UMIN = 38
OP_SHIFT_RIGHT = 194
OP_BITWISE_AND = 199
# How a comparison is met from the other side, `n > i` for `i < n`.
MIRRORED = {170: 170, 171: 171, 172: 176, 173: 177, 174: 178, 175: 179, 176: 172, 177: 173,
            178: 174, 179: 175}
NEGATED = {170: 171, 171: 170, 172: 178, 173: 179, 174: 176, 175: 177, 176: 174, 177: 175,
           178: 172, 179: 173}
LARGEST = (1 << 32) - 1


class Function:
    """A function's blocks, and what its instructions define and use."""

    def __init__(self, body, reader):
        self.blocks = {}
        self.defined = {}
        self.home = {}
        self.escaped = set()
        self.uses = {}
        self.operands = {}
        self.next = {}
        at = None
        for x in body:
            words = reader.read(x)
            if x[0] == OP_FUNCTION_END:
                break
            if x[0] == OP_LABEL:
                at = words.result
                self.blocks[at] = []
                self.next[at] = []
            elif at is not None and x[0] not in LINES:
                self.blocks[at].append(x)
                if x[0] == OP_BRANCH:
                    self.next[at] = words.ids
                elif x[0] in (OP_BRANCH_CONDITIONAL, OP_SWITCH):
                    self.next[at] = words.ids[1:]
            if words.result != 0:
                self.defined[words.result] = x
                self.home[words.result] = at
                self.operands[words.result] = words.ids
            # Anything that names a variable but to load it whole or store to
            # it whole may write it.
            whole = 3 if x[0] == OP_LOAD else 1 if x[0] == OP_STORE else None
            for place, ident in words.uses:
                self.uses[ident] = self.uses.get(ident, 0) + 1
                if place != whole:
                    self.escaped.add(ident)

    def within(self, header, merge):
        """The blocks of a loop, or more: those it may reach before its end."""
        reached, pending = set(), [header]
        while pending:
            at = pending.pop()
            if at not in reached and at != merge:
                reached.add(at)
                pending += self.next[at]
        return reached


class Loops:
    """The loops of a module's functions."""

    def __init__(self, found):
        self.words = {}
        self.integers = set()
        self.zeros = set()
        self.storage = {}
        for x in found:
            if x[0] == OP_FUNCTION:
                break
            if x[0] == OP_TYPE_INT and x[2] == 32:
                self.integers.add(x[1])
            elif x[0] == OP_CONSTANT and x[1] in self.integers and len(x) == 4:
                self.words[x[2]] = x[3]
            elif x[0] == OP_CONSTANT_NULL:
                self.zeros.add(x[2])
                if x[1] in self.integers:
                    self.words[x[2]] = 0
            elif x[0] == OP_CONSTANT_COMPOSITE and all(self.words.get(w) == 0 for w in x[3:]):
                self.zeros.add(x[2])
            elif x[0] == OP_VARIABLE:
                self.storage[x[2]] = x[3]

    def steady(self, function, inside, ident, depth=0):
        """Whether a value is the same in every turn of a loop."""
        if ident not in function.defined or function.home[ident] not in inside:
            return True
        x = function.defined[ident]
        if x[0] == OP_LOAD:
            pointer = x[3]
            chain = function.defined.get(pointer)
            if chain is not None and chain[0] == OP_VARIABLE:
                return pointer not in function.escaped and not any(
                    y[0] == OP_STORE and y[1] == pointer
                    for label in inside for y in function.blocks[label])
            if chain is not None and chain[0] in OP_ACCESS_CHAIN:
                return (self.storage.get(self.root(function, chain)) in UNWRITTEN and
                        self.each(function, inside, pointer, depth))
            return self.storage.get(pointer) in UNWRITTEN
        if x[0] == OP_EXT_INST and x[4] not in LEAST_OR_MOST:
            return False
        # A buffer's length by its pointer, which is steady as a chain's
        # base and indices are.
        return x[0] in STEADY and self.each(function, inside, ident, depth)

    def root(self, function, chain):
        """What a chain starts from, through the chains it stands on, whose
        own indices `each` asks for."""
        for _ in range(8):
            base = function.defined.get(chain[3])
            if base is None or base[0] not in OP_ACCESS_CHAIN:
                return chain[3]
            chain = base
        return None

    def each(self, function, inside, ident, depth):
        """Whether all that an instruction uses is steady."""
        return depth < 8 and all(self.steady(function, inside, used, depth + 1)
                                 for used in function.operands[ident])

    def most(self, function, bound, depth=0):
        """The largest an unsigned value may be, as far as it can be told."""
        if bound in self.words:
            return self.words[bound]
        x = function.defined.get(bound)
        if x is not None and depth < 8:
            if x[0] == OP_EXT_INST and x[4] == UMIN:
                return min(self.most(function, i, depth + 1) for i in x[5:])
            if x[0] == OP_BITWISE_AND:
                return min(self.most(function, i, depth + 1) for i in x[3:])
            if x[0] == OP_SHIFT_RIGHT and self.words.get(x[4], 32) < 32:
                return self.most(function, x[3], depth + 1) >> self.words[x[4]]
        return LARGEST

    def leaves(self, function, stays, step, bound):
        """Whether the test `variable stays bound` fails for one of the
        values the variable takes at least. They lie a power of two apart, the
        largest that divides the step, from some first value on."""
        apart = step & -step
        if apart == 0:
            return False
        if stays == 171:
            # `!=` fails for the bound alone, which only steps of 1 must meet.
            return apart == 1
        if stays == 170:
            return True
        # In order, signed numbers are the unsigned ones moved by half.
        value = self.words.get(bound)
        if value is not None and stays in (173, 175, 177, 179):
            value ^= (LARGEST + 1) // 2
        elif value is None and stays in (176, 178):
            value = self.most(function, bound)
        if stays in (176, 177):    # below: the top values fail.
            return apart == 1 or (value is not None and value <= LARGEST - (apart - 1))
        if stays in (178, 179):
            return value is not None and value < LARGEST - (apart - 1)
        if stays in (172, 173):    # above: the low values fail.
            return apart == 1 or (value is not None and value >= apart - 1)
        return value is not None and value > apart - 1

    def ends(self, function, first, merge, tail, inside):
        """Whether a loop, whose turns begin at a block, surely ends."""
        at, seen = first, set()
        while at not in seen and at in inside:
            seen.add(at)
            last = function.blocks[at][-1]
            if last[0] != OP_BRANCH:
                break
            at = last[1]
        else:
            return False
        if last[0] != OP_BRANCH_CONDITIONAL:
            return False
        out = [side == merge or (side in function.blocks and
                                 function.blocks[side] == [[OP_BRANCH, merge]])
               for side in last[2:4]]
        test = function.defined.get(last[1])
        if out[0] == out[1] or test is None or test[0] not in MIRRORED:
            return False
        stays = test[0] if out[1] else NEGATED[test[0]]
        for counted, bound, kind in ((test[3], test[4], stays),
                                     (test[4], test[3], MIRRORED[stays])):
            step = self.step(function, inside, tail, counted, seen)
            if (step is not None and self.steady(function, inside, bound) and
                    self.leaves(function, kind, step, bound)):
                return True
        return False

    def step(self, function, inside, tail, counted, seen):
        """What each turn adds to the variable a value was loaded from, or
        None where it may take another course. The load is in a block that
        each turn passes before its test."""
        x = function.defined.get(counted)
        if x is None or x[0] != OP_LOAD or function.home[counted] not in seen:
            return None
        variable = function.defined.get(x[3])
        if (variable is None or variable[0] != OP_VARIABLE or variable[3] != STORAGE_FUNCTION or
                x[3] in function.escaped):
            return None
        stores = [(label, y[2]) for label in inside for y in function.blocks[label]
                  if y[0] == OP_STORE and y[1] == x[3]]
        if len(stores) != 1 or stores[0][0] != tail:
            return None
        made = function.defined.get(stores[0][1])
        if made is None or made[0] not in (OP_IADD, OP_ISUB) or made[1] not in self.integers:
            return None
        for one, other in ((made[3], made[4]), (made[4], made[3])):
            loaded = function.defined.get(one)
            if (other in self.words and loaded is not None and loaded[0] == OP_LOAD and
                    loaded[3] == x[3] and function.home[one] == tail and
                    (made[0] == OP_IADD or one == made[3])):
                add = self.words[other]
                return add if made[0] == OP_IADD else (-add) & LARGEST
        return None

    def counter(self, function, header, merge):
        """naga's counter at a loop's header: its two blocks, the block after
        them and the variable; None where there is none of that very shape."""
        last = function.blocks[header][-1]
        if last[0] != OP_BRANCH:
            return None
        check = function.blocks.get(last[1], [])
        if [x[0] for x in check] != [OP_LOAD, OP_IEQUAL, OP_ALL, OP_SELECTION_MERGE,
                                     OP_BRANCH_CONDITIONAL]:
            return None
        load, equal, both, _, leave = check
        variable = function.defined.get(load[3])
        if (load[2] not in equal[3:] or not self.zeros & set(equal[3:]) or
                both[3] != equal[2] or leave[1] != both[2] or leave[2] != merge or
                variable is None or variable[0] != OP_VARIABLE or
                load[3] in function.escaped):
            return None
        count = function.blocks.get(leave[3], [])
        if [x[0] for x in count] != [OP_COMPOSITE_EXTRACT, OP_IEQUAL, OP_SELECT,
                                     OP_COMPOSITE_CONSTRUCT, OP_ISUB, OP_STORE, OP_BRANCH]:
            return None
        if count[4][3] != load[2] or count[5][1:] != [load[3], count[4][2]]:
            return None
        # Nobody else may use what these blocks make. In them each value is used
        # once, but for the loaded pair: by the comparison, the extract and the
        # subtraction.
        if any(function.uses[x[2]] != (3 if x is load else 1)
               for x in (load, equal, both, *count[:5])):
            return None
        # That load and that store are all that names the variable.
        if function.uses[load[3]] != 2 or any(x[0] == OP_PHI for x in function.blocks[merge]):
            return None
        return last[1], leave[3], count[6][1], load[3]


def drop_loop_counters(code, wanted=None):
    """The module without the counters of the loops that surely end, in the
    functions whose ids are wanted (None for all), how many that were, and how
    many loops there are in those."""
    header, found = split(code)
    loops, reader = Loops(found), Reader()
    out, body, taken, total, gone = [], None, 0, 0, set()
    for x in found:
        if x[0] == OP_FUNCTION:
            body = []
        if body is None:
            reader.read(x)
            out.append(x)
            continue
        body.append(x)
        if x[0] != OP_FUNCTION_END:
            continue
        if wanted is None or body[0][2] in wanted:
            changed, count = without(loops, Function(body, reader), body, gone)
            taken += count
            total += sum(y[0] == OP_LOOP_MERGE for y in body)
            body = changed
        else:
            for y in body:
                reader.read(y)
        out += body
        body = None
    return join(header, [x for x in out if x[0] not in ANNOTATIONS or x[1] not in gone]), taken, total


def without(loops, function, body, gone):
    """A function's instructions without such counters, how many those were,
    and their variables in gone."""
    emptied, taken = {}, 0
    for label, block in function.blocks.items():
        merges = [x for x in block if x[0] == OP_LOOP_MERGE]
        if not merges:
            continue
        merge, tail = merges[0][1:3]
        counter = loops.counter(function, label, merge)
        if counter is None:
            continue
        check, count, first, variable = counter
        inside = function.within(label, merge)
        if tail in inside and loops.ends(function, first, merge, tail, inside):
            emptied[check] = [OP_BRANCH, count]
            emptied[count] = [OP_BRANCH, first]
            made = {x[2] for x in function.blocks[check] + function.blocks[count][:-1]
                    if x[0] in (OP_LOAD, OP_IEQUAL, OP_ALL, OP_COMPOSITE_EXTRACT, OP_SELECT,
                                OP_COMPOSITE_CONSTRUCT, OP_ISUB)}
            gone |= made | {variable}
            taken += 1
    out, at = [], None
    for x in body:
        if x[0] == OP_LABEL:
            at = x[1]
            out.append(x)
            if at in emptied:
                out.append(emptied[at])
        elif at in emptied and x[0] != OP_FUNCTION_END:
            continue
        elif x[0] != OP_VARIABLE or x[2] not in gone:
            out.append(x)
    return out, taken


# A loop as naga writes it: `for (var i = 0u; i < n; i++) { }` with n in
# variable 41, i in 40, the counter in 42. Header 50, the counter's blocks 51
# and 52, the test in 53, the body 55, the continue block 56, the end 57.
SELF_TEST = """
    11 1 1280527431 1685353262 808793134 0
    5 42 27491
    21 2 32 0
    21 3 32 1
    20 4
    23 5 2 2
    23 6 4 2
    7 9 97
    32 25 12 2
    59 25 26 12
    43 2 10 0
    43 2 11 1
    43 2 12 256
    43 2 13 4294967295
    43 2 14 4294967040
    43 3 15 1
    43 3 16 2147483647
    43 3 17 0
    44 5 18 10 10
    44 5 19 13 13
    32 7 7 2
    32 8 7 5
    32 9 2 2
    59 9 20 2
    32 21 12 2
    59 21 22 12
    33 23 1 2
    54 1 30 0 23
    55 2 31
    248 32
    59 7 40 7 10
    59 7 41 7 10
    59 8 42 7 19
    249 50
    248 50
    246 57 56 0
    249 51
    248 51
    61 5 60 42
    170 6 61 18 60
    155 4 62 61
    247 52 0
    250 62 57 52
    248 52
    81 2 63 60 1
    170 4 64 63 10
    169 2 65 64 11 10
    80 5 66 65 11
    130 5 67 60 66
    62 42 67
    249 53
    248 53
    61 2 70 40
    61 2 71 41
    176 4 72 70 71
    247 55 0
    250 72 55 54
    248 54
    249 57
    248 55
    249 56
    248 56
    61 2 73 40
    128 2 74 73 11
    62 40 74
    249 50
    248 57
    253
    56
"""
# Changes of it, and whether the loop still ends for sure.
CASES = (
    ("as it is", True),
    ("the bound a constant", True, ("176 4 72 70 71", "176 4 72 70 12")),
    ("the bound a parameter", True, ("176 4 72 70 71", "176 4 72 70 31")),
    ("the bound a uniform", True, ("61 2 71 41", "61 2 71 20")),
    ("the bound in a buffer, which may change", False, ("61 2 71 41", "61 2 71 22")),
    ("the bound written in the loop", False, ("248 55\n", "248 55\n    62 41 31\n")),
    ("the bound's variable given to a call", False, ("248 55\n", "248 55\n    57 1 80 30 41\n")),
    ("the bound a sum of steady ones", True,
     ("176 4 72 70 71", "128 2 81 71 31\n    176 4 72 70 81")),
    ("the bound the variable itself and one", False,
     ("176 4 72 70 71", "128 2 81 70 11\n    176 4 72 70 81")),
    ("the bound on the left", True, ("176 4 72 70 71", "172 4 72 71 70")),
    ("the sides of the branch turned", True,
     ("176 4 72 70 71", "174 4 72 70 71"), ("250 72 55 54", "250 72 54 55")),
    ("the test turned alone", False, ("250 72 55 54", "250 72 54 55")),
    ("up to a bound and with it", False, ("176 4 72 70 71", "178 4 72 70 71")),
    ("up to a constant and with it", True, ("176 4 72 70 71", "178 4 72 70 12")),
    ("up to the largest number and with it", False, ("176 4 72 70 71", "178 4 72 70 13")),
    ("signed, up to its largest and with it", False,
     ("176 4 72 70 71", "179 4 72 70 16")),
    ("signed, up to one and with it", True, ("176 4 72 70 71", "179 4 72 70 15")),
    ("down to more than a bound", True,
     ("128 2 74 73 11", "130 2 74 73 11"), ("176 4 72 70 71", "172 4 72 70 71")),
    ("down to zero and with it", False,
     ("128 2 74 73 11", "130 2 74 73 11"), ("176 4 72 70 71", "174 4 72 70 10")),
    ("down to one and with it", True,
     ("128 2 74 73 11", "130 2 74 73 11"), ("176 4 72 70 71", "174 4 72 70 11")),
    ("one less a variable, which goes to and fro", False, ("128 2 74 73 11", "130 2 74 11 73")),
    ("until it is a bound", True, ("176 4 72 70 71", "171 4 72 70 71")),
    ("until it is a bound, by 256", False,
     ("176 4 72 70 71", "171 4 72 70 71"), ("128 2 74 73 11", "128 2 74 73 12")),
    ("by 256 to any bound", False, ("128 2 74 73 11", "128 2 74 73 12")),
    ("by 256 to the last it cannot pass", True,
     ("128 2 74 73 11", "128 2 74 73 12"), ("176 4 72 70 71", "176 4 72 70 14")),
    ("by 256 to the largest number", False,
     ("128 2 74 73 11", "128 2 74 73 12"), ("176 4 72 70 71", "176 4 72 70 13")),
    ("by 256 to the least of a bound and a constant", True,
     ("128 2 74 73 11", "128 2 74 73 12"),
     ("176 4 72 70 71", "12 2 81 1 38 71 14\n    176 4 72 70 81")),
    ("by 256 to the most of a bound and a constant", False,
     ("128 2 74 73 11", "128 2 74 73 12"),
     ("176 4 72 70 71", "12 2 81 1 41 71 14\n    176 4 72 70 81")),
    ("by nothing", False, ("128 2 74 73 11", "128 2 74 73 10")),
    ("by a variable", False, ("128 2 74 73 11", "128 2 74 73 31")),
    ("the variable written in the body too", False, ("248 55\n", "248 55\n    62 40 10\n")),
    ("the variable written in the body alone", False,
     ("    62 40 74\n", ""), ("248 55\n", "248 55\n    62 40 11\n")),
    ("the bound in a buffer, and a source line of its number after the loop", False,
     ("61 2 71 41", "61 2 71 22"), ("248 57\n    253", "248 57\n    8 9 71 1\n    253")),
    ("source lines among all of it", True,
     ("170 6 61 18 60", "8 9 60 1\n    170 6 61 18 60"), ("130 5 67 60 66", "8 9 42 1\n    130 5 67 60 66"),
     ("249 57\n", "8 9 40 1\n    249 57\n"), ("62 40 74", "8 9 74 1\n    62 40 74")),
    ("the bound a buffer's length", True,
     ("61 2 71 41", "65 25 80 26 10\n    68 2 71 80 0")),
    ("the bound the length of a buffer another turn chooses", False,
     ("61 2 71 41", "61 2 83 22\n    65 25 80 26 83\n    68 2 71 80 0")),
    ("the bound the same by a chain on a chain", False,
     ("61 2 71 41", "61 2 83 22\n    65 25 80 26 83\n    65 25 81 80 10\n    68 2 71 81 0")),
    ("the bound a uniform's member, by a chain on a chain", True,
     ("61 2 71 41", "65 9 80 20 10\n    65 9 81 80 11\n    61 2 71 81")),
    ("the same, the first chain before the loop", True,
     ("59 8 42 7 19", "59 8 42 7 19\n    65 9 80 20 10"),
     ("61 2 71 41", "65 9 81 80 11\n    61 2 71 81")),
    ("a uniform's member another turn chooses in the first chain", False,
     ("61 2 71 41", "61 2 83 22\n    65 9 80 20 83\n    65 9 81 80 11\n    61 2 71 81")),
    ("a member of a buffer, which may change, by a chain on a chain", False,
     ("61 2 71 41", "65 21 80 22 10\n    65 21 81 80 11\n    61 2 71 81")),
    ("a member of a parameter's pointer, by a chain on a chain", False,
     ("61 2 71 41", "65 9 80 31 10\n    65 9 81 80 11\n    61 2 71 81")),
    ("the variable given to a call", False, ("248 55\n", "248 55\n    57 1 80 30 40\n")),
    ("a branch before the test", False,
     ("61 2 70 40", "247 55 0\n    250 72 55 58\n    248 58\n    61 2 70 40")),
    ("no test", False, ("247 55 0\n    250 72 55 54", "249 55")),
    ("the counter compared with something else", False, ("170 6 61 18 60", "170 6 61 19 60")),
    ("the counter read once more", False, ("248 55\n", "248 55\n    61 5 82 42\n")),
)


def assemble(text):
    """A module from lines of an opcode and its words."""
    return join([0x07230203, 0x10000, 0, 100, 0],
                [[int(word) for word in line.split()] for line in text.split("\n") if line.strip()])


def ends_by_running(stays, step, bound, numbers):
    """Whether `for (i = start; i stays bound; i += step)` ends for each start,
    in a world of so many numbers."""
    half = numbers // 2

    def signed(value):
        return value ^ half

    met = {170: lambda i: i == bound, 171: lambda i: i != bound,
           172: lambda i: i > bound, 174: lambda i: i >= bound,
           176: lambda i: i < bound, 178: lambda i: i <= bound,
           173: lambda i: signed(i) > signed(bound), 175: lambda i: signed(i) >= signed(bound),
           177: lambda i: signed(i) < signed(bound), 179: lambda i: signed(i) <= signed(bound)}
    return all(any(not met[stays]((start + turn * step) % numbers) for turn in range(numbers))
               for start in range(numbers))


def wrong_by_running():
    """How often `leaves` is wrong in a world of 16 numbers: with a constant
    bound it must say just when the loop ends, with an unknown one just when it
    ends for every bound."""
    global LARGEST
    whole, LARGEST = LARGEST, 15
    try:
        loops, function, wrong = Loops([]), Function([], Reader()), 0
        for stays in MIRRORED:
            for step in range(16):
                each = [ends_by_running(stays, step, bound, 16) for bound in range(16)]
                for bound in range(16):
                    loops.words = {1: bound}
                    told = loops.leaves(function, stays, step, 1)
                    # `!=` with a longer step may still meet a bound, and a
                    # step of 0 leave at once: neither is looked into.
                    spared = step == 0 or (step % 2 == 0 and stays == 171)
                    if told != each[bound] and (told or not spared):
                        wrong += 1
                loops.words = {}
                wrong += loops.leaves(function, stays, step, 1) != (all(each) and step != 0)
        return wrong
    finally:
        LARGEST = whole


def self_test():
    failed = wrong_by_running()
    if failed:
        print(f"spirv loops: {failed} loops of 16 numbers end otherwise than told", file=sys.stderr)
    for what, ends, *changes in CASES:
        text = SELF_TEST
        for old, new in changes:
            if text.count(old) != 1:
                sys.exit(f"spirv loops: {what}: {old!r} is there {text.count(old)} times")
            text = text.replace(old, new)
        module = assemble(text)
        out, taken, total = drop_loop_counters(module)
        found = split(out)[1]
        if total != 1 or taken != int(ends) or (not ends and out != module):
            failed += 1
            print(f"spirv loops: {what}: {taken} of {total} counters taken", file=sys.stderr)
        elif ends and (any(42 in x[1:3] for x in found) or
                       [OP_LABEL, 52, OP_BRANCH, 53] != [*found[found.index([OP_LABEL, 52])],
                                                         *found[found.index([OP_LABEL, 52]) + 1]]):
            failed += 1
            print(f"spirv loops: {what}: something of the counter is left", file=sys.stderr)
    module = assemble(SELF_TEST)
    if drop_loop_counters(module, {29})[0] != module or drop_loop_counters(module, {30})[1] != 1:
        failed += 1
        print("spirv loops: not the functions that were asked for", file=sys.stderr)
    print(f"spirv loops: {failed} of the self-test's checks failed" if failed else
          "spirv loops: self-test passed")
    return 1 if failed else 0


if __name__ == "__main__":
    if sys.argv[1:] != ["--self-test"]:
        sys.exit("usage: spirv_loops.py --self-test")
    sys.exit(self_test())
