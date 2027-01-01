# Shaders, pipelines and binding

Maul RHI compiles and translates no shaders at run time. Shaders are cooked offline into containers; a device loads a container, makes pipelines from it, and a pass binds resources through binding tables, a small root block of constants and, where the GPU allows, bindless heaps.

## Shader containers

A container holds a set of entry points in every form a driver needs: SPIR-V for Vulkan, WGSL for WebGPU, DXIL for Direct3D 12, and Metal Shading Language or a metallib for Metal, beside one reflection that describes every entry point, binding and constant in WebGPU's terms. The reflection lets the library check and lay out pipelines identically on every API, and refuse any pipeline WebGPU would refuse. [The format](shader-container-format.md) is documented byte by byte for cooks of other kinds.

A build that targets only some drivers needs only their code: a container without WGSL loads everywhere but WebGPU, and one without DXIL everywhere but Direct3D 12.

### Cooking a container

The library's tools make containers from GLSL, HLSL or any source that compiles to SPIR-V:

1. Compile each stage to SPIR-V for Vulkan 1.3 and link them into one module (`glslangValidator`, `spirv-link`, `spirv-val`).
2. Write the reflection as JSON: the root block's size, each entry's stage, inputs, outputs and inter-stage variables, each binding's table, slot, kind and stages, the specialization constants, and whether the float math is [exact or free](#float-math-exact-or-free). A binding's stages name every stage whose entry point uses it, also behind a branch that is never taken; step 4 refuses a container that leaves one out, since a driver may crash on it and a browser refuses the pipeline. It reads the SPIR-V and the WGSL: a compiler may keep a use in one that it took out of the other. The opening comment of `tools/mrhi_container.py` shows the form; enum names are the API's without their prefixes.
3. Make the native code: `tools/mrhi_msl.py SPIRV REFLECTION DIR` writes each entry's MSL through SPIRV-Cross, and `tools/mrhi_dxil.py SPIRV REFLECTION DIR` each entry's DXIL through SPIRV-Cross and DXC. Each runs only with the spirv-cross and DXC this release pins, those of a Vulkan SDK release on every host ([development.md](../operations/development.md#generated-files) lists them, and `tools/fetch_shader_tools.py` fetches them), and refuses others by name, so a container cooked with a release's tools was made by that release's crossing tools, and is the same bytes on Windows, macOS and Linux. `tools/mrhi_container.py --tools` prints those pins as `tool` lines, one per line, for a cook to keep in a stamp beside its containers; the cook pins its own tools of steps 1 and 2. For exact float math `tools/mrhi_msl.py` opens each entry's MSL with `#pragma clang fp contract(off)`: Metal's compiler otherwise fuses a multiply and an add into one rounding, even under `MTLMathModeSafe`, and computes something other than the other APIs. A cook that writes its own MSL should open it the same way. Both tools let a shader name its functions, values and types as it likes: a name that is also one of HLSL's or Metal's own, such as `saturate`, `lerp` or `level`, is replaced in the made code where the two would clash. Only an entry point's name must be free in Metal, and the tool says which is not. The pragma keeps the shader's own arithmetic, not the inside of Metal's built-ins: Metal computes `cross`, `dot`, `length`, `normalize` and `mix` with fused multiply-adds, and no API promises these built-ins the same bits as another. A shader that needs the same bits from them writes them out as plain multiplies and adds, for instance `dot(a, b)` as `a.x * b.x + a.y * b.y + a.z * b.z` ([metal.md](../internals/metal.md#pipelines) lists Metal's forms), and marks the result `precise` in GLSL or HLSL. The written form alone stays unfused on Metal, under the pragma, and on Direct3D 12, under `-Gis`, but SPIR-V lets a Vulkan driver fuse a multiply and an add unless they carry the `NoContraction` decoration, which `precise` emits; SPIRV-Cross carries it into HLSL as `precise` and into MSL as multiplies and adds Metal cannot fuse. One difference remains: on Metal, a `precise` product that is a negative zero comes out as positive zero, so `-1.0 * 0.0` has another sign bit there, and dividing by it gives the other infinity. The cook adds no `NoContraction` of its own: fusing is faster on every GPU that has it, and a shader asks for the same bits where it needs them. WGSL has no `precise`, so a shader cooked from WGSL gets no such promise on Vulkan or WebGPU.
4. Write the container: `tools/mrhi_container.py [--msl DIR] [--metallib FILE] [--dxil DIR] [--device-has CAPABILITY] SPIRV WGSL REFLECTION OUTPUT`, with `-` for the WGSL of a container whose entries read heaps or the view index, or whose SPIR-V uses 64-bit integers, none of which WGSL has. A metallib is built from the MSL by Apple's compiler alone, which comes with Xcode (as its Metal toolchain component since Xcode 26) and as [Metal developer tools for Windows](https://developer.apple.com/metal/tools/). It saves a program the compile of its MSL at a first start, which can take seconds for each large entry; how long a start with one takes has not been measured. It holds code for one platform and lowest system version, so a program for macOS and iOS needs a container for each, where MSL serves both. For exact float math it is built in the safe math mode with the precise math functions: `xcrun metal -fmetal-math-mode=safe -fmetal-math-fp32-functions=precise -fpreserve-invariance`, or `-fno-fast-math` in place of the first two with a toolchain older than those options. The last keeps positions marked invariant, which the compiler otherwise ignores. Apple's compiler uses fast math and the fast functions by default: the first reassociates and folds float math, and the second makes `sqrt`, for one, a unit in the last place off on many normal inputs. So a metallib built with its defaults computes differently from the same container's MSL, which the driver compiles with those options, and from the other APIs.

**Calls in a large kernel.** Most compilers to SPIR-V leave a shader's functions as calls, naga and glslang among them, and a Vulkan driver may run them so. NVIDIA's did on a GeForce RTX 5080 with kernels of many small functions, written in WGSL. Direct3D 12 and Metal need nothing here, since their compilers put calls in their place themselves. `tools/mrhi_inline.py --entry NAME SPIRV OUTPUT` does it for Vulkan, for the entry points it is given, one `--entry` for each. Hand its output to step 4 as the SPIR-V, and leave step 3 the module as it was. It runs `spirv-opt` of the pinned release and refuses its own output if a call of a named entry point is left, if a decoration that matters was lost, or if the entry points or the bindings are not what they were. The outcome is the same bytes on Windows, macOS and Linux.

Its passes do no arithmetic, so the module still asks for the same bits where a result is marked `precise` in GLSL or HLSL. Whether a driver gives them, only a test on the card shows. What is not marked may change by right: a Vulkan driver may fuse a multiply and an add into one rounding, and with the calls gone also where the two stood in different functions. A shader cooked from WGSL marks nothing, unless its cook adds `NoContraction` itself.

naga gives arrays in workgroup memory a stride, which Vulkan forbids there and drivers ignore, but the pinned SPIRV-Tools refuse. The tool takes it off, in the whole module, and changes nothing else in the entry points it was not given.

It helps some kernels and harms others, so measure, and name only those that gain. On that card:

| Kernels | As compiled | Calls in their place |
|---|---:|---:|
| Cloth | 28.8 ms | 4.2 ms |
| 512 boxes that meet each other | 36.9 ms | 27.7 ms |
| 20 crowds of 16 boxes | 13.8 ms | 11.6 ms |
| Rigid bodies being made | | 22 % slower |
| Hulls on a sphere | | 28 % slower |

Do not read back from a buffer what the same invocation has just stored there, but keep it in a variable: with the calls in place, NVIDIA's driver 617.14 gave such a read in one kernel the value from before the store.

**Run your tests on the card again** with the inlined code, not only in software. A driver compiles one large function otherwise than many small ones, and may get it wrong: on the card above one test of one library, of particle chains held to another emitter's particles, was 0.013 off with the calls in place and right with them left, though every operation was marked `NoContraction`, while Mesa's lavapipe gave the right numbers with the same inlined module. Every other test there kept its numbers.

A workgroup variable that a named entry point and one that is not named both use stands twice in the output, and Vulkan's validation layer counts a module's workgroup memory whole. A module with large shared ones can so go over a device's limit: name both entry points then, or neither.

The code grows as well, since a function that many entry points share is written out in each: 35 kernels inlined whole went from 2 to 23 MB of SPIR-V, and the pipeline cache from 33 to 241 MB.

**Counters in the loops.** naga counts the turns of every loop and leaves it after 2^64, since a driver may do anything with a loop that never ends. The count is work in each turn, and it hides from a driver how often a short loop runs. `tools/mrhi_inline.py --drop-loop-counters` takes it out of the loops of the entry points it inlines, but only where a loop surely ends, and prints how many those were; every other loop keeps its counter, and nothing is refused. It also merges the blocks that the inlining leaves in a row, since the one gains little without the other: on the card above the cloth, its calls in their place, went from 4.6 to 2.7 ms by both. Measure it for each kernel too. A loop surely ends when each turn begins with its test, the test compares a variable with a bound that stays the same in the loop, the variable changes once a turn, by a constant and in the loop's last part, and it cannot step over the bound. `for (var i = 0u; i < n; i++)` does, for any `n` the loop does not change. That says nothing of how soon: a loop of nearly 2^32 turns ends too, and hangs a card with naga's counter as without it. Three habits keep a loop from it:

- **The bound is read from a storage buffer in the test.** Another invocation could change it: read it into a `let` before the loop.
- **The step is larger than 1 and the bound is only known when the shader runs.** The variable could wrap past the largest number: write `i < min(n, 0xffffff00u)` for a step of 256.
- **The test is `<=` against such a bound**, which no number exceeds when the bound is the largest: write `<`.

**Copying the scripts.** A program that keeps a copy of them takes every `.py` file of `tools/` and, in a folder `contract` beside that one, `contract/mrhi.json`, all from one release: the scripts import others that lie beside them, a release may add one, and `tools/mrhi_container.py` reads the contract's enums from that file.

**A shader may ask for more than a device has on.** SPIR-V declares the capabilities it uses, compilers add some without being asked, and Vulkan allows most of them only where the device was opened with a certain feature. A driver need not say when that is missing: it may draw, draw wrongly or crash. So step 4 refuses SPIR-V with a capability the library asks of no device, by its name and with a way around it. The most likely are `DrawParameters`, from HLSL's `SV_VertexID` in Slang (`SV_VulkanVertexID` needs none), `ImageGatherExtended`, from a gather whose offset is not constant, `Int16` and `Int8`, and `StorageImageWriteWithoutFormat`, from a storage texture whose format the shader does not name. A program that turns the feature on itself, through [`mrhiDeviceVulkanExtensions`](native-interop.md), is cooked for with `--device-has` and the capability's name or number. There is no such way for `GroupNonUniformClustered`, subgroup operations over clusters: a card may have subgroups without them, and the library refuses the container on every device. Use operations over the whole subgroup or over a quad.

**A chain of products needs more than `precise`.** Some drivers compute `v * a * t` as `v * (a * t)`, whatever the shader is marked with: NVIDIA's 617.14 on a GeForce RTX 5080 and AMD's 24.10.24 on an integrated Radeon do, on Vulkan and on Direct3D 12, where about a third of the results have other bits. Both keep a `precise` sum, and a `precise` product and sum, as written. SPIR-V forbids the regrouping, so a later driver may stop it. Until then a shader that needs the same bits writes every product of the chain but the last as a fused multiply-add of a negative zero, still marked `precise`: `fma(v, a, n) * t` for `v * a * t`. The zero does not change a product. It has to be a value the compiler cannot know, such as a uniform or a buffer's word that the program sets to -0.0 (the bits `0x80000000`), since AMD's compiler turns a constant one back into a plain product.

The writer applies the reader's rules and refuses code that disagrees with the reflection: each module must hold exactly the reflection's entry points, and every binding a module declares must be in the reflection with the same kind. A module may leave out a binding it does not use.

It also refuses an entry that reads a texture through a sampler of the kind `filtering` when the texture's sample type is not `float`, as WebGPU refuses the pipeline: a device may not filter such a format, and what is read then is undefined. The ways out:

- Every format the program binds can be filtered: say the sample type `float` in the reflection. The library then refuses a texture whose format the device does not filter.
- Otherwise make the sampler `non_filtering`, and have the program bind a sampler there that filters nothing (`mrhi_filterNearest` for all three filters): the slot no longer takes a linear one.
- Load the texture without a sampler.
- Read a depth texture through a `comparison` sampler, where a comparison is what the shader wants.

A texture and its sampler in one, as GLSL's `sampler2D` or DXC's `combinedImageSampler`, is refused too: each needs a slot of its own.

The WGSL counts as well as the SPIR-V, since a browser also refuses a call whose result no one uses. The writer names each such pair in the container, and the library refuses a wrong one from any cook with `mrhi_errorFormat`. A cook of your own has to name them all, since the library does not hold them against the code. Textures and samplers of the heap are left out, as they are chosen while the shader runs: neither the cook nor the library sees a wrong pair there. `tools/gen_test_shaders.py` runs the whole cook for the library's own tests and samples, and is a working example.

### Float math: exact or free

By default the math of a container is **exact**: the cook and the drivers keep each multiply, add and function as the shader writes it, as far as each API lets them. That is what a kernel needs whose results have to match a reference or another card. A shader that only draws pays for it, on Metal above all. In a game's scene of an engine, 1920 by 1080 on an Apple M5 Pro, a whole picture took this long, in milliseconds:

| | Open country | Tunnel |
|---|---:|---:|
| Exact | 23.4 | 43.9 |
| Free | 14.2 | 21.4 |

Two words in a container's reflection free it, each for all its entry points:

- **`"math": "free"`** frees it on Metal. The container says so, and the Metal driver compiles by it.
- **`"d3d12_math": "free"`** frees it on Direct3D 12, whose code is compiled at the cook. The container does not say it.

Neither word speaks for the other, so a shader is freed on Direct3D 12 only where its author asks for it. **Try the pictures there first, on a card of each maker.** Free math goes further on Direct3D 12 than on Metal: its compiler also takes for granted that no operation meets a NaN or an infinity.

All three tools of the cook read the words, so make the MSL, the DXIL and the container from the same file. No header of DXIL says which of the two kinds it is, and neither the writer nor the library looks at the operations, so neither can refuse the wrong one by its code. The file's name does it for the cook: free DXIL is `NAME.free.dxil` and exact is `NAME.dxil`, and the writer refuses an entry that has only the other kind. `tools/mrhi_dxil.py` removes an entry's file of the other kind when it writes its own. Put shaders whose bits matter in containers of their own.

**What free math may change.** A compiler may regroup terms, fuse a multiply and an add, divide by way of a reciprocal, drop the sign of a zero and use less exact functions. So a result may differ from the exact one, between cards, between drivers, and between two pipelines that spell the same term. Mostly it is the last bits. A result that lives from the order of its terms may be another altogether: `(1.0 + 1e8) - 1e8` is 0 as written and 1 regrouped. In three still pictures of that game at most 33 of 2 million pixels differed by more than 2 of 255.

**What it keeps.**

- **Invariant positions.** Two vertex entries that compute the same position from the same inputs by the same terms land on the same depth, when both mark it invariant (`@invariant` in WGSL, `invariant gl_Position` in GLSL) and both are of the same math. A pass that tests depth for equal after a pass of its own needs that mark, such as the light after a pass that writes depth alone; without it free math may tear the two apart. The library's own test of this holds with the mark on Metal and on Direct3D 12, and fails without it on an Apple M5 Pro, on an integrated Radeon and on Microsoft's software adapter. `precise` on the position and all it is made of does the same on Direct3D 12. An exact entry and a free one do not agree, marked or not: on an Apple M5 Pro 743,611 of 1,048,576 positions differed. So cook the programs of such a pair with the same words. When you change a word, cook both again.
- **NaN and infinity on Metal.** The library never picks a Metal mode in which the compiler may assume that there are none. Apple's Metal Shading Language Specification (version 4.1, section 1.6.3) says of the relaxed mode that it "honors INFs and NaNs", and of the fast functions that "starting with Apple GPU Family 4, the math functions honor INF and NaN". What the fast `clamp` and `saturate` give for a NaN it leaves undefined (section 6.3), and SPIRV-Cross writes the fast `clamp`, `min` and `max` in exact math too. Vulkan and WebGPU promise to keep neither value, whichever the math. On Direct3D 12 a driver may take an infinity less itself for 0, as AMD's 24.10.24 does, in exact math too.
- **What you mark `precise`.** The adds and multiplies that make such a value stay as written on Direct3D 12, and on Vulkan as in any container. On Direct3D 12 the mark goes back over **everything in the entry that feeds the value**: three marked values in one large pixel shader made two thirds of its operations exact again, and its code as long as the exact one's. So mark as little as you can, or leave such a shader exact. On Metal, SPIRV-Cross puts each of them in a function that the compiler does not optimize, so they are not fused or regrouped, which costs time; divisions and functions such as `sqrt` stay free there.

**See that the mark arrives.** Not every compiler writes it into the SPIR-V. The Slang of the Vulkan SDK this release pins, 2026.1, drops `precise` without a word; Slang 2026.19 and glslang write it. `spirv-dis` shows it as `OpDecorate %x NoContraction` on the operation. In the DXIL, `dxc -dumpbin` shows it in two ways: an add, a multiply, a division or a comparison that is free has the word `fast`, while a call, such as `Sqrt`, `Dot3` or `FMad`, has `!dx.precise` where it is exact and nothing where it is free.

**Testing for a NaN or an infinity in free math.** Direct3D 12's compiler marks each operation of free math as one that meets neither. So write such a test like this:

- **Not `v != v` or `v == v`.** The compiler takes the first for false and the second for true, for a value just loaded and for a `precise` one too. An `x - x` it makes 0.
- **`isnan(v)`, `isinf(v)` or the bits,** `(floatBitsToUint(v) & 0x7fffffffu) > 0x7f800000u`. The compiler keeps both.
- **Not a comparison.** `v > 0.5` carries the mark too, so what it answers for a NaN is not promised. Test first, then compare.
- **Mark `precise` what the test looks at,** when the shader computes it: `precise float v = a * b;`. Without it the tests by name and by the bits held on the three adapters tried, an RTX 5080, an integrated Radeon and Microsoft's software adapter, but nothing guarantees that, for a test of the bits either. Only the mark does. A value read from a buffer or a texture needs none.
- **Not in WGSL.** It has neither `isnan` nor `precise`. A shader written in it that tests for these values stays exact.

**When a picture is wrong with free math on one card alone,** the driver may be at fault and not your shader: free math leads its compiler down other paths. In an engine, soft shadows went dark on a GeForce RTX 5080 with NVIDIA's driver 617.14, and there only. The line was `pow(pow(a, 0.25), b)`. Free math let the compiler take the logarithm and the power between the two away, which is right, and NVIDIA's compiler made wrong code of what was left. The same DXIL with the step taken away by hand and every operation exact was wrong on that card too, and right on a Radeon and on Microsoft's software adapter. `sqrt(sqrt(a))` for the inner power was right everywhere, and cheaper.

**Free a container only after you compared its pictures,** exact and free, on a card of each maker you ship for. Single pixels that differ here and there are what free math does. A place that differs is worth a look.

**First see whether the shader itself hangs on last digits.** Draw the picture with exact math on two makers' cards. If the place differs between them, free math is not what makes the difference. Most often the shader is. `fract(sin(x) * 43758.5453)`, the random number of many shaders, is such a case: the sine is multiplied so far that only its last digits are left, and each card has its own. A material that picked a window's passenger by it chose differently on a Radeon than on an RTX 5080 for a fifth of the windows, with exact math on both, and free math moved some as well. Make such a number from whole numbers, by an integer hash: then it is the same on every card, exact and free.

If the exact pictures agree, look for the place:

1. **The container.** Cook one container at a time as exact, with the others free, until the picture is right. That names the container within minutes. Two containers can be at fault, as when they share a function, and then no single one makes the whole picture right. So judge by one wrong spot, or leave exact what helped and go on with the rest. The same holds for two entries in step 3: there OUT.mrsc is the next IN.mrsc.
2. **Marks or folding.** Take that container as cooked free, and make its operations exact without cooking it again: `python tools/dxil_marks.py IN.mrsc OUT.mrsc`. This needs Windows and the `dxc` of the Vulkan SDK on the PATH. If the picture turns right, as the soft shadows did, a mark lets the driver do what brings the fault out: go on with step 3. If it stays wrong, DXC had already folded the code that way, and no mark shows where: go to step 5.
3. **The operations.** `--entry NAME` makes one entry exact and leaves the others as they are, which finds the entry. `--entry NAME --free FIRST END` leaves the operations from FIRST up to END free, without END itself. Look for the two ends of the stretch the fault needs, one after the other:
   - **The last operation.** Keep FIRST at 0. Always halve between an END with which the picture is right and one with which it is wrong, until the two are neighbors: wrong with END, right with END - 1. Operation END - 1 is the last.
   - **The first.** Keep that END and do the same with FIRST: wrong with FIRST, right with FIRST + 1. Operation FIRST is the first.
   - **The proof.** `--free FIRST END-1` has to be right. If it is wrong, the shorter stretch is enough: go on with that one.

   The fault may need operations that lie far apart, so do not take one half alone for the search. The soft shadows needed two of 548, found in some 30 runs. Where it needs three or more, this finds the first and the last but not those between, as the tool leaves one stretch free and not two.
4. **From the operations to the line.** `--list NAME` shows an entry's operations with their numbers, their functions and their constants. The soft shadows' two were an `Exp` and a `Log` of its result, which is a power taken of a power. Look for the line that computes this, mark its value `precise` and cook the container free again. If the picture is right, you have the line.
5. **Without the tool,** or where DXC's folding is at fault: mark values `precise` and cook again, from the entry's end backwards. A mark reaches back over all that feeds its value, so the picture turns right with a mark that may lie well behind the place. Move the mark towards the inputs, value by value, until the picture is wrong again. Where each value is made from the one before, the place lies between the last two. Where a value is made from several, mark each of those in turn, and follow the one that keeps the picture right; if none does alone, the fault needs more than one of them.
6. Write that line otherwise, or leave the container exact.

What the tool writes is for this search and not to ship.

**What it does on each driver.** On Metal by `"math"`, on Direct3D 12 by `"d3d12_math"`:

- **Metal** on macOS 15 and iOS 18 and later compiles free MSL in its relaxed mode with its fast functions, on Apple's own GPUs. Numbers too small for the normal form may be flushed to zero in either math (section 8.1).
- **Metal on a Mac with another GPU** compiles it as exact, since Apple describes the relaxed mode for its own GPUs alone.
- **Metal before those** has only fast math, which assumes that there is no NaN, or none of it. So the MSL of a free container is compiled as exact there: right, and as slow as that of an exact one.
- **Neither of these two** gives a free container the bits of an exact one. Its MSL lacks the pragma that keeps a multiply and an add apart, so Metal may still fuse them.
- **Direct3D 12** gets DXIL compiled without `-Gis` where `"d3d12_math"` is free, and the same as an exact container's where only `"math"` is. The compiler then regroups and folds, and the driver may fuse a multiply and an add, as NVIDIA's and AMD's do.
- **Vulkan and WebGPU** get the same code as for an exact container. On Vulkan a driver may fuse what is not marked `precise` in any container.
- **A metallib** has to be compiled for its container's math: for free math with `xcrun metal -fmetal-math-mode=relaxed -fmetal-math-fp32-functions=fast -fpreserve-invariance`. The library cannot tell which a metallib was compiled with, and takes it as it is on every system and GPU. Without the last flag Metal ignores the mark on a position, in exact math too.

### Loading

`mrhiCreateShader` takes the container's bytes, 8-byte aligned, and checks every one as hostile input, so a damaged or hostile file is refused with `mrhi_errorFormat`, never read past its end. Bad bytes count no misuse, since a correct program can load them from content; NULL or misaligned bytes are `mrhi_errorInvalid` and count one. A container cooked by the tools of another release, whose format is another, is `mrhi_errorVersion`, and the device's [diagnostic](troubleshooting.md) says which release cooks the current one: cook your shaders again when you take a release that raises the format. It also refuses, as unsupported, a container that needs what the device lacks: limits, 16-bit floats, 64-bit integers, subgroups, multiview or heaps; and, on every device, one with subgroup operations over clusters. `mrhiShader_GetInfo` reads the reflection back. The bytes may be freed once the call returns.

## Pipelines

`mrhiCreateGraphicsPipeline` and `mrhiCreateComputePipeline` return a pipeline id at once, and `mrhi_devicePipelineReady` answers in the device's queue when it can be used: compiling a pipeline takes long enough to stall a frame, and the browser offers only asynchronous creation. A program starts its pipelines while loading and polls for them as it polls for frames. Destroying a pending pipeline answers it `mrhi_errorStale` at once.

- A graphics def carries every state of WebGPU's render pipeline: vertex buffers and attributes as arrays with counts, primitive state, depth and stencil (with `mrhi_formatNone` for none), multisampling and each color target's format, blending and write mask. A field for an aspect the depth format lacks must keep its default, so a forgotten format is refused rather than ignored.
- Specialization constants are doubles, converted to each constant's type as WebGPU converts them: a boolean is true when not 0, an integer is truncated toward zero and must then fit its type, and a float must round to a finite 32-bit float. NaN and infinities are refused. Every constant without a default must be set, by every pipeline made from the container. An entry, a constant id or a value the reflection does not take is `mrhi_errorFormat`, counting no misuse; a NULL entry, NULL values with a count or a constant set twice is `mrhi_errorInvalid`.
- A pipeline's binding layout is its whole container's, and it keeps working after its shader is destroyed.
- Everything the reflection allows is checked before the driver sees the pipeline: a def that contradicts itself or WebGPU's rules is `mrhi_errorInvalid`; state its shader refuses (a vertex input without its attribute, a target or blend the fragment output does not fit, a fragment input no vertex output matches) is `mrhi_errorFormat`, counting no misuse, since a correct program may pair its own state with a shader from content; one the device cannot do is `mrhi_errorUnsupported`, and one past the device's limits [is capacity or unsupported](devices.md#past-a-device-limit). When a def has several faults, invalid input outranks format, format outranks unsupported, and unsupported outranks capacity, so a def with a real bug still counts it.

**Pipeline caches.** `mrhiDevice_GetPipelineCache` writes the driver's compiled pipelines in an envelope that names the ABI version, the driver and the adapter. A later device's def may give the bytes back (`pipelineCache`); they are checked as hostile input and never fail the device. `mrhiDevice_GetPipelineCacheOutcome` says whether the driver took the cache, or why not: another ABI version (`mrhi_errorVersion`), another driver or adapter (`mrhi_errorStale`), or damage (`mrhi_errorFormat`); [devices.md](devices.md#opening-a-device) says what survives an upgrade. Only the Vulkan driver fills a cache; Direct3D 12, Metal and WebGPU write an empty one, take back only that, and report any other as stale. Metal and the browser keep caches of their own.

### Pipelines compiled on your own thread

Compiling a pipeline takes from a millisecond to seconds, and on the native drivers the creation does it inside the call. On Metal the first pipeline of an entry also compiles that entry's MSL, so `mrhiCreateShader` returns soon there, and source that Metal refuses is told by the pipeline. To keep that out of a frame, set the def's `build` to `mrhi_buildByProgram`. The creation then checks the def and returns without compiling. Hand the id to a worker of yours, which calls `mrhiComputePipeline_Build` or `mrhiGraphicsPipeline_Build`: that call compiles, while your other threads use the device as they like. The answer comes in the device's queue, as for any pipeline.

- **You give the order.** Start with what the picture needs next. Each worker builds one pipeline at a time, and as many build at once as you start.
- **You keep the threads.** A build cannot be stopped, also not by destroying its pipeline, and the device refuses to be destroyed until it has returned. A program that ends lets its workers finish first.
- **Storing the cache meanwhile.** `mrhiDevice_GetPipelineCache` may run while your workers build. The cache can grow between the call that asks its size and the one that writes it, which then answers `mrhi_errorCapacity` with the new size: ask again, or give it room to spare.
- **On Metal, two pipelines of one entry share a compile.** The first that needs an entry compiles its source, and any other that needs it meanwhile waits for that. So a pipeline without `build` set, made while a worker compiles the same entry, holds your thread until the worker's compile is done.
- **Room for the answers.** Each pipeline that waits for its build holds one of the device's `pipelines` and one of its `notifications`.
- **No threads, as on the web?** Make the same calls in a frame. In a browser they return at once, as the browser compiles by itself.

**A pass that needs a pipeline not ready yet.** Setting it is refused with `mrhi_errorState`. The library neither waits nor leaves anything out by itself, so check that status:

- **The pass had a pipeline before.** It keeps that one, and a draw or dispatch after the refused call runs with it. Leave out the draws meant for the new one.
- **The pass had none.** Every draw and dispatch in it is refused with `mrhi_errorState` too, and the pass does nothing but its loads, clears and copies. That is a valid pass: end it and submit the frame.

What to show meanwhile is yours to choose: nothing, as for a new effect; a simpler pipeline made at the start, as for a material; or a loading screen, until `mrhi_devicePipelineReady` has come for every pipeline the first picture needs.

### A game's first start

The first start of a game waits for the graphics driver to compile its pipelines; later ones find them in the driver's own store and take hundredths of a second for hundreds of pipelines. So measure a first start by itself. What emptied the store for a program on Windows, with an NVIDIA and an AMD card:

| What changed | Direct3D 12 | Vulkan, AMD |
|---|---|---|
| The program's bytes, as by an update of the game | Kept | Kept |
| Its folder | Kept | Empty |
| Its file name | Empty | Empty |

Expect an empty store after an update of the graphics driver too. On Vulkan `mrhiDevice_GetPipelineCache` fills the gap: give its bytes back at the next start.

- **Build on several threads,** with `mrhi_buildByProgram`. The drivers truly compile side by side: a game's 214 pipelines took 20 s on one thread of a 16 core processor and 3 s on 16.
- **One thread a core is enough.** Twice as many gained about a tenth on Direct3D 12 and made Vulkan on AMD half as slow again, since each compile takes longer the more run at once.
- **The pipelines of the first picture first,** and among them the longest. A few large shaders take most of the time, and one begun last keeps everybody waiting.
- **Open the device beside your other work.** It takes some tenths of a second, nearly all of it in the system and the graphics driver, and needs none of the game's files. It needs the window only when the adapter request names a `compatibleSurface`. A worker thread may make the instance and the device and hand them over.

## Binding tables and the root block

A pipeline reads its resources through up to four binding tables, set per pass with `mrhiPass_SetBindings`, and through the root block, a few bytes of constants set with `mrhiPass_SetRootBlock` (the limit `rootBlockBytes`, 64 bytes on every adapter and more where one grants it).

- `mrhiPass_SetBindings` sets one whole table: exactly the slots the pass's pipeline's reflection lists for it, at most `MRHI_MAX_TABLE_BINDINGS`. A table the shader lacks takes none, and setting it does nothing, as WebGPU ignores a bind group past the layout's last. A binding is a buffer range, a texture of the frame seen through an inline view, or a sampler, each checked as WebGPU checks a bind group entry.
- Direct3D 12 lets a frame see 2,048 samplers, less the `samplerHeapSize` of each heap in the budget of a device with heaps. A table counts once however often it is set, and so do samplers of the same settings, but each different table of samplers takes places of its own. A frame past that is refused at its submission with `mrhi_errorCapacity`, and a device whose `budgets.diagnostics` is above its default of 0 also records `mrhi_diagnosticSubmitDescriptors`. Where a graphics card's driver has no room for so many, a frame sees fewer, down to 64. The tables stay for later frames; when they have filled all places, the frame that needs a new one waits at its submission until those before it have finished, which can cost a picture its time. So keep the samplers in a table of their own that many materials share, apart from their textures.
- Every bound resource needs an access the pass declares, of the kind the slot needs, so the frame's barriers always cover it.
- A draw or dispatch needs every table its pipeline's container declares to be set, whichever entry reads it, under a container with the same digest; identical containers are compatible. A table stays set until the pass sets it again, also while the pass sets pipelines of other containers. So cook a culling pass and the draw it feeds as separate containers: in one, the culling pass would have to bind the draw's tables, which read what it writes.
- Each pass starts with its root block zeroed. Bytes written before the pass sets a pipeline are kept for it.

## Bindless heaps

Where the device grants `bindlessSampling`, a heap (`mrhiCreateHeap`, `maul-rhi/heap.h`) holds resource and sampler entries at indices the program chooses, so a shader can pick resources by index, for instance per material. `bindlessHeterogeneous` adds storage textures and storage buffers to sampled textures. Uniform buffers never go in a heap.

- `mrhiHeap_SetEntry` writes an empty entry, and `mrhiHeap_SetSampler` an empty sampler entry. `mrhiHeap_ClearEntry` and `mrhiHeap_ClearSampler` free an index once the frames submitted before the clear have finished; writing it again earlier, or writing an occupied entry, is `mrhi_errorState`. No running frame ever reads an entry that changes.
- Destroying a view, texture, buffer or sampler empties the entries that name it.
- A pass names at most one heap (`mrhiPassDef::heap`), which all its draws and dispatches read; a pipeline whose shader reads a heap is set only in such a pass.
- The pass still declares every resource it reaches through the heap, so the frame's barriers cover it. Reading an entry the pass neither declares nor has sealed, writing one it does not declare as written, reading an empty entry, or reading an entry as another kind gives undefined results, as the native APIs cannot hide entries.

**Sealing.** Streamed assets are read by many passes and written once. `mrhiResource_Seal`, on a texture or buffer the open frame imports, leaves it in the sealed state after the frame. From the next frame on, any pass may read it through a heap without declaring it, and a pass that does declare it may only read it, with no barrier. `mrhiResource_Unseal` returns it to the frame graph's tracking. Sealing needs `bindlessSampling`.
