// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// What a device holds for its program: the objects alive of each kind, and
// the bytes of the buffers and textures, counted over the device's tables
// when a program asks, so that nothing is kept beside them that could go
// wrong.

#include "capabilities_core.h"
#include "device_core.h"
#include "outputs.h"

#include "generated/out_copies.h"

// Whether the object of a slot is alive: a pipeline's slot is taken a while
// longer than its id lives.
MRHI_NODISCARD static bool IsAlive(const mrhiPool* pool, uint32_t index)
{
    return (pool->generations[index] & 1u) == 1u;
}

static uint32_t Alive(const mrhiPool* pool)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < pool->capacity; ++i)
    {
        count += IsAlive(pool, i) ? 1 : 0;
    }
    return count;
}

// The bytes of a block of a format. No copy tells a depth's beside a
// stencil, which takes four as each other depth does.
static uint32_t BlockBytes(mrhiFormat format)
{
    if (!mrhiFormatHasDepth(format))
    {
        return mrhiGetFormatCopy(format, mrhi_aspectAll).bytes;
    }
    return mrhiFormatHasStencil(format) ? 5 : 4;
}

static uint64_t Halved(uint32_t size, uint32_t mip)
{
    return size >> mip > 0 ? size >> mip : 1;
}

// The bytes of a texture's texels. Its def was checked against the device's
// limits, so no product of them overflows.
static uint64_t TexelBytes(const mrhiTextureDef* def)
{
    const mrhiFormatBlock block = mrhiGetFormatBlock(def->format);
    uint64_t blocks = 0;
    for (uint32_t mip = 0; mip < def->mipLevels; ++mip)
    {
        uint64_t layers =
            def->kind == mrhi_texture3d ? Halved(def->depthOrLayers, mip) : def->depthOrLayers;
        blocks += (Halved(def->width, mip) + block.width - 1) / block.width *
                  ((Halved(def->height, mip) + block.height - 1) / block.height) * layers;
    }
    return blocks * BlockBytes(def->format) * def->sampleCount;
}

mrhiResult mrhiDevice_GetObjects(mrhiDevice* device, mrhiDeviceObjects* objectsOut)
{
    mrhiClearOutput(objectsOut, sizeof(*objectsOut));
    if (device == nullptr || objectsOut == nullptr)
    {
        return device == nullptr ? mrhi_errorInvalid
                                 : mrhiDeviceMisuse(device, mrhi_diagnosticNullArgument);
    }
    mrhiDeviceObjects objects = {
        .buffers = Alive(&device->buffers),
        .textures = Alive(&device->textures),
        .views = Alive(&device->views),
        .samplers = Alive(&device->samplers),
        .querySets = Alive(&device->querySets),
        .heaps = Alive(&device->heaps),
        .shaders = Alive(&device->shaders),
        .pipelines = Alive(&device->pipelines),
        .surfaces = Alive(&device->swapchains),
    };
    for (uint32_t i = 0; i < device->buffers.capacity; ++i)
    {
        objects.bufferBytes += IsAlive(&device->buffers, i) ? device->bufferSlots[i].size : 0;
    }
    for (uint32_t i = 0; i < device->textures.capacity; ++i)
    {
        objects.textureBytes +=
            IsAlive(&device->textures, i) ? TexelBytes(&device->textureSlots[i].def) : 0;
    }
    mrhiOutDeviceObjects(objectsOut, &objects);
    return mrhi_success;
}
