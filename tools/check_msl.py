#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Compiles the MSL of every entry of the committed containers
# (test/shaders/ and samples/shaders/) with Xcode's metal compiler, as the
# Metal driver compiles it when a container's shader is made. The
# container tools check only the MSL's text, and SPIRV-Cross can write MSL
# that Metal refuses, so such a container cooks without a word and is
# refused only at pipeline creation. This needs Xcode's metal compiler but
# no GPU, and runs in CI before the macOS 15 cell builds (tools/ci_metal.sh,
# docs/operations/checks.md). It names each refused entry with Metal's
# errors, their lines in the entry's MSL. A container of free math, which has a
# math section, is compiled with the options of that.
#
# A container is "MRSC", its version, its size and a digest, then its
# section count at byte 48 and a table of 24-byte sections (type, offset,
# size) from byte 64 (docs/user/shader-container-format.md). Each entry's
# name lies in the strings, and the Metal map's 16-byte record per entry,
# after its 8-byte head, holds the offset and length of its MSL.
#
# usage: check_msl.py [HEADER ...]

import concurrent.futures
import glob
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mrhi_msl import METAL_FLAGS  # noqa: E402
from shader_stamp import array_bytes  # noqa: E402

FOLDERS = ("test/shaders", "samples/shaders")
STRINGS, ENTRIES, METAL_MAP, MSL, MATH = 2, 3, 11, 12, 16
ENTRY_BYTES = 48
METAL_HEAD_BYTES = 8
METAL_ENTRY_BYTES = 16


def u32(data, at):
    return int.from_bytes(data[at:at + 4], "little")


def sections(data):
    found = {}
    for i in range(u32(data, 48)):
        at = 64 + 24 * i
        offset = int.from_bytes(data[at + 8:at + 16], "little")
        size = int.from_bytes(data[at + 16:at + 24], "little")
        found[u32(data, at)] = data[offset:offset + size]
    return found


def entries(header):
    """Each entry's name and MSL in a header's container, and whether its
    math is free: none when it holds no container or no MSL."""
    with open(os.path.join(ROOT, header), encoding="utf-8") as f:
        data = array_bytes(f.read())
    if data[:4] != b"MRSC":
        return []
    found = sections(data)
    if MSL not in found:
        return []
    out = []
    for i in range(len(found[ENTRIES]) // ENTRY_BYTES):
        record = found[ENTRIES][i * ENTRY_BYTES:]
        name = found[STRINGS][u32(record, 4):u32(record, 4) + u32(record, 8)].decode()
        at = METAL_HEAD_BYTES + i * METAL_ENTRY_BYTES
        offset, length = u32(found[METAL_MAP], at), u32(found[METAL_MAP], at + 4)
        out.append((name, found[MSL][offset:offset + length], MATH in found))
    return out


def compile_msl(work, header, entry, code, free):
    """Compiles one entry's MSL as the driver does: its errors."""
    path = os.path.join(work, f"{os.path.basename(header)}.{entry}.metal")
    with open(path, "wb") as f:
        f.write(code)
    result = subprocess.run(["xcrun", "-sdk", "macosx", "metal", *METAL_FLAGS[free],
                             "-c", path, "-o", os.devnull], capture_output=True, text=True)
    where = re.compile(re.escape(path) + r":(\d+):(\d+): error: (.*)")
    errors = [f"line {m.group(1)}, column {m.group(2)}: {m.group(3)}"
              for m in map(where.match, result.stderr.splitlines()) if m]
    return header, entry, result.returncode, errors


def main():
    headers = sys.argv[1:] or sorted(os.path.relpath(p, ROOT).replace(os.sep, "/")
                                     for folder in FOLDERS
                                     for p in glob.glob(os.path.join(ROOT, folder, "*_container.h")))
    if subprocess.run(["xcrun", "-sdk", "macosx", "-f", "metal"], capture_output=True).returncode:
        sys.exit("check_msl: no metal compiler; Xcode 26 and later fetch it with "
                 "xcodebuild -downloadComponent MetalToolchain")
    jobs = [(header, *entry) for header in headers for entry in entries(header)]
    if not jobs:
        sys.exit("check_msl: no container holds MSL")
    refused = 0
    with tempfile.TemporaryDirectory() as work, \
            concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 1) as pool:
        for header, entry, code, errors in pool.map(lambda job: compile_msl(work, *job), jobs):
            if code != 0:
                refused += 1
                print(f"{header}: Metal refuses the MSL of entry {entry}")
                for line in errors[:5] or ["(no error line; metal exited with " f"{code})"]:
                    print(f"  {line}")
    if refused:
        sys.exit(f"check_msl: {refused} of {len(jobs)} entries' MSL does not compile")
    free = sum(job[3] for job in jobs)
    print(f"check_msl: {len(jobs)} entries' MSL compiles, {free} of them with free math")


if __name__ == "__main__":
    main()
