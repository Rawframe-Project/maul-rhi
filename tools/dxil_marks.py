#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Makes float operations of a free Direct3D 12 container (docs/user/shaders.md,
# "Float math: exact or free") exact again, all or some of them, to find the
# one a wrong picture comes from. What it writes is for that search alone and
# not for a program to ship: DXC folded the code as free before, which this
# does not undo.
#
# DXC marks in two ways. An add, a multiply, a division or a comparison that is
# free has the word `fast`; a call that gives a float, whether Sqrt, an input's
# load or a wave's sum, has `!dx.precise` where it is exact. So this takes the one off and puts the other on, in the
# text `dxc -dumpbin` writes, and has DXC's own library assemble and validate it.
#
# The free operations of an entry are numbered from 0 in the text's order.
# Without --entry every entry becomes exact. With it only that entry changes,
# and --free leaves its operations from FIRST up to but without END free.
#
# Needs Windows, but for --list, and a dxc on the PATH with its dxcompiler.dll
# beside it.
#
# usage: dxil_marks.py IN.mrsc OUT.mrsc [--entry NAME [--free FIRST END]]
#        dxil_marks.py IN.mrsc --list NAME
#        dxil_marks.py --self-test

import argparse
import ctypes
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid

STRINGS, ENTRIES, D3D12_MAP, DXIL = 2, 3, 14, 15
ENTRY_BYTES, MAP_ENTRIES, MAP_ENTRY_BYTES = 48, 32, 16

MARKED = re.compile(r"^(  %\S+ = (?:fadd|fsub|fmul|fdiv|frem|fcmp|select|phi|call) )fast ")
CALL = re.compile(r"^(  %\S+ = call (?:float|half|double) @dx\.op\.[\w.]+\([^)]*\))(?=  ;|$)")


def need(ok, message):
    if not ok:
        sys.exit(f"dxil_marks: {message}")


def free_lines(text):
    """The places of the lines of text that hold a free float operation."""
    return [i for i, line in enumerate(text) if MARKED.match(line) or CALL.match(line)]


def make_exact(dump, kept):
    """The text of an entry with its free operations exact, but for the
    numbers in kept; None when that changes nothing."""
    text = dump.split("\n")
    change = [at for number, at in enumerate(free_lines(text)) if number not in kept]
    if not change:
        return None
    one = next((line.split(" = ")[0] for line in text if re.fullmatch(r"!\d+ = !\{i32 1\}", line)),
               None)
    if one is None:
        used = [int(n) for n in re.findall(r"^!(\d+) = ", dump, re.M)]
        one = f"!{max(used, default=-1) + 1}"
        text.append(f"{one} = !{{i32 1}}\n")
    for at in change:
        text[at] = CALL.sub(rf"\1, !dx.precise {one}", MARKED.sub(r"\1", text[at]))
    return "\n".join(text)


# DXC's own library, through the COM interfaces of its dxcapi.h.

ASSEMBLER = "d728db68-f903-4f80-94cd-dccf76ec7151", "091f7a26-1c1f-4948-904b-e6e3a8a771d5"
VALIDATOR = "8ca3e215-f728-4cf3-8cdd-88af917587a1", "a6e82bd2-1fd7-4826-9811-2857e797f49a"
LIBRARY = "6245d6af-66e0-48fd-80b4-4d271796748c", "e5204dc7-d18c-4c3c-bdfb-851673980fe7"
UTF8 = 65001
# A validator signs the container it is given instead of a copy.
IN_PLACE = 1


def call(this, method, *arguments, result=ctypes.c_long):
    """Calls the method at a place of a COM object's table."""
    table = ctypes.cast(this, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
    kinds = [type(a) if isinstance(a, ctypes._SimpleCData) else ctypes.c_void_p for a in arguments]
    return ctypes.WINFUNCTYPE(result, ctypes.c_void_p, *kinds)(table[method])(this, *arguments)


def blob_bytes(blob):
    return ctypes.string_at(call(blob, 3, result=ctypes.c_void_p),
                            call(blob, 4, result=ctypes.c_size_t))


def taken(outcome):
    """The blob of an operation's result; ends with DXC's words if it failed."""
    status, blob = ctypes.c_long(), ctypes.c_void_p()
    call(outcome, 3, ctypes.byref(status))
    if status.value < 0:
        call(outcome, 5, ctypes.byref(blob))
        need(False, blob_bytes(blob).decode(errors="replace") if blob else "DXC refused the text")
    call(outcome, 4, ctypes.byref(blob))
    return blob


def assemble(text):
    """The signed DXIL of a text."""
    library = ctypes.WinDLL(os.path.join(os.path.dirname(shutil.which("dxc")), "dxcompiler.dll"))

    def made(ids):
        this = ctypes.c_void_p()
        status = library.DxcCreateInstance(*(uuid.UUID(i).bytes_le for i in ids),
                                           ctypes.byref(this))
        need(status == 0 and this, "this dxcompiler.dll has no assembler")
        return this
    data, source, outcome = text.encode(), ctypes.c_void_p(), ctypes.c_void_p()
    need(call(made(LIBRARY), 7, ctypes.c_char_p(data), ctypes.c_uint32(len(data)),
              ctypes.c_uint32(UTF8), ctypes.byref(source)) == 0, "no memory for the text")
    need(call(made(ASSEMBLER), 3, source, ctypes.byref(outcome)) == 0, "DXC cannot assemble")
    code = taken(outcome)
    need(call(made(VALIDATOR), 3, code, ctypes.c_uint32(IN_PLACE), ctypes.byref(outcome)) == 0,
         "DXC cannot validate")
    taken(outcome)
    return blob_bytes(code)


def dumped(code):
    """DXIL as the text dxc writes of it."""
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "entry.dxil")
        with open(path, "wb") as f:
            f.write(code)
        done = subprocess.run(["dxc", "-dumpbin", path], capture_output=True, check=False)
    need(done.returncode == 0, done.stderr.decode(errors="replace"))
    return done.stdout.decode().replace("\r\n", "\n")


# The container (docs/user/shader-container-format.md).

def read(data):
    """A container's sections by their types, in its order."""
    need(data[:4] == b"MRSC" and len(data) >= 64, "not a shader container")
    count = struct.unpack_from("<I", data, 48)[0]
    sections = {}
    for i in range(count):
        kind, _, at, size = struct.unpack_from("<IIQQ", data, 64 + 24 * i)
        sections[kind] = data[at:at + size]
    need(DXIL in sections and D3D12_MAP in sections, "the container holds no DXIL")
    return sections


def write(data, sections):
    """The container of data with these sections in place of its own."""
    at = 64 + 24 * len(sections)
    table, body = b"", b""
    for kind, section in sections.items():
        table += struct.pack("<IIQQ", kind, 0, at + len(body), len(section))
        body += section + bytes(-len(section) % 8)
    rest = struct.pack("<I12x", len(sections)) + table + body
    return (data[:8] + struct.pack("<Q", 48 + len(rest)) + hashlib.sha256(rest).digest() + rest)


def entries_of(sections):
    """Each entry's name and its DXIL."""
    found = []
    for i in range(len(sections[ENTRIES]) // ENTRY_BYTES):
        name, length = struct.unpack_from("<II", sections[ENTRIES], i * ENTRY_BYTES + 4)
        at, size = struct.unpack_from("<II", sections[D3D12_MAP], MAP_ENTRIES + i * MAP_ENTRY_BYTES)
        found.append((sections[STRINGS][name:name + length].decode(), sections[DXIL][at:at + size]))
    return found


def with_code(sections, codes):
    """The sections with each entry's DXIL replaced."""
    placed, code = bytearray(sections[D3D12_MAP]), b""
    for i, entry in enumerate(codes):
        code += bytes(-len(code) % 4)
        struct.pack_into("<II", placed, MAP_ENTRIES + i * MAP_ENTRY_BYTES, len(code), len(entry))
        code += entry
    return {**sections, D3D12_MAP: bytes(placed), DXIL: code}


def self_test():
    free = """define void @main() {
  %1 = call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 0, i32 undef)  ; LoadInput(a)
  %2 = fmul fast float %1, 2.000000e+00
  %3 = call float @dx.op.unary.f32(i32 24, float %2)  ; Sqrt(value)
  %4 = fcmp fast ogt float %3, %2
  %5 = add i32 %0, 1
  %6 = call float @dx.op.unary.f32(i32 24, float %2), !dx.precise !3  ; Sqrt(value)
  %7 = fadd float %6, %3
  %8 = call i32 @dx.op.unaryBits.i32(i32 31, i32 %5)  ; Countbits(value)
  %9 = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 60, float %7)  ; Sample(srv)
  %10 = call float @dx.op.waveActiveOp.f32(i32 119, float %7, i8 0, i8 0)  ; WaveActiveOp(value)
}

!3 = !{i32 1}"""
    exact = free.replace("fast ", "").replace("undef)  ;", "undef), !dx.precise !3  ;")
    exact = exact.replace("i8 0, i8 0)", "i8 0, i8 0), !dx.precise !3")
    exact = exact.replace("  %3 = call float @dx.op.unary.f32(i32 24, float %2)",
                          "  %3 = call float @dx.op.unary.f32(i32 24, float %2), !dx.precise !3")
    bare = free.replace(", !dx.precise !3", "").replace("!3 = !{i32 1}", "!7 = !{i32 5}")
    whole = make_exact(bare, ())
    data = write(b"MRSC\6\0\0\0", {STRINGS: b"ab", ENTRIES: b"".join(
        struct.pack("<III36x", 4, i, 1) for i in range(2)), D3D12_MAP: bytes(64), DXIL: b""})
    sections = with_code(read(data), [b"first", b"second code"])
    again = write(data, sections)
    cases = [
        ("the free operations", [i for i in free_lines(free.split("\n"))] == [1, 2, 3, 4, 10]),
        ("all of them exact", make_exact(free, ()) == exact),
        ("exact text has none", free_lines(exact.split("\n")) == [] and
         make_exact(exact, ()) is None),
        ("all kept free", make_exact(free, range(5)) is None),
        ("some kept free", make_exact(free, (1, 2, 4)) == free.replace(
            "undef)  ;", "undef), !dx.precise !3  ;").replace("fcmp fast", "fcmp")),
        ("a mark of its own", whole.count("!dx.precise !8") == 4 and "\n!8 = !{i32 1}\n" in whole),
        ("a container's entries", entries_of(read(again)) == [("a", b"first"),
                                                              ("b", b"second code")]),
        ("a container unchanged", write(again, read(again)) == again and
         again[16:48] == hashlib.sha256(again[48:]).digest()),
    ]
    for what, right in cases:
        if not right:
            print(f"self-test: {what}: wrong")
    print(f"self-test: {sum(right for _, right in cases)} of {len(cases)} right")
    return 0 if all(right for _, right in cases) else 1


def main():
    parser = argparse.ArgumentParser(description="Makes a free container's operations exact.")
    parser.add_argument("source")
    parser.add_argument("made", nargs="?")
    parser.add_argument("--entry", metavar="NAME")
    parser.add_argument("--free", nargs=2, type=int, metavar=("FIRST", "END"))
    parser.add_argument("--list", metavar="NAME")
    options = parser.parse_args()
    need((options.made is None) == (options.list is not None), "give OUT.mrsc or --list NAME")
    need(options.free is None or options.entry is not None, "--free needs --entry")
    need(options.made is None or not (os.path.exists(options.made) and
                                      os.path.samefile(options.source, options.made)),
         "OUT.mrsc is IN.mrsc, which the search still needs")
    need(shutil.which("dxc") is not None, "dxc is not on the PATH")
    need(options.list is not None or os.name == "nt", "only Windows assembles; --list runs here")
    with open(options.source, "rb") as f:
        data = f.read()
    sections = read(data)
    entries = entries_of(sections)
    wanted = options.list or options.entry
    need(wanted is None or wanted in (name for name, _ in entries), f"no entry {wanted}")
    if options.list:
        text = dumped(dict(entries)[wanted]).split("\n")
        for number, at in enumerate(free_lines(text)):
            print(f"{number:5} {text[at].strip()}")
        return 0
    kept = range(*options.free) if options.free else ()
    codes = []
    for name, code in entries:
        if wanted in (None, name):
            text = dumped(code)
            count = len(free_lines(text.split("\n")))
            exact = make_exact(text, kept)
            code = code if exact is None else assemble(exact)
            left = sum(number in kept for number in range(count))
            print(f"{name}: {count - left} of {count} free operations made exact")
        codes.append(code)
    with open(options.made, "wb") as f:
        f.write(write(data, with_code(sections, codes)))
    return 0


if __name__ == "__main__":
    sys.exit(self_test() if sys.argv[1:] == ["--self-test"] else main())
