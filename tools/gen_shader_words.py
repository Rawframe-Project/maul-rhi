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
# - NAMES: a value can, but no constant or type of the whole text, or no
#   function;
# - FUNCTIONS: the language has a function of the name. A function of the
#   shader's may share it and be told apart by its parameters, but whether it
#   is depends on every type the language's takes: Metal refuses a call it
#   finds ambiguous, and DXC takes its own without a word wherever a
#   conversion lets it.
# The table also records what it was measured with, which the self-test of
# tools/shader_names.py holds against the versions the cook uses.
#
# usage: gen_shader_words.py metal   (on a Mac: the system's Metal compiler)
#        gen_shader_words.py hlsl    (on Linux, with the pinned dxc on the path)
# Each writes its own half and keeps the other. Some words make DXC take all
# the memory there is, so each of its processes runs under LIMIT, and one that
# meets it counts as refusing the word.

import collections
import concurrent.futures
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import shader_tools  # noqa: E402
from mrhi_msl import HEAP_MSL_VERSION, MSL_VERSION  # noqa: E402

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

# Answers for many sources at once: which Metal refuses, and why.
ASKER = r"""
#import <Metal/Metal.h>
int main(int count, char** args) { @autoreleasepool {
    NSUInteger version = (NSUInteger)atoi(args[1]);
    if (count > 2) {
        NSUInteger newest = [MTLCompileOptions new].languageVersion;
        printf("%lu.%lu", (unsigned long)(newest >> 16), (unsigned long)(newest & 0xFFFF));
        return 0;
    }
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
            if (version > 0) {
                options.languageVersion = version / 10000 << 16 | version / 100 % 100;
            }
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


class Metal:
    def __init__(self, folder):
        source = os.path.join(folder, "ask.m")
        self.asker = os.path.join(folder, "ask")
        with open(source, "w", encoding="utf-8") as f:
            f.write(ASKER)
        subprocess.run(["clang", "-fobjc-arc", "-framework", "Metal", "-framework", "Foundation",
                        source, "-o", self.asker], check=True)

    def refused(self, sources):
        """For each refused source its message, for the MSL versions the
        cook writes and the newest, 0, together: the driver names none, so
        Metal compiles by the newest the system has."""
        found = {}
        for version in (MSL_VERSION, HEAP_MSL_VERSION, "0"):
            answer = subprocess.run([self.asker, version], capture_output=True,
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

    def functions(self, found):
        """The names only a function can share with Metal: its functions."""
        return {w for w, forms in found.items() if not forms & {"value", "function"}}

    def measured(self):
        built = subprocess.run(["sw_vers", "-productVersion"], capture_output=True, text=True,
                               check=True).stdout.strip()
        compiler = os.path.realpath(HEADERS[0].split("Libraries", 1)[0])
        newest = subprocess.run([self.asker, "0", "newest"], capture_output=True, text=True,
                                check=True).stdout
        return (f"MSL {MSL_VERSION} and {HEAP_MSL_VERSION}",
                f"MSL {newest}, the newest of macOS {built}, compiler {os.path.basename(compiler)}")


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
        return self.own

    def measured(self):
        return (shader_tools.identities(("dxc",))["dxc"],)


def lines_of(names, indent):
    out, line = [], indent
    for name in names:
        if len(line) + len(name) + 1 > 96:
            out.append(line.rstrip())
            line = indent
        line += name + " "
    return "\n".join(out + [line.rstrip()])


def section(title, measured, lists):
    """A language's half of the table."""
    text = f"{title}_MEASURED = (\n" + "".join(f'    "{one}",\n' for one in measured) + ")\n"
    for name, words in lists.items():
        text += f"\n{title}_{name} = frozenset(\"\"\"\n{lines_of(sorted(words), '')}\n"
        text += "\"\"\".split())\n"
    return text


def main():
    if sys.argv[1:] not in (["metal"], ["hlsl"]):
        print("usage: gen_shader_words.py metal|hlsl", file=sys.stderr)
        return 2
    language = sys.argv[1]
    if sys.platform != {"metal": "darwin", "hlsl": "linux"}[language]:
        print(f"gen_shader_words: {language} is measured on another system", file=sys.stderr)
        return 2
    if language == "hlsl":
        # No dxc starts on a system that cannot hold it to its limit.
        subprocess.run([*LIMIT, "true"], check=True)
        shader_tools.refuse_unpinned("gen_shader_words", ("dxc",))
    with tempfile.TemporaryDirectory() as folder:
        asked = Metal(folder) if language == "metal" else Hlsl(folder)
        found = asked.sort(asked.words())
        words = {w for w, forms in found.items() if "value" in forms}
        lists = {"WORDS": words, "NAMES": set(found) - words,
                 "FUNCTIONS": set(asked.functions(found)) - words}
        half = section(language.upper(), asked.measured(), lists)
    title = language.upper()
    with open(TABLE, encoding="utf-8") as f:
        text = f.read()
    start, end = f"# {title} begins.\n", f"# {title} ends.\n"
    head, rest = text.split(start)
    _, tail = rest.split(end)
    with open(TABLE, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + start + half + end + tail)
    print(f"{language}: " + ", ".join(f"{len(w)} {name}" for name, w in lists.items()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
