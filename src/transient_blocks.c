// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A frame slot's blocks of memory (transient_blocks.h). A program's frames
// grow by small steps, as when a view turns to more of a scene, and a new
// block for all of a frame makes each of its transients again, which costs
// a game's frame milliseconds. So a block has some room, and what does not
// fit takes a further one. Blocks are not joined while they serve: that
// would make everything again too.

#include "transient_blocks.h"

#include "invariant.h"

// Blocks begin at a multiple of this, the largest alignment a transient
// has: a multisampled texture's on Direct3D 12.
#define BASE_ALIGNMENT ((uint64_t)4 << 20)

// And their bytes are a multiple of this, Direct3D 12's alignment of
// everything else.
#define SIZE_ALIGNMENT ((uint64_t)64 << 10)

// The part of a frame's bytes a block has more than it needs: little in the
// first, as most programs' frames stay as they are, and more once one grew.
#define FIRST_ROOM   16
#define FURTHER_ROOM 8

static uint64_t Rounded(uint64_t bytes)
{
    return (bytes + SIZE_ALIGNMENT - 1) & ~(SIZE_ALIGNMENT - 1);
}

static uint64_t HeldBytes(const mrhiFrameBlocks* blocks)
{
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < MRHI_FRAME_BLOCKS; ++i)
    {
        bytes += blocks->at[i].bytes;
    }
    return bytes;
}

// Takes every block away, and gives their bits.
static uint32_t ReleaseAll(mrhiFrameBlocks* blocks)
{
    uint32_t released = 0;
    for (uint32_t i = 0; i < MRHI_FRAME_BLOCKS; ++i)
    {
        released |= blocks->at[i].bytes != 0 ? 1u << i : 0u;
        blocks->at[i] = (mrhiFrameBlock){0};
    }
    blocks->loose = false;
    return released;
}

bool mrhiHasRested(uint64_t usedNs, uint64_t nowNs)
{
    return nowNs > usedNs && nowNs - usedNs >= MRHI_REST_NS;
}

bool mrhiIsPlaced(const mrhiDriverResource* resource)
{
    return resource->needed && resource->memoryBytes > 0 &&
           (resource->kind == mrhiDriverTransientTexture ||
            resource->kind == mrhiDriverTransientBuffer);
}

uint32_t mrhiFindBlock(const mrhiFrameBlocks* blocks, uint64_t offset, uint64_t bytes)
{
    for (uint32_t i = 0; i < MRHI_FRAME_BLOCKS; ++i)
    {
        const mrhiFrameBlock* block = &blocks->at[i];
        if (bytes <= block->bytes && offset >= block->base &&
            offset - block->base <= block->bytes - bytes)
        {
            return i;
        }
    }
    return MRHI_NO_BLOCK;
}

// Notes which blocks the frame uses, takes those away that rested long
// enough, and gives the range of what lies in none, empty where all fits.
static uint32_t Settle(mrhiFrameBlocks* blocks, const mrhiDriverFrame* frame, uint64_t nowNs,
                       uint64_t* baseOut, uint64_t* endOut)
{
    *baseOut = UINT64_MAX;
    *endOut = 0;
    for (uint32_t i = 0; i < frame->resourceCount; ++i)
    {
        const mrhiDriverResource* resource = &frame->resources[i];
        if (!mrhiIsPlaced(resource))
        {
            continue;
        }
        uint32_t at = mrhiFindBlock(blocks, resource->memoryOffset, resource->memoryBytes);
        if (at != MRHI_NO_BLOCK)
        {
            blocks->at[at].usedNs = nowNs;
            continue;
        }
        uint64_t end = resource->memoryOffset + resource->memoryBytes;
        *baseOut = resource->memoryOffset < *baseOut ? resource->memoryOffset : *baseOut;
        *endOut = end > *endOut ? end : *endOut;
    }
    uint32_t released = 0;
    for (uint32_t i = 0; i < MRHI_FRAME_BLOCKS; ++i)
    {
        if (blocks->at[i].bytes != 0 && mrhiHasRested(blocks->at[i].usedNs, nowNs))
        {
            released |= 1u << i;
            blocks->at[i] = (mrhiFrameBlock){0};
        }
    }
    return released;
}

mrhiBlockChange mrhiFitBlocks(mrhiFrameBlocks* blocks, const mrhiDriverFrame* frame, uint64_t nowNs)
{
    mrhiBlockChange change = {.made = MRHI_NO_BLOCK};
    const uint64_t needed = frame->memoryBytes;
    blocks->neededBytes = needed;
    bool loose = HeldBytes(blocks) / 2 > Rounded(needed + needed / FIRST_ROOM);
    blocks->looseNs = blocks->loose ? blocks->looseNs : nowNs;
    blocks->loose = loose;
    if (loose && mrhiHasRested(blocks->looseNs, nowNs))
    {
        change.released = ReleaseAll(blocks);
    }
    uint64_t base = 0;
    uint64_t end = 0;
    change.released |= Settle(blocks, frame, nowNs, &base, &end);
    if (end == 0)
    {
        return change;
    }
    uint32_t at = 0;
    while (at < MRHI_FRAME_BLOCKS && blocks->at[at].bytes != 0)
    {
        ++at;
    }
    if (at == MRHI_FRAME_BLOCKS)
    {
        change.released |= ReleaseAll(blocks);
        at = 0;
        base = 0;
        end = needed;
    }
    base &= ~(BASE_ALIGNMENT - 1);
    uint64_t room = needed / (HeldBytes(blocks) == 0 ? FIRST_ROOM : FURTHER_ROOM);
    change.made = at;
    change.leastBytes = Rounded(end - base);
    blocks->at[at] =
        (mrhiFrameBlock){.base = base, .bytes = Rounded(end - base + room), .usedNs = nowNs};
    MRHI_ASSERT(blocks->at[at].bytes >= change.leastBytes);
    return change;
}

void mrhiCountBlocks(const mrhiFrameBlocks* blocks, mrhiDeviceMemory* memoryOut)
{
    uint64_t held = HeldBytes(blocks);
    memoryOut->textureBlockBytes += held;
    memoryOut->textureUsedBytes += blocks->neededBytes < held ? blocks->neededBytes : held;
}
