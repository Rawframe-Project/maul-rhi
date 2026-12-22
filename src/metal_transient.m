// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The Metal driver's kept transients (metal_transient.h). The first use of
// new memory is dear on Metal: the system prepares it as the GPU meets it,
// which for the targets of a game's frame took a laptop's GPU 4.5 ms of
// every frame, against 0.1 ms in memory used before. So a frame's
// transients are kept, whole sets of them, and a frame takes a set no
// running frame uses, the one used last first.
//
// Between frames a set's memory is purgeable: the system may take it back
// when it runs short, as when the program is in the background, and gives
// it anew at the next use. No frame needs what it held.
//
// Nothing else is noted between two uses: the frame that had a set has
// finished, and Metal tracks each resource's uses within a queue, as the
// lanes' events do between queues.

#include "metal_transient.h"

#include "invariant.h"
#include "metal_resource.h"

// Lets the system take a resource's memory back, or no longer. A
// memoryless texture has none.
static void SetPurgeable(id object, bool purgeable)
{
    id<MTLResource> resource = object;
    if (resource.storageMode != MTLStorageModeMemoryless)
    {
        (void)[resource
            setPurgeableState:purgeable ? MTLPurgeableStateVolatile : MTLPurgeableStateNonVolatile];
    }
}

static void Release(mrhiMetalTransient* transients, uint32_t* count)
{
    for (uint32_t i = 0; i < *count; ++i)
    {
        [transients[i].object release];
        transients[i].object = nil;
    }
    *count = 0;
}

mrhiMetalTransients* mrhiMetalTakeSet(mrhiMetalTransients* sets, uint32_t count, uint64_t serial)
{
    mrhiMetalTransients* set = nullptr;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!sets[i].taken && (set == nullptr || sets[i].serial > set->serial))
        {
            set = &sets[i];
        }
    }
    MRHI_ASSERT(set != nullptr && set->usedCount == 0);
    set->taken = true;
    set->serial = serial;
    return set;
}

static id Make(id<MTLDevice> device, const mrhiDriverResource* resource)
{
    uint64_t handle = 0;
    if (resource->kind == mrhiDriverTransientBuffer)
    {
        mrhiBufferDef def = mrhiDefaultBufferDef();
        def.size = resource->size;
        def.usage = resource->usage;
        (void)mrhiMetalCreateBuffer(device, &def, &handle);
    }
    else
    {
        mrhiTextureDef def = *resource->texture;
        def.usage = resource->usage;
        (void)mrhiMetalCreateTexture(device, &def, &handle);
    }
    return handle != 0 ? mrhiMetalObject(handle) : nil;
}

// Takes a kept transient of a shape, looking from where the last one was
// found on: nil when there is none.
static id TakeKept(mrhiMetalTransients* set, const mrhiTransientShape* shape)
{
    for (uint32_t step = 0; step < set->keptCount; ++step)
    {
        uint32_t at = set->next + step;
        at = at < set->keptCount ? at : at - set->keptCount;
        mrhiMetalTransient* kept = &set->kept[at];
        if (kept->object != nil && mrhiIsSameShape(&kept->shape, shape))
        {
            id object = kept->object;
            kept->object = nil;
            SetPurgeable(object, false);
            set->next = at + 1 < set->keptCount ? at + 1 : 0;
            return object;
        }
    }
    return nil;
}

id mrhiMetalTakeTransient(mrhiMetalTransients* set, id<MTLDevice> device,
                          const mrhiDriverResource* resource)
{
    MRHI_ASSERT(set->taken && set->usedCount < set->limit);
    const mrhiTransientShape shape = mrhiShapeOfTransient(resource);
    id object = TakeKept(set, &shape);
    object = object != nil ? object : Make(device, resource);
    if (object != nil)
    {
        set->used[set->usedCount++] = (mrhiMetalTransient){.object = object, .shape = shape};
    }
    return object;
}

void mrhiMetalGiveSet(mrhiMetalTransients* set)
{
    // Those the frame left, as far as it leaves room for them, and then
    // its own.
    uint32_t count = 0;
    for (uint32_t i = 0; i < set->keptCount; ++i)
    {
        mrhiMetalTransient* kept = &set->kept[i];
        if (kept->object == nil)
        {
            continue;
        }
        if (++kept->idle >= MRHI_METAL_IDLE_FRAMES || count + set->usedCount >= set->limit)
        {
            [kept->object release];
            kept->object = nil;
            continue;
        }
        set->kept[count++] = *kept;
    }
    set->next = set->usedCount > 0 ? count : 0;
    for (uint32_t i = 0; i < set->usedCount; ++i)
    {
        SetPurgeable(set->used[i].object, true);
        set->kept[count++] = set->used[i];
        set->used[i].object = nil;
    }
    MRHI_ASSERT(count <= set->limit);
    set->keptCount = count;
    set->usedCount = 0;
    set->taken = false;
}

void mrhiMetalDropSet(mrhiMetalTransients* set)
{
    Release(set->used, &set->usedCount);
    set->taken = false;
}

void mrhiMetalTrimSets(mrhiMetalTransients* sets, uint32_t count, uint64_t serial)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!sets[i].taken && sets[i].serial + MRHI_METAL_IDLE_FRAMES <= serial)
        {
            Release(sets[i].kept, &sets[i].keptCount);
        }
    }
}

void mrhiMetalCloseSet(mrhiMetalTransients* set)
{
    Release(set->used, &set->usedCount);
    Release(set->kept, &set->keptCount);
}
