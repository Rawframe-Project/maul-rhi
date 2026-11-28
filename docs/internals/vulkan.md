# The Vulkan driver

How the Vulkan driver (`driver_vulkan.c`, `vulkan_*.c`) meets the SPI, and the places where Vulkan's rules or its implementations bite. It is the native driver of Linux, Android and the BSDs, and an option on Windows.

## Loader and adapters

The driver compiles against the Khronos headers kept as published in `khronos/` and opens the loader when an instance starts (`libvulkan.so.1`, then `libvulkan.so` for Android, `vulkan-1.dll`, `libvulkan.1.dylib`), reading every function through `vkGetInstanceProcAddr`. With no loader, or no device that qualifies, the instance simply has no adapters. A physical device is listed when it reports Vulkan 1.3, a queue family with graphics and compute, dynamic rendering, synchronization2, timeline semaphores, buffer device addresses and descriptor indexing, and the Vulkan 1.0 features the floor uses (`fullDrawIndexUint32`, `imageCubeArray`, `independentBlend`, `sampleRateShading`, `depthBiasClamp`, `fragmentStoresAndAtomics`, `samplerAnisotropy`, `shaderStorageImageExtendedFormats`). Adapters are keyed by the physical device, so one found again keeps its id.

`vulkan_recipe.c` composes the `VkDeviceCreateInfo` for a device def, the extensions and the feature chain included, and is the only place that does: devices the driver opens itself and devices described for an OpenXR runtime to make are built from the same recipe.

## Limits that were easy to map wrongly

Two limits once rejected the Android emulator and many mobile devices, and the reasons are worth keeping:

- `bindingsPerTable` bounds a slot's number in a table (WebGPU's `maxBindingsPerBindGroup`). Vulkan bounds no binding number, so the driver reports the contract's 1000, not `maxPerStageResources`, which bounds how many resources a stage binds.
- `tablesPlusVertexBuffers` is the most a pipeline reaches. Vulkan bounds descriptor sets and vertex buffers apart, never together, so the driver reports their sum, or the contract's 24 when the sum is less.
- The five per-stage limits (sampled textures, samplers, storage buffers, storage textures, uniform buffers) are what one pipeline may bind at once, and `maxPerStageResources` counts them all plus the color attachments. Their sum is fitted under that bound by bringing the limits above a common cap down to it, none below the contract's floor, whose sum fits Vulkan's least bound of 128. Devices with a large bound keep their limits.

## Memory

Buffers and textures are suballocated with TLSF from device-local blocks ([memory.md](memory.md#gpu-memory-per-driver)). The bookkeeping is sized from the device's budgets when the device is made, so the driver allocates nothing later either.

## Pipelines

A shader is a module over the container's SPIR-V. A pipeline's layout comes from the reflection: a descriptor set per binding table up to the last one used, each slot a binding, and the root block as one push constant range for the pipeline's stages. Graphics pipelines use dynamic rendering, with the viewport, scissor, blend constant and stencil reference dynamic. Pipelines are made at the call and answered at the next poll. The device keeps one pipeline cache, which takes a blob only when Vulkan's own cache header names the device and its cache UUID.

## Frames

Each frame in flight has a slot: its command buffers, its transients made at submission and bound where the core placed them in the slot's block, its mapped staging, the readback ranges it fills, and descriptor pools that reset when the slot is reused. A frame signals the device's timeline semaphore with its serial, so a poll reads one counter, copies finished frames' readbacks into the core's ring and reports them in order. A frame also waits on the timeline for the frame that used its slot before it. The host has already seen that frame finish before reusing the slot, so the wait costs nothing, but it puts the reuse in the queue's order, where synchronization validation can see it. A command buffer that fails to begin or end stops the recording: nothing more is recorded into or ended on the frame's buffers, nothing is submitted, and the submission reports the failure (`test_vulkan_frame` fails each begin in turn).

The core's resource states map to Vulkan stages, accesses and layouts for its barriers. A barrier marked aliasing waits for all commands' writes. A copy destination's barriers name the clear stage beside the copy stage, since `mrhiPass_ClearBuffer` is `vkCmdFillBuffer` and the core's clear of a new texture is a clear command too.

The core's clear of a new texture runs in the transfer destination layout: `vkCmdClearColorImage` over every mip and layer of a color format, `vkCmdClearDepthStencilImage` of a depth format, and for a compressed format, which no clear takes, copies from a host-visible buffer of zeros the device keeps, in bands of as many rows of blocks as it holds: 64 KiB, or a row of blocks of the widest texture the device takes where that is more. So every image but a transient one is made with `TRANSFER_DST`; an adopted image is never cleared.

### Queues and lanes

A device opens a queue of the graphics family, and beside it a queue of each of two more families where the adapter has them (`mrhiVulkanQueueFamilies`): a compute family, with compute and without graphics, and a transfer family, which only transfers (no video or other work), copies images texel by texel (`minImageTransferGranularity` of 1x1x1), and keeps the graphics family's timestamp bits. Only families without graphics are taken, as that is where GPUs put their asynchronous compute and copy engines; a family that fails a condition is left out rather than worked around per pass, so an AMD Radeon integrated GPU, whose transfer family copies in granules of 16x16x8, runs transfer passes on its compute queue. An adopted device has the one queue the program gave, and a device described for OpenXR asks for that one alone.

The frame is recorded in lanes, one per pass class: async compute passes run on the compute queue and transfer passes on the transfer queue, or on the compute queue where the adapter has no transfer family, and a class with no queue of its own shares the graphics lane. A pass runs on its class's lane unless that queue cannot take it, since the class is a hint:

- **The graphics lane** takes a native pass, whose command buffer is of the graphics family, and a pass that uses a depth or stencil texture, which a queue without graphics neither copies nor clears, a surface image or an adopted texture, which only the graphics family holds.
- **The compute lane** takes a transfer pass that clears a texture (`vkCmdClearColorImage`) or copies between a buffer and a texture at a buffer offset that is not a multiple of 4, which a transfer queue refuses.

A pass follows the passes its `waitFor` names on other lanes and, so that a class keeps its order when its passes run on two lanes, the pass of its class before it. A lane's passes go in the frame's order into batches: a new batch where a pass follows a pass on another lane, and the batch ends after a pass another lane follows. Each batch is a submission to its lane's queue that waits on the other lanes' timeline semaphores for the batches its first pass follows, and signals its own lane's. The batches go to the queues in the order they open, each run of batches on one queue in one `vkQueueSubmit2`, so each wait names a value already submitted. A submission refused after others were taken refuses the frame once the queues that took the others are idle, as those wait only for earlier batches. The frame's first batch, on the graphics lane, resets its query sets, and every lane's first batch waits for it; a lane's first batch also begins with a barrier after the lane's own earlier work, which that wait already orders through the graphics lane, but by a chain synchronization validation does not follow back to the lane's commands. A last batch on the graphics lane waits for every lane and records the frame's end barriers. A frame whose passes all run on the graphics lane is one batch, recorded as with one queue.

Each frame slot has a command pool on each family the lanes use. Buffers, textures, transients and the device's own buffers are made `VK_SHARING_MODE_CONCURRENT` over those families, so no ownership transfer splits a barrier; an exclusive image with transfers waits for a measurement that it pays. Surface images and adopted textures stay exclusive to the graphics family, which is why a pass that uses one runs there.

A queue without graphics runs only some stages, so a barrier on such a lane keeps the stages and accesses its queue has (`Fit` in `vulkan_record.c`): what the other stages did ran on another queue, which the batch's semaphore wait at all commands already orders and makes visible. A first scope left with no stage waits for all commands instead, so that its layout transition still chains with that wait. Timestamps on a lane read the device's timestamp period like the graphics queue's; a pass's start and end are written on the one queue, and the contract orders no two passes' times against each other, so the queues' clocks are never compared and `VK_KHR_calibrated_timestamps` is not needed.

The test-only option `MAUL_RHI_VULKAN_SPLIT_LANES` gives every class its lane even where the adapter has one family, all on the graphics queue, so that CI's lavapipe runs the batching.

What checks the lanes, each for its own part:

- The core's assertions check the `waitFor` edges themselves against every use in the frame ([frame-graph.md](frame-graph.md)).
- An assertion before each submission, in Debug and sanitizer builds, works the edges between lanes out again from the frame view and the passes' lanes and finds each in the submissions themselves: the batch holding a pass waits on the followed lane's semaphore for at least the value that the batch holding the followed pass, submitted before it, signals. A wait dropped in the recording or in the submission traps there.
- The `linux-lanes` cell runs every suite in the split build with those assertions on, under synchronization validation, which checks every barrier in the queue's order and the timeline semaphores' use.
- `test_vulkan_frame` checks that each class's batches reach its family's queue and the frame's first and last the graphics queue, or with one family that the frame is one submission, and fails each submission in turn.
- `hazards.pass_classes` reads back wrong values when a pass lands in a batch submitted before one it follows.

No CI runner has an adapter with a second family, so the lanes on queues of their own are checked on a developer's machine: every suite under synchronization validation on an adapter that has them ([#64](https://github.com/Rawframe-Project/maul-rhi/issues/64)).

## Passes

A pass renders between `vkCmdBeginRendering` and `vkCmdEndRendering` over views of its targets, a resolve averaging samples. Its viewport covers the targets with a negative height, so that +Y points up in normalized device coordinates as on every driver, with the targets' origin at their top-left corner. Every draw state starts at its default. A table's bindings are written into a descriptor set taken from the slot's pools, and each recorded binding carries its slot's kind, so the driver knows the descriptor type without the reflection. The root block is pushed as constants to the pipeline's stages: whole, from the pass's zeroed copy, with each pipeline, and each write after it as far as the pipeline reads.

Counted multi-draw is `vkCmdDrawIndirectCount` (with `drawIndirectCount` and `multiDrawIndirect`); multiview is the rendering view mask. Vulkan leaves an indirect dispatch past `maxComputeWorkGroupCount` undefined, so each indirect dispatch copies its counts into the slot's guard buffer, where a one-thread kernel of the library's (`src/vulkan_guard.comp`, compiled into `src/generated/vulkan_guard.h`) zeroes them when one passes `workgroupsPerDimension`, or when they make more than 2<sup>32</sup> - 1 workgroups, or invocations, for a pipeline whose entry reads WGSL's `workgroup_index`, or `global_invocation_index` (the pipeline keeps which, and its workgroup's invocations, from the entry's reflection), as WebGPU's `dispatchWorkgroupsIndirect` does nothing then; the dispatch reads the copy. The kernel reaches the copy by its buffer device address, which the floor's `bufferDeviceAddress` gives, so an indirect buffer is made a copy source too. Its pipeline and push constants replace the pass's, which the recording binds again before the dispatch, with the set of each table the pass's pipeline reads: a set bound for an earlier pipeline of the pass may not fit the empty layout this one has for a table it lacks.

## Queries

A query set is a query pool. Each set a frame names is reset once before its first pass, in every recording: a frame that failed to record is not submitted, so the next one, under the same serial, resets it again; a pass's timestamps are written before and after it, and occlusion queries bracket draws. As it records, the driver marks the queries the frame writes, and a resolve copies those with their results awaited and fills the others with zero, since Vulkan writes nothing for a query never written. After copying pipeline statistics it fills each query's geometry and tessellation counters with zero too: the contract gives them as 0, since no pipeline runs those stages, but a driver may count one anyway (an AMD Radeon integrated GPU counts a geometry invocation per draw).

Each dispatch of a pass is a usage scope of its own, as in WebGPU, so a dispatch after another in the same pass, direct or indirect, follows a memory dependency from compute shader writes to compute shader reads and writes. Without it a GPU may overlap the two dispatches; lavapipe, which runs them in order, never shows it.

## Heaps

`bindlessSampling` is granted with descriptor indexing over sampled images and samplers (runtime arrays, partially bound and update-after-bind bindings updatable while pending, non-uniform indexing) and five bound sets; `bindlessHeterogeneous` adds the storage types' equivalents, storage images without a format, and `VK_EXT_mutable_descriptor_type`. The heap sizes are the update-after-bind limits less what four full tables and the color targets may take, since per-stage limits count every set.

A device has one set layout at set 4: binding 0 holds `heapSize` sampled images, or mutable descriptors that may also be storage images and buffers, and binding 1 `samplerHeapSize` samplers. Only a set's last binding may vary in count, so every heap takes the device's counts. Each heap is a set from its own pool. Pipelines from containers that read heaps have the layout at set 4, and the pass's heap is bound again after each pipeline, since other table layouts disturb it. A sealed texture is in `SHADER_READ_ONLY_OPTIMAL` with every shader stage's sampled reads.

## Surfaces

The platform headers of the same Khronos tag are kept beside `vulkan_core.h` and compiled on their platform only (XCB and Wayland on Linux and the BSDs, Win32, Android, Metal). The driver declares the three XCB types the XCB header names, so no window library is needed to build. The instance enables `VK_KHR_surface`, the platform surface extensions and `VK_EXT_swapchain_colorspace` its loader offers; a source without its extension, and a canvas, are unsupported.

An adapter presents to a surface when it offers `VK_KHR_swapchain` and its queue family presents there. Its colors are the surface's format and color space pairs the contract's rows map, an sRGB format standing for its unorm twin, at most `MRHI_SURFACE_COLORS` in the surface's order. The first 8-bit sRGB pair in Rec. 709 the surface lists, a floor of every presenting surface, keeps a slot however many pairs `VK_EXT_swapchain_colorspace` lists before it. The driver reads the first 256 pairs a surface lists (`MRHI_VULKAN_SURFACE_FORMATS`), far past what drivers list: Vulkan returns a list from its start only, and the driver allocates nothing after it is made, so a pair past those is not seen. A configuration makes a swapchain of at least three images, with `VK_KHR_swapchain_mutable_format` for twin views; a retired swapchain is destroyed once the queue is idle. Each swapchain has a semaphore per image, signalled by the frame for its present, and one acquire semaphore more than its images, each reused once the frame that waited on it finishes. A frame waits on its images' acquires, which its first transitions wait for, and presents after its submission. A present's result is reported at the next acquire, and a window with no area is occluded.

## Labels

The instance enables `VK_EXT_debug_utils` where the loader offers it, which costs nothing unless a tool listens. Objects are named from their defs' labels, each labelled pass is a labelled region around its barriers and work, and debug groups and markers become command labels. Labels are copied with a terminating NUL, as Vulkan reads them.

## Interop

Adopted instances, devices and images, the native pass and the feature chain merge are described from the program's side in [native interop](../user/native-interop.md). Inside the driver: an adopted instance's functions all come through the adopted `vkGetInstanceProcAddr`, surfaces and labels are used only where the adopted extensions name them, swapchains are enabled on a device only where the instance has surfaces (as `VK_KHR_swapchain` requires `VK_KHR_surface`), and an adopted swapchain image costs a frame that renders to it and then reads it one more barrier, back to the target layout, at its end. A native pass ends the driver's command buffer with every barrier into the pass ordered against all commands and memory access, submits the program's buffer, and begins the next one with a barrier that orders everything after it behind the program's writes.
