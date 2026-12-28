#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# tools/shader_tools.py's pins, with each installed tool's answer faked:
# the pinned spirv-cross and DXC pass as the Vulkan SDK's Windows, Linux
# and macOS builds answer, each built at another time, the macOS
# spirv-cross naming the pin's commit as Git describes it; another DXC,
# a spirv-cross naming another revision or describing another commit, a
# distribution's spirv-cross naming none and a missing one are each
# named with its pin; tools/mrhi_dxil.py refuses another DXC or spirv-cross before it
# reads anything, and tools/mrhi_msl.py another spirv-cross but not
# another DXC, which it does not run; `tools/mrhi_container.py --tools`
# prints the pins as the committed headers' stamps name them.
# tools/mrhi_dxil.py leaves no DXIL of the other float math in its folder.
# tools/fetch_shader_tools.py keeps a download whose SHA-256 is the
# pinned one and removes one whose is not, and from a Linux SDK unpacks
# only the tools and DXC's library, refusing a link out of its folder.
#
# usage: test_shader_tools.py

import contextlib
import glob
import hashlib
import importlib.util
import io
import os
import sys
import tarfile
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
sys.path.insert(0, TOOLS)

import shader_tools  # noqa: E402

failures = 0


def expect(condition, what):
    global failures
    if not condition:
        failures += 1
        print(f"FAIL: {what}")


# What each probe of the pinned SDK prints: its Windows build's, its
# Linux build's, built on another day, and its macOS build's, whose
# spirv-cross describes its commit from an earlier tag.
PINNED_ANSWERS = {
    ("dxc", "--version"):
        "dxcompiler.dll: 1.10(5180-e3554182)(1.9.0.5180) - 1.9.0.5180 (e35541826)\n",
    ("spirv-cross", "--revision"): "Git commit: vulkan-sdk-1.4.341.0 Timestamp: 2026-02-03T16:24:03\n",
}
LINUX_ANSWERS = {
    ("dxc", "--version"): "libdxcompiler.so: 1.10(5180-e3554182)(1.9.0.5180)\n",
    ("spirv-cross", "--revision"): "Git commit: vulkan-sdk-1.4.341.0 Timestamp: 2026-04-21T14:54:36\n",
}
MAC_ANSWERS = {
    ("dxc", "--version"): "libdxcompiler.dylib: 1.10(5180-e3554182)(1.9.0.5180)\n",
    ("spirv-cross", "--revision"):
        "Git commit: vulkan-sdk-1.4.335.0-28-ga0fba56c Timestamp: 2026-02-04T09:12:40\n",
}


def answering(answers):
    """A stand-in for shader_tools.output answering from a table."""
    return lambda *command: answers.get(command, "")


def with_answers(answers, call):
    """call's result with the tools answering from answers."""
    real = shader_tools.output
    shader_tools.output = answering(answers)
    try:
        return call()
    finally:
        shader_tools.output = real


def refusal(call):
    """The message call exits with, or None when it does not exit."""
    try:
        call()
    except SystemExit as stop:
        return str(stop.code)
    return None


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(TOOLS, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def run_main(module, answers):
    """A crossing script's main on files that do not exist, with the
    tools answering from answers: its refusal, or its status."""
    argv = sys.argv
    sys.argv = [module.__name__, "missing.spv", "missing.json", "out"]
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            stopped = with_answers(answers, lambda: refusal(module.main))
    finally:
        sys.argv = argv
    return stopped


found = with_answers(PINNED_ANSWERS, lambda: shader_tools.identities(shader_tools.CROSSING))
expect(shader_tools.unpinned(found, shader_tools.CROSSING) == [],
       f"the pinned spirv-cross and DXC pass: {found}")
found = with_answers(LINUX_ANSWERS, lambda: shader_tools.identities(shader_tools.CROSSING))
expect(shader_tools.unpinned(found, shader_tools.CROSSING) == [],
       f"and so do their builds for another host, built at another time: {found}")
found = with_answers(MAC_ANSWERS, lambda: shader_tools.identities(shader_tools.CROSSING))
expect(shader_tools.unpinned(found, shader_tools.CROSSING) == [],
       f"and the macOS build, describing the pin's commit: {found}")

described = dict(PINNED_ANSWERS)
described[("spirv-cross", "--revision")] = (
    "Git commit: vulkan-sdk-1.4.335.0-27-g5e1fd3b2 Timestamp: 2026-02-04T09:12:40\n")
found = with_answers(described, lambda: shader_tools.identities(("spirv-cross",)))
expect(shader_tools.unpinned(found, ("spirv-cross",)) ==
       ["spirv-cross: installed spirv-cross vulkan-sdk-1.4.335.0-27-g5e1fd3b2, "
        "pinned spirv-cross vulkan-sdk-1.4.341.0"],
       "a spirv-cross describing another commit named with its pin")

other_dxc = dict(PINNED_ANSWERS)
other_dxc[("dxc", "--version")] = "dxcompiler.so: 1.9(1-0d3ee6b5)(1.9.0.1)\n"
found = with_answers(other_dxc, lambda: shader_tools.identities(shader_tools.CROSSING))
expect(shader_tools.unpinned(found, shader_tools.CROSSING) ==
       ["dxc: installed libdxcompiler 1.9.0.1, 0d3ee6b5, pinned libdxcompiler 1.9.0.5180, e3554182"],
       "another DXC named with its pin")

own_revision = dict(PINNED_ANSWERS)
own_revision[("spirv-cross", "--revision")] = "2024-06-11\n"
found = with_answers(own_revision, lambda: shader_tools.identities(("spirv-cross",)))
expect(found == {"spirv-cross": "spirv-cross 2024-06-11"},
       "a spirv-cross naming its own revision read as it")
expect(len(shader_tools.unpinned(found, ("spirv-cross",))) == 1, "and refused")

other_tag = dict(PINNED_ANSWERS)
other_tag[("spirv-cross", "--revision")] = "Git commit: vulkan-sdk-1.4.335.0 Timestamp: 2025-12-01T10:00:00\n"
found = with_answers(other_tag, lambda: shader_tools.identities(("spirv-cross",)))
expect(shader_tools.unpinned(found, ("spirv-cross",)) ==
       ["spirv-cross: installed spirv-cross vulkan-sdk-1.4.335.0, "
        "pinned spirv-cross vulkan-sdk-1.4.341.0"],
       "another SDK's spirv-cross named with its pin")

debian = dict(PINNED_ANSWERS)
debian[("spirv-cross", "--revision")] = "(Debian package)\n"
found = with_answers(debian, lambda: shader_tools.identities(("spirv-cross",)))
expect(found == {"spirv-cross": "spirv-cross (Debian package)"} and
       len(shader_tools.unpinned(found, ("spirv-cross",))) == 1,
       f"a distribution's spirv-cross, naming no revision, refused: {found}")

found = with_answers({}, lambda: shader_tools.identities(shader_tools.CROSSING))
expect(found == {"spirv-cross": "spirv-cross: not found", "dxc": "dxc: not found"},
       f"missing tools named as missing: {found}")

stopped = with_answers(other_dxc, lambda: refusal(
    lambda: shader_tools.refuse_unpinned("a cook", shader_tools.CROSSING)))
expect(stopped is not None and stopped.startswith("a cook: ") and "dxc: installed" in stopped,
       "a refusal names the program and the tool")
expect(with_answers(PINNED_ANSWERS, lambda: refusal(
    lambda: shader_tools.refuse_unpinned("a cook", shader_tools.CROSSING))) is None,
    "no refusal of the pinned tools")

dxil = load("mrhi_dxil")
msl = load("mrhi_msl")
for name, answers in (("DXC", other_dxc), ("spirv-cross", own_revision)):
    stopped = run_main(dxil, answers)
    expect(stopped is not None and stopped.startswith("mrhi_dxil: "),
           f"mrhi_dxil.py refuses another {name} before reading its inputs")
expect(run_main(dxil, PINNED_ANSWERS) is None,
       "mrhi_dxil.py runs with the pinned tools, to fail on its missing inputs")
stopped = run_main(msl, own_revision)
expect(stopped is not None and stopped.startswith("mrhi_msl: "),
       "mrhi_msl.py refuses another spirv-cross")
expect(run_main(msl, other_dxc) is None, "mrhi_msl.py runs no DXC, so takes any")

for free, kept in ((True, ".free.dxil"), (False, ".dxil")):
    with tempfile.TemporaryDirectory() as folder:
        for name in ("vs", "fs", "other"):
            for suffix in (".dxil", ".free.dxil"):
                with open(os.path.join(folder, name + suffix), "wb"):
                    pass
        dxil.remove_other_math(dxil.load_writer(), folder, [{"name": "vs"}, {"name": "fs"}], free)
        left = sorted(os.listdir(folder))
        expect(left == sorted(["vs" + kept, "fs" + kept, "other.dxil", "other.free.dxil"]),
               f"the other math's DXIL of the entries is removed, and no other file: {left}")

printed = io.StringIO()
with contextlib.redirect_stdout(printed):
    status = load("mrhi_container").main(["--tools"])
lines = printed.getvalue().splitlines()
expect(status == 0 and lines == shader_tools.pin_lines(dxil.DXC_FLAGS, dxil.FREE_DXC_FLAGS),
       "mrhi_container.py --tools prints the pins")
stamped = set()
for header in glob.glob(os.path.join(ROOT, "test", "shaders", "*_container.h")):
    with open(header, encoding="utf-8") as f:
        stamped.update(line[3:].rstrip("\n") for line in f
                       if line.startswith("// tool spirv-cross") or line.startswith("// tool dxc"))
expect(stamped == set(lines), f"the committed headers stamp the same tools: {sorted(stamped)}")

fetcher = load("fetch_shader_tools")


def fetched(payload, digest):
    """fetch()'s path for a download of the payload with the digest
    pinned, or its refusal, and whether the file is left."""
    real_open, real_files = fetcher.urllib.request.urlopen, dict(shader_tools.SDK_FILES)
    fetcher.urllib.request.urlopen = lambda request: io.BytesIO(payload)
    shader_tools.SDK_FILES["linux"] = ("sdk.tar.xz", digest)
    with tempfile.TemporaryDirectory() as folder:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                result = refusal(lambda: fetcher.fetch("linux", folder)) or "kept"
            return result, os.path.exists(os.path.join(folder, "sdk.tar.xz"))
        finally:
            fetcher.urllib.request.urlopen = real_open
            shader_tools.SDK_FILES.clear()
            shader_tools.SDK_FILES.update(real_files)


payload = b"an SDK"
expect(fetched(payload, hashlib.sha256(payload).hexdigest()) == ("kept", True),
       "a download with the pinned SHA-256 kept")
result, left = fetched(payload, "0" * 64)
expect(result.startswith("fetch_shader_tools: sdk.tar.xz has SHA-256") and not left,
       "a download with another SHA-256 refused and removed")


def unpacked(members):
    """What unpack_linux() leaves from an archive of the members (name
    and bytes, or name and "-> target" for a link), or its refusal."""
    with tempfile.TemporaryDirectory() as folder:
        archive = os.path.join(folder, "sdk.tar.xz")
        with tarfile.open(archive, "w:xz") as tar:
            for name, content in members:
                info = tarfile.TarInfo(f"{shader_tools.SDK}/x86_64/{name}")
                if content.startswith(b"-> "):
                    info.type, info.linkname = tarfile.SYMTYPE, content[3:].decode()
                    tar.addfile(info)
                else:
                    info.size = len(content)
                    tar.addfile(info, io.BytesIO(content))
        out = os.path.join(folder, "out")
        stopped = refusal(lambda: fetcher.unpack_linux(archive, out))
        if stopped is not None:
            return stopped
        return sorted(os.path.relpath(os.path.join(root, name), out).replace(os.sep, "/")
                      for root, _, names in os.walk(out) for name in names)


SDK_MEMBERS = [("bin/dxc-3.7", b"dxc"), ("bin/spirv-cross", b"cross"), ("bin/vkcube", b"cube"),
               ("lib/libdxcompiler.so", b"lib"), ("lib/cmake/libdxcompiler.so", b"deep"),
               ("lib/libvulkan.so", b"loader")]
expect(unpacked(SDK_MEMBERS) == ["bin/dxc-3.7", "bin/spirv-cross", "lib/libdxcompiler.so"],
       "only the tools and DXC's library unpacked")
if os.name != "nt":
    expect(unpacked(SDK_MEMBERS + [("bin/dxc", b"-> dxc-3.7")]) ==
           ["bin/dxc", "bin/dxc-3.7", "bin/spirv-cross", "lib/libdxcompiler.so"],
           "a tool's link to another unpacked")
stopped = unpacked([("bin/spirv-link", b"-> ../../../../etc/passwd")])
expect(stopped is not None and "links outside" in stopped, "a link out of the folder refused")

print(f"test_shader_tools: {failures} failures")
sys.exit(1 if failures else 0)
