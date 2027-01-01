# Checks

What to run before pushing, what each tier covers, and what the test presets expect of the machine.

## The tiers

`tools/check.sh` has four tiers; each includes the one before it.

| Tier | Runs | Budget |
|---|---|---|
| `quick` | The source, module, length, documentation, snippet and test hygiene rules; the contract's generated files; the organization's documentation check; clang-format on the changed files. It builds nothing. | under a minute |
| `changed` | Also clang-tidy in Release and in Debug on the changed sources of the set `pr` checks; the `linux-clang-20-asan` preset's tests without the `integration` label. A change to documentation alone builds nothing. | under 2 minutes |
| `pr` | Every rule; clang-format on every file; clang-tidy in Release and in Debug on the sources it can see on Linux (`src/*.c` but the web and D3D12 ones); the `linux-clang-20-asan` and `linux-gcc-14` presets, integration tests included, on lavapipe under Xvfb; the seam check on X11; 10 seconds of fuzzing per target. | under 10 minutes |
| `full` | Also ThreadSanitizer, the shared library, labels compiled out, the Vulkan driver's lanes split (`linux-lanes`), the seam check on Wayland under weston's headless compositor, and 60 seconds of fuzzing per target. | under 20 minutes |

The pre-push hook (`tools/hooks/pre-push`) runs `quick`. Before a push, also build what changed and run the tests it reaches; CI builds and tests every push on every platform, and nothing merges until it is green. Run `pr` and `full` through the workspace's heavy-job wrapper (on Windows, in the workspace's WSL distribution through its `tools/linux.sh`):

```sh
"$RAWFRAME_ROOT/tools/heavy.sh" tools/check.sh full
```

Every preset the script configures is followed by `check_test_hygiene.py --ctest`, which fails a test without a label and a build that registers none; the tree scan rejects a sleep, the wall clock, a retry or a skip in the tests unless it is marked `// hygiene: <reason>`. The macOS, Windows, Android, iOS and web cells run in CI only. The organization's documentation check runs when the `.github` repository is checked out beside the workspace (`ORG_DEFAULTS` overrides where).

## Continuous integration

`.github/workflows/ci.yml` runs on every pull request, on `main` and every night. Its one required check, `required`, passes when every other job passed or was skipped.

| Job | What it runs |
|---|---|
| `changes` | Whether anything beyond documentation changed, or, on a release pull request, beyond its notes and version lines; the builds skip when not. |
| `docs`, `zizmor` | The organization's documentation check, from the `docs-check` action at the pinned commit (with `khronos/` and `directx/` left out), and the workflow audit. |
| `checks` | In the CI image: clang-format on every file, the rules below, the test hygiene check and every test's label, the contract's files and, on a pull request, its version against the base, the documentation site, and clang-tidy on the native sources and, against `wasm32-wasi`, the web sources. |
| `build` | One cell per preset through the organization's `cpp.yml`, with a setup script run before configuring: the Linux presets in the CI image with Xvfb, or weston for `linux-seam-wayland` (`tools/ci_display.sh`); `web-wasi` in the image with Puppeteer's headless Chrome (`tools/ci_browser.sh`); `macos-clang` on macOS 15 and `macos-clang-debug` on macOS 26 after the Metal texture usage check (`tools/ci_metal.sh`), the macOS 15 cell first compiling every committed container's MSL with Xcode's `metal` (`tools/check_msl.py`, naming each refused entry with Metal's errors and their lines, since the container tools check the MSL's text only); `windows-ninja-d3d12` with the Agility SDK, its download checked by digest (`tools/ci_agility.sh`), and `windows-ninja-vulkan`. The Windows cells build through Ninja, since Visual Studio's generator does not call ccache; at night `windows-generator`, `reused-memory`, `windows-d3d12-canary`, `windows-display-restart` and `quarantine-d3d12` build with that generator, as users do. `linux-lanes` builds the Vulkan driver with a lane per pass class (`MAUL_RHI_VULKAN_SPLIT_LANES`, [vulkan.md](../internals/vulkan.md#queues-and-lanes)). On a pull request `linux-clang-20-asan` runs each test up to three times, so a flaky one fails before it merges. |
| `msvc-headers` | The public headers alone under MSVC's `cl`, as C17 and C++17 with `/W4 /WX`. |
| `android-libraries`, `windows-x86` | The library where `size_t` is 32 bits, beside the web, so a change that breaks a 32-bit build fails on its own pull request: the `android-x86` and `android-armv7` presets, the library alone through the NDK for 32-bit x86 and armeabi-v7a with warnings as errors, on the runner, with `android-arm64` beside them nightly and by hand; and `tools/check_windows32.sh` in the CI image with MinGW-w64's i686 headers, Clang's syntax check of the core's and the D3D12 driver's sources for 32-bit Windows, which no runner here links, with the family's warnings as errors. Locally, `tools/check_windows32.sh` needs `mingw-w64-i686-dev`. |
| `linux-arm64` | On GitHub's ARM runner with GCC 14: the library with warnings as errors, and the tests of the container digests and the containers, which fail if the program does not find the processor's SHA-256 instructions there. |
| `ios-build` | The library and its tests with the `ios-simulator` preset, booting nothing, so a call of Metal that iOS 15 lacks fails on its own pull request. |
| `web-emscripten` | The `web-emscripten` preset on the runner with the emsdk action and a pinned Emscripten, and the library's size at `-Oz` against `tools/wasm_size.py`'s budget. |
| `fuzz` | Each fuzz target for 30 seconds on a pull request and 5 minutes on `main`, from its seeds and the latest corpus `fuzz-nightly` saved, restored read-only, so a change that breaks a harness's promise fails on its own pull request, through `tools/fuzz_target.sh`: a finding fails the job with the target, the kind and count of its findings and the sanitizer report, never the input, its file name or the seed. Those and the target's log are uploaded only sealed with age to the maintainers' key (`tools/fuzz_recipient.txt`), as the `fuzz-sealed` artifact, kept 7 days; nothing readable is uploaded. A target that cannot run, `fuzz_vulkan_cache` without a Vulkan adapter, exits 77 before any input. Here and in `fuzz-nightly`, which run in the CI image with lavapipe and set `MAUL_RHI_FUZZ_REQUIRE_ADAPTER=1`, that fails the job, since the image broke. `tools/check.sh` on a machine without Vulkan skips the target with a line instead. |
| `fuzz-targets`, `fuzz-nightly` | Nightly and by hand only: each fuzz target for 10 minutes in a job of its own, from its seeds and the corpus of the nights before. The corpus lives in an Actions cache per target, keyed by the target and the run, so every run restores the target's latest corpus, whatever build saved it; after the run the fuzzer's merge minimizes it with the seeds, which stay its floor, and saves it for the next night, unless the run found something or ran on a branch other than `main`. The run's summary gives the seeds' coverage beside the corpus's. Each target runs through `tools/fuzz_target.sh` as in `fuzz`; no run uploads a corpus, and a finding and its log are uploaded only sealed to the maintainers' key, as `fuzz-sealed-<target>`. |
| `windows-d3d12-canary` | Nightly and by hand only: `test/d3d12_uav_check.c` a hundred times as `d3d12_uav_check 20 8` under GPU-based validation on the pinned Agility SDK, which fails when an SDK brings back the false state errors of 1.619 ([#7](https://github.com/Rawframe-Project/maul-rhi/issues/7), [debugging.md](debugging.md#direct3d-12)). Never retried. |
| `windows-display-restart` | Nightly and by hand only: `test/d3d12_restart_check.c` on Direct3D 12, which keeps an instance and its devices open while `tools/ci_restart_display.ps1` restarts the machine's display device, as an update of a driver does on a player's PC. The instance must find as many adapters as before and draw on each; a device open meanwhile goes on or is lost. Do not run the script on a PC in use: its screens go dark for a moment, and programs on it can lose their devices. |
| `windows-generator` | Nightly and by hand only: the Vulkan driver on Windows built with Visual Studio's generator, the way the README gives, and its tests (the preset `windows-vulkan`). |
| `reused-memory` | Nightly and by hand only: every test on Vulkan, Metal and Direct3D 12 in a build with `MAUL_RHI_REUSE_MEMORY=ON` (the presets `linux-reused-memory`, `macos-reused-memory` and `windows-reused-memory`), where the C library's freed blocks go out again holding what they held (`test/reused_memory.h`). Code that trusts memory it never wrote can pass on new memory, whose bytes are zeros or a pattern no check takes for real, and fails here. |
| `android-emulator`, `ios-simulator` | Nightly and by hand only: the presets of those names in the Android emulator and the iOS simulator, which take minutes to boot. |
| `prune-caches` | On `main` only, the last job: the organization's `cache-prune.yml` deletes each cache entry a newer save on `main` replaced. Those are the `build` and `reused-memory` cells' ccache and Mesa entries, keyed by the commit, and `fuzz-nightly`'s corpora, keyed by the run. So the cache keeps one entry per cell, CPU and target, and the 10 GB limit never evicts a corpus. Skipped on a pull request. |

One check is off on pull requests. On macOS 26 shader validation's texture usage check is known to misfire: on macOS 26.6.2 (25G83, runner image 20261021), on the Apple Paravirtual device, it reports a mismatch on every texture a shader reads and zeroes the read, so `tools/ci_metal.sh` turns that check off for `macos-clang-debug` (`MTL_SHADER_VALIDATION_TEXTURE_USAGE=0`). The rest of Metal's validation stays on, `macos-clang` on macOS 15 keeps the check, `test_metal_native` checks on both images that every texture the library makes has the usage flags its accesses need, and the cell takes the check back by itself once `test/metal_usage_check.m` prints `ok` there ([#9](https://github.com/Rawframe-Project/maul-rhi/issues/9)).

A red `windows-d3d12-canary` run means the pinned Agility SDK reports the false errors of [#7](https://github.com/Rawframe-Project/maul-rhi/issues/7) again, usually message 1358, "Incompatible texture barrier layout": move the pin back, or turn the state tracking off on pull requests, and reopen #7.

A failed cell uploads its ctest logs for a week. The other workflows: `codeql.yml` (CodeQL, built with GCC 14), `pages.yml` (the documentation site), `pr-title.yml` (conventional titles with the scopes of [AGENTS.md](../../AGENTS.md#pull-requests)), `pr-gate.yml`, `release.yml` ([release.md](release.md)) and `scorecard.yml`.

## The rules

| Check | Tool |
|---|---|
| Formatting | `clang-format` 22.1.5, `.clang-format` |
| Naming, complexity | `clang-tidy-20`, `.clang-tidy` |
| SPDX lines, comments, banned calls, file-scope state, file names | `tools/check_source.py` |
| The module graph | `tools/check_modules.py`, `tools/modules.txt` |
| File and function lengths | `tools/check_lengths.py`, `tools/length-exceptions.txt` |
| Public documentation blocks and thread safety statements | `tools/check_docs.py` |
| Documentation snippets run by `test/test_guide.c` | `tools/check_guide.py` |
| Every internal function returning `bool` carries `MRHI_NODISCARD`; a deliberate drop is spelled `(void)` | `tools/check_nodiscard.py`, with its self-test |
| Headers and generated sources match the contract | `tools/gen_contract.py --check` |
| Allowed Markdown files, em dash, record numbers, links | the organization's `docs_check.py` |

Each tool's header comment and message state its rule and why.

## What the test presets expect

The Linux presets run Vulkan on lavapipe and set, through their test presets:

| Variable | Effect |
|---|---|
| `MAUL_RHI_REQUIRE_VULKAN` | A test that finds no Vulkan adapter fails instead of skipping. |
| `MAUL_RHI_REQUIRE_SURFACE` | The surface cases and window samples fail without a window system; run under `xvfb-run -a -s "-screen 0 1280x1024x24 -noreset"`. Without `-noreset`, Xvfb resets each time its last client leaves and refuses the clients that connect meanwhile. With `DISPLAY` set, a test whose connection the server refuses fails with xcb's error; only an unset `DISPLAY` is a skip. |
| `MAUL_RHI_REQUIRE_BINDLESS`, `MAUL_RHI_REQUIRE_STATISTICS`, `MAUL_RHI_REQUIRE_TIMESTAMPS` | The heap, pipeline statistics and timestamp cases fail when the adapter does not grant them. The D3D12 preset sets the last two as well. Elsewhere, a conformance case or part left out for a feature the adapter lacks prints `case <name>: skipped without <feature>` and counts in the report, so a skip never reads as a pass. |
| `MAUL_RHI_REQUIRE_EXTERNAL` | `test_conformance_external` must exist and pass. |
| `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`, `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true` | The validation layer with synchronization validation; any "Validation Error" in a test's output fails it. The layers of the Linux checks and of a newer Vulkan SDK judge some rules differently: 1.3.275 refuses a transition that waits at no stage after a semaphore's wait, 1.4.341 lets it pass. So a change to the Vulkan driver's synchronization passes both, lavapipe under the older layer and a GPU under the SDK's. |
| `LVP_POISON_MEMORY=true` | Lavapipe fills new memory with nonzero bytes, so a read of memory nothing wrote fails reliably. |

The other presets set their platform's counterparts: `MAUL_RHI_REQUIRE_METAL` with `MTL_DEBUG_LAYER` and `MTL_SHADER_VALIDATION`, `MAUL_RHI_REQUIRE_D3D12` with `MAUL_RHI_D3D12_DEBUG` for the debug layer and GPU-based validation, `MAUL_RHI_REQUIRE_WEBGPU` for headless Chrome. The D3D12 and Metal presets also set `MAUL_RHI_REQUIRE_SHARING`, under which the shared viewport sample fails on an adapter without `sharedTextures`; without it, the sample passes after printing that the adapter shares nothing, as on lavapipe. A test that finds no adapter and is not required exits 77 and counts as skipped, and so do `d3d12_barriers` and `d3d12_transients` without the debug layer, as they may see none of a list's calls then; CI fails any cell with a skipped test, so a preset excludes by name the tests its runner cannot run, with the reason in its description. `ctest --preset windows-d3d12` turns the layer on; for one suite alone, set `MAUL_RHI_D3D12_DEBUG=1` ([debugging.md](debugging.md#direct3d-12)).

## Labels

Every suite `test/test_<name>.c` carries the label `<name>`. Tests that drive a real GPU, window or browser also carry `integration`: the conformance suite and its external and worker forms, the samples (`sample`), the guide, the seam check, the native interop suites and the outside-driver build. `ctest -L <label>` runs one suite, `-LE integration` everything that needs no GPU. In Linux shared builds, `exports` (`tools/check_exports.py`) checks that the library exports every function the public headers declare and nothing else, no data included.
