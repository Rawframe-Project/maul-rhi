# Maul RHI

A C library that puts one GPU API over Vulkan, Direct3D 12, Metal and WebGPU, with all work sent through a frame graph that plans barriers and transient memory. [overview.md](docs/internals/overview.md) explains how the parts fit, and [maul-conventions.md](docs/internals/maul-conventions.md) has the Maul family's rules. Tests, documentation and pull requests follow the [repository standard](https://github.com/Rawframe-Project/.github/blob/main/docs/repository-standard.md).

It never compromises on:

1. **WebGPU's rules everywhere.** The core refuses on every driver what WebGPU would refuse; a driver never meets an unchecked call.
2. **No hazard can be written.** The API has no barriers, states or fences: passes declare every access.
3. **No threads, no callbacks.** What finishes later is a request, answered once in its owner's queue.
4. **Memory up front.** Recording and submitting never allocate.
5. **Hostile input.** Containers, caches and arguments are refused with a status in every build.

## Commands

```sh
tools/check.sh quick            # what the pre-push hook runs; builds nothing
tools/check.sh changed          # adds tidy, the asan preset, and the Metal suites on a Mac when the Metal driver changed
tools/check.sh pr               # the Linux part of the pull request check; full goes further
cmake --preset linux-clang-20-asan && cmake --build --preset linux-clang-20-asan
xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" ctest --preset linux-clang-20-asan -L draw   # one suite
./out/linux-clang-20-asan/test_conformance --case binding.draws  # one conformance case; --list lists them
python3 tools/gen_contract.py   # after editing contract/mrhi.json
```

CI is the full check: before a push, run the tests the change reaches, not a whole tier. The Linux tests need lavapipe, the Vulkan validation layer and an X server.

## What to know before a change

- **The contract.** `contract/mrhi.json` is the source of the public API, its headers and most of `src/generated/`. Edit it and regenerate ([contract.md](docs/internals/contract.md)).
- **The driver interface.** A change to the types, macros or inline functions the installed SPI headers declare, or to what a driver must do or may assume even without a header edit, raises `MRHI_SPI_VERSION` and renames `conformance/mustpass/spi-<N>.txt`. Any change a driver sees needs `tools/check_spi_version.py --write`; two pull requests that both do conflict on the digest line, so merge main and write it again.
- **Drivers never call the core.** They answer when the core polls, and read a frame only through the view in `src/driver.h`.
- **The shader container's version** rises with any change to its bytes, in `src/container_table.c`, `tools/mrhi_container.py` and [shader-container-format.md](docs/user/shader-container-format.md) together.
- **Shader bytes are committed** because CI has no glslang, SPIRV-Cross or DXC. Regenerate them only with the pinned tools ([development.md](docs/operations/development.md#generated-files)). `khronos/` and `directx/` are replaced whole, never patched.
- **`MAUL_RHI_SEAM=ON`** fetches Maul Window from GitHub at configure time; nothing else touches the network.
- **Shared family files.** A file that also exists under `maul/files/` in the organization's `.github` repository, or that `maul/libraries.txt` there names for this library, is synced from it. Change it there first.

## Testing

- Behavior is tested on the test driver (`maul-rhi/test.h`): what a caller sees and what a driver is handed, never the core's bookkeeping.
- What every driver must do is a case in `test/test_conformance.c`, added to the current mustpass list. A rule taken from WebGPU is a case in `test/test_cts.c`.
- A Metal change is proven on a real Mac before a release ([release.md](docs/operations/release.md)).

## Pull requests

Scopes: `contract`, `instance`, `device`, `resources`, `graph`, `encoder`, `binding`, `shader`, `pipeline`, `query`, `surface`, `diagnostics`, `spi`, `vulkan`, `d3d12`, `metal`, `webgpu`, `conformance`, `samples`, `bench`, `tools`, `build`, `family`.

A change to the contract, the container format or the SPI says who sees it: programs, shader cooks, or drivers built outside the tree.
