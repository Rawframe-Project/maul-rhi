// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The D3D12 driver's transients, seen from D3D12's side: the suite
// wraps the device's CreatePlacedResource and CreateHeap, the queues'
// ExecuteCommandLists and the direct lists' ResourceBarrier and
// DiscardResource, patching the runtime's tables in this process, and puts them back at the end.
// A frame like one before it places nothing new, whether its transients
// share memory or not, while one of another size does; a frame that
// comes back after a few others finds its transients, and one that
// stayed away too long, by a clock the suite stands in for, does not; a
// frame that grew makes what grew alone, in a further heap, and one that
// stays small gives the memory back; and a texture that ends in two states
// is made anew. A kept
// texture whose memory another used since has an aliasing barrier
// before it, and one alone in its memory has none. So has a buffer,
// whose first pass then leaves the copy queue for that frame. Each
// frame's contents are read back, whatever its memory held before. A
// transfer pass that writes a texture stays on the compute queue in
// every frame, though the frame before left the texture to the pixel
// shader. A pass's barriers go out in one call, its new targets' among
// them, each of which is then discarded, unless the pass clears all of
// it. Under the debug layer, whose errors fail the suite. Skipped without
// it, as the lists' calls may not be seen then; and where there is no
// D3D12 adapter, unless
// MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "host_clock.h"
#include "test_harness.h"
#include "transient_blocks.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/resources.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

// The frames the driver has slots for, each with transients of
// its own, and more frames than a slot keeps an unused one through.
#define SLOTS 3
#define LONG  30

// The blocks made so far.
#define BLOCKS s_heaps

// The host's clock, which the suite stands in for, so that it can tell a
// driver that a long time went by.
static uint64_t s_nowNs = 1000000000;

uint64_t mrhiHostNs(void)
{
    return s_nowNs;
}

typedef HRESULT(STDMETHODCALLTYPE* PlaceFn)(ID3D12Device*, ID3D12Heap*, UINT64,
                                            const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES,
                                            const D3D12_CLEAR_VALUE*, REFIID, void**);
typedef HRESULT(STDMETHODCALLTYPE* HeapFn)(ID3D12Device*, const D3D12_HEAP_DESC*, REFIID, void**);
typedef void(STDMETHODCALLTYPE* ExecuteFn)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

typedef void(STDMETHODCALLTYPE* BarrierFn)(ID3D12GraphicsCommandList*, UINT,
                                           const D3D12_RESOURCE_BARRIER*);
typedef void(STDMETHODCALLTYPE* DiscardFn)(ID3D12GraphicsCommandList*, ID3D12Resource*,
                                           const D3D12_DISCARD_REGION*);

static ID3D12DeviceVtbl* s_deviceTable;
static ID3D12CommandQueueVtbl* s_queueTable;
static ID3D12GraphicsCommandListVtbl* s_listTable;
static PlaceFn s_place;
static HeapFn s_heap;
static ExecuteFn s_execute;
static BarrierFn s_barrier;
static DiscardFn s_discard;
// The resources placed, the aliasing barriers recorded, and the lists the
// compute queue ran.
static uint32_t s_placed;
// The heaps made, and how many of the next the device has no memory for.
static uint32_t s_heaps;
static uint32_t s_refusedBlocks;
static uint32_t s_aliased;
// Whether the device places nothing more, as when memory runs out.
static bool s_refusing;
// The calls that recorded barriers, and the targets discarded.
static uint32_t s_barrierCalls;
static uint32_t s_discarded;
static uint32_t s_computeRuns;

static HRESULT STDMETHODCALLTYPE Place(ID3D12Device* device, ID3D12Heap* heap, UINT64 offset,
                                       const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state,
                                       const D3D12_CLEAR_VALUE* clear, REFIID riid, void** out)
{
    if (s_refusing)
    {
        return E_OUTOFMEMORY;
    }
    ++s_placed;
    return s_place(device, heap, offset, desc, state, clear, riid, out);
}

static HRESULT STDMETHODCALLTYPE Heap(ID3D12Device* device, const D3D12_HEAP_DESC* desc,
                                      REFIID riid, void** out)
{
    if (s_refusedBlocks > 0)
    {
        --s_refusedBlocks;
        return E_OUTOFMEMORY;
    }
    ++s_heaps;
    return s_heap(device, desc, riid, out);
}

static void STDMETHODCALLTYPE Execute(ID3D12CommandQueue* queue, UINT count,
                                      ID3D12CommandList* const* lists)
{
    D3D12_COMMAND_QUEUE_DESC desc;
    (void)ID3D12CommandQueue_GetDesc(queue, &desc);
    s_computeRuns += desc.Type == D3D12_COMMAND_LIST_TYPE_COMPUTE ? count : 0;
    s_execute(queue, count, lists);
}

static void STDMETHODCALLTYPE Barrier(ID3D12GraphicsCommandList* list, UINT count,
                                      const D3D12_RESOURCE_BARRIER* barriers)
{
    ++s_barrierCalls;
    for (UINT i = 0; i < count; ++i)
    {
        s_aliased += barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING ? 1 : 0;
    }
    s_barrier(list, count, barriers);
}

static void STDMETHODCALLTYPE Discard(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                                      const D3D12_DISCARD_REGION* region)
{
    ++s_discarded;
    s_discard(list, resource, region);
}

// Writes a table's entry, which lies in the runtime's read-only data.
static void Patch(void* entry, const void* value, size_t size)
{
    DWORD old = 0;
    if (VirtualProtect(entry, size, PAGE_READWRITE, &old))
    {
        memcpy(entry, value, size);
        (void)VirtualProtect(entry, size, old, &old);
    }
}

// The table of the device's direct lists, from one made for it.
static ID3D12GraphicsCommandListVtbl* ListTable(ID3D12Device* device)
{
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12GraphicsCommandListVtbl* table = nullptr;
    if (SUCCEEDED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      &IID_ID3D12CommandAllocator,
                                                      (void**)&allocator)))
    {
        if (SUCCEEDED(ID3D12Device_CreateCommandList(
                device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr,
                &IID_ID3D12GraphicsCommandList, (void**)&list)))
        {
            table = (ID3D12GraphicsCommandListVtbl*)list->lpVtbl;
            (void)ID3D12GraphicsCommandList_Close(list);
            (void)ID3D12GraphicsCommandList_Release(list);
        }
        (void)ID3D12CommandAllocator_Release(allocator);
    }
    return table;
}

static void Hook(mrhiDevice* device)
{
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success, "the native objects");
    ID3D12GraphicsCommandListVtbl* lists = native != nullptr ? ListTable(native) : nullptr;
    CHECK(lists != nullptr, "a list's table");
    if (lists == nullptr || queue == nullptr)
    {
        return;
    }
    s_listTable = lists;
    s_barrier = lists->ResourceBarrier;
    const BarrierFn barrier = Barrier;
    Patch(&s_listTable->ResourceBarrier, &barrier, sizeof(barrier));
    s_discard = lists->DiscardResource;
    const DiscardFn discard = Discard;
    Patch(&s_listTable->DiscardResource, &discard, sizeof(discard));
    s_deviceTable = (ID3D12DeviceVtbl*)((ID3D12Device*)native)->lpVtbl;
    s_queueTable = (ID3D12CommandQueueVtbl*)((ID3D12CommandQueue*)queue)->lpVtbl;
    s_place = s_deviceTable->CreatePlacedResource;
    s_execute = s_queueTable->ExecuteCommandLists;
    s_heap = s_deviceTable->CreateHeap;
    const HeapFn heap = Heap;
    Patch(&s_deviceTable->CreateHeap, &heap, sizeof(heap));
    const PlaceFn place = Place;
    const ExecuteFn execute = Execute;
    Patch(&s_deviceTable->CreatePlacedResource, &place, sizeof(place));
    Patch(&s_queueTable->ExecuteCommandLists, &execute, sizeof(execute));
}

static void Unhook(void)
{
    if (s_deviceTable != nullptr)
    {
        Patch(&s_deviceTable->CreatePlacedResource, &s_place, sizeof(s_place));
        Patch(&s_deviceTable->CreateHeap, &s_heap, sizeof(s_heap));
        Patch(&s_queueTable->ExecuteCommandLists, &s_execute, sizeof(s_execute));
        Patch(&s_listTable->ResourceBarrier, &s_barrier, sizeof(s_barrier));
        Patch(&s_listTable->DiscardResource, &s_discard, sizeof(s_discard));
        s_deviceTable = nullptr;
    }
}

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

// What a frame declares: how many targets of which size, whether the
// first is still read after the others are drawn, so that none may share
// its memory, the mips each has, of which only the first is drawn, and
// the last one's size when it is another.
typedef struct Shape
{
    uint32_t targets;
    uint32_t size;
    bool apart;
    uint32_t mips;
    uint32_t lastSize;
} Shape;

#define TARGETS 3
// The most a frame of a shape has.
#define MOST_TARGETS 6

static mrhiPassId AddedPass(mrhiDevice* device, mrhiPassClass passClass, const mrhiAccess* accesses,
                            uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

static mrhiResourceId DeclaredTarget(mrhiDevice* device, const Shape* shape, uint32_t index)
{
    bool other = shape->lastSize != 0 && index + 1 == shape->targets;
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = other ? shape->lastSize : shape->size;
    def.height = def.width;
    def.mipLevels = shape->mips;
    mrhiResourceId target = {0};
    CHECK(mrhiDeclareTexture(device, &def, &target) == mrhi_success, "a declared target");
    return target;
}

// Waits for a frame and takes its records.
static void Finish(mrhiDevice* device, mrhiRequestId token)
{
    CHECK(mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "the frame finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
}

// Runs a frame of a shape: each target cleared to a color of its own and
// this frame's, then read back at once, or, apart, after every clear.
// Checks the colors, and gives the resources D3D12 placed for it.
static uint32_t Run(mrhiDevice* device, const Shape* shape)
{
    static uint32_t frames;
    ++frames;
    s_placed = 0;
    s_aliased = 0;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    mrhiResourceId targets[MOST_TARGETS] = {{0}};
    mrhiPassId clears[MOST_TARGETS] = {{0}};
    mrhiPassId reads[MOST_TARGETS] = {{0}};
    for (uint32_t i = 0; i < shape->targets; ++i)
    {
        targets[i] = DeclaredTarget(device, shape, i);
    }
    for (uint32_t step = 0; step < 2 * shape->targets; ++step)
    {
        uint32_t i = shape->apart ? step % shape->targets : step / 2;
        if (shape->apart ? step >= shape->targets : step % 2 == 1)
        {
            mrhiAccess read = Whole(targets[i], mrhi_accessCopySource);
            read.range = (mrhiTextureRange){.mipCount = 1, .layerCount = 1};
            reads[i] = AddedPass(device, mrhi_passGraphics, &read, 1);
            continue;
        }
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = targets[i],
            .load = mrhi_loadClear,
            .clear = {(double)(frames % 256) / 255.0, (double)(i * 40) / 255.0, 1.0, 1.0},
        };
        def.colorTargetCount = 1;
        CHECK(mrhiAddPass(device, &def, &clears[i]) == mrhi_success, "a clearing pass");
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiRequestId requests[MOST_TARGETS] = {{0}};
    for (uint32_t i = 0; i < shape->targets; ++i)
    {
        const mrhiTextureCopy source = {.resource = targets[i]};
        const mrhiExtent3d texel = {1, 1, 1};
        CHECK(mrhiPass_Begin(device, clears[i]) == mrhi_success &&
                  mrhiPass_End(device, clears[i]) == mrhi_success &&
                  mrhiPass_Begin(device, reads[i]) == mrhi_success &&
                  mrhiPass_ReadTexture(device, reads[i], &source, &texel, &requests[i]) ==
                      mrhi_success &&
                  mrhiPass_End(device, reads[i]) == mrhi_success,
              "cleared and read");
    }
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
    Finish(device, token);
    for (uint32_t i = 0; i < shape->targets; ++i)
    {
        const uint8_t wanted[4] = {(uint8_t)(frames % 256), (uint8_t)(i * 40), 255, 255};
        uint8_t got[4] = {0};
        size_t taken = 0;
        CHECK(mrhiRequest_TakeReadback(device, requests[i], got, sizeof(got), &taken) ==
                      mrhi_success &&
                  taken == sizeof(got) && memcmp(got, wanted, sizeof(got)) == 0,
              "this frame's color");
    }
    return s_placed;
}

// Runs frames of a shape, and gives the resources placed for them all.
static uint32_t RunSome(mrhiDevice* device, const Shape* shape, uint32_t frames)
{
    uint32_t placed = 0;
    for (uint32_t i = 0; i < frames; ++i)
    {
        placed += Run(device, shape);
    }
    return placed;
}

// Lets a long time go by and the slots run a frame of their own each, so
// that nothing is kept of what the suite ran before.
static void Forget(mrhiDevice* device)
{
    const Shape other = {.targets = 1, .size = 16, .mips = 1};
    (void)RunSome(device, &other, SLOTS);
    s_nowNs += 2 * MRHI_REST_NS;
    (void)RunSome(device, &other, SLOTS);
}

// The least that each slot holds for the wide view.
#define WIDE_BYTES ((uint64_t)3 << 20)

// A view that grows by small steps, two targets as they were and a third
// that is larger in each: nothing is made but the third, whatever block it
// lies in, and the slot takes a further block now and then. Then between
// the wide view and a narrow one, nothing is made. At last the narrow one
// alone for long: its slots give the memory of the wide one back.
static void CheckGrowth(mrhiDevice* device)
{
    Forget(device);
    const Shape narrow = {.targets = 6, .size = 128, .apart = true, .mips = 1};
    Shape wide = {.targets = 3, .size = 512, .apart = true, .mips = 1, .lastSize = 512};
    CHECK(RunSome(device, &wide, SLOTS) == 3 * SLOTS, "the first frames make all");
    uint32_t blocks = BLOCKS;
    for (wide.lastSize = 528; wide.lastSize <= 704; wide.lastSize += 16)
    {
        CHECK(RunSome(device, &wide, SLOTS) == SLOTS, "each step makes what grew alone");
    }
    wide.lastSize = 704;
    blocks = BLOCKS - blocks;
    CHECK(blocks >= SLOTS && blocks <= 3 * SLOTS, "in a few further blocks");
    CHECK(RunSome(device, &narrow, SLOTS) == 6 * SLOTS, "a narrow view's own");
    CHECK(RunSome(device, &wide, SLOTS) == 0 && RunSome(device, &narrow, LONG) == 0 &&
              RunSome(device, &wide, SLOTS) == 0,
          "wide, narrow and wide again, with nothing made");
    mrhiDeviceMemory before = {0};
    mrhiDeviceMemory after = {0};
    (void)RunSome(device, &narrow, SLOTS);
    CHECK(mrhiDevice_GetMemory(device, &before) == mrhi_success, "the memory told");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, &narrow, SLOTS) == MRHI_MOVED_A_FRAME &&
              RunSome(device, &narrow, SLOTS) == 6 - MRHI_MOVED_A_FRAME,
          "after long, one slot alone moves into a block of its size, a few a frame");
    CHECK(RunSome(device, &narrow, 6 * SLOTS) == 6 * (SLOTS - 1) &&
              RunSome(device, &narrow, SLOTS) == 0,
          "then the others, one after another");
    CHECK(mrhiDevice_GetMemory(device, &after) == mrhi_success &&
              after.frameBlockBytes + SLOTS * WIDE_BYTES < before.frameBlockBytes &&
              after.frameUsedBytes <= after.frameBlockBytes && after.frameUsedBytes > 0 &&
              after.textureBlockBytes == before.textureBlockBytes,
          "the wide view's memory given back");
}

// No memory for a further block, nor for the least of it: the frame's
// transients all go into one, and the frame runs.
static void CheckNoFurther(mrhiDevice* device)
{
    Forget(device);
    Shape shape = {.targets = 3, .size = 512, .apart = true, .mips = 1};
    CHECK(RunSome(device, &shape, SLOTS) == 3 * SLOTS, "a block for each slot");
    shape.lastSize = 768;
    s_refusedBlocks = 2;
    CHECK(Run(device, &shape) >= 3 && s_refusedBlocks == 0, "all made again in one block");
    CHECK(RunSome(device, &shape, SLOTS - 1) == SLOTS - 1, "the other slots take a further one");
    CHECK(RunSome(device, &shape, SLOTS) == 0, "and all are kept");
}

static void CheckKept(mrhiDevice* device)
{
    const Shape large = {.targets = 3, .size = 256, .apart = true, .mips = 1};
    const Shape shared = {.targets = 3, .size = 64, .mips = 1};
    const Shape apart = {.targets = 3, .size = 64, .apart = true, .mips = 1};
    const Shape scaled = {.targets = 3, .size = 96, .mips = 1};
    const Shape mipped = {.targets = 1, .size = 64, .mips = 2};
    CHECK(RunSome(device, &shared, SLOTS) == 3 * SLOTS, "each slot's first frame places its own");
    CHECK(RunSome(device, &shared, 3 * SLOTS) == 0, "a frame like the last places nothing");
    CHECK(s_aliased == 3, "three targets in the same memory, each after an aliasing barrier");
    CHECK(RunSome(device, &large, SLOTS) == 3 * SLOTS, "a larger frame places its own");
    CHECK(RunSome(device, &large, 2 * SLOTS) == 0, "targets apart in memory kept as well");
    CHECK(s_aliased == 0, "no aliasing barrier between them");
    CHECK(RunSome(device, &shared, SLOTS) == 0, "the smaller one's still there");
    CHECK(RunSome(device, &scaled, SLOTS) == 3 * SLOTS, "another size placed");
    CHECK(RunSome(device, &shared, SLOTS) == 0 && RunSome(device, &scaled, SLOTS) == 0,
          "two sizes in turns, both kept");
    CHECK(s_aliased == 3, "each after an aliasing barrier");
    CHECK(RunSome(device, &apart, SLOTS) > 0 && RunSome(device, &apart, SLOTS) == 0,
          "the same targets elsewhere placed once");
    CHECK(RunSome(device, &scaled, LONG) == 0 && RunSome(device, &large, SLOTS) == 0,
          "one unused for many frames too");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, &large, SLOTS) == 0 && RunSome(device, &scaled, SLOTS) == 3 * SLOTS,
          "one unused for long is gone");
    CHECK(RunSome(device, &mipped, 2 * SLOTS) == 2 * SLOTS,
          "a texture left in two states is placed each time");
}

// A kept texture whose memory another used since its last use, though the
// frame before is not one that shared memory, and nothing is placed.
static void CheckActivated(mrhiDevice* device)
{
    const Shape one = {.targets = 1, .size = 64, .mips = 1};
    const Shape other = {.targets = 1, .size = 96, .mips = 1};
    const Shape both = {.targets = 2, .size = 64, .mips = 1, .lastSize = 96};
    const Shape mipped = {.targets = 1, .size = 64, .mips = 2};
    Forget(device);
    CHECK(RunSome(device, &mipped, LONG) == LONG && s_aliased == 1,
          "a new one in used memory, after an aliasing barrier");
    CHECK(RunSome(device, &one, LONG) == SLOTS && s_aliased == 0, "one target, alone");
    CHECK(RunSome(device, &mipped, SLOTS) == SLOTS, "one not kept in its memory");
    CHECK(RunSome(device, &one, SLOTS) == 0 && s_aliased == 1,
          "the first again, after an aliasing barrier");
    CHECK(RunSome(device, &one, SLOTS) == 0 && s_aliased == 0, "and then without one");
    CHECK(RunSome(device, &other, SLOTS) == SLOTS, "one kept in its memory");
    CHECK(RunSome(device, &both, SLOTS) == 0 && s_aliased == 2,
          "both again, each after an aliasing barrier");
}

// Adds a pass that clears a target of its own, and gives the pass.
static mrhiPassId ClearedPass(mrhiDevice* device, const Shape* shape)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = DeclaredTarget(device, shape, 0),
        .load = mrhi_loadClear,
    };
    def.colorTargetCount = 1;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a clearing pass");
    return pass;
}

// Runs a frame whose transfer pass writes a buffer that a graphics pass
// reads back, and gives the resources D3D12 placed for it. Beside others,
// two targets that share memory are cleared while the buffer is in use.
static uint32_t RunBuffer(mrhiDevice* device, bool besideOthers)
{
    const Shape one = {.targets = 1, .size = 64, .mips = 1};
    static uint32_t word;
    ++word;
    s_placed = 0;
    s_aliased = 0;
    s_computeRuns = 0;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success,
          "a frame of a buffer");
    const mrhiAccess write = Whole(buffer, mrhi_accessCopyDestination);
    mrhiPassId upload = AddedPass(device, mrhi_passTransfer, &write, 1);
    mrhiPassId others[2] = {{0}};
    for (uint32_t i = 0; i < 2 && besideOthers; ++i)
    {
        others[i] = ClearedPass(device, &one);
    }
    const mrhiAccess read = Whole(buffer, mrhi_accessCopySource);
    mrhiPassId back = AddedPass(device, mrhi_passTransfer, &read, 1);
    mrhiRequestId request = {0};
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, buffer, 0, &word, sizeof(word)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "written");
    for (uint32_t i = 0; i < 2 && besideOthers; ++i)
    {
        CHECK(mrhiPass_Begin(device, others[i]) == mrhi_success &&
                  mrhiPass_End(device, others[i]) == mrhi_success,
              "cleared");
    }
    CHECK(mrhiPass_Begin(device, back) == mrhi_success &&
              mrhiPass_ReadBuffer(device, back, buffer, 0, sizeof(word), &request) ==
                  mrhi_success &&
              mrhiPass_End(device, back) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "read");
    Finish(device, token);
    uint32_t got = 0;
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, &got, sizeof(got), &taken) == mrhi_success &&
              taken == sizeof(got) && got == word,
          "this frame's word");
    return s_placed;
}

// A buffer where the slot's frame before had a texture has an aliasing
// barrier before its first use, which no copy list takes; in a frame like
// the last it has none and is written on the copy queue.
static void CheckBuffer(mrhiDevice* device)
{
    const Shape one = {.targets = 1, .size = 64, .mips = 1};
    Forget(device);
    CHECK(RunSome(device, &one, LONG) == SLOTS, "one target, alone");
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        CHECK(RunBuffer(device, false) == 1 && s_aliased == 1 && s_computeRuns == 1,
              "a new buffer in a texture's memory, after an aliasing barrier");
    }
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        CHECK(RunBuffer(device, false) == 0 && s_aliased == 0 && s_computeRuns == 0,
              "the same again, on the copy queue without one");
    }
    CHECK(RunSome(device, &one, SLOTS) == 0 && s_aliased == 1, "the target again, after one");
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        CHECK(RunBuffer(device, false) == 0 && s_aliased == 1 && s_computeRuns == 1,
              "the kept buffer again, after one");
    }
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        CHECK(RunBuffer(device, true) > 0, "a buffer beside targets");
    }
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        CHECK(RunBuffer(device, true) == 0 && s_aliased == 2 && s_computeRuns == 0,
              "a buffer with its memory to itself, on the copy queue beside two that share");
    }
}

// A clearing pass on a mip of a target.
static mrhiPassId ClearedMip(mrhiDevice* device, mrhiResourceId target, uint32_t mip)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = target,
        .mip = mip,
        .load = mrhi_loadClear,
        .clear = {(float)(mip * 80) / 255.0f, 1.0f, 0.0f, 1.0f},
    };
    def.colorTargetCount = 1;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass on a mip");
    return pass;
}

// Each frame an async compute pass writes a texture and a graphics pass
// samples it last, so the frame leaves it in a state no compute list takes.
// In parts, a graphics pass writes the first mip before, and the async one
// the second. Shared, another target had the memory earlier in the frame: the
// aliasing barrier is on the graphics queue, and the second mip's pass on
// the compute queue.
static void CheckAsyncStart(mrhiDevice* device, bool parts, bool shared)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 4;
    def.height = 4;
    def.mipLevels = parts ? 2 : 1;
    for (uint32_t i = 0; i < 3 * SLOTS; ++i)
    {
        s_computeRuns = 0;
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        mrhiResourceId texture = {0};
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                  mrhiDeclareTexture(device, &def, &texture) == mrhi_success,
              "a frame of a texture");
        const Shape other = {.targets = 1, .size = 64, .mips = 1};
        mrhiPassId before = {0};
        if (shared)
        {
            before = ClearedMip(device, DeclaredTarget(device, &other, 0), 0);
        }
        mrhiAccess write = Whole(texture, mrhi_accessCopyDestination);
        write.range.mipCount = 1;
        mrhiPassId first = {0};
        if (parts)
        {
            first = AddedPass(device, mrhi_passGraphics, &write, 1);
            write.range.baseMip = 1;
        }
        mrhiPassId upload = AddedPass(device, mrhi_passAsyncCompute, &write, 1);
        const mrhiAccess source = Whole(texture, mrhi_accessCopySource);
        mrhiPassId reading = AddedPass(device, mrhi_passGraphics, &source, 1);
        const mrhiAccess sample = Whole(texture, mrhi_accessSampled);
        mrhiPassId sampled = AddedPass(device, mrhi_passGraphics, &sample, 1);
        static const uint8_t texels[64] = {1, 2, 3, 4};
        const mrhiTextureCopy top = {.resource = texture};
        const mrhiTextureCopy destination = {.resource = texture, .mip = parts ? 1 : 0};
        const mrhiTexelLayout layout = {.bytesPerRow = 16, .rowsPerImage = 4};
        const mrhiExtent3d whole = {4, 4, 1};
        const mrhiExtent3d extent = {parts ? 2 : 4, parts ? 2 : 4, 1};
        mrhiRequestId token = {0};
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        s_aliased = 0;
        CHECK(!shared || (mrhiPass_Begin(device, before) == mrhi_success &&
                          mrhiPass_End(device, before) == mrhi_success),
              "the other target cleared");
        CHECK(!parts || (mrhiPass_Begin(device, first) == mrhi_success &&
                         mrhiPass_WriteTexture(device, first, &top, texels, sizeof(texels), &layout,
                                               &whole) == mrhi_success &&
                         mrhiPass_End(device, first) == mrhi_success),
              "the first mip written");
        mrhiRequestId pixel = {0};
        const mrhiExtent3d texel = {1, 1, 1};
        CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
                  mrhiPass_WriteTexture(device, upload, &destination, texels, sizeof(texels),
                                        &layout, &extent) == mrhi_success &&
                  mrhiPass_End(device, upload) == mrhi_success &&
                  mrhiPass_Begin(device, reading) == mrhi_success &&
                  mrhiPass_ReadTexture(device, reading, &destination, &texel, &pixel) ==
                      mrhi_success &&
                  mrhiPass_End(device, reading) == mrhi_success &&
                  mrhiPass_Begin(device, sampled) == mrhi_success &&
                  mrhiPass_End(device, sampled) == mrhi_success &&
                  mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
              "written, read back and sampled");
        Finish(device, token);
        CHECK(s_computeRuns == 1, "the write on the compute queue");
        CHECK(!shared || s_aliased >= 1, "an aliasing barrier");
        uint8_t got[4] = {0};
        size_t taken = 0;
        CHECK(mrhiRequest_TakeReadback(device, pixel, got, sizeof(got), &taken) == mrhi_success &&
                  taken == sizeof(got) && memcmp(got, texels, sizeof(got)) == 0,
              "the written texel");
    }
}

// A pass that draws to three new targets, stores into another mip of the
// first and reads a buffer an earlier pass wrote takes its barriers in
// one call, and one more for the mip, which leaves the target state only
// after the discard; with no such mip, one call. The pass that reads them
// back takes one. The debug layer holds each discard to its target's
// state. The calls are counted once every frame slot has the buffer, whose
// first use in memory another had takes a barrier too.
static void CheckGathered(mrhiDevice* device, bool stores, bool counted)
{
    static const uint32_t kWord = 7;
    const Shape shape = {.targets = TARGETS, .size = 64, .mips = 2};
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 256;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &buffer) == mrhi_success,
          "a frame and a buffer");
    mrhiAccess written = Whole(buffer, mrhi_accessCopyDestination);
    mrhiPassId writing = AddedPass(device, mrhi_passGraphics, &written, 1);
    mrhiResourceId targets[TARGETS];
    mrhiAccess reads[TARGETS];
    mrhiPassDef def = mrhiDefaultPassDef();
    for (uint32_t i = 0; i < TARGETS; ++i)
    {
        targets[i] = DeclaredTarget(device, &shape, i);
        reads[i] = Whole(targets[i], mrhi_accessCopySource);
        reads[i].range = (mrhiTextureRange){.mipCount = 1, .layerCount = 1};
        def.colorTargets[i] = (mrhiColorTarget){
            .resource = targets[i],
            .load = mrhi_loadClear,
            .clear = {(double)(i * 80) / 255.0, 1.0, 0.0, 1.0},
        };
    }
    mrhiAccess uses[2] = {Whole(buffer, mrhi_accessVertex),
                          Whole(targets[0], mrhi_accessStorageWrite)};
    uses[1].range = (mrhiTextureRange){.baseMip = 1, .mipCount = 1, .layerCount = 1};
    def.colorTargetCount = TARGETS;
    def.accesses = uses;
    def.accessCount = stores ? 2 : 1;
    def.neverCull = true;
    mrhiPassId drawing = {0};
    CHECK(mrhiAddPass(device, &def, &drawing) == mrhi_success, "a pass with three targets");
    mrhiPassId reading = AddedPass(device, mrhi_passGraphics, reads, TARGETS);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, writing) == mrhi_success &&
              mrhiPass_WriteBuffer(device, writing, buffer, 0, &kWord, sizeof(kWord)) ==
                  mrhi_success &&
              mrhiPass_End(device, writing) == mrhi_success &&
              mrhiPass_Begin(device, drawing) == mrhi_success &&
              mrhiPass_End(device, drawing) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "written and drawn");
    mrhiRequestId requests[TARGETS] = {{0}};
    for (uint32_t i = 0; i < TARGETS; ++i)
    {
        const mrhiTextureCopy source = {.resource = targets[i]};
        const mrhiExtent3d texel = {1, 1, 1};
        CHECK(mrhiPass_ReadTexture(device, reading, &source, &texel, &requests[i]) == mrhi_success,
              "a target read");
    }
    s_barrierCalls = 0;
    s_discarded = 0;
    mrhiRequestId token = {0};
    CHECK(mrhiPass_End(device, reading) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "submitted");
    CHECK(!counted || s_barrierCalls == (stores ? 3 : 2), "a call for each pass that has barriers");
    CHECK(s_discarded == TARGETS, "each target discarded");
    Finish(device, token);
    for (uint32_t i = 0; i < TARGETS; ++i)
    {
        const uint8_t wanted[4] = {(uint8_t)(i * 80), 255, 0, 255};
        uint8_t got[4] = {0};
        size_t taken = 0;
        CHECK(mrhiRequest_TakeReadback(device, requests[i], got, sizeof(got), &taken) ==
                      mrhi_success &&
                  taken == sizeof(got) && memcmp(got, wanted, sizeof(got)) == 0,
              "each target its own color");
    }
}

// The discards of a frame with one pass, which draws to a new target of
// each kind: a color texture, whose load is given, of some mips, and a
// depth texture with stencil, whose stencil's load is given.
static uint32_t DiscardsOf(mrhiDevice* device, mrhiLoadOp color, uint32_t mips, mrhiLoadOp stencil)
{
    const Shape shape = {.targets = 1, .size = 64, .mips = mips};
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    mrhiTextureDef depthDef = mrhiDefaultTextureDef();
    depthDef.format = mrhi_formatDepthStencil;
    depthDef.width = shape.size;
    depthDef.height = shape.size;
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] =
        (mrhiColorTarget){.resource = DeclaredTarget(device, &shape, 0), .load = color};
    def.colorTargetCount = 1;
    def.depthTarget.depthLoad = mrhi_loadClear;
    def.depthTarget.clearDepth = 1.0f;
    def.depthTarget.stencilLoad = stencil;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiDeclareTexture(device, &depthDef, &def.depthTarget.resource) == mrhi_success &&
              mrhiAddPass(device, &def, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "a pass with both");
    s_discarded = 0;
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
    Finish(device, token);
    return s_discarded;
}

// A clear of a whole target starts it, so nothing discards it too; a
// target whose mips, stencil or contents the pass does not clear is
// discarded.
static void CheckStarts(mrhiDevice* device)
{
    for (uint32_t frame = 0; frame < 2 * SLOTS; ++frame)
    {
        CHECK(DiscardsOf(device, mrhi_loadClear, 1, mrhi_loadClear) == 0, "both cleared whole");
        CHECK(DiscardsOf(device, mrhi_loadDiscard, 1, mrhi_loadClear) == 1, "the color drawn over");
        CHECK(DiscardsOf(device, mrhi_loadClear, 2, mrhi_loadClear) == 1, "a mip not cleared");
        CHECK(DiscardsOf(device, mrhi_loadClear, 1, mrhi_loadDiscard) == 1, "the stencil left");
    }
}

// Submits a frame that writes a device's buffer, and with more, copies it
// into a declared one: what the submission answers.
static mrhiResult WriteFirst(mrhiDevice* device, mrhiBufferId buffer, bool more)
{
    static const uint32_t kWord = 9;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiBufferDef copyDef = mrhiDefaultBufferDef();
    copyDef.size = 12288;
    mrhiResourceId target = {0};
    mrhiResourceId copy = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &target) == mrhi_success &&
              (!more || mrhiDeclareBuffer(device, &copyDef, &copy) == mrhi_success),
          "a frame");
    mrhiAccess written = Whole(target, mrhi_accessCopyDestination);
    mrhiPassId writing = AddedPass(device, mrhi_passGraphics, &written, 1);
    const mrhiAccess copied[2] = {Whole(target, mrhi_accessCopySource),
                                  Whole(copy, mrhi_accessCopyDestination)};
    mrhiPassId copying = {0};
    if (more)
    {
        copying = AddedPass(device, mrhi_passGraphics, copied, 2);
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, writing) == mrhi_success &&
              mrhiPass_WriteBuffer(device, writing, target, 0, &kWord, sizeof(kWord)) ==
                  mrhi_success &&
              mrhiPass_End(device, writing) == mrhi_success,
          "written");
    CHECK(!more || (mrhiPass_Begin(device, copying) == mrhi_success &&
                    mrhiPass_CopyBuffer(device, copying, target, 0, copy, 0, 4) == mrhi_success &&
                    mrhiPass_End(device, copying) == mrhi_success),
          "copied");
    mrhiRequestId token = {0};
    mrhiResult status = mrhiDevice_SubmitFrame(device, &token);
    if (status == mrhi_success)
    {
        Finish(device, token);
    }
    return status;
}

// A placed buffer's first use has an aliasing barrier, in the first frame
// that is submitted with it and not in one refused before.
static void CheckRefused(mrhiDevice* device)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 65536;
    def.usage = mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    s_placed = 0;
    CHECK(mrhiCreateBuffer(device, &def, &buffer) == mrhi_success && s_placed == 1,
          "a buffer placed");
    s_refusing = true;
    mrhiResult refused = WriteFirst(device, buffer, true);
    s_refusing = false;
    // Resource heap tier 1 commits a frame's buffers, which goes on.
    CHECK(refused == mrhi_errorMemory || refused == mrhi_success, "no room for its copy");
    s_aliased = 0;
    CHECK(WriteFirst(device, buffer, false) == mrhi_success &&
              s_aliased == (refused == mrhi_success ? 0 : 1),
          "its memory made its own by the frame that runs");
    s_aliased = 0;
    CHECK(WriteFirst(device, buffer, false) == mrhi_success && s_aliased == 0, "once");
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success, "ended");
}

static mrhiDevice* OpenDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    return device;
}

// A target whose mips are first used in a pass each, as a bloom chain's,
// in memory that another had before: one aliasing barrier gives the whole
// resource the memory, for the mips used later as well.
static void CheckMips(mrhiDevice* device)
{
    const Shape before = {.targets = 1, .size = 128, .mips = 1};
    const Shape chain = {.targets = 1, .size = 64, .mips = 3};
    for (uint32_t frame = 0; frame < 2 * SLOTS; ++frame)
    {
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
        mrhiPassId passes[4];
        passes[0] = ClearedMip(device, DeclaredTarget(device, &before, 0), 0);
        mrhiResourceId target = DeclaredTarget(device, &chain, 0);
        for (uint32_t mip = 0; mip < 3; ++mip)
        {
            passes[mip + 1] = ClearedMip(device, target, mip);
        }
        mrhiAccess access = Whole(target, mrhi_accessCopySource);
        mrhiPassId reading = AddedPass(device, mrhi_passGraphics, &access, 1);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        for (uint32_t i = 0; i < 4; ++i)
        {
            CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                      mrhiPass_End(device, passes[i]) == mrhi_success,
                  "cleared");
        }
        CHECK(mrhiPass_Begin(device, reading) == mrhi_success, "reading");
        mrhiRequestId requests[3] = {{0}};
        for (uint32_t mip = 0; mip < 3; ++mip)
        {
            const mrhiTextureCopy source = {.resource = target, .mip = mip};
            const mrhiExtent3d texel = {1, 1, 1};
            CHECK(mrhiPass_ReadTexture(device, reading, &source, &texel, &requests[mip]) ==
                      mrhi_success,
                  "a mip read");
        }
        CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
        s_aliased = 0;
        mrhiRequestId token = {0};
        CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
        CHECK(frame < SLOTS || s_aliased == 2,
              "one for the first, whose memory the chain had last, and one for the whole chain");
        Finish(device, token);
        for (uint32_t mip = 0; mip < 3; ++mip)
        {
            const uint8_t wanted[4] = {(uint8_t)(mip * 80), 255, 0, 255};
            uint8_t got[4] = {0};
            size_t taken = 0;
            CHECK(mrhiRequest_TakeReadback(device, requests[mip], got, sizeof(got), &taken) ==
                          mrhi_success &&
                      taken == sizeof(got) && memcmp(got, wanted, sizeof(got)) == 0,
                  "each mip its own color");
        }
    }
}

int main(void)
{
    // Before the library opens a device, as the debug layer needs.
    mrhiTestWatchD3d12(true);
    if (!mrhiTestD3d12Layer() && mrhiTestD3d12Errors() == 0)
    {
        printf("skip: no debug layer (MAUL_RHI_D3D12_DEBUG), which shows the calls counted\n");
        return 77; // hygiene: its counts need the layer; CI fails any skipped test
    }
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    bool found = instance != nullptr &&
                 mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
                 mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                 mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success &&
                 count >= 1;
    mrhiDevice* device = found ? OpenDevice(instance, adapter) : nullptr;
    if (device != nullptr)
    {
        Hook(device);
        CheckKept(device);
        CheckActivated(device);
        CheckMips(device);
        CheckBuffer(device);
        for (uint32_t frame = 0; frame < 4; ++frame)
        {
            CheckGathered(device, false, frame == 3);
        }
        CheckGathered(device, true, true);
        CheckStarts(device);
        CheckAsyncStart(device, false, false);
        CheckAsyncStart(device, true, false);
        CheckAsyncStart(device, true, true);
        CheckRefused(device);
        CheckGrowth(device);
        CheckNoFurther(device);
        Unhook();
        mrhiDestroyDevice(device);
    }
    else
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_D3D12");
        CHECK(required == nullptr || required[0] == '\0', "D3D12 where required");
        printf("skip: no D3D12 adapter\n");
    }
    mrhiDestroyInstance(instance);
    CHECK(mrhiTestD3d12Errors() == 0, "no D3D12 debug layer error");
    return s_failures == 0 ? 0 : 1;
}
