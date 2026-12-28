# Troubleshooting

How to learn why a call was refused, check a driver, see names in GPU debuggers, and test a program without a GPU.

## Why a call was refused

Every `mrhi_errorInvalid`, `mrhi_errorLimit` and `mrhi_errorBusy` counts one misuse on its instance or device (`mrhiInstance_GetMisuse`, `mrhiDevice_GetMisuse`), which a release build can watch cheaply: a count that grows means the program has a bug. Bad data, a damaged container or an entry, constants or pipeline state its reflection refuses, is `mrhi_errorFormat` and counts none, so data a program does not control cannot move the count.

To learn which check refused a call, give the instance's limits or the device's budgets a `diagnostics` capacity (0 by default, keeping none). Each refusal, `mrhi_errorInvalid`, `mrhi_errorLimit`, `mrhi_errorBusy` or `mrhi_errorFormat`, is then also a record in a bounded queue, as is each `mrhi_errorVersion` of `mrhiCreateShader`, whose text says which release's tools cook the container this one reads, each `mrhi_errorCapacity` of a frame call, and each refusal past one of the device's limits (`mrhiLimits`), capacity or unsupported, under a code naming the limit it reached or, for a submission its driver refused, the driver's budget that ran out, taken with `mrhiInstance_TakeDiagnostic` or `mrhiDevice_TakeDiagnostic`. A record holds an `mrhiDiagnosticCode`, which names the check, and `callsRefused`, the calls in a row that check refused: a refusal by the same check as the newest record adds one to it. A full queue keeps its first records and drops new ones; the misuse counts stay exact.

`mrhiGetDiagnosticText` gives each code's English sentence. A web build without the test driver gives the code's name instead, such as `"mrhi_diagnosticNullArgument"`, which keeps the library within its wasm budget; look the name up in `base.h`. Compare codes, not texts: texts may be reworded.

Results other than `mrhi_errorInvalid` and `mrhi_errorLimit` say what went wrong by themselves; [getting started](getting-started.md#the-rules-every-call-follows) lists them, and each function's documentation says when it returns each.

## The validation layer

The core already checks every call on every build, including every use of a resource against its pass's declared accesses. What the core cannot check is the driver below it. A build with `MAUL_RHI_VALIDATION=ON` adds a layer between the core and the driver that walks every submitted frame and checks every answer the driver gives: events only for requests made, adapters with distinct handles and names inside their buffers, objects made with valid handles, sensible memory alignments and sample counts, device tables that pass the handshake.

Breaches are counted, never printed: `mrhiInstance_GetDriverFaultCount` returns the count of an instance and its devices, always 0 without the layer, and each breach is also a record in the instance's diagnostic queue under a driver code. A driver built outside the library should run its conformance suite this way ([external drivers](external-drivers.md#admission)). The layer costs a wrapper per driver call and a walk per frame, so release builds leave it out.

Errors in shaders, such as reads out of bounds, are the native validators' to find: the Vulkan validation layers, the D3D12 debug layer with GPU-based validation, Metal's API and shader validation (`MTL_DEBUG_LAYER`, `MTL_SHADER_VALIDATION`), and the browser's WebGPU errors. Maul RHI's frames are meant to pass all of them, synchronization validation included; an error they report is a bug worth reporting.

## Parts of a transient nobody wrote

A part of a transient that no pass wrote holds whatever its memory held, often what the last frame wrote there, so reading one can look right for a long time. A device made with `mrhiDeviceDef.fillTransients` makes such a read show. In every frame, just before the first kept pass that uses a transient, it fills the whole of it, every mip, layer and byte:

| The transient | What it holds until a pass writes it |
|---|---|
| A floating point texture | NaN in every channel, which spreads into what is computed from it |
| A normalized texture | magenta: 1, 0, 1, 1 |
| An integer texture | every bit set: the greatest unsigned integer, or -1 |
| A compressed texture | every bit set |
| A depth texture | a depth of 0.8 and a stencil of 205 |
| A buffer | every bit set, so NaN where a float is read |
| A buffer a pass reads indirect arguments from | zeros |

A black, magenta or flickering place in the image then names a pass that reads what nobody wrote. Three kinds of transient are left alone, as nothing in them could be read unwritten: one whose first pass clears it whole and keeps that, a texture the plan calls `transient`, and one no kept pass uses.

- **Never time a frame with it.** It adds a pass before many of the program's, writes memory the program does not, and makes the device's tables larger. Without it, none of that happens. A normalized texture is also made as a render target, which its fill needs, so the driver may give it another size or alignment; apart from that, transients share memory as they do without the option.
- **A loop can run very long.** A shader that takes a loop's bound or a count from an unwritten part of a buffer reads the greatest integer, and may hang the GPU. Only buffers with indirect arguments are kept from that, by their zeros: where one of them reads as zeros, nobody may have written it.
- **On WebGPU** a multisampled floating point texture holds 65504 instead of NaN, which no clear takes there.

`mrhiResource_GetPlan` says what a compiled frame fills each resource with. A program that has names for its transients can list them once at its start:

```c
// Once, after the program's first frame compiled: what each of its
// transients holds until a pass writes it.
static void ListFills(mrhiDevice* device, const mrhiResourceId* transients,
                      const char* const* names, uint32_t count)
{
    static const char* const fills[] = {"nothing", "loud values", "zeros"};
    for (uint32_t i = 0; i < count; ++i)
    {
        mrhiResourcePlan plan;
        if (mrhiResource_GetPlan(device, transients[i], &plan) == mrhi_success)
        {
            printf("%s: %s\n", names[i], fills[plan.fill]);
        }
    }
}
```

## Names in GPU tools

Objects, passes, debug groups and markers carry labels: a def's `label`, a pass def's label, `mrhiPass_PushDebugGroup`, `mrhiPass_PopDebugGroup` and `mrhiPass_InsertDebugMarker`. They show in RenderDoc, PIX, Xcode and the browser's tools where the API takes them; on Vulkan they need `VK_EXT_debug_utils`, which the instance enables where the loader offers it.

A build with `MAUL_RHI_LABELS=OFF` still checks every label, so a call refused in one build is refused in every build, and then drops it: nothing is named, copied or recorded, and debug groups still have to balance. Every other result is the same.

## Device loss

See [devices](devices.md#device-loss) for what a lost device answers and how to recover. The loss report's reason, frames and message are small enough to keep or send with a crash report.

## Testing a program without a GPU

The test driver, built when `MAUL_RHI_TEST_DRIVER` is on (as it is when the library's tests are), lets a program's own tests run on any machine. Chain an `mrhiTestDriverDef` on the instance def with the adapters it should find, each described by an `mrhiTestAdapter`: its facts, features and limits, how a device opening on it ends, and optionally a flag that loses its devices when set. Its header, `maul-rhi/test.h`, is test-only and outside the 1.x promise: its structs may change in any release, a patch release too, so rebuild such tests with each release.

Every call is checked and every request answered exactly as on a GPU, but nothing runs: frames finish at once, and readbacks hold no rendered bytes. Each submitted frame is walked as a real driver would read it, and the walk stops the test at any record a driver could not translate. `mrhiTestAdapter.frameLog` points at an `mrhiTestFrameLog` that counts what the walk found (passes, barriers, transients, commands, upload bytes), so a test can check what its frames recorded. Those counts include the library's pass that zeroes new buffers and textures, with one clear per object, in the first frame that imports each, and the passes and clears of a device that fills transients.
