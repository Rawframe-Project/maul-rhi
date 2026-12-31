#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Builds the shader containers of the conformance suite and the samples
# the way a program's cook would, offline: test/shaders/conformance.*
# (vert, frag, comp, placed.vert, root.frag, add.comp, wgsl, json),
# test/shaders/bindless.{comp,json}, whose entry reads heaps and so has
# no WGSL, test/shaders/{f16,subgroups,int64}.*, one optional
# shader feature each (int64 without WGSL, which has no 64-bit
# integers), test/shaders/instanced.*, a color per instance,
# test/shaders/culling.* and culled.*, a culling pass and the indirect
# draw it feeds,
# test/shaders/dual.*, two blend sources, test/shaders/outputs.* and
# blends.*, the fragment outputs the CTS's alpha-to-coverage,
# fragment_state and frag_depth cases write, test/shaders/inputs.* and
# inputs_past.*, the vertex inputs of its vertex_state cases,
# test/shaders/linear.*, two compute entries reading WGSL's flattened
# indices, test/shaders/constants.*, a constant of each type,
# test/shaders/names.*, names HLSL and Metal have too,
# test/shaders/free.* and free_kernel.*, whose float math is free on
# Metal and on Direct3D 12, and exact_kernel.*, the second in exact math,
# test/shaders/late_loads.*, values read before a call that changes them,
# test/shaders/relay.*, dispatches that each read what the last one wrote,
# test/shaders/samplers.*, a texture read through each sampler of a table,
# test/shaders/depth_read.*, a depth texture read beside a depth target,
# test/shaders/depth_heap.*, the same through a heap,
# test/shaders/sized.*, a storage buffer's length in a vertex entry,
# test/shaders/scene.*, a table of 29 bindings for the frame benchmark,
# test/shaders/choose.* and chosen.*, the choosing benchmark's,
# and each sample's samples/shaders/NAME.*. glslangValidator compiles each stage
# under its entry name, spirv-link joins them into one module, spirv-val
# checks it for Vulkan 1.3, tools/mrhi_msl.py crosses each entry to MSL
# through spirv-cross, tools/mrhi_dxil.py
# compiles every entry to DXIL through spirv-cross and dxc, and
# tools/mrhi_container.py writes the container, which lands beside its
# sources in NAME_container.h as bytes. CI runs none of these tools; the
# headers are committed, and this script is run again whenever a source
# changes.
#
# Each header carries a stamp (tools/shader_stamp.py): the digest of its
# inputs, the pinned tools that made it, and the digest of its bytes.
# The script refuses to generate with tools other than PINS, and --check
# tells, with no tools, whether every header still matches its inputs,
# the pins and its stamp; --self-test proves that check on a copy of the
# tree (--skip-inputs turns off the input comparison, which the
# self-test must then fail; it is refused without --self-test).
# docs/operations/development.md names where each pinned tool comes from.
#
# usage: gen_test_shaders.py [--check | --self-test [--skip-inputs]]

import argparse
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import shader_stamp  # noqa: E402
import shader_tools  # noqa: E402

# The tools every committed header was made by, as tool_identities()
# reads them, DXC the family's (shader_stamp.DXC).
PINNED = shader_tools.PINNED
# The stamp's tool lines.
PINS = (PINNED["glslang"], PINNED["SPIRV-Tools"], PINNED["spirv-cross"], *shader_stamp.DXC)
# The scripts every container is made by, and the contract's values the
# writer reads.
SCRIPTS = ("tools/gen_test_shaders.py", "tools/shader_stamp.py", "tools/shader_tools.py",
           "tools/mrhi_container.py", "tools/mrhi_dxil.py", "tools/mrhi_msl.py",
           "tools/spirv_loads.py", "tools/shader_names.py", "tools/shader_words.py",
           "tools/shader_pairs.py", "tools/shader_stages.py", "tools/shader_capabilities.py",
           shader_stamp.CONTRACT_VALUES)
# Each container: its directory, its name, its stages' sources and
# entries, and whether it has WGSL (a container reading heaps or the
# view index has none); every container has MSL and DXIL.
CONTAINERS = (
    ("test/shaders", "conformance", (("vert", "vs"), ("frag", "fs"), ("comp", "cs"),
                                     ("placed.vert", "vp"), ("root.frag", "fr"),
                                     ("add.comp", "ca")), True),
    ("test/shaders", "bindless", (("comp", "cs"),), False),
    ("test/shaders", "multiview", (("vert", "vs"), ("frag", "fs")), False),
    ("test/shaders", "noop", (("vert", "vs"), ("frag", "fs"), ("comp", "cs")), True),
    ("test/shaders", "storage", (("comp", "cs"),), True),
    ("test/shaders", "lone_table", (("comp", "cs"),), True),
    ("test/shaders", "split_tables", (("comp", "cs"),), True),
    ("test/shaders", "constants", (("comp", "cs"),), True),
    ("test/shaders", "names", (("comp", "cs"),), True),
    ("test/shaders", "free", (("early.vert", "early"), ("late.vert", "late"), ("frag", "fs")), True),
    ("test/shaders", "free_kernel", (("comp", "cs"),), True),
    ("test/shaders", "exact_kernel", (("comp", "cs"),), True),
    ("test/shaders", "late_loads", (("comp", "cs"),), True),
    ("test/shaders", "relay", (("comp", "cs"), ("in.comp", "in_place")), True),
    ("test/shaders", "samplers", (("comp", "cs"),), True),
    ("test/shaders", "depth_read", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "depth_heap", (("vert", "vs"), ("frag", "fs")), False),
    ("test/shaders", "sized", (("vert", "vs"), ("six.vert", "six"), ("frag", "fs")), True),
    ("test/shaders", "linear", (("comp", "wi"), ("gi.comp", "gi")), True),
    ("test/shaders", "flat", (("comp", "wi"), ("gi.comp", "gi")), True),
    ("test/shaders", "f16", (("comp", "cs"),), True),
    ("test/shaders", "subgroups", (("comp", "cs"),), True),
    ("test/shaders", "int64", (("comp", "cs"),), False),
    ("test/shaders", "instanced", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "culling", (("comp", "cs"),), True),
    ("test/shaders", "culled", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "dual", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "discards", (("vert", "vs"), ("demoted.frag", "demoted"),
                                  ("ended.frag", "ended")), True),
    ("test/shaders", "outputs", (("vert", "vs"), ("second.frag", "f1"), ("masked.frag", "fm"),
                                 ("uint.frag", "fu"), ("sint.frag", "fi"), ("none.frag", "on"),
                                 ("float1.frag", "of1"), ("float2.frag", "of2"),
                                 ("float3.frag", "of3"), ("uint1.frag", "ou1"),
                                 ("uint2.frag", "ou2"), ("uint3.frag", "ou3"),
                                 ("sint1.frag", "oi1"), ("sint2.frag", "oi2"),
                                 ("sint3.frag", "oi3"), ("depth.frag", "fd")), True),
    ("test/shaders", "blends", (("vert", "vs"), ("d1.frag", "d1"), ("d2.frag", "d2"),
                                ("d3.frag", "d3")), True),
    ("test/shaders", "inputs", (("float1.vert", "vf1"), ("float2.vert", "vf2"),
                                ("float3.vert", "vf3"), ("float4.vert", "vf4"),
                                ("uint1.vert", "vu1"), ("uint2.vert", "vu2"),
                                ("uint3.vert", "vu3"), ("uint4.vert", "vu4"),
                                ("sint1.vert", "vi1"), ("sint2.vert", "vi2"),
                                ("sint3.vert", "vi3"), ("sint4.vert", "vi4"),
                                ("location1.vert", "vl1"), ("location4.vert", "vl4"),
                                ("location5.vert", "vl5"), ("location15.vert", "vl15"),
                                ("frag", "fs")), True),
    ("test/shaders", "inputs_past", (("vert", "vl16"), ("frag", "fs")), True),
    ("test/shaders", "storage_rgba8_unorm", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rgba16_float", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rg32_float", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rgba32_float", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_r32_float", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_r32_uint", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_r32_sint", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_r8_unorm", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rg8_unorm", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_r16_float", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rg16_float", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rgb10a2_unorm", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rg11b10_ufloat", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_bgra8_unorm", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rw_float_uint", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "storage_rw_sint", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "scene", (("vert", "vs"), ("frag", "fs")), True),
    ("test/shaders", "choose", (("comp", "choose"),), True),
    ("test/shaders", "chosen", (("vert", "vs"), ("frag", "fs")), True),
    ("samples/shaders", "triangle", (("vert", "vs"), ("frag", "fs")), True),
    ("samples/shaders", "textured", (("vert", "vs"), ("frag", "fs")), True),
    ("samples/shaders", "compute_plan", (("comp", "plan"),), True),
    ("samples/shaders", "compute_square", (("comp", "square"),), True),
    ("samples/shaders", "shadow_depth", (("vert", "place"),), True),
    ("samples/shaders", "shadow_scene", (("vert", "place"), ("lit.frag", "lit"),
                                         ("solid.frag", "solid")), True),
)


def tool_identities():
    """The installed tools, as PINS names them."""
    return shader_tools.identities(PINNED)


def units(root):
    """Each header and the inputs it is made from, relative to the root."""
    found = []
    for folder, name, stages, wgsl in CONTAINERS:
        inputs = [f"{folder}/{name}.{suffix}" for suffix, _ in stages]
        inputs.append(f"{folder}/{name}.json")
        if wgsl:
            inputs.append(f"{folder}/{name}.wgsl")
        inputs += list(SCRIPTS)
        found.append((f"{folder}/{name}_container.h", inputs))
    return found


def contract_edit(emitted):
    """A self-test change to a copy's contract: swapping the values of the
    first two sample types, which containers emit, or only rewording that
    enum's doc."""
    def change(work):
        path = os.path.join(work, "contract", "mrhi.json")
        with open(path, encoding="utf-8") as file:
            contract = json.load(file)
        item = next(item for header in contract["headers"] for item in header["items"]
                    if item.get("name") == "sample_type")
        if emitted:
            first, second = item["values"][1], item["values"][2]
            first["value"], second["value"] = second["value"], first["value"]
        else:
            item["doc"] += " Reworded."
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            json.dump(contract, file, indent=2)
    return change


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"{command[0]} failed:\n{result.stdout}{result.stderr}")


def build(work, shaders, name, stages, wgsl):
    modules = []
    for suffix, entry in stages:
        module = os.path.join(work, f"{name}_{entry}.spv")
        run("glslangValidator", "-V", "--target-env", "vulkan1.3", "-e", entry,
            "--source-entrypoint", "main", "-o", module,
            os.path.join(shaders, f"{name}.{suffix}"))
        modules.append(module)
    linked = os.path.join(work, f"{name}.spv")
    run("spirv-link", "--target-env", "vulkan1.3", *modules, "-o", linked)
    run("spirv-val", "--target-env", "vulkan1.3", linked)
    container = os.path.join(work, f"{name}.mrsc")
    reflection = os.path.join(shaders, f"{name}.json")
    dxil = os.path.join(work, "dxil")
    run(sys.executable, os.path.join(ROOT, "tools", "mrhi_dxil.py"), linked, reflection, dxil)
    msl = os.path.join(work, "msl")
    run(sys.executable, os.path.join(ROOT, "tools", "mrhi_msl.py"), linked, reflection, msl)
    code = ["--dxil", dxil, "--msl", msl]
    run(sys.executable, os.path.join(ROOT, "tools", "mrhi_container.py"), *code, linked,
        os.path.join(shaders, f"{name}.wgsl") if wgsl else "-",
        reflection, container)
    with open(container, "rb") as file:
        return file.read()


def notices(folder, name, stages, wgsl):
    """The licenses and copyright lines of a container's source, its WGSL
    where it has one, which its header carries too."""
    source = f"{name}.{'wgsl' if wgsl else stages[0][0]}"
    with open(os.path.join(ROOT, folder, source), encoding="utf-8") as file:
        return file.read().split("\n//\n", 1)[0].split("\n")


def header(folder, name, stages, wgsl, data, stamp):
    guard = f"MAUL_RHI_TEST_{name.upper()}_CONTAINER_H"
    lines = [
        *notices(folder, name, stages, wgsl),
        "//",
        "// A shader container, generated by tools/gen_test_shaders.py",
        f"// from {folder}/{name}.*: edit the sources and run the script,",
        "// not this file.",
        "//",
        *stamp,
        "",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <stdalign.h>",
        "#include <stdint.h>",
        "",
        f"alignas(8) static const uint8_t s_{name}Container[{len(data)}] = {{",
    ]
    for at in range(0, len(data), 16):
        lines.append("    " + " ".join(f"0x{b:02X}," for b in data[at:at + 16]))
    lines += ["};", "", f"#endif // {guard}", ""]
    return "\n".join(lines)


def parse(argv):
    """The arguments. --skip-inputs is refused without --self-test, where
    it would quietly turn off the input comparison of --check."""
    parser = argparse.ArgumentParser(prog="gen_test_shaders.py")
    parser.add_argument("--check", action="store_true",
                        help="check every header against its inputs and the pins, with no tools")
    parser.add_argument("--self-test", action="store_true",
                        help="prove the check on a copy of the tree")
    parser.add_argument("--skip-inputs", action="store_true",
                        help="with --self-test only: leave out the input comparison, which the "
                        "self-test must fail")
    args = parser.parse_args(argv)
    if args.skip_inputs and not args.self_test:
        parser.error("--skip-inputs goes only with --self-test")
    return args


def main(argv=None):
    args = parse(argv)
    if args.check or args.self_test:
        if args.self_test:
            cases = (("a changed contract value", contract_edit(True), {"inputs"}),
                     ("the contract's prose reworded", contract_edit(False), set()))
            return shader_stamp.self_test(ROOT, ("tools", "test/shaders", "samples/shaders",
                                                 "contract"),
                                          units, PINS, parse, not args.skip_inputs, cases)
        return shader_stamp.check(ROOT, units(ROOT), PINS, "tools/gen_test_shaders.py",
                                  not args.skip_inputs)
    shader_stamp.refuse_unpinned(tool_identities(), PINNED)
    stamped = dict(units(ROOT))
    for folder, name, stages, wgsl in CONTAINERS:
        shaders = os.path.join(ROOT, folder)
        with tempfile.TemporaryDirectory() as work:
            data = build(work, shaders, name, stages, wgsl)
        relative = f"{folder}/{name}_container.h"
        stamp = shader_stamp.stamp_lines(ROOT, stamped[relative], PINS, data)
        path = os.path.join(ROOT, relative)
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(header(folder, name, stages, wgsl, data, stamp))
        print(f"{relative}: {len(data)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
