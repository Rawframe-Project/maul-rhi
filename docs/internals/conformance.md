# Conformance

How the library proves that every driver does the same thing, and that the core refuses exactly what WebGPU refuses. The testing rules that apply to every change are in [AGENTS.md](../../AGENTS.md#testing); this page explains the two suites they lean on.

## The conformance suite

`test/test_conformance.c` is the specification of a driver. It runs the same named cases through the public API on the test driver and on every native adapter the build's driver finds, with shader containers made offline from `test/shaders/` and committed as bytes, so CI needs no shader tools. Its cases fall in ten categories: `api`, `capabilities`, `binding`, `hazards`, `transfers`, `swapchain`, `loss`, `threads`, `limits` and `validation`.

- `test_conformance --list` prints the cases, `--case <name>` runs one, and every run ends with each case's outcome.
- **It runs on every adapter of the machine,** a discrete card that someone else measures on among them, and prints each one's name. `MAUL_RHI_ADAPTER=<part of a name>` keeps it to the one adapter whose name holds that text, case and all. A run that finds none fails, and so does one that finds several, which prints their names and uses none. Two cards of one name cannot be told apart this way.
- `loss.simulated` loses a device with `mrhiDevice_SimulateLoss` and checks every answer owed. `threads.recording` records two passes at once on two threads; the web builds, which have no threads, interleave them on one.
- `swapchain.present` presents to a real window: an XCB window it makes itself where the XCB client library is installed, a Win32 window, a `CAMetalLayer` outside any window, the web runner's canvas, or Android's NativeActivity window.
- `hazards.frames` submits a frame while the last one keeps the device at work, and finds a wait left out between two queues by the sums it reads. That shows only on a device with more than one queue, such as WARP or a Metal GPU: lavapipe and the browser have one, which keeps the order by itself, so there the case checks the results alone.
- `validation.clean` requires the validation layer to have counted no fault, in builds that have it.
- The `MAUL_RHI_REQUIRE_*` variables turn what would be a skip into a failure: a driver with no adapter, a missing surface, heaps or pipeline statistics not granted, or the outside-driver path not built. CI sets them for what each runner has, so a runner that changes cannot quietly skip cases.

A case that every driver must pass is added here rather than to a per-module suite: per-module suites check the core's refusals on the test driver, the conformance suite checks that a driver does what the core promised.

On Linux CI the suite runs on lavapipe under the Khronos validation layer with synchronization validation, which checks the barriers the graph makes; any "Validation Error" in a test's output fails it. Lavapipe poisons new memory there (`LVP_POISON_MEMORY`), so reading memory nothing wrote fails reliably. D3D12 runs on WARP under the Agility SDK's debug layer with GPU-based validation, whose errors fail the suite; Metal under API and shader validation; WebGPU in headless Chrome, where any error the browser logs fails it.

## Mustpass lists

A driver built outside the tree is admitted on a run that passes every case of the current SPI version's list, `conformance/mustpass/spi-<N>.txt`. The `mustpass` test compares that list with the suite's `--list`, so a case added, renamed or dropped must be recorded there. Raising the SPI version renames the list; only the current version has one.

Without an outside driver, a Linux build hands the suite its own Vulkan driver through the outside-driver path (`test_conformance_external`), so that path is exercised in CI. `test/external/` builds a minimal driver against an install of the library alone.

## The WebGPU CTS as reference cases

The core refuses on every driver what breaks WebGPU's rules, and the WebGPU conformance test suite (CTS) states those rules as small tables of calls and outcomes, maintained with the specification. The CTS itself tests a WebGPU implementation, which the library only uses, so it is not run against the library. Instead `test/test_cts.c` translates the CTS validation cases that have Maul RHI counterparts into a table-driven test on the test driver: each case names its CTS test, the call it becomes and the outcome the CTS expects. The CTS revision is pinned in the file, whose header carries the CTS's BSD-3-Clause notice for the translated cases.

A case the library decides otherwise is listed in the test with its reason. Ten rules differ, each on purpose:

- A layout's `bytesPerRow` or `rowsPerImage` of 0 means absent, where WebGPU's 0 is a value; the WebGPU driver passes it as undefined.
- An index range is whole indices; WebGPU takes any bytes.
- A query is written at most once a frame, where WebGPU allows once a pass, so Vulkan never meets a query written twice between resets.
- A destroyed texture has no views: destroying it frees its id and destroys its views, so a view of that id is refused as stale, where WebGPU still views a destroyed texture.
- A buffer or texture destroyed after a frame imported it is still what that frame runs on, as the library keeps what a frame uses until the frame has finished; WebGPU fails the submit instead. One destroyed before the import is refused as stale, as WebGPU refuses it.
- A depth target always gives both aspects' operations, where WebGPU leaves out those of an aspect it does not write: keep and keep stand for none given. So an aspect WebGPU needs given is never left out, and a load or store given to an aspect the format lacks, or to a read-only one, reads as none.
- In a pass with targets, a part of a texture that one access declares as read and written is bound to be written or to be only read throughout, where WebGPU compares the mips and layers each binding names. A program that writes one mip and only reads another declares an access for each.
- A part of a texture is read in one way in a pass: sampled, or as a read-only storage texture. WebGPU lets a usage scope mix the reads, but here a part has one state in a pass, by which barriers are planned. A read-only depth target may be sampled beside.
- What a pass declares holds for all its dispatches. In WebGPU each dispatch is a usage scope of its own, so one may write a texture and the next in the same pass sample it, or take its arguments or uniforms from a buffer the first wrote. Here that takes two passes, since barriers are planned between passes and never inside one. Only storage may change between two dispatches of a pass from written to read.
- A depth target has one read-only flag for both aspects, where WebGPU has one for each, so no pass reads one aspect while writing the other.

One rule the core holds only as far as the cook tells it: that a filtering sampler reads only textures of the sample type `float`. The container names the pairs each entry reads ([shader-container-format.md](../user/shader-container-format.md#sampled-pairs)), and the core refuses a wrong one as it makes the shader, where WebGPU refuses the pipeline. A pair that a cook leaves out is not seen.

Cases the library cannot express are counted, not run: 1D textures and views, which the library does not have; a buffer mapped at creation or with a map usage, as the library maps no buffer; and depth and stencil formats the library does not have. A buffer takes any size, 0 included, as WebGPU's, so every copy case runs with the CTS's own data size. Both counts are pinned in the test, so a change in either is seen. Translating the copy cases found one real difference: WebGPU allows empty copies, which Vulkan refuses, so empty copies, writes and reads now record nothing.

## Samples and the guide

`samples/` holds small programs, each checking its own result, so CTest runs them as integration tests on the build's native driver and in headless Chrome on the web. `test/test_guide.c` builds and runs the C snippets of `docs/user/` exactly as written, and `tools/check_guide.py` fails when a snippet drifts from it.
