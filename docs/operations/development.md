# Development

Setting up a machine to build and test Maul RHI, and regenerating what is generated.

## Toolchains

| Target | Needs |
|---|---|
| Linux | CMake 3.25, Ninja, GCC 14 and Clang 20 (`gcc-14`, `clang-20`; a system GCC 13 is refused), `clang-tidy-20`, clang-format 22.1.5 (`pip install clang-format==22.1.5`), and to run the tests lavapipe (`mesa-vulkan-drivers`), the Vulkan validation layers, the XCB client library and Xvfb; weston for the Wayland seam check. |
| Windows | Visual Studio with "C++ Clang tools for Windows" (`clang-cl`); the Agility SDK for the tests. |
| macOS, iOS | Xcode's Apple Clang; a booted iOS simulator for the iOS tests. |
| Android | The NDK r28 or newer (`ANDROID_NDK_HOME`), the SDK with an x86_64 Android 15 system image, and KVM for the emulator. |
| The web | Emscripten, the version `ci.yml` pins for `web-emscripten` (`EMSDK` set, as `emsdk activate` does), or Clang 20 with `lld-20`, wasi-libc and `libclang-rt-20-dev-wasm32`; Node 22.12 or newer, which Puppeteer 25 needs; Puppeteer for headless Chrome, as `test/browser`'s lockfile pins it (copy `test/browser/package*.json` to `<dir>`, run `npm ci --prefix <dir>`, then set `MRHI_NODE_MODULES=<dir>/node_modules`). An npm that holds back install scripts skips Puppeteer's Chrome download; run `node <dir>/node_modules/puppeteer/install.mjs` then. |

The organization's CI image has everything the Linux and WASI cells need. In the workspace, run full checks, large builds, fuzzing and emulators through `$RAWFRAME_ROOT/tools/heavy.sh`. The `changed` tier of `tools/check.sh` runs before every push once `git config core.hooksPath tools/hooks` installs `tools/hooks/pre-push`; inside the Rawframe workspace on Windows the hook runs it in the workspace's WSL distribution.

## Building

Every CI cell is a preset of `CMakePresets.json`, built in `out/<preset>`:

```sh
cmake --preset linux-clang-20-asan
cmake --build --preset linux-clang-20-asan
xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" ctest --preset linux-clang-20-asan
```

The Linux test presets require lavapipe, the validation layer and an X server, and fail rather than skip without them. The server runs with `-noreset`, which keeps it from resetting, and refusing connections, whenever its last client leaves. A plain build needs none of that:

```sh
cmake -B build -G Ninja -DCMAKE_C_COMPILER=clang-20
cmake --build build
ctest --test-dir build -LE integration   # the test driver only, no GPU
```

The options a developer uses besides the user's: `MAUL_RHI_SANITIZE` (AddressSanitizer and UBSan), `MAUL_RHI_TSAN`, `MAUL_RHI_FUZZ` (the libFuzzer targets, Clang only), `MAUL_RHI_COVERAGE`, `MAUL_RHI_SEAM` (the check against Maul Window, which fetches it at configure time), `MAUL_RHI_CONFORMANCE_DRIVER` (a target defining an outside driver for the conformance suite), `MAUL_RHI_VULKAN_SPLIT_LANES` (the Vulkan driver's work submitted in a lane per pass class, for the `linux-lanes` cell) and `MAUL_RHI_D3D12_AGILITY` (the Agility SDK's `bin/x64` folder, copied into `D3D12/` beside the tests).

## Platform runs

- **Android.** Boot an emulator with SwiftShader (`emulator -avd <avd> -no-window -no-audio -gpu swiftshader_indirect`), then `cmake --preset android-emulator` and `ctest --preset android-emulator`. Tests run on the device `ANDROID_SERIAL` names through `tools/run_android.sh`, which pushes each executable over adb and passes the host's `MAUL_RHI_*` variables, which adb's shell does not carry. adb can lose its connection to the emulator while tests start side by side: the script tries each step that only moves files up to three times, and takes a test's status from a file of that run's own (`status.1` to `status.3`) the device writes when the run completes, running it again (up to three runs, and saying so) only when the device answers that the file is missing; a status the script cannot read fails the test. The conformance suite also runs as an application on the system's NativeActivity (`tools/build_android_app.sh`, `tools/run_android_app.sh`), presenting to its window. That runner tries each step before the start up to three times, reading each answer whole so that a lost read fails the run. It removes an install an earlier run left before installing, and then waits, a minute at most, for the system's broadcasts to go idle: Android's media provider handles a package's data clearing and removal in its own time, and orphans what the package owns then, so the runner never clears data with `pm clear`, and a removal is handled before the test makes anything. It removes a lost run's result line as it writes the environment and fails unless the device answers that it is absent, gives the test four minutes from its start, fails it when `system_server` restarted or its pid cannot be read after the test, and stops and removes the application without letting either change the verdict. Stop the emulator you started when the run ends.
- **iOS.** Boot a simulator, set `MWIN_IOS_DEVICE` to its UDID (or leave one booted), then use the `ios-simulator` presets; tests run through `xcrun simctl spawn`.
- **Windows.** Unpack the Agility SDK's NuGet package (`Microsoft.Direct3D.D3D12`, the version `tools/ci_agility.sh` pins) into `out/agility`, as `tools/ci_agility.sh` does with the download's digest checked; the `windows-d3d12` preset copies its DLLs beside the tests. CI builds with `windows-ninja-d3d12` and `windows-ninja-vulkan`, which take the Ninja and the `clang-cl` on the `PATH`.
- **The web.** `cmake --preset web-emscripten` (with `EMSDK` set) or `--preset web-wasi`, then `ctest` with `MRHI_NODE_MODULES` naming Puppeteer's modules.

## Benchmarks

`maul-rhi_bench` times single calls. `maul-rhi_bench_frame` times a game's frame, for comparing one release with the next: its header says what the frame holds and which frame of rawframe-engine it was counted from. It prints the CPU time of each step and the time on the GPU, with a frame right after the other and at 60 frames a second. The second is the one a game sees, and some calls cost far more there. A third run has tables that differ from one another by as little as the engine's do, so what a table takes over from the last shows there.

`maul-rhi_bench_overlap` tells whether a picture's vertices run beside the pixels before them, and whether a small copy before each pass keeps them from it: its header says how to read what it prints. It is run by hand, after a change to how a driver orders passes, and builds as the other one does.

`maul-rhi_bench_choose` tells what it is worth to let the card choose what is drawn: the same pictures of models in pieces, chosen by the processor or by a kernel, in one, two and six views. Its arguments are the views, the groups of draws a view has, and the models (`6 40 3200`). It checks that every way draws the same picture, and prints the processor's time in each step and the card's. On Metal a draw that is only possible costs about as much as one that is made, so there the kernel's ways are by far the slowest: on an Apple M5 Pro, with 800 models, six views and 40 groups, the processor needs 2.6 ms for a frame whose draws the kernel counts, and 0.25 ms for one it chooses itself. The models and the rule are made up after rawframe-engine's pieces, and no frame of a game was counted for them, so these times are not the engine's.

| Driver | How to build and run it |
|---|---|
| Direct3D 12, on Windows | `cmake -S . -B out/bench -T ClangCL -DMAUL_RHI_SEAM=OFF -DMAUL_RHI_BUILD_TESTS=OFF`, then `cmake --build out/bench --config Release --target maul-rhi_bench_frame` and `out/bench/Release/maul-rhi_bench_frame.exe` |
| Vulkan, on Windows | the same in a build folder of its own, with `-DMAUL_RHI_D3D12_DRIVER=OFF -DMAUL_RHI_VULKAN_DRIVER=ON` too |
| Metal, on a Mac | `cmake -S . -B out/bench -DCMAKE_BUILD_TYPE=Release -DMAUL_RHI_SEAM=OFF -DMAUL_RHI_BUILD_TESTS=OFF`, then `cmake --build out/bench --target maul-rhi_bench_frame` and `out/bench/maul-rhi_bench_frame` |

Run each version a few times in turns on an otherwise quiet machine, and compare the runs' spread before their medians. To time an older release, copy `bench/bench_frame.c`, `bench/Local.cmake` and `test/shaders/scene_container.h` into its tree.

## Generated files

| Files | Generator | Inputs | In CI |
|---|---|---|---|
| `include/maul-rhi/*.h`, `src/generated/{capabilities,defaults,diagnostic_texts,result_names}.c`, `src/generated/out_copies.h` | `python3 tools/gen_contract.py` | `contract/mrhi.json` | regenerated, and any difference fails |
| `test/shaders/*_container.h`, `samples/shaders/*_container.h` | `python3 tools/gen_test_shaders.py` | the GLSL and WGSL sources and JSON reflections beside them, the generator and writer scripts, and the contract's values the writer reads | committed and stamped; CI has no shader tools and checks the stamps |
| `src/generated/d3d12_expand.h`, `src/generated/d3d12_guard.h`, `src/generated/vulkan_guard.h` | `python3 tools/gen_kernels.py [dxc]` | `src/d3d12_expand.hlsl`, `src/d3d12_guard.hlsl`, `src/vulkan_guard.comp` and the generator | committed and stamped; CI has no DXC or glslang and checks the stamp |
| `tools/shader_words.py` | `python3 tools/gen_shader_words.py metal` on a Mac, `hlsl` on Linux | Metal's headers and compiler, and the pinned DXC and its library | committed; the containers' stamps hold it, and CI cannot make it. `tools/shader_names.py --self-test` fails when the pinned DXC or the cook's MSL versions are not those it was measured with. Make the Metal half again with each new macOS too, which brings a newer MSL that nothing pins |
| `tools/spirv_grammar.py` | `python3 tools/gen_spirv_grammar.py GRAMMAR` | `spirv.core.grammar.json` of the SPIRV-Headers in the pinned Vulkan SDK (in `Include/spirv-headers` on Windows) | committed; CI has no SDK. Make it again with each new pin of the SDK |
| the `// SPI digest:` line of `src/driver.h` | `python3 tools/check_spi_version.py --write` | the declarations the SPI headers reach, parsed by clang-20 | recomputed, and any difference fails; a digest that moved since the latest release needs a higher `MRHI_SPI_VERSION` ([contract.md](../internals/contract.md#versions)) |
| `maul-rhi.mjs` (in the build tree) | `tools/gen_web_glue.py`, run by the build | the `EM_JS` functions of the WebGPU driver | built every time |

The benchmarks' own containers come from `python3 bench/gen_bench_shaders.py`, which runs the same generator. A script that shapes no program's container stays out of `tools/*.py`, and so does a list only our own tests need where it can: a cook may take every script there as an input, as Rawframe Engine's does, and then any change to one has all its shaders cooked again.

`gen_test_shaders.py` needs `glslangValidator`, `spirv-link`, `spirv-val`, `spirv-cross` and `dxc` on the path, and runs `tools/mrhi_msl.py`, `tools/mrhi_dxil.py` and `tools/mrhi_container.py` for each container. `gen_kernels.py` needs `dxc`, `glslangValidator`, `spirv-link` and `spirv-val`, and refuses DXIL that DXC did not sign. Run a generator again whenever its inputs change, and commit what it writes.

Both generators make only with the pinned tools, compared exactly, and refuse others by name. `tools/shader_tools.py` holds the pins, and `tools/mrhi_dxil.py` and `tools/mrhi_msl.py`, which cooks outside the tree run too, refuse a `spirv-cross` or `dxc` other than its pin the same way (`test/test_shader_tools.py` proves both refusals with each tool's answer faked). Every pinned tool is the one of [Vulkan SDK](https://vulkan.lunarg.com/sdk/home) 1.4.341.1, on every host:

| Tool | Pinned identity |
|---|---|
| `glslangValidator` | glslang 16.2.0 |
| `spirv-link`, `spirv-opt`, `spirv-val` | SPIRV-Tools v2026.1 |
| `spirv-cross` | Git revision `vulkan-sdk-1.4.341.0` |
| `dxc`, `libdxcompiler` | libdxcompiler 1.9.0.5180, commit e3554182 |

An identity names the tool's source, never its build: `spirv-cross --revision` also names when it was built, which differs between the SDK's builds for each host and is not compared. The SDK's macOS build names its spirv-cross's commit as Git describes it from an earlier tag, `vulkan-sdk-1.4.335.0-28-ga0fba56c`; that is the commit of the tag `vulkan-sdk-1.4.341.0`, so it reads as the pin. The SDK's builds for Windows, macOS and Linux cook the same bytes: every committed container and kernel comes out byte for byte the same from each. The crossing scripts write the MSL and HLSL they pass on with LF line ends on every host, since `spirv-cross` on Windows ends its lines with CRLF.

`python3 tools/fetch_shader_tools.py DIR` fetches the SDK's download for the host from LunarG and checks it against the SHA-256 LunarG publishes, which `tools/shader_tools.py` keeps, before anything in it runs. On Linux it unpacks the tools into `DIR/bin` and DXC's library into `DIR/lib`; on macOS it runs the SDK's installer with its root in `DIR/sdk` and `copy_only=1`, which writes nothing outside `DIR` and needs no admin rights. Either way it then refuses any tool that is not its pin and prints the `PATH` to run them with. On Windows the SDK is an installer that sets up the system, so it only fetches and checks it; install it and put its `Bin` on `PATH`. `python3 tools/shader_tools.py` prints each installed tool's identity beside its pin and exits 1 when any differs.

Each generated header carries a stamp: `// inputs sha256:` over every input it was made from (each named by its path, CRLF read as LF; for a container, also every value the writer reads from `contract/mrhi.json`, so renumbering one stales the containers while rewording the contract does not), a `// tool` line per pinned tool, and `// bytes sha256:` over its array. `--check` on either generator needs no tools: it fails on a changed input, a moved pin or an edited header, on DXIL made without `-Gis` whose reflection does not free Direct3D 12's float math, on DXIL made with it whose reflection does, and on a container of exact float math whose MSL for an entry does not open with `#pragma clang fp contract(off)`, or one of free math whose MSL has it, naming the header. `--self-test` proves that check on a copy of the tree: it passes as committed and with CRLF line ends, and fails on each of the three, on DXIL whose flags are not those of its math and on MSL without the pragma; for the containers it also fails when two of the contract's sample type values are swapped and passes when only the contract's prose changes. With `--skip-inputs`, which turns off the input comparison, the self-test exits 1; either generator refuses `--skip-inputs` without `--self-test`, so it never weakens `--check`, and the self-test proves that refusal too. `tools/check.sh` and CI's `checks` job run all four. Moving a pin means regenerating every header with the new tool, in a pull request of its own that says why its bytes changed.

The library version in `base.h` is not generated: release-please moves it, and `gen_contract.py` keeps it.

## Vendored headers

`khronos/` and `directx/` hold the Khronos Vulkan and Video headers and the DirectX headers exactly as published, each with a README naming the source, the version and the files. An update replaces the files from a newer release and updates the README in the same pull request.

## Family files

Every file that also exists under `maul/files/` in the organization's `.github` repository, and the renamed ones its `maul/libraries.txt` names for this library, is synced from there. Take a new family revision with

```sh
python3 ../../.github/maul/family_sync.py --write maul-rhi
python3 ../../.github/maul/family_sync.py --check maul-rhi
```

in a pull request of its own.
