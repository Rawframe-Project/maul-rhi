#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Reads what each word of a SPIR-V instruction is, by Khronos' grammar
# (tools/spirv_grammar.py), for tools/mrhi_inline.py, tools/spirv_layouts.py and
# tools/spirv_loops.py. (tools/spirv_loads.py goes by a list of its own.) An id and a
# number look alike in a word: a source line, a storage class or an offset taken
# for an id gives a wrong answer without a sign of it. So they do not guess
# from a word's place; they ask here, and an opcode the grammar does not have is
# refused, as is an instruction whose words do not come out even.
#
# usage: spirv_words.py --self-test

import sys

import spirv_grammar

OP_TYPE_INT = 21
OP_TYPE_FLOAT = 22


class Unreadable(Exception):
    """An instruction the grammar does not know or that does not fit it."""


SHAPES = {int(opcode): shape.split()
          for shape, opcodes in spirv_grammar.SHAPES.items() for opcode in opcodes.split()}


class Words:
    """An instruction's type and result, 0 for none, and the ids it uses, each
    with its place in the instruction."""

    def __init__(self):
        self.type = 0
        self.result = 0
        self.uses = []

    @property
    def ids(self):
        """The ids it uses, in their order and as often as it names them."""
        return [ident for _, ident in self.uses]


class Reader:
    """Reads a module's instructions, each as [opcode, *operands], in their
    order: how wide a number is depends on types named before it."""

    def __init__(self):
        self.widths = {}
        self.types = {}

    def read(self, x):
        """An instruction's words."""
        shape = SHAPES.get(x[0])
        if shape is None:
            raise Unreadable(f"opcode {x[0]}, which the SPIR-V grammar of these tools does not have")
        words = Words()
        if self.operands(x, 1, shape, words) != len(x):
            raise Unreadable(f"an instruction of opcode {x[0]} with words left over")
        if words.result != 0:
            self.types[words.result] = words.type
            if x[0] in (OP_TYPE_INT, OP_TYPE_FLOAT):
                self.widths[words.result] = max(1, x[2] // 32)
        return words

    def operands(self, x, at, shape, words):
        """Reads operands of a shape from a place on, and gives the place
        after them."""
        for kind in shape:
            often = kind[-1] if kind[-1] in "?*" else ""
            kind = kind.rstrip("?*")
            if often == "":
                at = self.operand(x, at, kind, words)
            elif often == "?":
                at = self.operand(x, at, kind, words) if at < len(x) else at
            else:
                while at < len(x):
                    at = self.operand(x, at, kind, words)
        return at

    def operand(self, x, at, kind, words):
        if "+" in kind:
            for one in kind.split("+"):
                at = self.operand(x, at, one, words)
            return at
        if at >= len(x):
            raise Unreadable(f"an instruction of opcode {x[0]} that is too short")
        word = x[at]
        if kind == "type":
            words.type = word
        elif kind == "result":
            words.result = word
        elif kind == "id":
            words.uses.append((at, word))
        elif kind == "string":
            # It ends in the word with its first zero byte.
            while all(x[at] >> shift & 0xFF for shift in (0, 8, 16, 24)):
                at += 1
                if at >= len(x):
                    raise Unreadable(f"an instruction of opcode {x[0]} with a string without end")
        elif kind == "value":
            at += self.width(x, words.type) - 1
        elif kind == "case":
            # The first id of a switch is its selector.
            at += self.width(x, self.types.get(words.uses[0][1], 0))
            if at >= len(x):
                raise Unreadable(f"an instruction of opcode {x[0]} that is too short")
            words.uses.append((at, x[at]))
        elif kind == "operation":
            shape = SHAPES.get(word)
            if shape is None:
                raise Unreadable(f"opcode {word}, which the SPIR-V grammar of these tools "
                                 "does not have")
            return self.operands(x, at + 1, [k for k in shape if k not in ("type", "result")],
                                 words)
        elif kind in spirv_grammar.MASKS:
            brought = spirv_grammar.MASKS[kind]
            shape = [k for bit in range(32) if word >> bit & 1
                     for k in brought.get(1 << bit, "").split()]
            return self.operands(x, at + 1, shape, words)
        elif kind in spirv_grammar.VALUES:
            return self.operands(x, at + 1, spirv_grammar.VALUES[kind].get(word, "").split(), words)
        if at >= len(x):
            raise Unreadable(f"an instruction of opcode {x[0]} that is too short")
        return at + 1

    def width(self, x, kind):
        """How many words a number of a type takes."""
        if kind not in self.widths:
            raise Unreadable(f"an instruction of opcode {x[0]} with a number of an unknown type")
        return self.widths[kind]


# Instructions, each with its type, its result and the ids it uses.
KNOWN = (
    ("21 2 32 0", 0, 2, []),
    ("21 3 64 0", 0, 3, []),
    ("22 4 16", 0, 4, []),
    ("43 2 10 7", 2, 10, []),
    ("43 3 11 7 8", 3, 11, []),
    ("32 12 4 2", 0, 12, [2]),                      # a storage class
    ("5 10 97", 0, 0, [10]),                        # a name
    ("8 9 71 1", 0, 0, [9]),                        # a line
    ("71 12 6 4", 0, 0, [12]),                      # a stride
    ("332 12 5634 10", 0, 0, [12, 10]),             # a decoration by an id
    ("61 2 20 12", 2, 20, [12]),
    ("61 2 21 12 2 4", 2, 21, [12]),                # an alignment
    ("61 2 22 12 50 4 10", 2, 22, [12, 10]),        # and a scope made visible
    ("62 12 20", 0, 0, [12, 20]),
    ("81 2 23 20 5", 2, 23, [20]),                  # an index of a member
    ("88 2 24 20 21 12 10 11 23", 2, 24, [20, 21, 10, 11, 23]),
    ("245 2 25 20 30 21 31", 2, 25, [20, 30, 21, 31]),
    ("250 20 30 31 5 6", 0, 0, [20, 30, 31]),       # weights
    ("251 20 30 5 31 6 32", 0, 0, [20, 30, 31, 32]),
    ("41 3 13", 3, 13, []),
    ("52 2 26 128 10 10", 2, 26, [10, 10]),         # an addition of constants
    ("11 1 97", 0, 1, []),
    ("12 2 27 1 38 10 20", 2, 27, [1, 10, 20]),     # the number in a set
    ("99 20 21 22", 0, 0, [20, 21, 22]),            # an image written
    ("56", 0, 0, []),
)
REFUSED = (
    ("60000 1", "opcode 60000"),
    ("128 2 40 10", "too short"),
    ("128 2 40 10 10 10", "words left over"),
    ("5 10 1633771873", "a string without end"),
    ("43 99 41 7", "an unknown type"),
    ("43 3 41 7", "too short"),
    ("52 2 26 60000 10", "opcode 60000"),
)


def self_test():
    failed = 0
    reader = Reader()
    for text, kind, result, ids in KNOWN:
        words = reader.read([int(word) for word in text.split()])
        if (words.type, words.result, words.ids) != (kind, result, ids):
            failed += 1
            print(f"spirv words: {text}: {words.type}, {words.result}, {words.ids}",
                  file=sys.stderr)
    # With a wide selector each number of a switch takes two words.
    reader.read([43, 3, 50, 1, 0])
    if reader.read([251, 50, 30, 5, 0, 31, 6, 0, 32]).ids != [50, 30, 31, 32]:
        failed += 1
        print("spirv words: a wide switch", file=sys.stderr)
    for text, wanted in REFUSED:
        try:
            reader.read([int(word) for word in text.split()])
            told = "nothing"
        except Unreadable as refusal:
            told = str(refusal)
        if wanted not in told:
            failed += 1
            print(f"spirv words: {text}: told {told}", file=sys.stderr)
    print(f"spirv words: {failed} of the self-test's checks failed" if failed else
          "spirv words: self-test passed")
    return 1 if failed else 0


if __name__ == "__main__":
    if sys.argv[1:] != ["--self-test"]:
        sys.exit("usage: spirv_words.py --self-test")
    sys.exit(self_test())
