# Adapters and devices

An adapter is a GPU a driver found; a device is a program's connection to one. This page covers finding adapters, what they offer, opening a device that asks for exactly what the program needs, and what happens when the GPU is lost.

## Finding adapters

`mrhiInstance_RequestAdapters` searches with a power preference, software rasterizers allowed when the request says so, and the instance's queue answers it with `mrhi_instanceAdaptersFound`. `mrhiInstance_GetAdapters` then lists the adapters best first and reports the total, which may exceed the room given. `mrhiAdapter_GetInfo` names an adapter and its driver. Its kind is always one the library lists, `mrhi_adapterUnknown` when the driver named another, and its name always well-formed UTF-8 within `MRHI_ADAPTER_NAME_BYTES`, ending before the driver's first byte that would break that.

**A program that opens one adapter should ask for one** (`maxAdapters`), with the features and limits it cannot do without (`features`, `limits`). It gets the best by its preference; an adapter that lacks something the request names leaves its place to the next. `mrhiAdapter_GetInfo` tells which one it got. That matters on Direct3D 12, where reading a graphics card means making a device on it, a tenth of a second and more for each, in the call that takes the search's answer. Only a search on Direct3D 12 opens an adapter, and passes over one that does not open. Where `mrhiCreateDevice` fails on the one you got, search for all and try the next. A search with a number opens no card it does not need, and holds what it opened, so that `mrhiCreateDevice` does not make it again. A search without a number opens every card and holds none; make it when the player opens a list of graphics cards.

On Direct3D 12 the best is what Windows says for the preference. Developers report that the graphics card a player chose for a program in Windows' graphics settings comes first there; Microsoft's documentation does not say so, and this library has not tried it. On Vulkan and Metal, which have no order by power, the kind of adapter decides for low and high power, and the default preference keeps the system's order. A browser gives one adapter for a search; the preference is a hint to it, which it may ignore.

What a search holds goes when the instance opens a device, searches again or ends. Until then, if such a card is lost, no other instance and no Direct3D code of your own in the process can open it again, and Direct3D's debug layer has to be turned on before. So a program that has searched and then opens nothing ends the instance.

A request may name a surface (`compatibleSurface`): only adapters that present to it are listed, and the search answers `mrhi_errorStale` if the surface ends first. An adapter found again by a later search keeps its id. A search answers `mrhi_errorCapacity` when the driver knows more adapters than the instance keeps (`limits.adapters`, 16 by default) and one of those left out may belong in the list; what it lists then may lack the best.

### When the graphics card is not there

A graphics card that lacks what every device of the library has is not in the list, and the best adapter may then be a software one, which runs a game at a picture or two a second. `mrhiInstance_GetLeftOutAdapters` tells of such cards after the search: each with its info, why it was left out (`mrhiLeftOutReason`), and the system's own answer where a call was refused. So a program that finds only a software adapter can say what is wrong. Pass over entries whose `info.kind` is `mrhi_adapterSoftware`: they are rasterizers, such as an old one beside the card, and not what the player calls a graphics card. For the others:

- **`mrhi_leftOutVersion`, `mrhi_leftOutShaderModel`, `mrhi_leftOutFeature`, `mrhi_leftOutFormat`, `mrhi_leftOutLimit`:** the card or its driver is too old. A newer driver often helps; name the card and `driverVersion` to the player.
- **On the web** `mrhi_leftOutFeature` is the browser's doing, which gave an adapter without WebGPU's core features: a newer browser may help, not a newer driver.
- **`mrhi_leftOutOpen`:** the system did not open the card. Write `nativeResult` into the log.

What the request itself excludes is not told of, such as an adapter without a feature it asks for. `driverVersion` is there for every adapter, listed or left out, and belongs into a program's log beside the name.

## Features, limits and formats

Every listed adapter meets a floor, which a program can rely on without asking: compute with storage buffers, storage textures and atomics, indirect draws and dispatches, instancing, 2D, 2D array, cube, cube array and 3D textures, independent blending, occlusion queries, and the limits `mrhiDefaultLimits` returns, which are WebGPU's defaults. An adapter below the floor is not listed.

Above the floor, each adapter reports:

- **Optional features** (`mrhiAdapter_GetFeatures`, `mrhiFeatures`): timestamps, pipeline statistics, the BC, ETC2 and ASTC compressed formats, filterable 32-bit floats, rendering to `rg11b10ufloat` (blended, or multisampled at 4 samples and resolved), dual-source blending, unclipped depth, 16-bit floats, subgroups and 64-bit integers in shaders, indirect draws with a first instance, counted multi-draw indirect, multiview, bindless heaps (`bindlessSampling`, `bindlessHeterogeneous`), present timing and textures shared with another process ([shared textures](shared-textures.md)).
- **Limits** (`mrhiAdapter_GetLimits`, `mrhiLimits`): texture sizes, binding counts per table and stage, buffer sizes and alignments, workgroup sizes, heap sizes, the root block's bytes, the views of a multiview pass and more. Alignments are powers of two and better lower; every other limit is better higher.
- **Format capabilities** (`mrhiAdapter_GetFormatCaps`): whether a format samples, filters, renders, blends and serves as storage, and at which sample counts.

A feature is granted only where the driver's API can do it and the adapter reports it. The [mappings](https://rawframe-project.github.io/maul-rhi/mappings.html) page of the documentation site shows, for every feature, limit and format, how each of Vulkan, Direct3D 12, Metal and WebGPU provides it, and which do not. Present timing is reported by Direct3D 12 and Vulkan only, and shared textures by Direct3D 12, Vulkan and Metal on macOS; on Metal, bindless heaps need a Metal 3 GPU with argument buffers at tier 2 on macOS 15 or iOS 18 and later.

## Opening a device

`mrhiCreateDevice` takes a def naming the adapter, the features and the limits the program asks for (the floor by default, `framesInFlight` among them), its own budgets (`budgets`, an `mrhiDeviceBudgets`), its allocator, and optionally a pipeline cache from an earlier run. It returns the device at once, opening; the instance's queue answers with `mrhi_instanceDeviceReady` when it is ready or failed (`mrhiDevice_GetState`).

A pipeline cache is state, not an asset: it is read only under the ABI version that wrote it (`MRHI_ABI_VERSION`). Before 1.0 that is the whole version, so every other release refuses the cache, a patch release included. From 1.0 on it is the major and minor version, so a patch release keeps the cache and a minor release refuses it. One of another ABI version or envelope version is refused with `mrhi_errorVersion`, and one from another driver or adapter with `mrhi_errorStale`; either way the device opens without it, and `mrhiDevice_GetPipelineCacheOutcome` reports why. Keep shader containers, not caches, across an upgrade, and write a new cache from the new version.

A device has exactly what it asked for, not what the adapter could give: asking for more than the adapter grants is `mrhi_errorUnsupported`, and a limit below the floor, or an alignment that is not a power of two, is invalid. A program that runs on one adapter therefore runs on any other that grants the same. `mrhiDevice_GetFeatures` and `mrhiDevice_GetLimits` read back what was granted.

### A device that does not open

`mrhiInstance_GetDeviceRefusal` tells how the last `mrhiCreateDevice` ended: which part of the device was refused (`mrhiRefusedPart`), how much of it was asked for, and what the system answered. Write all of it into the program's log, with the adapter's name and `driverVersion`: it is what finds the cause on a computer nobody can sit at.

- **`mrhi_refusedDescriptors`, `mrhi_refusedMemory`:** a try with smaller budgets may succeed.
- **`mrhi_refusedOpen`, `mrhi_refusedQueue`, `mrhi_refusedProgram`:** budgets do not help. Take the next adapter, or tell the player that the card needs a newer driver.
- **`mrhi_refusedHostMemory`:** the program's own allocator had no room.
- **`mrhi_refusedNone` with a failed `result`:** the driver refused what was asked for before it made anything, as heaps past what Direct3D 12 holds, or does not say. Ask for smaller budgets and limits.

### A driver that refuses indirect work

Indirect dispatches, and indirect draws whose vertex shader reads the vertex or instance number, need a small program of the library's on Direct3D 12, and a graphics card's driver may refuse it. Every frame that needs it is then refused with `mrhi_errorCapacity` and `mrhi_diagnosticSubmitKernel`. A program that builds on such work asks at its start, once the device is ready:

- `mrhiDevice_PrepareIndirect(device, true, true)` makes both programs and answers `mrhi_errorUnsupported` when the driver refuses one. Then take the next adapter, or tell the player that the card needs a newer driver.
- Ask for each alone to learn which is refused, if the program can do without one of them.

The first start on a computer may take a tenth of a second and more there. Without the call each program is made with the first pipeline that may need it.

### Past a device limit

A call given a value past one of the device's limits answers by what the adapter can do. When the adapter's limit (`mrhiAdapter_GetLimits`) holds the value, the call is `mrhi_errorCapacity`: a device asking for more would take it. When the adapter's limit does not hold it either, the call is `mrhi_errorUnsupported`. For an alignment, a value on the adapter's alignment but off the device's is capacity. This holds alike for:

- **Creations:** a buffer's or texture's size, a heap's entries, a shader's root block, bindings, workgroup or interface, a graphics pipeline's vertex buffers, attributes, strides, inter-stage variables, color bytes or views, and a surface's size.
- **Recording calls:** a table index, a vertex buffer slot, a binding's offset or size, a heap entry's offset, a pass's views, the root block, a viewport, a dispatch, and a draw's tables and vertex buffers together: as WebGPU counts them, the highest table and vertex buffer slot the pass has set, each plus one, within `tablesPlusVertexBuffers`, whether or not the pipeline reads them.

Neither counts as misuse. Each such refusal is recorded in the device's [diagnostics](troubleshooting.md) under the code that names the limit, `mrhi_diagnosticLimit` and the limit's name (`mrhi_diagnosticLimitTextureDimension2d`, `mrhi_diagnosticLimitWorkgroupSizeX`): the device's limit for capacity, the adapter's for unsupported. A call that checks several limits records each it passes, so a program learns which to raise.

A device's own budgets, `mrhiDeviceBudgets`, size everything it allocates when it is made: the buffers, textures, views, samplers, shaders, pipelines, query sets and heaps it holds at once, a frame's resources, passes, accesses and barriers, the bytes for recorded commands (`frameCommandBytes`), uploads (`frameUploadBytes`) and readbacks (`readbackBytes`), and the present times waiting to be taken (`presentTimings`). A call past one answers `mrhi_errorCapacity`. The limit `framesInFlight` bounds the frames submitted and not yet finished; past it, beginning a frame is refused for capacity rather than blocking.

To size a frame's budgets from what frames take, read `mrhiDevice_GetFrameUsage` after a frame compiles or is submitted. It holds what the frame begun last took of each frame budget, so the headroom is the difference. Each count is named for the `mrhiDeviceBudgets` member it is measured against, with `Count` added (`frameResourceCount` against `frameResources`); each measure of bytes keeps the budget's own name (`frameCommandBytes`). It also holds `frameMemoryBytes`, the memory its transients take once it compiled, which no budget bounds. The library's own pass, which zeroes new objects, is left out. After a refusal it holds what the frame took before it, until the next frame begins. With a `diagnostics` capacity, each refusal by a frame's budget also records a code naming the budget, such as `mrhi_diagnosticFramePasses` or `mrhi_diagnosticFrameUploadBytes`; it counts no misuse.

An instance refuses to be destroyed while devices made on it exist, counting the call as misuse. A device destroyed while it is still opening answers its request with `mrhi_errorStale`.

## The card's memory

Making a buffer or a texture is cheap where its memory is there already, and may take milliseconds where the system has to be asked for more. On Vulkan and Direct3D 12 the library therefore places buffers, and textures that are only sampled and copied, in blocks of up to 64 MiB. A program that streams should have those blocks made while it loads:

```c
// Has the memory for a level's meshes and textures made while it loads,
// and says how the card stands when it has less to give.
static bool LoadAhead(mrhiDevice* device)
{
    // 256 MiB for buffers and 512 MiB for textures.
    mrhiResult reserved = mrhiDevice_ReserveMemory(device, 256u << 20, 512u << 20);
    mrhiDeviceMemory memory;
    if (mrhiDevice_GetMemory(device, &memory) != mrhi_success)
    {
        return false;
    }
    if (reserved == mrhi_errorMemory)
    {
        // What could be made stays, so the rest is made as it is needed.
        printf("%llu MiB of %llu in use\n", (unsigned long long)(memory.usedBytes >> 20),
               (unsigned long long)(memory.budgetBytes >> 20));
    }
    return reserved == mrhi_success || reserved == mrhi_errorMemory;
}
```

- The bytes are what the blocks hold in all, with what is in use. Asking again for the same does nothing, asking for less gives empty blocks back, and memory can be moved from one kind to the other in one call. A program that looks before it reserves compares the bytes it wants with `bufferBlockBytes` and `textureBlockBytes`, and what is missing with `budgetBytes` less `usedBytes`, which holds the frames' blocks already.
- A buffer or texture over half a block, a render target, a storage texture, and a multisampled or shared texture has memory of its own. Make those while loading too.
- The system gives each process a budget, which on Windows and on most Vulkan drivers shrinks when other programs need the card, and on Metal is a fixed recommendation. Past it a process may be slowed down at times, so a reservation stops there. Making a resource does not, also after a reservation that fell short: whether to go over is the program's to decide.
- What frames declare lies in blocks of its own on Vulkan and Direct3D 12, which `frameBlockBytes` tells. No reservation makes or counts them: they come with the first frames, grow as frames do, and can hold a little over twice what a frame needs for each frame in flight.
- `mrhiDevice_GetMemory` costs a microsecond or a few, so a program can look once in a second and let go of what it needs least when the budget comes near. The library itself moves nothing out.
- Metal and WebGPU place each resource themselves. There a reservation succeeds and does nothing, and the blocks are 0. Metal tells a budget, but not on iOS before 16, and WebGPU tells none.

A resource's first use costs too: the first frame that uses it clears it on the card. Use large ones once before the player sees anything.

### What is never given back

A device destroys what it still holds when it ends, so a leak checker finds no texture or buffer a program forgot. `mrhiDevice_GetObjects` tells how many objects of each kind are alive, and the bytes of the buffers and textures:

```c
// Says what a level left behind: what the device holds more of than it did
// before the level was loaded.
static bool LeftBehind(mrhiDevice* device, const mrhiDeviceObjects* before)
{
    mrhiDeviceObjects now;
    if (mrhiDevice_GetObjects(device, &now) != mrhi_success ||
        (now.textures <= before->textures && now.buffers <= before->buffers))
    {
        return false;
    }
    printf("textures %u, %llu KiB; buffers %u, %llu KiB; before %u and %u\n", now.textures,
           (unsigned long long)(now.textureBytes >> 10), now.buffers,
           (unsigned long long)(now.bufferBytes >> 10), before->textures, before->buffers);
    return true;
}
```

- Ask before a level is loaded and again once it is left, and do it a few times over: what a program keeps on purpose, as a pool or a cache, stops growing after the first few.
- At the program's end, after it destroyed what it knows of, every count should be 0. A lost device answers too.
- A destroyed object leaves the counts at once. Its memory comes back later, once the frames in flight that may use it have ended, so look at `mrhiDevice_GetMemory` a few frames after.
- What frames declare is not in the counts, nor is what the library makes for itself. The views of a destroyed texture go with it. An adopted image or an opened shared texture counts as any other.
- The bytes come from the defs: a buffer's size, and a texture's texels with its mips, layers and samples. They are the same on every card, so a test can compare them. What the card holds is somewhat more, by its alignment and by what it keeps beside a texture, and `mrhiDevice_GetMemory` tells that for the whole process.
- It walks the device's tables, whose length `mrhiDeviceBudgets` sets. Ask at a level's change or once a second, not for every draw.

### When something is not made

Making an object, a pipeline or a frame can fail for reasons that ask different things of the program and of the player:

| Result | What happened | What helps |
|---|---|---|
| `mrhi_errorMemory` | The system, the card or its driver had no memory for it. | Let go of what is needed least and try again, use smaller textures, or tell the player to close other programs. |
| `mrhi_errorCapacity` | A budget or a limit the program gave the device is full, or its allocator gave nothing. | Open the device with a larger number. The player can do nothing. |
| `mrhi_errorPlatform` | The driver refused it for another reason, as a shader it cannot compile. | Log it and go on without. A newer graphics driver may take it. |
| `mrhi_errorDeviceLost` | The device is gone, and with it everything on it. | Open another ([device loss](#device-loss)). |

- **A pipeline can run out of memory too.** A graphics driver's compiler may take gigabytes of the computer's memory for one very large shader, and then a pipeline's answer is `mrhi_errorMemory` though the card has plenty free. A smaller shader is what helps.
- **A frame names what it found no memory for** with a diagnostic, `mrhi_diagnosticSubmitMemory` or `mrhi_diagnosticSubmitCommandLists`, and is dropped.
- **Not every system says why.** Metal tells nothing of a failed pipeline, and a browser calls it internal: both are `mrhi_errorPlatform`. In a browser a buffer or a texture that found no memory still seems to be made; the browser says so in its console only.

## Device loss

A GPU can hang, be reset or be removed, and a driver can fail. None of the four APIs recovers a device in place, so a loss is terminal. When a driver reports one:

1. The device's queue gives `mrhi_deviceLostNotice` once, then answers every frame, readback and pipeline still owed with `mrhi_errorDeviceLost`, in order.
2. `mrhiDevice_GetState` answers `mrhi_deviceLost`, and every call that needs the GPU (making objects, beginning a frame, acquiring an image) answers `mrhi_errorDeviceLost`. Submitting drops the open frame. Destroying objects and the device still works.
3. `mrhiDevice_GetLossReport` gives a fixed-size report: the reason (hung, reset, removed, a driver fault, or unknown), the last frame submitted and the last finished, room for the frame and pass the GPU was running, and the driver's message. Direct3D 12 names the reason from the device's removal reason and Metal names a hang from the failed command buffers' errors and leaves any other reason unknown; Vulkan and WebGPU report every reason as unknown. To find the one at fault, on Metal the call that finds the loss waits up to a quarter of a second, once, for the other work to end, even `mrhiDevice_WaitNotification` with a timeout of 0. No driver yet fills in the faulting frame and pass. A reason the driver gives outside that list reads as unknown. The message is always well-formed UTF-8 without NUL within `MRHI_LOSS_MESSAGE_BYTES`: the core ends it before the driver's first byte that would break that, a character the room cuts, a malformed sequence or a NUL. So a program can switch on the reason and print the message as given.

The program recovers by destroying the device and opening a new one, then making its objects again. Where the device does not open again on the same adapter, search again first: a card whose driver was updated meanwhile may come back as another adapter. `mrhiDevice_SimulateLoss` loses a ready device on any driver exactly as a driver's report would, so a program can test its recovery; `samples/device_loss.c` does.
