// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Where a D3D12 device's buffers and textures lie (d3d12_memory.h), on a
// device that makes nothing: placed beside each other in the heap of
// their pool, on their own where a heap would not suit them or cannot be
// made, and in a range again once it is given back.

#include "d3d12_memory.h"
#include "test_harness.h"

#include <string.h>

#define RESOURCES 8
#define MIB       (UINT64_C(1) << 20)
#define HEAP      (64 * MIB)

// What the device was asked for, and what it refuses.
static int s_heaps;
static int s_heapsMade;
static uint64_t s_heapBytes;
static D3D12_HEAP_FLAGS s_heapFlags;
static uint64_t s_offset;
static ID3D12Heap* s_heap;
// How many heaps it still makes.
static uint32_t s_heapsLeft;
static bool s_refusePlaces;

static ULONG STDMETHODCALLTYPE ReleaseHeap(ID3D12Heap* heap)
{
    (void)heap;
    --s_heaps;
    return 0;
}

static ID3D12HeapVtbl s_heapTable = {.Release = ReleaseHeap};
static ID3D12Heap s_heapObjects[2 * MRHI_D3D12_KEPT_HEAPS];
static ID3D12Resource s_resource;

static D3D12_RESOURCE_ALLOCATION_INFO* STDMETHODCALLTYPE
Needs(ID3D12Device* device, D3D12_RESOURCE_ALLOCATION_INFO* infoOut, UINT mask, UINT count,
      const D3D12_RESOURCE_DESC* desc)
{
    (void)device;
    (void)mask;
    (void)count;
    const uint64_t page = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    uint64_t bytes = desc->Width * desc->Height;
    *infoOut = (D3D12_RESOURCE_ALLOCATION_INFO){
        .SizeInBytes = (bytes + page - 1) / page * page,
        .Alignment = page,
    };
    return infoOut;
}

static HRESULT STDMETHODCALLTYPE MakeHeap(ID3D12Device* device, const D3D12_HEAP_DESC* desc,
                                          REFIID id, void** heapOut)
{
    (void)device;
    (void)id;
    if (s_heapsLeft == 0)
    {
        return E_OUTOFMEMORY;
    }
    --s_heapsLeft;
    s_heapBytes = desc->SizeInBytes;
    s_heapFlags = desc->Flags;
    ++s_heaps;
    ID3D12Heap* heap = &s_heapObjects[s_heapsMade++ % (2 * MRHI_D3D12_KEPT_HEAPS)];
    heap->lpVtbl = &s_heapTable;
    *heapOut = heap;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE PlaceIn(ID3D12Device* device, ID3D12Heap* heap, UINT64 offset,
                                         const D3D12_RESOURCE_DESC* desc,
                                         D3D12_RESOURCE_STATES state,
                                         const D3D12_CLEAR_VALUE* clear, REFIID id,
                                         void** resourceOut)
{
    (void)device;
    (void)desc;
    (void)state;
    (void)clear;
    (void)id;
    if (s_refusePlaces)
    {
        return E_OUTOFMEMORY;
    }
    s_heap = heap;
    s_offset = offset;
    *resourceOut = &s_resource;
    return S_OK;
}

static ID3D12DeviceVtbl s_table = {
    .GetResourceAllocationInfo = Needs,
    .CreateHeap = MakeHeap,
    .CreatePlacedResource = PlaceIn,
};
static ID3D12Device s_device = {.lpVtbl = &s_table};

static alignas(max_align_t) unsigned char s_block[65536];

static mrhiD3d12Memory Fresh(void)
{
    s_heaps = 0;
    s_heapsMade = 0;
    s_heapsLeft = UINT32_MAX;
    s_refusePlaces = false;
    mrhiLayout layout = {0};
    const mrhiD3d12MemoryRoom room = mrhiD3d12PlanMemory(&layout, RESOURCES);
    CHECK(!layout.overflow && layout.size <= sizeof(s_block), "room for the bookkeeping");
    // A device's block holds whatever was there before.
    memset(s_block, 0xCD, sizeof(s_block));
    mrhiD3d12Memory memory;
    mrhiD3d12LayMemory(&memory, &s_device, s_block, &room);
    return memory;
}

static D3D12_RESOURCE_DESC Buffer(uint64_t bytes)
{
    return (D3D12_RESOURCE_DESC){
        .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
        .Width = bytes,
        .Height = 1,
        .SampleDesc = {.Count = 1},
        .Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
    };
}

static D3D12_RESOURCE_DESC Texture(D3D12_RESOURCE_FLAGS flags, UINT samples)
{
    return (D3D12_RESOURCE_DESC){
        .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
        .Width = 1024,
        .Height = 1024,
        .SampleDesc = {.Count = samples},
        .Flags = flags,
    };
}

static void TestPools(void)
{
    mrhiD3d12Memory memory = Fresh();
    const D3D12_RESOURCE_DESC buffer = Buffer(100);
    const D3D12_RESOURCE_DESC texture = Texture(D3D12_RESOURCE_FLAG_NONE, 1);
    mrhiD3d12Allocation ranges[3];
    CHECK(mrhiD3d12PlaceResource(&memory, &buffer, &ranges[0]) != nullptr && ranges[0].node != 0 &&
              s_heaps == 1 && s_heapBytes == HEAP &&
              s_heapFlags == D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
          "a buffer in a heap of buffers");
    const ID3D12Heap* buffers = s_heap;
    const uint64_t first = s_offset;
    CHECK(mrhiD3d12PlaceResource(&memory, &buffer, &ranges[1]) != nullptr && s_heaps == 1 &&
              s_heap == buffers && s_offset != first,
          "the next beside it");
    CHECK(mrhiD3d12PlaceResource(&memory, &texture, &ranges[2]) != nullptr && s_heaps == 2 &&
              s_heap != buffers && s_heapFlags == D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
          "a texture in a heap of textures");
    mrhiD3d12GiveRange(&memory, ranges[0]);
    CHECK(mrhiD3d12PlaceResource(&memory, &buffer, &ranges[0]) != nullptr && s_heapsMade == 2,
          "a range given back is taken again");
    mrhiD3d12CloseMemory(&memory);
    CHECK(s_heaps == 0, "every heap released");
}

static void TestApart(void)
{
    mrhiD3d12Memory memory = Fresh();
    const D3D12_RESOURCE_DESC apart[] = {
        Buffer(HEAP / 2 + 1),
        Texture(D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 1),
        Texture(D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, 1),
        Texture(D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, 1),
        Texture(D3D12_RESOURCE_FLAG_NONE, 4),
    };
    for (size_t i = 0; i < sizeof(apart) / sizeof(apart[0]); ++i)
    {
        mrhiD3d12Allocation range = {.node = 9};
        CHECK(mrhiD3d12PlaceResource(&memory, &apart[i], &range) == nullptr && range.node == 0 &&
                  s_heapsMade == 0,
              "memory of its own");
        // The range of a committed resource gives nothing back.
        mrhiD3d12GiveRange(&memory, range);
    }
    mrhiD3d12CloseMemory(&memory);
}

static void TestHeapsComeAndGo(void)
{
    mrhiD3d12Memory memory = Fresh();
    const D3D12_RESOURCE_DESC half = Buffer(HEAP / 2);
    mrhiD3d12Allocation ranges[RESOURCES];
    for (int round = 0; round < 2; ++round)
    {
        for (int i = 0; i < RESOURCES; ++i)
        {
            CHECK(mrhiD3d12PlaceResource(&memory, &half, &ranges[i]) != nullptr,
                  "half a heap each");
        }
        CHECK(s_heaps == RESOURCES / 2, "two in each heap");
        for (int i = 0; i < RESOURCES; ++i)
        {
            mrhiD3d12GiveRange(&memory, ranges[i]);
        }
        CHECK(s_heaps == 1, "one empty heap stays");
    }
    mrhiD3d12CloseMemory(&memory);
    CHECK(s_heaps == 0, "and goes with the device");
}

static mrhiResult Keep(mrhiD3d12Memory* memory, uint64_t buffers, uint64_t textures)
{
    const uint64_t bytes[mrhiD3d12PoolCount] = {
        [mrhiD3d12PoolBuffers] = buffers,
        [mrhiD3d12PoolTextures] = textures,
    };
    return mrhiD3d12KeepHeaps(memory, bytes);
}

// The blocks a program has kept ahead, within the budget the adapter tells.
static HRESULT STDMETHODCALLTYPE TellBudget(IDXGIAdapter3* adapter, UINT node,
                                            DXGI_MEMORY_SEGMENT_GROUP group,
                                            DXGI_QUERY_VIDEO_MEMORY_INFO* infoOut)
{
    (void)adapter;
    (void)node;
    (void)group;
    *infoOut = (DXGI_QUERY_VIDEO_MEMORY_INFO){.Budget = 4 * HEAP + 1,
                                              .CurrentUsage = (UINT64)s_heaps * HEAP};
    return S_OK;
}

static ULONG STDMETHODCALLTYPE ReleaseAdapter(IDXGIAdapter3* adapter)
{
    (void)adapter;
    return 0;
}

static IDXGIAdapter3Vtbl s_adapterTable = {
    .Release = ReleaseAdapter,
    .QueryVideoMemoryInfo = TellBudget,
};
static IDXGIAdapter3 s_adapter = {.lpVtbl = &s_adapterTable};

static void TestKept(void)
{
    mrhiD3d12Memory memory = Fresh();
    memory.adapter = &s_adapter;
    mrhiDeviceMemory report;
    CHECK(Keep(&memory, 0, HEAP + 1) == mrhi_success && s_heaps == 2, "whole heaps ahead");
    const D3D12_RESOURCE_DESC texture = Texture(D3D12_RESOURCE_FLAG_NONE, 1);
    mrhiD3d12Allocation range;
    CHECK(mrhiD3d12PlaceResource(&memory, &texture, &range) != nullptr && s_heapsMade == 2,
          "a texture makes none");
    mrhiD3d12ReportMemory(&memory, &report);
    CHECK(report.budgetBytes == 4 * HEAP + 1 && report.usedBytes == 2 * HEAP &&
              report.textureBlockBytes == 2 * HEAP && report.textureUsedBytes == MIB &&
              report.bufferBlockBytes == 0 && report.bufferUsedBytes == 0,
          "told");
    mrhiD3d12GiveRange(&memory, range);
    CHECK(s_heaps == 2, "both stay when they are empty");
    CHECK(Keep(&memory, 8 * HEAP, 2 * HEAP) == mrhi_errorCapacity && s_heaps == 4,
          "up to the budget, and those stay");
    CHECK(Keep(&memory, HEAP, 3 * HEAP) == mrhi_success && s_heaps == 4, "moved to textures");
    CHECK(Keep(&memory, 3 * HEAP, HEAP) == mrhi_success && s_heaps == 4, "moved to buffers");
    CHECK(Keep(&memory, 2 * HEAP, 2 * HEAP) == mrhi_success && s_heaps == 4, "and shared again");
    const D3D12_RESOURCE_DESC half = Buffer(HEAP / 2);
    mrhiD3d12Allocation halves[5];
    for (int i = 0; i < 4; ++i)
    {
        CHECK(mrhiD3d12PlaceResource(&memory, &half, &halves[i]) != nullptr, "in those");
    }
    CHECK(s_heaps == 4, "no heap more");
    CHECK(mrhiD3d12PlaceResource(&memory, &half, &halves[4]) != nullptr && s_heaps == 5,
          "a resource past the budget still has a heap to share");
    mrhiD3d12GiveRange(&memory, halves[4]);
    CHECK(Keep(&memory, 2 * HEAP, 2 * HEAP) == mrhi_success && s_heaps == 5,
          "asking again changes nothing, though the budget is passed");
    CHECK(Keep(&memory, 3 * HEAP, 2 * HEAP) == mrhi_success && s_heaps == 5,
          "what is there counts");
    CHECK(Keep(&memory, 0, 0) == mrhi_success && s_heaps == 2, "those in use stay");
    for (int i = 0; i < 4; ++i)
    {
        mrhiD3d12GiveRange(&memory, halves[i]);
    }
    mrhiD3d12ReportMemory(&memory, &report);
    CHECK(s_heaps == 1 && report.bufferUsedBytes == 0, "a spare one is left");
    CHECK(Keep(&memory, 0, 4 * HEAP) == mrhi_success && s_heaps == 4 &&
              Keep(&memory, 0, 0) == mrhi_success && s_heaps == 0,
          "which goes where the other kind has no room without it");
    memory.adapter = nullptr;
    CHECK(Keep(&memory, UINT64_MAX, 0) == mrhi_errorCapacity && s_heaps == MRHI_D3D12_KEPT_HEAPS,
          "no more than the bookkeeping holds");
    CHECK(Keep(&memory, UINT64_MAX, UINT64_MAX) == mrhi_errorCapacity &&
              s_heaps == MRHI_D3D12_KEPT_HEAPS,
          "nor when the other asks beside it");
    CHECK(Keep(&memory, HEAP, UINT64_MAX) == mrhi_errorCapacity && s_heaps == MRHI_D3D12_KEPT_HEAPS,
          "of both kinds");
    mrhiD3d12CloseMemory(&memory);
    CHECK(s_heaps == 0, "all released");
}

// The system refuses a reservation's second heap: the first stays and is
// kept, nothing more is asked for, and the same call succeeds later.
static void TestRefusedMidway(void)
{
    mrhiD3d12Memory memory = Fresh();
    s_heapsLeft = 1;
    CHECK(Keep(&memory, 3 * HEAP, HEAP) == mrhi_errorCapacity && s_heaps == 1, "one made");
    mrhiDeviceMemory report;
    mrhiD3d12ReportMemory(&memory, &report);
    CHECK(report.bufferBlockBytes == HEAP && report.textureBlockBytes == 0, "for buffers");
    CHECK(memory.pools[mrhiD3d12PoolBuffers].keptHeaps == 1 &&
              memory.pools[mrhiD3d12PoolTextures].keptHeaps == 0,
          "and kept");
    CHECK(Keep(&memory, 3 * HEAP, HEAP) == mrhi_errorCapacity && s_heaps == 1, "refused again");
    s_heapsLeft = UINT32_MAX;
    CHECK(Keep(&memory, 3 * HEAP, HEAP) == mrhi_success && s_heaps == 4 && s_heapsMade == 4,
          "the rest once the system gives again");
    mrhiD3d12CloseMemory(&memory);
}

// A program that makes and lets go of one resource past a full heap asks
// for a heap once, not each time.
static void TestEdge(void)
{
    mrhiD3d12Memory memory = Fresh();
    const D3D12_RESOURCE_DESC half = Buffer(HEAP / 2);
    mrhiD3d12Allocation full[2];
    mrhiD3d12Allocation more;
    CHECK(mrhiD3d12PlaceResource(&memory, &half, &full[0]) != nullptr &&
              mrhiD3d12PlaceResource(&memory, &half, &full[1]) != nullptr && s_heapsMade == 1,
          "a full heap");
    for (int i = 0; i < 4; ++i)
    {
        CHECK(mrhiD3d12PlaceResource(&memory, &half, &more) != nullptr, "one more");
        mrhiD3d12GiveRange(&memory, more);
    }
    CHECK(s_heapsMade == 2 && s_heaps == 2, "in the same heap each time");
    mrhiD3d12GiveRange(&memory, full[0]);
    mrhiD3d12GiveRange(&memory, full[1]);
    CHECK(s_heaps == 1, "the second empty one goes");
    mrhiD3d12CloseMemory(&memory);
}

static void TestRefusals(void)
{
    mrhiD3d12Memory memory = Fresh();
    const D3D12_RESOURCE_DESC half = Buffer(HEAP / 2);
    mrhiD3d12Allocation ranges[2];
    s_heapsLeft = 0;
    CHECK(mrhiD3d12PlaceResource(&memory, &half, &ranges[0]) == nullptr && ranges[0].node == 0,
          "no heap, no range");
    s_heapsLeft = UINT32_MAX;
    s_refusePlaces = true;
    CHECK(mrhiD3d12PlaceResource(&memory, &half, &ranges[0]) == nullptr && ranges[0].node == 0,
          "a place refused");
    s_refusePlaces = false;
    CHECK(mrhiD3d12PlaceResource(&memory, &half, &ranges[0]) != nullptr &&
              mrhiD3d12PlaceResource(&memory, &half, &ranges[1]) != nullptr && s_heapsMade == 1,
          "the refused range is free again");
    mrhiD3d12CloseMemory(&memory);
}

static void TestHeapSizes(void)
{
    mrhiD3d12Memory memory = Fresh();
    mrhiD3d12SizeHeaps(&memory, 16384 * MIB);
    CHECK(memory.heapBytes == HEAP, "64 MiB on a large card");
    mrhiD3d12SizeHeaps(&memory, 128 * MIB + 8);
    CHECK(memory.heapBytes == 16 * MIB, "an eighth of a small one, in whole pages");
    mrhiD3d12SizeHeaps(&memory, 0);
    CHECK(memory.heapBytes == HEAP, "64 MiB where the adapter tells nothing");
}

int main(void)
{
    TestPools();
    TestApart();
    TestHeapsComeAndGo();
    TestKept();
    TestRefusedMidway();
    TestEdge();
    TestRefusals();
    TestHeapSizes();
    return s_failures == 0 ? 0 : 1;
}
