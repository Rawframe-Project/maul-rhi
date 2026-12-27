# Resources and frames

All GPU work reaches a device as a frame. A frame declares its resources and passes up front; the library culls what nothing needs, plans the barriers and places transient memory, the program records each pass, and the driver translates the frame at submission. There are no barriers, states, fences or semaphores in the API, so a hazard cannot be written.

## Contents

- [Resources](#resources)
- [A frame, step by step](#a-frame-step-by-step)
- [Moving bytes](#moving-bytes)
- [Draws beyond the basics](#draws-beyond-the-basics)
- [Queries](#queries)

## Resources

**Device objects** outlive frames: buffers (`mrhiCreateBuffer`), textures (`mrhiCreateTexture`) and their views (`mrhiCreateView`), samplers and query sets. A buffer takes any size up to the device's `bufferBytes`, 0 included, as WebGPU's does; its copies, clears, reads and binding ranges still keep to multiples of 4. A texture's usages are fixed when it is made, and its view formats may name only its own format and its sRGB or linear twin. Destroying an object that a submitted frame still uses is safe: the driver keeps it until that frame has finished. So is destroying a buffer or texture that the open frame has imported: its id ends at once, so a later import of it is refused as stale, but the frame still runs on it, where WebGPU would fail the submit of work that uses a destroyed object. A new buffer or texture reads as zeros: the first frame that imports it clears it whole, every mip, layer and aspect of a texture, in a pass of the library's own that takes nothing from the device's frame budgets, so the frame's first pass that uses it sees zeros; passes that do not use it may run beside the clear. A texture of one mip and layer whose first use is a target that clears it and keeps the result skips that clear, as the target writes all of it. A texture made `mrhi_textureTransient`, which must be one 2D layer of one mip without view formats, is never cleared, as its contents live only inside a render pass. So, as WebGPU requires, a pass that targets one clears it and discards it, its stencil too, and no pass resolves into one. The textures a frame declares follow the rule for transient resources below. That pass may appear in a frame's barriers and plans, and the program's passes never have its id.

**Transient resources** live for one frame: `mrhiDeclareBuffer` and `mrhiDeclareTexture` describe them, and the compile places them in the frame's memory, overlapping those whose uses do not overlap. A pass may read a transient only after an earlier pass of the frame wrote it, or `mrhiAddPass` refuses it with `mrhi_errorInvalid`. Only what a pass wrote is defined: after a write to part of a transient, the rest holds whatever its memory held, which differs by backend, so a pass writes all that a later pass reads. A device made with `fillTransients` fills what nobody wrote with values that show ([troubleshooting](troubleshooting.md#parts-of-a-transient-nobody-wrote)). A render target that is only written and then discarded stays on chip on tile GPUs, if it is one 2D layer of one mip without view formats, as WebGPU's transient attachments are.

Declare what one frame needs, and do not make and destroy a device object for it: the drivers keep the memory of transients for the frames after. New memory is dear to use the first time. On Metal, clearing the targets of a game's frame takes 4.5 ms of the GPU when they are made anew each frame, and 0.1 ms when their memory was used before.

A device object joins a frame through `mrhiImportBuffer` or `mrhiImportTexture`. An imported object carries its state from frame to frame, and is never aliased. A texture shared with another process joins a frame only in its side's turn ([shared textures](shared-textures.md)).

## A frame, step by step

```c
// Draws a triangle in a color its pipeline's root block takes into a
// 64x64 target the frame alone holds, and reads the target back: the
// pixels answer *pixelsOut once the frame *tokenOut has finished.
static bool DrawAndRead(mrhiDevice* device, mrhiGraphicsPipelineId pipeline, const float color[4],
                        mrhiRequestId* pixelsOut, mrhiRequestId* tokenOut)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    if (mrhiDevice_BeginFrame(device, &frame) != mrhi_success)
    {
        return false;
    }

    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 64;
    targetDef.height = 64;
    mrhiResourceId target = {0};
    bool built = mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success;

    mrhiPassDef drawDef = mrhiDefaultPassDef();
    drawDef.colorTargets[0] =
        (mrhiColorTarget){.resource = target, .load = mrhi_loadClear, .store = mrhi_storeKeep};
    drawDef.colorTargetCount = 1;
    mrhiPassId draw = {0};
    built = built && mrhiAddPass(device, &drawDef, &draw) == mrhi_success;

    const mrhiAccess read = {.resource = target,
                             .kind = mrhi_accessCopySource,
                             .range = {.mipCount = 1, .layerCount = 1}};
    mrhiPassDef readDef = mrhiDefaultPassDef();
    readDef.passClass = mrhi_passTransfer;
    readDef.accesses = &read;
    readDef.accessCount = 1;
    readDef.neverCull = true;
    mrhiPassId reading = {0};
    built = built && mrhiAddPass(device, &readDef, &reading) == mrhi_success &&
            mrhiDevice_CompileFrame(device) == mrhi_success;

    const mrhiTextureCopy source = {.resource = target};
    const mrhiExtent3d extent = {64, 64, 1};
    bool recorded =
        built && mrhiPass_Begin(device, draw) == mrhi_success &&
        mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success &&
        mrhiPass_SetRootBlock(device, draw, 0, color, 4 * sizeof(float)) == mrhi_success &&
        mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
        mrhiPass_End(device, draw) == mrhi_success &&
        mrhiPass_Begin(device, reading) == mrhi_success &&
        mrhiPass_ReadTexture(device, reading, &source, &extent, pixelsOut) == mrhi_success &&
        mrhiPass_End(device, reading) == mrhi_success;
    if (!recorded)
    {
        // Nothing of the frame runs.
        (void)mrhiDevice_DropFrame(device);
        return false;
    }
    return mrhiDevice_SubmitFrame(device, tokenOut) == mrhi_success;
}
```

**Declaring.** A device has one open frame at a time. Each pass has a class (`mrhi_passGraphics`, `mrhi_passAsyncCompute` or `mrhi_passTransfer`), its render and depth targets with their load and store operations, and every other access it makes (`mrhiAccess`: a resource, how it is used, which mips and layers). Within a pass a buffer is used in read-only ways or in one writable way, as WebGPU's usage scopes require, and a part of a texture in one way only: a texture that is both sampled and read as a storage texture is sampled in one pass and read as storage in another, or loaded from as a sampled texture for both. Only a read-only depth target may be sampled as well. This holds for the pass as a whole, all its dispatches together: one that writes a texture and one that samples it, or one that writes a buffer and one that takes its arguments or uniforms from it, belong in two passes. Dispatches that write and read the same thing as storage stay in one, which declares it `mrhi_accessStorageReadWrite`. A color target whose resource is null leaves its location without a target, as WebGPU's null color attachment does, but a pass with targets has at least one color or depth target. A depth target gives operations only for the aspects its format has, as WebGPU requires: on a format without stencil, its stencil operations stay keep and keep, the defaults, which stand for none given, and a read-only target keeps both aspects. A multisampled color target may resolve into a single-sampled texture of its format and size that is not 3D, if WebGPU resolves the format: every color format but the 32-bit floats and integers. Its color targets' bytes per sample, counted as WebGPU counts them (each format's render target bytes, from a multiple of its component alignment, in the targets' order), stay within the device's `colorBytesPerSample` limit, as a graphics pipeline's targets do. Null locations after the last target count for nothing, so such a pass draws with pipelines whose formats match location by location, whatever their count of trailing targets without a format. Passes of one class run in the order they are added.

**Where passes run.** A class says where a pass may run beside the graphics work, and the library and the driver decide.

A transfer pass runs beside it only where nothing else in the frame uses what it copies: a level's textures streamed for later pictures, or an upload that the next frame reads. A texture counts by its mips, layers and planes, so a mip streamed into a texture runs beside a frame that samples its other mips, as long as the frame's accesses name only those. One that shares a buffer, or a part of a texture, with a graphics pass runs as a graphics pass, and one that shares with async compute passes alone runs as one of those, on every driver. On a queue of its own it would wait for what used the resource before, and what uses it after would wait for it, so the two queues would take turns, at a frame's start with the whole frame before. A pass that copies for both this frame and later ones runs with this frame's, so upload what is for later in a pass of its own. The library's pass that zeroes new objects goes the same way.

On D3D12, async compute and transfer passes run on a compute and a copy queue of their own, ordered after the passes they depend on, except where those queues cannot take the pass: a transfer pass that touches a texture or clears a buffer runs on the compute queue, as does the library's pass that zeroes new objects, unless it clears a new render target or depth texture, which takes the graphics queue, and an async compute or transfer pass that samples a texture, or that uses one a graphics pass left as a target or sampled, runs on the graphics queue in the frame's order. So async compute overlaps graphics work when its textures are storage or copy textures. On Metal, async compute passes run on a command queue of their own, except a pass that touches a surface image, which runs on the graphics queue. Of the frames before, such a pass waits there only for the work that shares something with it, so one at a picture's start that uses nothing of the last picture's runs while that one still draws. Transfer passes run on Metal's graphics queue, which runs their copies beside the passes that do not touch what they copy, but for those that share what they copy with async compute passes alone, which run with them. On D3D12 and Vulkan a frame's first work on a queue besides the graphics one waits for the whole frame before. On Vulkan, async compute passes run on a queue of a compute family without graphics and transfer passes on a queue of a family that only transfers, or on the compute queue, where the adapter has such families; a pass that uses a depth or stencil texture, a surface image, an adopted texture or a shared texture, or a native pass, runs on the graphics queue, and a transfer pass that clears a texture runs on the compute queue. A device adopted from the program runs every pass on its one queue. WebGPU runs every pass on one queue in the frame's order.

**Async compute that a picture's first graphics work waits for** costs time on D3D12 and Vulkan, since there it begins only when the whole picture before has ended. On Metal it runs beside that picture if the two share nothing. In a bench, a pass at each picture's start wrote a buffer that the first drawing pass read, with an empty kernel of 0.26 ms on an RTX 5080 (driver 617.14) and of 0.94 ms on AMD's integrated GPU, both on Windows 11. What it added to pictures of 3.7 and 7.0 ms, in milliseconds:

| | In the graphics class | As async compute |
|---|---:|---:|
| RTX 5080, D3D12 | 0.29 | 0.53 |
| RTX 5080, Vulkan | 0.33 | 0.45 |
| AMD's integrated GPU, D3D12 and Vulkan | 0.94 | 1.12 |

So give such a pass the graphics class on those two. This is not about the class in general: a pass whose result is needed only later can run beside its own picture's graphics work there as well. Measure it with your own kernels.

A copy into a buffer that an earlier pass's shaders read waits for that pass wherever it runs, and what reads the copy waits with it: a buffer for each frame that may run keeps a copy in the middle of a picture from holding it up.

**Compiling.** `mrhiDevice_CompileFrame` culls passes whose results nothing reads, unless a pass sets `neverCull`; chooses each target's store, keeping it only when a later kept pass reads it or the texture is imported; plans the barriers per mip, layer and plane; and places the transients. `mrhiPass_IsKept`, `mrhiPass_GetPlan`, `mrhiResource_GetPlan` and `mrhiDevice_GetFrameBarriers` show the result, for tests and graph tools, and `mrhiDevice_GetFrameUsage` the memory the transients take.

**Recording.** Between `mrhiPass_Begin` and `mrhiPass_End`, the encoder calls record a kept pass: pipelines, bindings, the root block, dynamic state, draws, dispatches, copies, debug groups and queries. Passes may record on several threads at once, each pass on one. Every call is checked against WebGPU's rules and against the pass's declarations, on every driver: a binding, copy or draw that touches a resource the pass did not declare is refused. A kept pass that is never begun records nothing, but still loads and stores its targets.

**Written or only read.** An access declared `mrhi_accessStorageReadWrite` lets a pass bind a buffer or texture both to storage a shader writes and to storage it only reads. As in WebGPU, one dispatch does one of the two with a buffer, also where the ranges lie apart, and so does a whole pass with targets. No two bindings of one draw or dispatch overlap where one of them may be written. What breaks this is refused as `mrhi_errorInvalid`, with `mrhi_diagnosticBindingScope`. A shader that reads and writes one buffer binds it once, to a slot that may be written.

**Dispatches of one pass.** Each sees what those before it wrote, and those that share nothing written run at the same time. The library finds them by what they bind, so three habits make a pass of many dispatches faster:

- Bind the range of a buffer a dispatch uses, not all of it: two that write different ranges of one buffer overlap, and two that bind it whole do not. A texture counts whole.
- Record what is independent side by side. A dispatch that must wait waits for all before it, so for two chains A and B the order A1, B1, A2, B2 waits once, and A1, A2, B1, B2 twice.
- Bind storage through tables where the order matters for time. A shader that uses storage through a heap waits, and the dispatch after it does too.

**Submitting.** `mrhiDevice_SubmitFrame` returns a token that `mrhi_deviceFrameDone` answers in the device's queue. `mrhiRequest_WaitFrame` waits for it with a timeout where the platform allows blocking; on the web it never blocks. `mrhiDevice_WaitNotification` waits instead for the device's next record, whatever it answers: it takes in what the driver finished, then waits for the oldest running frame, and returns `mrhi_success` with the record left in the queue, `mrhi_timeout`, or `mrhi_empty` at once when nothing is owed. A readback is owed only once its frame is submitted: one recorded in the frame still open counts as nothing to wait for. A present time is owed from its frame's submission until the display reports it, which no wait covers ([surfaces.md](surfaces.md#present-times)). A pending pipeline needs no wait on a native driver, which makes it at its creation and answers at the next poll. `mrhiDevice_DropFrame` abandons an open frame: nothing of it runs.

**When a submission waits.** On Vulkan, Metal and the web `mrhiDevice_SubmitFrame` never waits for the GPU. On Direct3D 12 all frames in flight share the places that shaders find descriptors in. A frame that finds too few left waits in the call until frames before it have finished, which can cost a picture its time. With the default budgets that takes many different tables of samplers ([shaders.md](shaders.md)), or heaps that leave the frames little room. A frame that needs more places than there are for all is refused with `mrhi_errorCapacity` and `mrhi_diagnosticSubmitDescriptors`.

## Moving bytes

- **Uploads.** `mrhiPass_WriteBuffer` and `mrhiPass_WriteTexture` copy the program's bytes at the call into the frame's staging, which `frameUploadBytes` sizes for each frame in flight, and record a copy from it. The program's memory is free again when the call returns.
- **Readbacks.** `mrhiPass_ReadBuffer` and `mrhiPass_ReadTexture` copy into the device's readback ring (`readbackBytes`). Once the frame has finished, `mrhi_deviceReadbackReady` answers, and `mrhiRequest_TakeReadback` copies the bytes out, rows packed tightly. Take every readback: the ring frees in order from the oldest, so one left untaken holds the ring.
- **Clears.** `mrhiPass_ClearBuffer` zeros a range of a buffer, without staging, in a pass that declares it a copy destination: counters, indirect arguments and a culling pass's output start this way.
- **Copies.** `mrhiPass_CopyBuffer`, `mrhiPass_CopyBufferToTexture`, `mrhiPass_CopyTextureToBuffer` and `mrhiPass_CopyTexture` record in passes without targets, checked as WebGPU checks them. An empty copy, write or read records nothing; a read is still answered, with no bytes.

A full command arena, staging or ring refuses the call with `mrhi_errorCapacity` and marks its pass; the frame's submission is then refused too, so nothing is dropped silently. The device's diagnostics name the limit, and `mrhiDevice_GetFrameUsage` shows how much of each the frame took ([devices](devices.md#opening-a-device)). Raise the device limit and try again on the next frame.

## Draws beyond the basics

- **Indirect draws and dispatches** read their arguments from a buffer the pass declares with the indirect access. As in WebGPU, the arguments are read on the GPU and not checked: a draw with a nonzero first instance on a device without `indirectFirstInstance`, or a dispatch past the limit or too large for the flattened index its entry point reads, does nothing. On Direct3D 12 a small program of the library's checks those counts, and another writes the arguments of indirect draws whose vertex shader reads the vertex or instance number. Where a graphics card's driver refuses such a program, every frame that needs it is refused with `mrhi_errorCapacity` and `mrhi_diagnosticSubmitKernel`: run without those passes, or ask for a newer driver.
- **Many indirect draws** cost least as one multi-draw. Single ones come close where nothing is set between them and their records follow one another in the buffer. A root block, a table or a pipeline set between each two makes every one a call of its own, which costs most on Direct3D 12 with a vertex shader that reads the vertex's or instance's number: close to a microsecond of the processor each, measured on an integrated AMD card. What differs from draw to draw then belongs in a buffer, found by a number of the draw.
- **The cheap way to such a number** is a vertex buffer that holds 0, 1, 2 and so on, stepped by instance: a record's first instance picks from it, and the shader never asks for the instance's number. On Direct3D 12 the records are then read where they lie; for a shader that asks, the library writes them again and sets the numbers for each draw. For 4,096 records on an integrated AMD card the wait for the GPU was 0.2 ms that way and 0.7 ms with the number asked for. The same buffer stepped by vertex gives the vertex's number, base vertex included. A first instance other than zero needs `indirectFirstInstance` either way.
- **Counted multi-draw** (`multiDrawIndirectCount`): `mrhiPass_DrawIndirectCount` and `mrhiPass_DrawIndexedIndirectCount` make up to `maxCount` draws from packed records, the number drawn read on the GPU from a count a culling pass wrote. With a null count resource they draw all `maxCount` records, on every device and without the feature: one call for many draws where the count is not available, as on the web. A frame's `maxCount`s together stay within the device limit `frameIndirectDraws`.
- **Multiview** (`multiview`): a pass's `viewCount` renders it into that many consecutive layers of its targets, with pipelines made for as many views. Shader entries read the view index, so their containers carry no WGSL. The adapter limit `multiviewViews` bounds the views: four on Direct3D 12, often two on Metal.

## Queries

Query sets hold occlusion results, timestamps or pipeline statistics, at most 4096 queries each. A set of 0 queries is made, as WebGPU's is, though no pass writes or resolves a query of it.

- **Occlusion:** a render pass names its occlusion set; `mrhiPass_BeginOcclusionQuery` and `mrhiPass_EndOcclusionQuery` bracket draws, one query at a time. A nonzero result means some sample passed.
- **Timestamps** (`timestampQuery`): a pass names its timestamp set and the queries written at its start and end. Values are ticks; `mrhiDevice_GetTimestampPeriod` gives nanoseconds per tick. Timestamps are written at pass boundaries only, the one place WebGPU allows, by a pass of any class. A pass that declares a query resolve access runs after every timed pass before it, and a timed pass after every such pass before it, whatever their classes and queues, so a resolve reads the times of the passes before it in the frame's order and zero for the others. A pass's end is never before its start, but two passes' times are not ordered against each other, even when one follows the other: a later pass may start, by its time, before an earlier one ends.
- **Pipeline statistics** (`pipelineStatisticsQuery`, Vulkan and Direct3D 12): `mrhiPass_BeginStatisticsQuery` and `mrhiPass_EndStatisticsQuery` bracket work in one graphics-class pass; each resolves to eleven 64-bit counters.

Occlusion and statistics queries are written, and every query is resolved, in graphics-class passes; timestamps are written by a pass of any class. Each query is written at most once a frame. `mrhiPass_ResolveQueries`, in a graphics pass without targets, writes 64-bit values into a buffer the pass declares with the query resolve access, at an offset that is a multiple of 256; a query the frame did not write resolves to zero. Read the values back with `mrhiPass_ReadBuffer` in a later pass.
