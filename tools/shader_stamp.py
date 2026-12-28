#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# The stamp of a committed generated shader header, which
# tools/gen_test_shaders.py and tools/gen_kernels.py write and check.
# CI has none of the shader tools, so a header could go stale unseen;
# the stamp lets a check with no tools tell. Three lines in the header's
# comment:
#   // inputs sha256:HEX   every input it was made from: its sources, the
#                          generator and the writer scripts, each named
#                          by its path, with CRLF read as LF
#   // tool NAME VERSION   each pinned tool that made it, a line each, and
#                          for DXC the flags it compiled with, which differ
#                          between exact float math and free
#   // bytes sha256:HEX    the bytes its array holds
# A check recomputes the inputs' digest from the tree and the bytes'
# digest from the array, and compares the tools with the generator's
# pins, so it fails on a changed input, a moved pin or a hand-edited
# header. It also refuses DXIL whose DXC flags lack -Gis, which keeps DXC
# from marking the math fast, unless the header's reflection says
# "d3d12_math": "free", and a container whose MSL for an entry does not open
# with tools/mrhi_msl.py's FP_CONTRACT, which keeps Metal from fusing
# multiplies and adds, even when the pins agree. In a container that says its
# math is free, it refuses MSL that has it, or that does not open with
# tools/mrhi_container.py's FREE_MARK. The self-test
# proves each of those fails on a copy of the tree, and that a copy with
# CRLF line ends passes.
#
# Standard library only.

import contextlib
import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import sys
import tempfile

STAMP = re.compile(r"^// (inputs|tool|bytes) (.*)$", re.MULTILINE)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mrhi_dxil import DXC_FLAGS, FREE_DXC_FLAGS  # noqa: E402
from mrhi_container import D3D12_MATH, FREE_MARK, free_math  # noqa: E402
from mrhi_msl import FP_CONTRACT  # noqa: E402
import shader_tools  # noqa: E402
# The stamp's lines of the family's DXC, which both generators pin
# (shader_tools.PINNED): the release asset of
# microsoft/DirectXShaderCompiler with its SHA-256, and the flags every
# compile passes.
DXC = (*shader_tools.DXC_RELEASE, shader_tools.flag_line(DXC_FLAGS))


def refuse_unpinned(found, pinned):
    """Exits naming each installed tool whose identity is not exactly its
    pin; both map a tool's name to its identity."""
    wrong = [f"{name}: installed {found.get(name)}, pinned {pin}"
             for name, pin in pinned.items() if found.get(name) != pin]
    if wrong:
        sys.exit("the installed tools are not the pinned ones:\n  " + "\n  ".join(wrong))


# An input that is not a file's bytes: the contract's values the container
# writer reads (mrhi_container.Enums.canonical), so that changing one
# stales every container while an edit to the contract's prose does not.
CONTRACT_VALUES = "contract/mrhi.json values"


def contract_values(root):
    """The contract's values the root's container writer reads, as bytes."""
    spec = importlib.util.spec_from_file_location(
        "stamped_writer", os.path.join(root, "tools", "mrhi_container.py"))
    writer = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(writer)
    with open(os.path.join(root, "contract", "mrhi.json"), encoding="utf-8") as f:
        return writer.Enums(json.load(f)).canonical()


def inputs_digest(root, paths):
    """The SHA-256 of the inputs, each its path and its bytes with CRLF as
    LF, in path order."""
    digest = hashlib.sha256()
    for path in sorted(paths):
        if path == CONTRACT_VALUES:
            digest.update(path.encode() + b"\0" + contract_values(root) + b"\0")
            continue
        with open(os.path.join(root, path), "rb") as f:
            data = f.read().replace(b"\r\n", b"\n")
        digest.update(path.encode() + b"\0" + str(len(data)).encode() + b"\0" + data)
    return digest.hexdigest()


def sections_of(data):
    """A container's sections by their type, or none for other bytes."""
    if data[:4] != b"MRSC":
        return {}
    sections = {}
    for i in range(int.from_bytes(data[48:52], "little")):
        record = data[64 + i * 24:88 + i * 24]
        offset = int.from_bytes(record[8:16], "little")
        sections[int.from_bytes(record[0:4], "little")] = data[offset:offset + int.from_bytes(
            record[16:24], "little")]
    return sections


def is_free(data):
    """Whether bytes are a container that says its float math is free."""
    return MATH_SECTION in sections_of(data)


def is_free_on_d3d12(root, inputs):
    """Whether the reflection among a header's inputs frees Direct3D 12's float
    math. A container does not say it."""
    for path in inputs:
        if path.endswith(".json") and path != CONTRACT_VALUES:
            with open(os.path.join(root, path), encoding="utf-8") as f:
                reflection = json.load(f)
            if "entries" in reflection:
                return free_math(reflection, D3D12_MATH)
    return False


def tools_of(root, inputs, tools):
    """The pins of what a header holds: those given, with the flags of free
    float math in place of the exact ones where its reflection asks for them."""
    exact = shader_tools.flag_line(DXC_FLAGS)
    free = shader_tools.flag_line(FREE_DXC_FLAGS, True)
    return [free if tool == exact and is_free_on_d3d12(root, inputs) else tool for tool in tools]


def stamp_lines(root, inputs, tools, data):
    """The stamp's comment lines for a header made from the inputs by the
    tools, a list of pins."""
    return ([f"// inputs sha256:{inputs_digest(root, inputs)}"] +
            [f"// tool {tool}" for tool in tools_of(root, inputs, tools)] +
            [f"// bytes sha256:{hashlib.sha256(data).hexdigest()}"])


def array_bytes(text):
    """The bytes a header's array holds."""
    body = text[text.index("] = {") + 5:text.index("};")]
    return bytes(int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", body))


# A container's section types and record sizes that msl_problem reads
# (docs/user/shader-container-format.md).
ENTRIES_SECTION = 3
METAL_MAP_SECTION = 11
MSL_SECTION = 12
MATH_SECTION = 16
ENTRY_BYTES = 48
METAL_HEAD_BYTES = 8
METAL_ENTRY_BYTES = 16


def msl_problem(data):
    """What is wrong with the MSL of a container, or None: each entry's opens
    with FP_CONTRACT where the math is exact, and with FREE_MARK, and FP_CONTRACT
    nowhere, where a section says that it is free. Bytes that are no container, and a
    container without MSL, have no problem."""
    sections = sections_of(data)
    msl = sections.get(MSL_SECTION)
    if not msl:
        return None
    free = MATH_SECTION in sections
    if free and FP_CONTRACT.strip().encode() in msl:
        return (f"its math is free, and an entry's MSL has {FP_CONTRACT.strip()!r}, which keeps it "
                "exact")
    head = FREE_MARK if free else FP_CONTRACT.encode()
    metal = sections.get(METAL_MAP_SECTION, b"")
    for i in range(len(sections.get(ENTRIES_SECTION, b"")) // ENTRY_BYTES):
        at = METAL_HEAD_BYTES + i * METAL_ENTRY_BYTES
        offset = int.from_bytes(metal[at:at + 4], "little")
        length = int.from_bytes(metal[at + 4:at + 8], "little")
        if not msl[offset:offset + length].startswith(head):
            return (f"an entry's MSL does not open with {head.decode().strip()!r}, as "
                    f"tools/mrhi_msl.py writes it for {'free' if free else 'exact'} math")
    return None


def header_bytes(root, header):
    """The bytes a header's array holds, or none when it cannot be read."""
    try:
        with open(os.path.join(root, header), encoding="utf-8") as f:
            return array_bytes(f.read())
    except (OSError, UnicodeDecodeError, ValueError):
        return b""


def problems(root, units, tools, compare_inputs=True):
    """What is wrong with each unit's header, as (header, kind, detail):
    kind is "missing", "inputs", "tools", "flags", "msl" or "bytes". A unit is a header's
    path and its inputs' paths, relative to the root."""
    found = []
    for header, inputs in units:
        try:
            with open(os.path.join(root, header), "rb") as f:
                text = f.read().replace(b"\r\n", b"\n").decode("utf-8")
            lines = STAMP.findall(text)
            data = array_bytes(text)
        except (OSError, UnicodeDecodeError, ValueError) as error:
            found.append((header, "missing", str(error)))
            continue
        stamp = {key: value for key, value in lines if key != "tool"}
        made_by = [value for key, value in lines if key == "tool"]
        if len(stamp) != 2:
            found.append((header, "missing", "no stamp"))
            continue
        if compare_inputs and stamp["inputs"] != f"sha256:{inputs_digest(root, inputs)}":
            found.append((header, "inputs", "an input changed since it was made"))
        pins = tools_of(root, inputs, tools)
        if made_by != pins:
            found.append((header, "tools", f"made by {'; '.join(made_by)}, the pins are "
                          f"{'; '.join(pins)}"))
        flags = [line.split()[2:] for line in made_by if line.startswith("dxc flags")]
        if not is_free_on_d3d12(root, inputs) and any(line.startswith("dxc ") for line in made_by) and not any(
                "-Gis" in line for line in flags):
            found.append((header, "flags", "its DXIL was compiled without -Gis, so DXC marked "
                          f"its float math fast, and its reflection does not free {D3D12_MATH}"))
        wrong = msl_problem(data)
        if wrong is not None:
            found.append((header, "msl", wrong))
        if stamp["bytes"] != f"sha256:{hashlib.sha256(data).hexdigest()}":
            found.append((header, "bytes", "its bytes were edited"))
    return found


def check(root, units, tools, script, compare_inputs=True):
    """Prints each problem and answers the exit status."""
    found = problems(root, units, tools, compare_inputs)
    for header, _, detail in found:
        print(f"{header}: {detail}; run {script} where its tools are")
    if not found:
        print(f"{script}: {len(units)} headers match their inputs and pins")
    return 1 if found else 0


def parse_failures(parse):
    """What is wrong with a script's flags: parse, given its arguments,
    must refuse --skip-inputs without --self-test, where it would quietly
    turn off the input comparison of --check, and accept the rest."""
    def refused(argv):
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                parse(argv)
        except SystemExit as stop:
            return stop.code not in (0, None)
        return False

    wanted = ((["--check", "--skip-inputs"], True), (["--skip-inputs"], True),
              (["--check"], False), (["--self-test", "--skip-inputs"], False))
    return [f"{' '.join(argv)}: {'accepted' if want else 'refused'}"
            for argv, want in wanted if refused(argv) != want]


def self_test(root, copied, units_of, tools, parse, compare_inputs=True, cases=()):
    """Proves the check on copies of the tree: it passes as committed and
    with CRLF inputs, and fails on a changed input, a changed pin and an
    edited header, each for its own reason, and as each of the cases says
    (what, a change of a copy's root, the problem kinds wanted). copied
    names the files and folders to copy; units_of answers the units for a
    root; parse is the script's parser, which parse_failures proves.
    Answers the exit status."""
    failures = parse_failures(parse)

    def copy():
        work = tempfile.mkdtemp()
        for path in copied:
            source = os.path.join(root, path)
            target = os.path.join(work, path)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)
        return work

    def kinds(work):
        return {kind for _, kind, _ in problems(work, units_of(work), tools, compare_inputs)}

    def expect(what, change, wanted, unit=0):
        work = copy()
        try:
            header, inputs = units_of(work)[unit]
            change(work, header, inputs)
            found = kinds(work)
        finally:
            shutil.rmtree(work)
        if found != wanted:
            failures.append(f"{what}: found {sorted(found) or 'nothing'}, wanted "
                            f"{sorted(wanted) or 'nothing'}")

    def edit(work, path, old, new):
        full = os.path.join(work, path)
        with open(full, "rb") as f:
            data = f.read()
        with open(full, "wb") as f:
            f.write(data.replace(old, new, 1) if old else data + new)

    def crlf(work, header, inputs):
        for path in [p for p in inputs if p != CONTRACT_VALUES] + [header]:
            full = os.path.join(work, path)
            with open(full, "rb") as f:
                data = f.read().replace(b"\r\n", b"\n")
            with open(full, "wb") as f:
                f.write(data.replace(b"\n", b"\r\n"))

    def edited_byte(work, header, inputs):
        full = os.path.join(work, header)
        with open(full, encoding="utf-8") as f:
            text = f.read()
        at = text.index("0x", text.index("] = {"))
        value = int(text[at + 2:at + 4], 16) ^ 1
        with open(full, "w", encoding="utf-8", newline="") as f:
            f.write(text[:at + 2] + f"{value:02X}" + text[at + 4:])

    def put(work, header, place, new):
        """Writes bytes into a header's array at the place its bytes tell."""
        full = os.path.join(work, header)
        with open(full, encoding="utf-8") as f:
            text = f.read()
        start = text.index("] = {")
        values = list(re.finditer(r"0x([0-9A-Fa-f]{2})", text[start:]))
        first = place(array_bytes(text))
        for value, byte in zip(values[first:], new):
            at = start + value.start()
            text = text[:at] + f"0x{byte:02X}" + text[at + 4:]
        with open(full, "w", encoding="utf-8", newline="") as f:
            f.write(text)

    def uncontracted(work, header, inputs):
        put(work, header, lambda data: data.index(FP_CONTRACT.encode()), b" ")

    def unmarked(work, header, inputs):
        put(work, header, lambda data: data.index(FREE_MARK), b" ")

    def contracted(work, header, inputs):
        put(work, header, lambda data: data.index(b"#include <metal_stdlib>"),
            FP_CONTRACT.encode())

    expect("the tree as committed", lambda work, header, inputs: None, set())
    expect("a changed input", lambda work, header, inputs: edit(work, inputs[0], b"", b"\n"),
           {"inputs"})
    expect("a changed pin", lambda work, header, inputs: edit(work, header, b"// tool ",
                                                              b"// tool moved "), {"tools"})
    expect("an edited header", edited_byte, {"bytes"})
    expect("CRLF line ends", crlf, set())
    if any(tool.startswith("dxc flags") for tool in tools):
        expect("DXIL without -Gis",
               lambda work, header, inputs: edit(work, header, b" -Gis", b""), {"tools", "flags"})
    with_msl = [i for i, (header, _) in enumerate(units_of(root))
                if FP_CONTRACT.encode() in header_bytes(root, header)]
    if with_msl:
        expect("MSL without the contraction pragma", uncontracted, {"bytes", "msl"}, with_msl[0])
    free = [i for i, (header, _) in enumerate(units_of(root))
            if is_free(header_bytes(root, header))]
    if free:
        expect("free math whose MSL has the pragma", contracted, {"bytes", "msl"}, free[0])
        expect("free math whose MSL does not say so", unmarked, {"bytes", "msl"}, free[0])
    free = [i for i, (_, inputs) in enumerate(units_of(root)) if is_free_on_d3d12(root, inputs)]
    if free:
        expect("free DXIL whose flags are the exact ones",
               lambda work, header, inputs: edit(work, header, b"dxc flags of free math",
                                                 b"dxc flags -Gis"), {"tools"}, free[0])
    for what, change, wanted in cases:
        expect(what, lambda work, header, inputs, change=change: change(work), wanted)
    for failure in failures:
        print(f"self-test: {failure}")
    if not failures:
        print("self-test: the check passes as committed and with CRLF, and fails on a changed "
              "input, pin or header, or DXIL flags or an MSL contraction pragma that are not what "
              "its math asks for; "
              "--skip-inputs is refused without --self-test"
              + "".join(f"; {what}: as wanted" for what, _, _ in cases))
    return 1 if failures else 0
