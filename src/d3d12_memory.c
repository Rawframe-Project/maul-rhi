// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A D3D12 device's memory for its buffers and textures (d3d12_memory.h).

#include "d3d12_memory.h"

#include "invariant.h"

// The most bytes a heap takes.
#define HEAP_BYTES (UINT64_C(64) << 20)

mrhiD3d12MemoryRoom mrhiD3d12PlanMemory(mrhiLayout* layout, uint64_t resources)
{
    // A heap but one empty one a pool holds a resource; a heap's free range
    // and each resource's used and split ranges take a node each.
    uint32_t heaps = mrhiLayoutPlus32(layout, resources, mrhiD3d12PoolCount);
    uint32_t nodes = mrhiLayoutPlus32(layout, mrhiLayoutTimes32(layout, 3, resources), heaps);
    return (mrhiD3d12MemoryRoom){
        .heaps = mrhiLayoutAdd(layout, heaps, sizeof(mrhiD3d12Block), alignof(mrhiD3d12Block)),
        .nodes = mrhiLayoutAdd(layout, nodes, sizeof(mrhiTlsfNode), alignof(mrhiTlsfNode)),
        .heapCount = heaps,
        .nodeCount = nodes,
    };
}

void mrhiD3d12LayMemory(mrhiD3d12Memory* memory, ID3D12Device* device, unsigned char* block,
                        const mrhiD3d12MemoryRoom* room)
{
    *memory = (mrhiD3d12Memory){
        .device = device,
        .heapBytes = HEAP_BYTES,
        .heaps = (mrhiD3d12Block*)(block + room->heaps),
        .heapCapacity = room->heapCount,
    };
    for (uint32_t i = 0; i < mrhiD3d12PoolCount; ++i)
    {
        mrhiTlsfInit(&memory->pools[i].ranges);
    }
    for (uint32_t i = 0; i < room->heapCount; ++i)
    {
        memory->heaps[i] = (mrhiD3d12Block){0};
    }
    mrhiTlsfNodesInit(&memory->nodes, (mrhiTlsfNode*)(block + room->nodes), room->nodeCount);
}

void mrhiD3d12SizeHeaps(mrhiD3d12Memory* memory, uint64_t adapterBytes)
{
    // A heap's size is a multiple of a placed resource's alignment.
    uint64_t eighth =
        adapterBytes / 8 & ~(uint64_t)(D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT - 1);
    memory->heapBytes = eighth > 0 && eighth < HEAP_BYTES ? eighth : HEAP_BYTES;
}

// Adds a heap to a pool: whether one could be made.
MRHI_NODISCARD static bool AddHeap(mrhiD3d12Memory* memory, mrhiD3d12Pool pool)
{
    static const D3D12_HEAP_FLAGS flags[mrhiD3d12PoolCount] = {
        [mrhiD3d12PoolBuffers] = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
        [mrhiD3d12PoolTextures] = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
    };
    uint32_t slot = 0;
    while (slot < memory->heapCapacity && memory->heaps[slot].heap != nullptr)
    {
        ++slot;
    }
    MRHI_ASSERT(slot < memory->heapCapacity);
    const D3D12_HEAP_DESC desc = {
        .SizeInBytes = memory->heapBytes,
        .Properties = {.Type = D3D12_HEAP_TYPE_DEFAULT},
        .Flags = flags[pool],
    };
    ID3D12Heap* heap = nullptr;
    if (FAILED(ID3D12Device_CreateHeap(memory->device, &desc, &IID_ID3D12Heap, (void**)&heap)))
    {
        return false;
    }
    // The node store is sized for every heap the table holds.
    if (mrhiTlsfAddBlock(&memory->pools[pool].ranges, &memory->nodes, slot, desc.SizeInBytes) == 0)
    {
        ID3D12Heap_Release(heap);
        return false;
    }
    memory->heaps[slot] = (mrhiD3d12Block){.heap = heap};
    ++memory->pools[pool].empty;
    return true;
}

// Whether a resource gets memory of its own whatever its size: a target
// or a storage texture, which the system should not move out of the
// card's memory with others, and a multisampled one, whose alignment is
// 4 MiB.
MRHI_NODISCARD static bool IsApart(const D3D12_RESOURCE_DESC* desc)
{
    const D3D12_RESOURCE_FLAGS written = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                         D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL |
                                         D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    return desc->Dimension != D3D12_RESOURCE_DIMENSION_BUFFER &&
           ((desc->Flags & written) != 0 || desc->SampleDesc.Count > 1);
}

ID3D12Resource* mrhiD3d12PlaceResource(mrhiD3d12Memory* memory, const D3D12_RESOURCE_DESC* desc,
                                       mrhiD3d12Allocation* rangeOut)
{
    *rangeOut = (mrhiD3d12Allocation){0};
    if (IsApart(desc))
    {
        return nullptr;
    }
    D3D12_RESOURCE_ALLOCATION_INFO needs = {0};
    (void)ID3D12Device_GetResourceAllocationInfo(memory->device, &needs, 0, 1, desc);
    // D3D12 gives a description it refuses the largest size there is.
    if (needs.SizeInBytes == 0 || needs.SizeInBytes > memory->heapBytes / 2)
    {
        return nullptr;
    }
    mrhiD3d12Pool pool = desc->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? mrhiD3d12PoolBuffers
                                                                            : mrhiD3d12PoolTextures;
    uint32_t heap = 0;
    uint64_t offset = 0;
    uint32_t node = mrhiTlsfAllocate(&memory->pools[pool].ranges, &memory->nodes, needs.SizeInBytes,
                                     needs.Alignment, &heap, &offset);
    if (node == 0)
    {
        if (!AddHeap(memory, pool))
        {
            return nullptr;
        }
        node = mrhiTlsfAllocate(&memory->pools[pool].ranges, &memory->nodes, needs.SizeInBytes,
                                needs.Alignment, &heap, &offset);
        MRHI_ASSERT(node != 0);
    }
    memory->pools[pool].empty -= memory->heaps[heap].resources == 0 ? 1 : 0;
    ++memory->heaps[heap].resources;
    const mrhiD3d12Allocation range = {.node = node, .pool = pool};
    ID3D12Resource* resource = nullptr;
    if (FAILED(ID3D12Device_CreatePlacedResource(memory->device, memory->heaps[heap].heap, offset,
                                                 desc, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                 &IID_ID3D12Resource, (void**)&resource)))
    {
        mrhiD3d12GiveRange(memory, range);
        return nullptr;
    }
    *rangeOut = range;
    return resource;
}

void mrhiD3d12GiveRange(mrhiD3d12Memory* memory, mrhiD3d12Allocation range)
{
    if (range.node == 0)
    {
        return;
    }
    mrhiD3d12HeapPool* pool = &memory->pools[range.pool];
    uint32_t node = mrhiTlsfFree(&pool->ranges, &memory->nodes, range.node);
    mrhiD3d12Block* block = &memory->heaps[memory->nodes.nodes[node - 1].block];
    if (--block->resources > 0)
    {
        return;
    }
    MRHI_ASSERT(mrhiTlsfIsBlockEmpty(&memory->nodes, node));
    if (pool->empty > 0)
    {
        mrhiTlsfRemoveBlock(&pool->ranges, &memory->nodes, node);
        ID3D12Heap_Release(block->heap);
        *block = (mrhiD3d12Block){0};
        return;
    }
    ++pool->empty;
}

void mrhiD3d12CloseMemory(mrhiD3d12Memory* memory)
{
    for (uint32_t i = 0; i < memory->heapCapacity; ++i)
    {
        if (memory->heaps[i].heap != nullptr)
        {
            ID3D12Heap_Release(memory->heaps[i].heap);
            memory->heaps[i] = (mrhiD3d12Block){0};
        }
    }
}
