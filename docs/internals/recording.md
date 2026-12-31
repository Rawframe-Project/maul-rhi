# Recording

What happens between a frame's compile and its submission: how passes record on several threads into memory the device sized up front, what each command is checked against, and how uploads, readbacks and queries fit the same budget.

## Why record into an arena

Vulkan and D3D12 record command buffers on any thread; Metal makes encoders from one command buffer per queue; WebGPU encodes on one thread and checks every command against its pass. The library allocates nothing after a device is made, starts no threads and takes no callbacks. So commands are recorded into the library's own memory, bounded when the device is made, and each driver translates them at submission into its API's form. A side effect is that the WebGPU driver, which must make its JavaScript calls on one thread, sees the same parallel recording as the others.

## Claiming a pass

Passes record between `mrhiDevice_CompileFrame` and `mrhiDevice_SubmitFrame`. `mrhiPass_Begin` claims a kept pass with an atomic exchange, so a pass is begun once, by one thread; a culled pass, a pass of another frame and a pass already begun are refused, and submission is refused while any pass still records. Different passes record on different threads at once. A kept pass that is never begun records nothing but still loads and stores its targets.

## The arena

Each frame's commands live in the device's `frameCommandBytes` (at least 4 KiB), handed out in chunks of 127 records, each counted as 4 KiB of it, by one atomic counter. The compile takes the chunks of the library's clears of new buffers first, and the program's passes then share the `frameCommandBytes` it asked for ([frame-graph.md](frame-graph.md#new-buffers)). A command is a 32-byte record, and its payload (root block bytes, a viewport, a color, a label, a binding table) follows it in the same chunk. Each payload struct, such as a copy's side, sits at the start of its own record without reserved fields to fill it, and is copied in and out one record at a time; a binding fills its record exactly, so a table's bindings are copied as one array. Each pass links its own chunks, so passes on different threads share nothing but the counter: one atomic operation per 4 KiB.

A command that finds no chunk is refused with `mrhi_errorCapacity` and marks its pass, which records nothing more, and the frame's submission is then refused as capacity. A command is never dropped silently. Because a table and its command must fit one chunk, a table holds at most `MRHI_MAX_TABLE_BINDINGS` bindings. Debug group pushes and pops that are refused for capacity still count, so a pass that filled the arena can still end balanced.

## What each command is checked against

Every command is checked as WebGPU checks it, so that a frame that records on any driver records on the web:

- **The pass's kind.** A pass with targets draws, a graphics or async compute pass without them dispatches, and only a pass without targets copies. A native pass records nothing through the encoder.
- **Pipelines.** The pipeline set is live, of the pass's kind and ready; a graphics pipeline's color formats, depth format, sample count and view count equal the pass's targets, and it writes neither depth nor stencil into a read-only depth target. A pipeline whose shader reads a heap needs a pass with a heap.
- **State.** Viewports, scissors, blend constants and root block writes (4-byte aligned, within `rootBlockBytes`) are checked before they are recorded. The root block is not tracked across draws: each pass starts with it zeroed, which drivers ensure.
- **Draws and dispatches** need the pass's pipeline; every table its reflection has bindings in, set under a container of the same digest; every vertex buffer it reads, holding the vertices and instances drawn; for an indexed draw an index buffer holding the indices, of the strip index format for a strip pipeline, so that a strip without one takes no indexed draw, as in WebGPU; workgroup counts within the limit. Something not set is `mrhi_errorState`; something too small is invalid.
- **Indirect arguments** (16, 20 or 12 bytes at an offset that is a multiple of 4) lie in a buffer the pass declares with the indirect access. They are read on the GPU, so nothing checks their values: as in WebGPU, a draw with a nonzero first instance without `indirectFirstInstance`, or a dispatch past the limit, does nothing, and a driver whose API does not ensure that validates on the GPU.
- **Copies** follow WebGPU's rules: aligned offsets and sizes, layouts given where needed and fitting, regions in whole blocks within a mip's physical size, only the aspects WebGPU copies, depth and multisampled textures whole, copy-compatible formats. The pass declares a copy source access covering what is read and a copy destination access covering what is written, so no part is both.
- **Declared access.** Every resource a command touches needs an access its pass declared, of the kind the use needs. The declarations stay the only source of hazards, so a command can never introduce one the plan did not see.
- **Usage scopes** (`src/scope.c`). An access declared as read and written covers bindings that write and bindings that only read, so the declarations alone do not keep WebGPU's usage scopes. In one scope a buffer, whole, or a part of a texture is bound to be written or to be only read, never both. A dispatch is a scope of its own for what the pass declares as read and written, compared when it is recorded, once for each change of a table or the pipeline. A pass with targets is one scope as a whole, so there the table that brings the second kind is refused when it is set. In either, no two bindings of one draw or dispatch meet where one may write.

A vertex or index buffer set as the pass already has it, the same resource, range and format, records nothing once it is checked, so a program may set its buffers for each draw. Setting a pipeline changes neither.

An empty copy, write or read records nothing: WebGPU allows them, while Vulkan refuses a zero-size copy. A read is still answered, with no bytes.

## What a draw takes over from the last

Programs draw many times with much the same pipeline, tables and buffers, so what was found right once is not asked again until something it rests on changes. Each such answer lies in the pass, which one thread records, or in the recorder of one list, so none is shared between threads.

- **The core** keeps that the pipeline's tables are all set and agree (`tablesReady`), and takes a vertex or index buffer that the pass has set in the same place for declared. That the pipeline and the buffer still live is asked at every call.
- **The Direct3D 12 driver** keeps that the buffers set are in the states the pipeline needs, and that the list has the vertex buffers (`buffersReady`). Debug builds check at each draw that asking again would change nothing.

- **A table** is most often the one before it but for a few bindings. A binding that asks for what the pass's table of the same container has in its place, the same slot, resource and range or view, is recorded as it was once its resource is found to live (`IsThere`, `src/binding.c`). A sampler is checked each time, since another may have come back under its handle.

| Between two draws or dispatches | Why the answer is right |
|---|---|
| Another pipeline, or another table | Both answers end. |
| Another vertex or index buffer | The driver's answer ends. The core asks whether the pass declares it. |
| A pipeline, buffer, texture or sampler destroyed, also with another made in its place | Ids carry a generation, which is asked at every call. |
| The pass's end, another frame, another list or lane | Neither answer outlives its pass. |
| A copy, a clear or a query resolve | What it writes, the pass uses in no other way, so it is bound nowhere in the pass. What it reads is only read, and such states gather. |
| An indirect draw or dispatch, counted or not | No pass writes a buffer it reads arguments from, and the state gathers. |
| Arguments written again for the vertex information, and the guard of dispatch counts | Both run before the pass's first command, on the driver's own buffer. |
| One of several ranges or offsets | A range is part of a table, and comes with setting it. |
| A table set again after another container's | It is held only against a table of the same container, whose slots are the same. |
| A table that was refused | The pass keeps the one before it. |
| A place whose table was set without bindings, under another container, since | The digest is that container's, which has no slots there, so the records before are never read. |
| A transient texture whose memory another takes later | A record names the resource, not its memory. |
| One slot asked for twice in one table | Refused before the table before is looked at. |
| A table without bindings | No pipeline that reads it can be set with it: the pipeline's container has the bindings, and another pipeline ends the answer. |
| A command that finds the frame's memory full | The pass refuses everything after it. |
| A root block, a viewport, a label, a query | None touches a table or a buffer's state. |

## Which dispatches may overlap

For storage, each dispatch of a pass is a usage scope of its own, as in WebGPU: one sees all that those before it wrote. What the pass writes is storage throughout, so no dispatch samples it or takes arguments or uniforms from it ([conformance.md](conformance.md#the-webgpu-cts-as-reference-cases)). A GPU that finishes each before it starts the next loses much time where they have nothing to do with one another, so the core tells the driver which need not wait (`src/overlap.c`). A dispatch's record says 0 when it waits for all before it in its pass, as the first does, or 1 when it may overlap those since the last that said 0, its group.

- **The rule.** A dispatch waits when its tables bind a part of a resource that one of its group may write, or may write a part that one of its group binds. Buffers are compared by the ranges bound, and a texture counts whole. Indirect arguments never make one wait, since no pass writes a buffer it reads arguments from.
- **In doubt it waits.** A shader that uses storage through a heap waits, and so does the dispatch after it, since nobody knows what it reached. So does one whose comparison would go through more than 512 records of its group.
- **The cost.** Each resource a pass declares has the span of bytes its group reads and the one it writes, so most dispatches are compared with these alone. Only a buffer's part that meets a span is compared with the tables the group set, one by one, as the span may cover bytes between two ranges that nobody binds.

A driver may take every dispatch for one that waits. The programs say nothing and see only the time: `test/test_overlap.c` holds the rule, and the conformance case `hazards.dispatches` holds a driver to it with dispatches that each read what the last one wrote.

## Uploads and readbacks

- **Uploads** (`mrhiPass_WriteBuffer`, `mrhiPass_WriteTexture`) copy the program's bytes at the call into the frame's staging region, the device's `frameUploadBytes` for each frame in flight, and record a copy from it. The region is memory of the driver's that the GPU reads (`uploadRegion`, `src/driver.h`), so the processor copies once; the core writes there forward and never reads it, since reading write-combined memory is very slow. Every upload starts at a 512-byte boundary and a texture's rows at a 256-byte pitch, the strictest of the four APIs, so no driver repacks. Each running frame keeps its own region, chosen free when the frame begins, whatever order frames finish in. A full staging marks the pass as a full arena does.
- **Readbacks** (`mrhiPass_ReadBuffer`, `mrhiPass_ReadTexture`) copy into the device's readback ring, `readbackBytes` at the same alignments, and each takes one of `readbacks` records and a request. A readback wraps to the ring's start rather than split (the bytes an empty ring skips are free at once, so an empty ring always holds a readback of its whole size), and is refused for capacity when the ring, the records or the answer room for it and its frame run out. The frame's finish queues `mrhi_deviceReadbackReady` for each, after the driver filled the ring. `mrhiRequest_TakeReadback` copies the bytes out with rows packed tightly, and taking frees the ring in order from the oldest, so a readback left untaken holds the ring.
- Readbacks are taken and recorded under a lock, the one lock the encoders hold, since passes record in parallel and records must stay in order. A dropped frame or a failed submission gives back its records and ring bytes.

## Queries

Query sets are device objects with a type, occlusion, timestamp or pipeline statistics, and a count of 1 to 4096 (WebGPU's bound). The device budgets `querySets` (16) and `queries` (4096 across all sets) bound them; each query keeps an 8-byte mark in a table the device allocates once, and a set takes a contiguous run of it, first fit.

- **Where queries go.** Occlusion and statistics queries are written in graphics-class passes, and every resolve is, where declaration order is execution order. Timestamps are written by passes of every class. A resolve is recorded after the compile, so the compile cannot see which sets it reads: a pass that declares a query resolve access follows every class's timed passes before it, and a timed pass follows every such pass before it ([frame-graph.md](frame-graph.md#compiling)). A resolve then sees what earlier passes wrote, on any queue, without query sets becoming frame resources. On D3D12 a timed pass never runs on the copy queue ([d3d12.md](d3d12.md#queues)), so copy-queue timestamps, which D3D12 keeps in a heap type of their own, never arise.
- **Once a frame.** A query is written at most once in a frame, stricter than WebGPU's once a pass. A driver then resets each set once before the frame's first use, as Vulkan requires. The check is one atomic exchange of the query's mark with the frame's serial, exact while passes record in parallel.
- **Timestamps** are written at pass boundaries, the one form WebGPU allows. A pass that is not one WebGPU pass, such as copies beside dispatches, gets its times from empty compute passes that write them. A culled pass writes none. Each pass's end is no earlier than its start, but the frame promises no order between two passes' times, even when one follows the other: Vulkan writes a start at the top of the pipe without waiting for an earlier barrier, so a later pass may start, by its time, before an earlier one ends. The conformance case checks only each pass's own pair.
- **Pipeline statistics** bracket work in one graphics-class pass rendering one view. The set is named at the begin, not on the pass def, since neither Vulkan nor D3D12 needs it when the pass begins. They are refused in async compute passes, since Vulkan asks a graphics-capable pool of a query counting graphics stages, and in multiview passes, over whose views Vulkan would spread a query. Each resolves to eleven 64-bit counters in Vulkan's bit order and D3D12's struct order, which are the same; the geometry and tessellation counters are zero, since the library has neither stage.
- **Resolving** writes 64-bit values into a buffer the pass declares with the query resolve access, at a multiple of 256. A query the frame did not write resolves to zero, which each driver ensures from the stream, since Vulkan writes nothing for a query never written.

## Debug labels

Pass labels are copied into a table of `framePasses` labels when the pass is added, and debug groups and markers are commands. In a build with `MAUL_RHI_LABELS=OFF` every label is still checked, so a call refused in one build is refused in every build, and then dropped: defs reach the driver without labels, passes keep none, the frame allocates no label storage, and markers record nothing. Group balance is still counted, so an unbalanced pass is refused in both builds.
