<h1 align="center">Maul RHI</h1>

<p align="center"><b>One GPU API in C, over Vulkan, Direct3D 12, Metal and WebGPU.</b><br>
Say what each pass reads and writes. The library plans every barrier.<br>
Shaders are compiled ahead of time. MIT.</p>

<p align="center">
<a href="https://github.com/Rawframe-Project/maul-rhi/actions/workflows/ci.yml"><img src="https://github.com/Rawframe-Project/maul-rhi/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
<a href="https://github.com/Rawframe-Project/maul-rhi/releases"><img src="https://img.shields.io/github/v/release/Rawframe-Project/maul-rhi?color=ff7a1a" alt="Release"></a>
<a href="LICENSE"><img src="https://img.shields.io/github/license/Rawframe-Project/maul-rhi?color=565d65" alt="License: MIT"></a>
<a href="https://scorecard.dev/viewer/?uri=github.com/Rawframe-Project/maul-rhi"><img src="https://api.scorecard.dev/projects/github.com/Rawframe-Project/maul-rhi/badge" alt="OpenSSF Scorecard"></a>
</p>

<p align="center"><img src="docs/media/gearbox.webp" width="100%" alt="A steel planetary gearbox turns, drawn by one program on two graphics APIs. A white line moves across it: Vulkan drew the left side, Direct3D 12 the right, and no seam shows. A readout says that about 98.5% of the pixels of the two pictures are identical."></p>

<p align="center"><a href="docs/user/getting-started.md">Get started</a> · <a href="docs/README.md">Documentation</a> · <a href="https://rawframe-project.github.io/maul-rhi/api.html">API reference</a> · <a href="https://rawframe-project.github.io/maul-rhi/mappings.html">How each API maps</a></p>

One program draws this gearbox on two graphics APIs: Vulkan left of the line, Direct3D 12 right of it. The program and its shaders are the same, and only the driver inside the library differs. It is a small path tracer, written for this page as a user of the library, not a renderer that ships with it. Both draw every frame whole, and the readout compares the two pictures. 98.5% of all pixels are equal to the last bit, and nearly all others are off by 1 of 255. Fewer than 0.04% differ by more, a single one by up to 108.

## A frame without barriers

<img src="docs/media/frame.svg" width="100%" alt="The last frame of the gearbox as the library planned it: eight passes in order, the 14 barriers it placed between them, and five buffers of 58.3 MB together that share 27.4 MB of memory.">

A frame is a list of passes, and each pass names what it reads and writes. From that the library drops passes nothing needs, plans every barrier and lets buffers and textures that are never alive together share memory. There is no call for a barrier, a fence or a semaphore, so there is none to forget. The plan above is the gearbox's, read back from the library, with its sizes on Vulkan. Direct3D 12 gets the same passes, the same barriers and the same sharing, with sizes rounded up a little more.

```c
// A buffer that lives for this frame only.
bool ok = mrhiDeclareBuffer(device, &lightDef, &light) == mrhi_success;

// The first pass reads the scene and writes the light.
const mrhiAccess traceUses[] = {
    {.resource = scene, .kind = mrhi_accessStorageRead},
    {.resource = light, .kind = mrhi_accessStorageWrite},
};
trace.accesses = traceUses;
trace.accessCount = 2;
ok = ok && mrhiAddPass(device, &trace, &tracePass) == mrhi_success;

// The second reads the light and writes the picture.
const mrhiAccess developUses[] = {
    {.resource = light, .kind = mrhi_accessStorageRead},
    {.resource = picture, .kind = mrhi_accessStorageWrite},
};
develop.accesses = developUses;
develop.accessCount = 2;
ok = ok && mrhiAddPass(device, &develop, &developPass) == mrhi_success;

// The library orders them and plans the barriers between them.
ok = ok && mrhiDevice_CompileFrame(device) == mrhi_success;
```

[Resources and frames](docs/user/frames.md) goes through a whole frame, and [`samples/`](samples) has small programs that each check their own result.

## Quick start

Maul RHI is below 1.0: a release may still change the API, and the [changelog](CHANGELOG.md) says what changed.

You need CMake 3.25 and GCC 14, Clang 19, Apple Clang, or `clang-cl` on Windows. Ubuntu 24.04 comes with GCC 13, which the build refuses, so install a newer one first: `sudo apt install git cmake gcc-14`, then `export CC=gcc-14`.

```sh
git clone https://github.com/Rawframe-Project/maul-rhi.git
cd maul-rhi
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -LE integration
./build/sample_triangle
cmake --install build --prefix /path/to/prefix
```

On Windows, add `-T ClangCL` to the first `cmake` line, `--config Release` to the other two and `-C Release` to `ctest`; the sample is then `build/Release/sample_triangle.exe`. Visual Studio needs its component "C++ Clang tools for Windows" for that.

If a `build/` folder was already configured with GCC 13, delete it first; it keeps the old compiler. The samples and the tests labeled `integration` need a GPU or a software rasterizer such as lavapipe, and report themselves skipped without one.

```cmake
find_package(maul-rhi REQUIRED CONFIG)
target_link_libraries(app PRIVATE maul-rhi::maul-rhi)
```

pkg-config knows it as `maul-rhi`. Your own code can be C17 or C++17.

| Platform | Driver |
|---|---|
| Linux, Android | Vulkan 1.3 |
| Windows | Direct3D 12, or Vulkan |
| macOS, iOS | Metal |
| The web | WebGPU, with Emscripten or Clang's `wasm32-wasi` |

CI tests Vulkan on lavapipe, Direct3D 12 on WARP, Metal on the hosted Macs' GPUs and WebGPU in headless Chrome. Every night it adds the Android emulator and the iOS simulator. The simulator offers the library no graphics device, so CI draws nothing on iOS.

## Maul RHI or SDL's GPU API?

[SDL](https://github.com/libsdl-org/SDL/tree/release-3.4.22) 3.4.22 has a GPU API too, over Vulkan, Direct3D 12 and Metal, and it also keeps barriers out of the program's hands.

| Choose Maul RHI if you need | Choose SDL's GPU API if you need |
|---|---|
| The web, through WebGPU | Nintendo Switch and Xbox |
| A frame graph that culls passes and shares memory between resources | A small API to learn, with its own 2D renderer beside it |
| Bindless heaps, async compute and handles for OpenXR, DLSS or FSR | A stable release with a large community |

## What is inside

- **Devices** that grant exactly the features and limits a program asks for, so what runs on one adapter runs on any that grants the same.
- **Resources and pipelines**, bound through tables and a root block on every API, and through bindless heaps where the GPU has them.
- **Work beside the graphics**: async compute and copies on queues of their own, ordered by the library.
- **Shaders** in one container that carries each API's code. Nothing is compiled while the program runs. A container can free its float math: on a Mac, shaders that only draw can then take a third to a half less of a picture's time.
- **Surfaces** from the native handles of any window library, with HDR formats where the platform has them.
- **Native doors** for OpenXR and upscalers (FSR, DLSS, XeSS, MetalFX), and an interface for drivers kept outside the tree.
- **Careful with input**: every call is checked by WebGPU's rules on every driver, so a frame that records anywhere records on the web.

The library starts no threads and calls nothing back: what finishes later is answered once, in a queue the program drains. All its memory comes from the program's allocator when an instance or a device is made.

## Learn more

[Getting started](docs/user/getting-started.md) · [Devices](docs/user/devices.md) · [Frames](docs/user/frames.md) · [Shaders](docs/user/shaders.md) · [Surfaces](docs/user/surfaces.md) · [Platforms](docs/user/platforms.md) · [How it works](docs/internals/overview.md) · [Developing it](docs/operations/development.md) · [All pages](docs/README.md)

Maul RHI belongs to the Maul family of standalone C libraries. [Maul Window](https://github.com/Rawframe-Project/maul-window) makes the windows it presents to, though any window library works.

## Contributing

Issues are welcome. Pull requests are accepted for issues a maintainer has approved; see [CONTRIBUTING.md](https://github.com/Rawframe-Project/.github/blob/main/CONTRIBUTING.md). Maul RHI is developed with AI coding agents, directed and reviewed by its maintainers; outside contributions follow the [AI policy](https://github.com/Rawframe-Project/.github/blob/main/AI_POLICY.md).

## License

Maul RHI is under the [MIT license](LICENSE). Some files come from other projects, or are altered versions of their code, and stay under those projects' licenses too:

- The allocator that hands out GPU memory on Vulkan and Direct3D 12 follows [Matt Conte's TLSF](https://github.com/mattconte/tlsf), copyright 2006-2016 Matt Conte, under the [BSD 3-Clause license](LICENSES/BSD-3-Clause-tlsf.txt).
- The table of SPIR-V instructions that the shader tools read is made from Khronos' [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers), under the [MIT license](LICENSES/MIT-spirv-headers.txt).
- Some tests are translated from the [WebGPU conformance test suite](https://github.com/gpuweb/cts), copyright 2019 WebGPU CTS Contributors, under the [BSD 3-Clause license](LICENSES/BSD-3-Clause-webgpu-cts.txt).
- The Khronos headers in `khronos/` are under the Apache 2.0 and MIT licenses, and the DirectX headers in `directx/` under the MIT license; their READMEs give the details.

If you pass the library on inside a program, pass on `LICENSE` and Matt Conte's text with it; an installed package has them in `share/licenses/maul-rhi/`. If you pass on the source, pass on all of these texts.
