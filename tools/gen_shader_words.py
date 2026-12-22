#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Measures which names Metal's and Direct3D's compilers take from a shader,
# and writes them into tools/shader_words.py for tools/shader_names.py. It
# asks the compilers instead of copying lists: every word of Metal's own
# headers, or of the DXC library, is given to a value, a constant, a type and
# a function, and the compiler's answer sorts it:
# - WORDS: a value cannot have the name (keywords and macros);
# - NAMES: a value can, but nothing of the whole text, a constant, a type or a
#   function;
# - OBJECTS: a function can too, but no constant and no type;
# - FUNCTIONS: a function cannot with some parameters, for which Metal finds
#   the call ambiguous. In HLSL it cannot with any, *: DXC takes its own
#   without a word wherever a conversion lets it.
#
# usage: gen_shader_words.py metal   (on a Mac: the system's Metal compiler)
#        gen_shader_words.py hlsl    (on Linux, with the pinned dxc on the path)
# Each writes its own half and keeps the other. Some words make DXC take all
# the memory there is, so each of its processes runs under LIMIT, and one that
# meets it counts as refusing the word.

import collections
import concurrent.futures
import glob
import itertools
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TABLE = os.path.join(HERE, "shader_words.py")
# What headers need not use: C++'s keywords and Metal's own. The compiler's
# answer sorts them too, so one too many does no harm.
METAL_KEYWORDS = """
alignas alignof and and_eq asm auto bitand bitor bool break case catch char char16_t char32_t
class compl concept const const_cast constexpr continue decltype default delete do double
dynamic_cast else enum explicit export extern false final float for friend goto if import inline
int long main module mutable namespace new noexcept not not_eq nullptr operator or or_eq override
private protected public register reinterpret_cast requires return short signed sizeof static
static_assert static_cast struct switch template this thread_local throw true try typedef typeid
typename union unsigned using virtual void volatile wchar_t while xor xor_eq
constant device fragment half intersection kernel mesh object object_data patch ray_data stitchable
thread threadgroup threadgroup_imageblock vertex visible
"""
# What DXC's library holds only as the end of a longer string, or makes from
# parts, as it does its vectors and matrices.
HLSL_SCALARS = """
bool int uint dword half float double min10float min16float min12int min16int min16uint int16_t
uint16_t int32_t uint32_t int64_t uint64_t float16_t float32_t float64_t
"""
HLSL_KEYWORDS = """
AcceptHitAndEndSearch AllMemoryBarrier AllMemoryBarrierWithGroupSync AllocateRayQuery Barrier
CallShader DebugBreak DeviceMemoryBarrier DeviceMemoryBarrierWithGroupSync DispatchMesh
DispatchRaysDimensions DispatchRaysIndex GeometryIndex GetGroupWaveCount GetGroupWaveIndex
GetRemainingRecursionLevels GetRenderTargetSampleCount GroupMemoryBarrier
GroupMemoryBarrierWithGroupSync HitKind IgnoreHit InstanceID InstanceIndex
InterlockedCompareExchange InterlockedExchange IsHelperLane ObjectRayDirection ObjectRayOrigin
ObjectToWorld ObjectToWorld3x4 ObjectToWorld4x3 PrimitiveIndex RayFlags RayQuery RayTCurrent
RayTMin ReportHit StructuredBuffer Texture1D Texture1DArray Texture2D Texture2DArray Texture2DMS
Texture2DMSArray Texture3D TextureCube TextureCubeArray TraceRay TriangleObjectPositions
WaveGetLaneCount WaveGetLaneIndex WaveIsFirstLane WorldRayDirection WorldRayOrigin WorldToObject
WorldToObject3x4 WorldToObject4x3 abort any compile dst isfinite isinf isnan isnormal linear main
matrix pass rcp source_mark string vector
"""
# The headers every text includes: Metal's, and simd's from the Mac's SDK.
HEADERS = ("/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions/Current/"
           "Libraries/lib/clang/*/include/metal", "{sdk}/usr/include/simd")
# DXC processes at once, and what holds each: 2 GB and 20 seconds.
JOBS = 2
LIMIT = ("prlimit", "--as=2000000000", "timeout", "--signal=KILL", "20")
# The widths a parameter is tried with, for a scalar and a vector.
WIDTHS = {"1": "", "v": "3"}
METAL_TYPES = {"f": "float", "h": "half", "i": "int", "u": "uint", "s": "short", "t": "ushort",
               "b": "bool", "l": "long", "m": "ulong", "c": "char", "d": "uchar"}
# Tried only where every parameter has the one type, as no function of
# Metal's mixes them.
ALONE = "lmcd"

# Answers for many sources at once: which Metal refuses, and why.
ASKER = r"""
#import <Metal/Metal.h>
int main(int count, char** args) { @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    NSData* data = [[NSFileHandle fileHandleWithStandardInput] readDataToEndOfFile];
    NSArray* sources = [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]
        componentsSeparatedByString:@"\x01"];
    NSLock* lock = [NSLock new];
    dispatch_semaphore_t slots = dispatch_semaphore_create(8);
    dispatch_group_t group = dispatch_group_create();
    for (NSUInteger i = 0; i < sources.count; ++i) {
        dispatch_semaphore_wait(slots, DISPATCH_TIME_FOREVER);
        dispatch_group_async(group, dispatch_get_global_queue(0, 0), ^{ @autoreleasepool {
            MTLCompileOptions* options = [MTLCompileOptions new];
            options.languageVersion = count > 1 ? MTLLanguageVersion3_0 : MTLLanguageVersion2_3;
            NSError* error = nil;
            if ([device newLibraryWithSource:sources[i] options:options error:&error] == nil) {
                [lock lock];
                printf("%lu\x02%s\x01", (unsigned long)i, error.localizedDescription.UTF8String);
                [lock unlock];
            } }
            dispatch_semaphore_signal(slots);
        });
    }
    dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
} return 0; }
"""

METAL_HEAD = "#include <metal_stdlib>\n#include <simd/simd.h>\nusing namespace metal;\n"
# {0} is the word and {1} a source's number; the other names are ones no
# compiler has.
FORMS = {
    "value": "float mrhiF{1}(float mrhiA) {{ float {0} = mrhiA; return {0} * 2.0; }}",
    "constant": "CONSTANT float {0} = 1.0; float mrhiF{1}(float mrhiA) {{ return {0} * mrhiA; }}",
    "type": "struct {0} {{ float mrhiA; }}; float mrhiF{1}(float mrhiB) "
            "{{ {0} mrhiV; mrhiV.mrhiA = mrhiB; return mrhiV.mrhiA; }}",
    "function": "struct mrhiS{1} {{ float mrhiA; }}; static float {0}(mrhiS{1} mrhiV) "
                "{{ return mrhiV.mrhiA; }} float mrhiF{1}(float mrhiB) "
                "{{ mrhiS{1} mrhiV; mrhiV.mrhiA = mrhiB; return {0}(mrhiV); }}",
}


def signatures(types):
    """The parameter lists a function is tried with: each parameter a
    type's letter and its width, the last followed by & when it is an
    out parameter."""
    found = []
    mixed = [base for base in types if base not in ALONE]
    for base in types:
        found += [((base, w),) * count for count in (1, 2, 3, 4) for w in WIDTHS]
    for bases in itertools.product(mixed, repeat=2):
        for widths in ("11", "vv", "v1", "1v"):
            found.append(tuple(zip(bases, widths)))
        if bases[0] in "fh":
            for w in WIDTHS:
                found.append(((bases[0], w), (bases[1] + "&", w)))
    threes = {(a, a, x) for a in mixed for x in mixed} | {(a, x, x) for a in mixed for x in mixed}
    for bases in sorted(threes):
        for widths in ("111", "vvv", "vv1", "v11", "11v"):
            found.append(tuple(zip(bases, widths)))
    # A value and an out parameter of one type take the same argument, so
    # the two kinds are tried in sources of their own.
    out = {signature for signature in found if "&" in signature[-1][0]}
    return sorted(set(found) - out), sorted(out)


def spell(signature):
    return "".join(b[0] + w + b[1:] for b, w in signature)


class Metal:
    def __init__(self, folder):
        source = os.path.join(folder, "ask.m")
        self.asker = os.path.join(folder, "ask")
        with open(source, "w", encoding="utf-8") as f:
            f.write(ASKER)
        subprocess.run(["clang", "-fobjc-arc", "-framework", "Metal", "-framework", "Foundation",
                        source, "-o", self.asker], check=True)

    def refused(self, sources, versions=("", "3")):
        """For each refused source its message, for MSL 2.3 and 3.0
        together."""
        found = {}
        for version in versions:
            answer = subprocess.run([self.asker, *version.split()], capture_output=True,
                                    input="\x01".join(sources).encode(),
                                    check=True).stdout.decode()
            for one in answer.split("\x01"):
                if one:
                    index, message = one.split("\x02", 1)
                    found[int(index)] = found.get(int(index), "") + message
        return found

    def words(self):
        sdk = subprocess.run(["xcrun", "--show-sdk-path"], capture_output=True, text=True,
                             check=True).stdout.strip()
        text = ""
        for pattern in HEADERS:
            for path in glob.glob(pattern.format(sdk=sdk) + "/**", recursive=True):
                # Metal's compiled modules lie beside its headers.
                if os.path.isfile(path) and not path.endswith(".pcm"):
                    with open(path, encoding="utf-8", errors="replace") as f:
                        text += f.read()
        # SPIRV-Cross writes no name with two underscores at its start.
        found = re.findall(r"[A-Za-z_]\w*", text + METAL_KEYWORDS)
        return sorted({w for w in found if not w.startswith("__")})

    def sort(self, words):
        jobs = [(w, form) for w in words for form in FORMS]
        refused = self.refused([METAL_HEAD + FORMS[f].format(w, "").replace("CONSTANT", "constant")
                                for w, f in jobs])
        found = collections.defaultdict(set)
        for index in refused:
            found[jobs[index][0]].add(jobs[index][1])
        return found

    def functions(self, names):
        """Each function's signatures that a call finds ambiguous, by MSL
        3.0, which has every function 2.3 has. Metal lists at most 20
        errors, so no source holds more calls."""
        sources = [kind[start:start + 19] for kind in signatures(METAL_TYPES)
                   for start in range(0, len(kind), 19)]
        jobs, keys = [], []
        for name in names:
            for tried in sources:
                source, lines = METAL_HEAD, {}
                for signature in tried:
                    types = [("thread " if "&" in b else "") + METAL_TYPES[b[0]] + WIDTHS[w] +
                             ("&" if "&" in b else "") for b, w in signature]
                    taken = ", ".join(f"{t} mrhiP{i}" for i, t in enumerate(types))
                    given = ", ".join(f"mrhiP{i}" for i in range(len(types)))
                    source += f"static float {name}({taken}) {{ return 1.0; }}\n"
                    source += f"float mrhiF({taken}) {{ return {name}({given}); }}\n"
                    lines[source.count("\n")] = spell(signature)
                jobs.append(source)
                keys.append((name, lines))
        found = collections.defaultdict(set)
        for index, message in self.refused(jobs, ("3",)).items():
            name, lines = keys[index]
            for line, why in re.findall(r"program_source:(\d+):\d+: error: (.*)", message):
                if int(line) not in lines or "ambiguous" not in why:
                    raise SystemExit(f"{name}: an answer that is no clash: {why}")
                found[name].add(lines[int(line)])
        return found


class Hlsl:
    def __init__(self, folder):
        self.folder = folder
        self.dxc = shutil.which("dxc")

    def ask(self, source, name):
        path = os.path.join(self.folder, name + ".hlsl")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(source)
        return subprocess.run([*LIMIT, self.dxc, "-T", "lib_6_3", "-Gis", path],
                              capture_output=True, text=True, encoding="utf-8", errors="replace")

    def words(self):
        """The words the DXC library holds: its keywords and functions
        are among them."""
        folder = os.path.dirname(os.path.realpath(self.dxc))
        with open(os.path.join(folder, "..", "lib", "libdxcompiler.so"), "rb") as f:
            data = f.read()
        found = re.findall(rb"(?<![A-Za-z0-9_])([A-Za-z_][A-Za-z0-9_]{0,63})\0", data)
        shapes = ["", *"1234", *(f"{row}x{column}" for row in "1234" for column in "1234")]
        made = {scalar + shape for scalar in HLSL_SCALARS.split() for shape in shapes}
        found = {w.decode() for w in found} | made | set(HLSL_KEYWORDS.split())
        return sorted(w for w in found if not w.startswith("__"))

    def batches(self, words, template, size=400):
        """The words whose line DXC reports an error in. It stops after
        some errors, so a batch is asked again without the words found
        until it has none."""
        def one(job):
            number, batch = job
            bad = {}
            while True:
                left = [w for w in batch if w not in bad]
                if not left:
                    return bad
                source = "".join(template.format(w, i) + "\n" for i, w in enumerate(left))
                answer = self.ask(source, f"b{number}")
                lines = re.findall(r"\.hlsl:(\d+):\d+: (?:fatal )?error: (.*)", answer.stderr)
                new = {left[int(n) - 1]: why for n, why in lines if int(n) <= len(left)}
                if not new and answer.returncode != 0:
                    # Some words crash DXC, which then names no line.
                    if len(left) == 1:
                        return {**bad, left[0]: answer.stderr.strip()}
                    half = len(left) // 2
                    return {**bad, **one((number, left[:half])), **one((number, left[half:]))}
                if not new:
                    return bad
                bad.update(new)
        jobs = list(enumerate(words[i:i + size] for i in range(0, len(words), size)))
        found = {}
        with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
            for bad in pool.map(one, jobs):
                found.update(bad)
        return found

    def sort(self, words):
        found = collections.defaultdict(set)
        for form, source in FORMS.items():
            source = source.replace("CONSTANT", "static const")
            for word in self.batches(words, source):
                found[word].add(form)
        # A call of a function that is none of DXC's finds nothing. DXC finds
        # its own only by the number of parameters too.
        self.own = set()
        for count in range(6):
            left = [w for w in words
                    if w not in self.own and not found.get(w, set()) & {"value", "function"}]
            given = ", ".join(["mrhiA"] * count)
            why = self.batches(
                left, f"float mrhiF{{1}}(float mrhiA) {{{{ return {{0}}({given}); }}}}")
            self.own |= {w for w in left if "undeclared identifier" not in why.get(w, "")}
        return found

    def functions(self, _):
        """DXC's functions, each for every signature: its conversions let
        nearly any reach its own, and it says nothing."""
        return {name: {"*"} for name in self.own}


def lines_of(names, indent):
    out, line = [], indent
    for name in names:
        if len(line) + len(name) + 1 > 96:
            out.append(line.rstrip())
            line = indent
        line += name + " "
    return "\n".join(out + [line.rstrip()])


def section(title, words, names, objects, functions):
    """A language's half of the table, the functions grouped by the
    signatures they share."""
    groups = collections.defaultdict(list)
    for name, found in functions.items():
        groups[" ".join(sorted(found))].append(name)
    text = f"{title}_WORDS = frozenset(\"\"\"\n{lines_of(sorted(words), '')}\n\"\"\".split())\n\n"
    text += f"{title}_NAMES = frozenset(\"\"\"\n{lines_of(sorted(names), '')}\n\"\"\".split())\n\n"
    text += (f"{title}_OBJECTS = frozenset(\"\"\"\n{lines_of(sorted(objects), '')}\n"
             "\"\"\".split())\n\n")
    text += f"{title}_FUNCTIONS = (\n"
    for found, members in sorted(groups.items(), key=lambda g: sorted(g[1])):
        text += f"    (\"\"\"\n{lines_of(sorted(members), '')}\n\"\"\", \"\"\"\n"
        text += f"{lines_of(found.split(), '')}\n\"\"\"),\n"
    return text + ")\n"


def main():
    if sys.argv[1:] not in (["metal"], ["hlsl"]):
        print("usage: gen_shader_words.py metal|hlsl", file=sys.stderr)
        return 2
    language = sys.argv[1]
    if sys.platform != {"metal": "darwin", "hlsl": "linux"}[language]:
        print(f"gen_shader_words: {language} is measured on another system", file=sys.stderr)
        return 2
    sys.path.insert(0, HERE)
    if language == "hlsl":
        import shader_tools
        # No dxc starts on a system that cannot hold it to its limit.
        subprocess.run([*LIMIT, "true"], check=True)
        shader_tools.refuse_unpinned("gen_shader_words", ("dxc",))
    with tempfile.TemporaryDirectory() as folder:
        asked = Metal(folder) if language == "metal" else Hlsl(folder)
        sorted_words = asked.sort(asked.words())
        words = {w for w, forms in sorted_words.items() if "value" in forms}
        names = {w for w, forms in sorted_words.items() if "function" in forms} - words
        objects = set(sorted_words) - words - names
        functions = asked.functions(sorted(objects))
    title = language.upper()
    half = section(title, words, names, objects, functions)
    with open(TABLE, encoding="utf-8") as f:
        text = f.read()
    start, end = f"# {title} begins.\n", f"# {title} ends.\n"
    head, rest = text.split(start)
    _, tail = rest.split(end)
    with open(TABLE, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + start + half + end + tail)
    print(f"{language}: {len(words)} words, {len(names)} names, {len(objects)} objects, "
          f"{len(functions)} functions")
    return 0


if __name__ == "__main__":
    sys.exit(main())
