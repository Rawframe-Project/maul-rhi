#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Writes tools/spirv_grammar.py: what each word of a SPIR-V instruction is, from
# the grammar that comes with Khronos' SPIRV-Headers. The Vulkan SDK this
# release pins has it, on Windows as
# Include/spirv-headers/spirv.core.grammar.json.
#
# usage: gen_spirv_grammar.py GRAMMAR

import json
import os
import sys
import textwrap

# What each kind of operand is in the table. An enumeration stands by its name
# where some of its values bring operands of their own, and is a number else.
KINDS = {
    "IdResultType": "type", "IdResult": "result", "IdRef": "id", "IdScope": "id",
    "IdMemorySemantics": "id", "LiteralInteger": "number", "LiteralFloat": "number",
    "LiteralExtInstInteger": "number", "LiteralString": "string",
    "LiteralContextDependentNumber": "value", "LiteralSpecConstantOpInteger": "operation",
    "PairLiteralIntegerIdRef": "case", "PairIdRefLiteralInteger": "id+number",
    "PairIdRefIdRef": "id+id",
}

HEAD = '''# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# What each word of a SPIR-V instruction is. Written by
# tools/gen_spirv_grammar.py from the grammar of SPIRV-Headers {version},
# Copyright 2014-2024 The Khronos Group Inc., whose MIT license is in
# LICENSES/MIT-spirv-headers.txt; do not edit.
# tools/spirv_words.py reads it.

# The opcodes by what follows them: `type` and `result` for the ids of the
# instruction's type and of what it makes, `id` for one it uses, `case` for a
# number as wide as the selector and an id, `value` for a number as wide as its
# type, `operation` for an opcode with its operands. `?` may be left out, `*`
# comes any number of times.
'''


def kind_of(name, enumerations, with_operands):
    if name in KINDS:
        return KINDS[name]
    if name not in enumerations:
        sys.exit(f"gen_spirv_grammar.py: {name}, a kind of operand this script does not know: "
                 "say in KINDS what it is")
    return name if name in with_operands else "number"


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: gen_spirv_grammar.py GRAMMAR")
    with open(sys.argv[1], encoding="utf-8") as file:
        grammar = json.load(file)
    enumerations = [kind for kind in grammar["operand_kinds"] if "enumerants" in kind]
    with_operands = {kind["kind"] for kind in enumerations
                     if any("parameters" in value for value in kind["enumerants"])}
    names = {kind["kind"] for kind in enumerations}
    shapes = {}
    for instruction in grammar["instructions"]:
        shape = " ".join(kind_of(operand["kind"], names, with_operands) +
                         operand.get("quantifier", "")
                         for operand in instruction.get("operands", ()))
        shapes.setdefault(shape, set()).add(instruction["opcode"])
    text = HEAD.format(version=f"{grammar['major_version']}.{grammar['minor_version']}, "
                               f"revision {grammar['revision']}")
    text += "SHAPES = {\n"
    for shape, opcodes in sorted(shapes.items(), key=lambda item: min(item[1])):
        numbers = " ".join(map(str, sorted(opcodes)))
        text += f'    "{shape}":\n'
        text += "\n".join(f'        "{line}"' for line in textwrap.wrap(
            numbers, 84, drop_whitespace=False)) + ",\n"
    text += "}\n\n"
    text += ("# The operands that values of an enumeration bring after it. Of a mask, each\n"
             "# bit that is set brings its own, the lowest first.\n")
    for name, category in (("MASKS", "BitEnum"), ("VALUES", "ValueEnum")):
        text += f"{name} = {{\n"
        for kind in enumerations:
            if kind["category"] != category or kind["kind"] not in with_operands:
                continue
            text += f'    "{kind["kind"]}": {{\n'
            told = {}
            for value in kind["enumerants"]:
                number = value["value"]
                number = int(number, 0) if isinstance(number, str) else number
                operands = " ".join(kind_of(operand["kind"], names, with_operands) +
                                    operand.get("quantifier", "")
                                    for operand in value.get("parameters", ()))
                if operands:
                    told[number] = operands
            for number, operands in sorted(told.items()):
                text += f'        {number}: "{operands}",\n'
            text += "    },\n"
        text += "}\n"
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "spirv_grammar.py")
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    print(f"{path}: {sum(map(len, shapes.values()))} opcodes in {len(shapes)} shapes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
