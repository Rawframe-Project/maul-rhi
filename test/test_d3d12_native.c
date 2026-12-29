// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A native pass on D3D12 (maul-rhi/d3d12.h): a texture uploaded by the
// library, overwritten by the program's own command list copying in
// texels of its own, and read back by the library, the program's texels
// coming back; pipelines dispatching and drawing on both sides of a
// native pass, after which the library records into a list of its own; new
// textures filled with ones through the device's queue before their first
// frame reading as zeros in it, whichever clear D3D12 takes; indirect
// dispatches past the workgroup limit doing nothing, as in WebGPU; a native
// pass finding a shared texture it samples first in its access's states;
// shared memory in a layout or with a flag no maker gives refused; a
// device opened in the memory of one that ended binding its own views; the
// device's native objects, and the refusals. Under the
// debug layer, whose errors fail the suite. Skipped where there is no
// D3D12 adapter, unless MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "dirty_textures.h"
#include "guarded_dispatch.h"
#include "test_harness.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/vulkan.h"
#include "shaders/noop_container.h"
#include "shaders/split_tables_container.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The texture's side, and the rows' pitch D3D12 copies from a buffer at.
#define SIZE  16
#define PITCH 256

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

// The program's side: an upload buffer of green texels and a closed
// list copying them into the texture, which a native pass's copy
// destination finds in D3D12_RESOURCE_STATE_COPY_DEST.
typedef struct Native
{
    ID3D12CommandAllocator* allocator;
    ID3D12GraphicsCommandList* list;
    ID3D12Resource* upload;
} Native;

static bool Record(ID3D12Device* device, ID3D12Resource* texture, Native* native)
{
    const D3D12_HEAP_PROPERTIES heap = {.Type = D3D12_HEAP_TYPE_UPLOAD};
    const D3D12_RESOURCE_DESC desc = {
        .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
        .Width = (UINT64)PITCH * SIZE,
        .Height = 1,
        .DepthOrArraySize = 1,
        .MipLevels = 1,
        .SampleDesc = {.Count = 1},
        .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
    };
    if (FAILED(ID3D12Device_CreateCommittedResource(device, &heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                    &IID_ID3D12Resource, (void**)&native->upload)))
    {
        return false;
    }
    uint8_t* bytes = nullptr;
    if (FAILED(ID3D12Resource_Map(native->upload, 0, nullptr, (void**)&bytes)))
    {
        return false;
    }
    for (uint32_t row = 0; row < SIZE; ++row)
    {
        for (uint32_t x = 0; x < SIZE; ++x)
        {
            uint8_t* texel = bytes + (size_t)row * PITCH + (size_t)x * 4;
            texel[0] = 0;
            texel[1] = 255;
            texel[2] = 0;
            texel[3] = 255;
        }
    }
    ID3D12Resource_Unmap(native->upload, 0, nullptr);
    if (FAILED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &IID_ID3D12CommandAllocator,
                                                   (void**)&native->allocator)) ||
        FAILED(ID3D12Device_CreateCommandList(
            device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, native->allocator, nullptr,
            &IID_ID3D12GraphicsCommandList, (void**)&native->list)))
    {
        return false;
    }
    const D3D12_TEXTURE_COPY_LOCATION to = {
        .pResource = texture,
        .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
        .SubresourceIndex = 0,
    };
    const D3D12_TEXTURE_COPY_LOCATION from = {
        .pResource = native->upload,
        .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
        .PlacedFootprint = {.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, SIZE, SIZE, 1, PITCH}},
    };
    ID3D12GraphicsCommandList_CopyTextureRegion(native->list, &to, 0, 0, 0, &from, nullptr);
    return SUCCEEDED(ID3D12GraphicsCommandList_Close(native->list));
}

static void Release(Native* native)
{
    if (native->list != nullptr)
    {
        ID3D12GraphicsCommandList_Release(native->list);
    }
    if (native->allocator != nullptr)
    {
        ID3D12CommandAllocator_Release(native->allocator);
    }
    if (native->upload != nullptr)
    {
        ID3D12Resource_Release(native->upload);
    }
}

// The frame: an upload, the program's copy, a readback; the program's
// texels must come back.
static void CheckFrame(mrhiDevice* device, mrhiTextureId texture, ID3D12GraphicsCommandList* list)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId resource = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &resource) == mrhi_success,
          "a frame with the texture");
    mrhiAccess write = Whole(resource, mrhi_accessCopyDestination);
    mrhiAccess read = Whole(resource, mrhi_accessCopySource);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.accessCount = 1;
    def.accesses = &write;
    mrhiPassId upload = {0};
    mrhiPassId native = {0};
    mrhiPassId back = {0};
    CHECK(mrhiAddPass(device, &def, &upload) == mrhi_success, "the upload");
    def.native = true;
    CHECK(mrhiAddPass(device, &def, &native) == mrhi_success, "the native pass");
    def.native = false;
    def.accesses = &read;
    CHECK(mrhiAddPass(device, &def, &back) == mrhi_success, "the readback");
    uint8_t texels[SIZE * SIZE * 4];
    memset(texels, 0x40, sizeof(texels));
    const mrhiTextureCopy whole = {.resource = resource};
    const mrhiTexelLayout layout = {.bytesPerRow = SIZE * 4, .rowsPerImage = SIZE};
    const mrhiExtent3d extent = {SIZE, SIZE, 1};
    mrhiRequestId bytes = {0};
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &whole, texels, sizeof(texels), &layout,
                                    &extent) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
    CHECK(mrhiPass_Begin(device, native) == mrhi_success &&
              mrhiPass_SetD3d12Commands(device, native, nullptr) == mrhi_errorInvalid &&
              mrhiPass_SetVulkanCommands(device, native, list) == mrhi_errorUnsupported &&
              mrhiPass_SetD3d12Commands(device, native, list) == mrhi_success &&
              mrhiPass_SetD3d12Commands(device, native, list) == mrhi_errorState &&
              mrhiPass_End(device, native) == mrhi_success,
          "the native pass given its list");
    CHECK(mrhiPass_Begin(device, back) == mrhi_success &&
              mrhiPass_ReadTexture(device, back, &whole, &extent, &bytes) == mrhi_success &&
              mrhiPass_End(device, back) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "read back and finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    uint8_t taken[sizeof(texels)] = {0};
    size_t size = 0;
    bool copied =
        mrhiRequest_TakeReadback(device, bytes, taken, sizeof(taken), &size) == mrhi_success &&
        size == sizeof(taken);
    for (size_t i = 0; copied && i < sizeof(taken); i += 4)
    {
        copied = taken[i] == 0 && taken[i + 1] == 255 && taken[i + 2] == 0 && taken[i + 3] == 255;
    }
    CHECK(copied, "the program's texels, after the upload and before the readback");
}

// Submits the open frame and waits for it, taking in its answers.
static void Finish(mrhiDevice* device)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
}

// A native pass whose first use of a shared texture in a frame samples
// it: the plan puts no barrier before it, as the texture rests in the
// state it samples in, yet the program's list, which moves it to a copy
// source and back, finds it in the shader resource states its access
// names, out of the common state D3D12 shares it in.
static void CheckSharedNative(mrhiDevice* device, ID3D12Device* native)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = SIZE;
    def.height = SIZE;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination | mrhi_textureShared;
    mrhiTextureId texture = {0};
    void* resource = nullptr;
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success &&
              mrhiTexture_GetD3d12Texture(device, texture, &resource) == mrhi_success,
          "a shared texture");
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    bool made =
        SUCCEEDED(ID3D12Device_CreateCommandAllocator(native, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      &IID_ID3D12CommandAllocator,
                                                      (void**)&allocator)) &&
        SUCCEEDED(ID3D12Device_CreateCommandList(native, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                 allocator, nullptr, &IID_ID3D12GraphicsCommandList,
                                                 (void**)&list));
    const D3D12_RESOURCE_STATES read =
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_BARRIER moves[2] = {
        {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
         .Transition = {.pResource = resource,
                        .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        .StateBefore = read,
                        .StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE}},
        {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
         .Transition = {.pResource = resource,
                        .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        .StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE,
                        .StateAfter = read}},
    };
    if (made)
    {
        ID3D12GraphicsCommandList_ResourceBarrier(list, 2, moves);
        made = SUCCEEDED(ID3D12GraphicsCommandList_Close(list));
    }
    CHECK(made && resource != nullptr, "the program's list");
    // The first frame clears the new texture; the second samples it first.
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId imported = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &imported) == mrhi_success,
          "cleared");
    Finish(device);
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &imported) == mrhi_success,
          "imported again");
    mrhiAccess sampled = Whole(imported, mrhi_accessSampled);
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.native = true;
    pass.neverCull = true;
    pass.accesses = &sampled;
    pass.accessCount = 1;
    mrhiPassId sampling = {0};
    CHECK(mrhiAddPass(device, &pass, &sampling) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "a native pass sampling it first");
    CHECK(made && mrhiPass_Begin(device, sampling) == mrhi_success &&
              mrhiPass_SetD3d12Commands(device, sampling, list) == mrhi_success &&
              mrhiPass_End(device, sampling) == mrhi_success,
          "the program's list, from the sampled states");
    Finish(device);
    if (list != nullptr)
    {
        ID3D12GraphicsCommandList_Release(list);
    }
    if (allocator != nullptr)
    {
        ID3D12CommandAllocator_Release(allocator);
    }
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "the shared texture ended");
}

// Opens a shared texture's description whose memory handle names a
// resource of the given layout and flags, made by hand in a shared heap
// of the given flags: the status the opener answers.
static mrhiResult OpenShaped(mrhiDevice* device, ID3D12Device* native,
                             const mrhiSharedTexture* exported, D3D12_TEXTURE_LAYOUT layout,
                             D3D12_RESOURCE_FLAGS flags, D3D12_HEAP_FLAGS heap)
{
    const D3D12_HEAP_PROPERTIES where = {.Type = D3D12_HEAP_TYPE_DEFAULT};
    const D3D12_RESOURCE_DESC desc = {
        .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
        .Width = SIZE,
        .Height = SIZE,
        .DepthOrArraySize = 1,
        .MipLevels = 1,
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .Layout = layout,
        .Flags = flags,
    };
    ID3D12Resource* resource = nullptr;
    HANDLE memory = nullptr;
    CHECK(SUCCEEDED(ID3D12Device_CreateCommittedResource(native, &where, heap, &desc,
                                                         D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                         &IID_ID3D12Resource, (void**)&resource)) &&
              SUCCEEDED(ID3D12Device_CreateSharedHandle(native, (ID3D12DeviceChild*)resource,
                                                        nullptr, GENERIC_ALL, nullptr, &memory)),
          "a resource shared by hand");
    D3D12_RESOURCE_ALLOCATION_INFO info = {0};
    (void)ID3D12Device_GetResourceAllocationInfo(native, &info, 0, 1, &desc);
    mrhiSharedTextureDef def = mrhiDefaultSharedTextureDef();
    def.shared = *exported;
    def.shared.memory = (uint64_t)(uintptr_t)memory;
    def.shared.bytes = info.SizeInBytes;
    def.shared.id = exported->id + 1;
    mrhiTextureId opened = {0};
    mrhiResult status =
        memory != nullptr ? mrhiImportSharedTexture(device, &def, &opened) : mrhi_errorPlatform;
    if (status == mrhi_success)
    {
        CHECK(mrhiDestroyTexture(device, opened) == mrhi_success, "the opened texture ended");
    }
    if (memory != nullptr)
    {
        CloseHandle(memory);
    }
    if (resource != nullptr)
    {
        ID3D12Resource_Release(resource);
    }
    return status;
}

// Memory a D3D12 maker never shares a texture in, behind a description
// that is right in every other field: a row-major texture across
// adapters, and one with a flag the maker does not set, are memory other
// than described, which the opener would otherwise sample as its own. The
// resource's own shape opens.
static void CheckSharedLayout(mrhiDevice* device, ID3D12Device* native)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = SIZE;
    def.height = SIZE;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination | mrhi_textureShared;
    mrhiTextureId texture = {0};
    mrhiSharedTexture exported = {0};
    bool ready = false;
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success &&
              mrhiTexture_IsSharedReady(device, texture, &ready) == mrhi_success && ready &&
              mrhiTexture_ExportShared(device, texture, &exported) == mrhi_success,
          "a shared texture exported");
    CHECK(OpenShaped(device, native, &exported, D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                     D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER,
                     D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER) ==
              mrhi_errorPlatform,
          "a row-major texture across adapters refused");
    CHECK(OpenShaped(device, native, &exported, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                     D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS,
                     D3D12_HEAP_FLAG_SHARED) == mrhi_errorPlatform,
          "a flag the maker does not set refused");
    CHECK(OpenShaped(device, native, &exported, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                     D3D12_RESOURCE_FLAG_NONE, D3D12_HEAP_FLAG_SHARED) == mrhi_success,
          "the maker's own layout and flags opened");
    CloseHandle((HANDLE)(uintptr_t)exported.memory);
    CloseHandle((HANDLE)(uintptr_t)exported.timeline);
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "the exported texture ended");
}

// Fills every subresource of a new texture with ones bytes through the
// device's queue, and waits: copies from an upload buffer, between
// transitions out of and back into the common state the library finds a
// new texture in. Whole subresources, as a depth texture takes.
static bool Dirty(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* texture)
{
    D3D12_RESOURCE_DESC desc;
    ID3D12Resource_GetDesc(texture, &desc);
    UINT count = desc.MipLevels *
                 (desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? 1 : desc.DepthOrArraySize);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[8];
    UINT64 total = 0;
    if (count > 8)
    {
        return false;
    }
    ID3D12Device_GetCopyableFootprints(device, &desc, 0, count, 0, layouts, nullptr, nullptr,
                                       &total);
    const D3D12_HEAP_PROPERTIES heap = {.Type = D3D12_HEAP_TYPE_UPLOAD};
    const D3D12_RESOURCE_DESC bufferDesc = {
        .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
        .Width = total,
        .Height = 1,
        .DepthOrArraySize = 1,
        .MipLevels = 1,
        .SampleDesc = {.Count = 1},
        .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
    };
    ID3D12Resource* upload = nullptr;
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence* fence = nullptr;
    uint8_t* bytes = nullptr;
    bool made =
        SUCCEEDED(ID3D12Device_CreateCommittedResource(
            device, &heap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr, &IID_ID3D12Resource, (void**)&upload)) &&
        SUCCEEDED(ID3D12Resource_Map(upload, 0, nullptr, (void**)&bytes)) &&
        SUCCEEDED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      &IID_ID3D12CommandAllocator,
                                                      (void**)&allocator)) &&
        SUCCEEDED(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                 allocator, nullptr, &IID_ID3D12GraphicsCommandList,
                                                 (void**)&list)) &&
        SUCCEEDED(ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence,
                                           (void**)&fence));
    if (made)
    {
        memset(bytes, 0xFF, (size_t)total);
        ID3D12Resource_Unmap(upload, 0, nullptr);
        D3D12_RESOURCE_BARRIER barrier = {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition = {.pResource = texture,
                           .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                           .StateBefore = D3D12_RESOURCE_STATE_COMMON,
                           .StateAfter = D3D12_RESOURCE_STATE_COPY_DEST},
        };
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &barrier);
        for (UINT i = 0; i < count; ++i)
        {
            const D3D12_TEXTURE_COPY_LOCATION to = {
                .pResource = texture,
                .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
                .SubresourceIndex = i,
            };
            const D3D12_TEXTURE_COPY_LOCATION from = {
                .pResource = upload,
                .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
                .PlacedFootprint = layouts[i],
            };
            ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, nullptr);
        }
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &barrier);
        ID3D12CommandList* lists[1] = {(ID3D12CommandList*)list};
        made = SUCCEEDED(ID3D12GraphicsCommandList_Close(list));
        if (made)
        {
            ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
        }
        // A null event blocks until the fence reaches the value.
        made = made && SUCCEEDED(ID3D12CommandQueue_Signal(queue, fence, 1)) &&
               SUCCEEDED(ID3D12Fence_SetEventOnCompletion(fence, 1, nullptr));
    }
    if (fence != nullptr)
    {
        ID3D12Fence_Release(fence);
    }
    if (list != nullptr)
    {
        ID3D12GraphicsCommandList_Release(list);
    }
    if (allocator != nullptr)
    {
        ID3D12CommandAllocator_Release(allocator);
    }
    if (upload != nullptr)
    {
        ID3D12Resource_Release(upload);
    }
    return made;
}

// A new texture, filled with ones before its first frame, reads as
// zeros in it.
static void CheckDirty(mrhiDevice* device, ID3D12Device* native, ID3D12CommandQueue* queue,
                       const DirtyTexture* dirty)
{
    mrhiTextureId texture = {0};
    void* resource = nullptr;
    CHECK(mrhiCreateTexture(device, &dirty->def, &texture) == mrhi_success &&
              mrhiTexture_GetD3d12Texture(device, texture, &resource) == mrhi_success &&
              Dirty(native, queue, (ID3D12Resource*)resource),
          dirty->what);
    CHECK(ReadsZerosFirst(device, texture, &dirty->def), dirty->what);
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "ended");
}

// Each new texture, compressed ones of the formats the device has among
// them, filled with ones before its first frame, reads as zeros in it.
static void CheckDirtyTextures(mrhiDevice* device, ID3D12Device* native, ID3D12CommandQueue* queue,
                               const mrhiFeatures* features)
{
    DirtyTexture textures[DIRTY_TEXTURES];
    DirtyTextures(textures);
    for (int i = 0; i < DIRTY_TEXTURES; ++i)
    {
        CheckDirty(device, native, queue, &textures[i]);
    }
    DirtyTexture compressed[DIRTY_COMPRESSED];
    DirtyCompressedTextures(compressed);
    for (int i = 0; i < DIRTY_COMPRESSED; ++i)
    {
        if (!DirtyGranted(&compressed[i].def, features))
        {
            printf("skip: %s, without the feature\n", compressed[i].what);
            continue;
        }
        CheckDirty(device, native, queue, &compressed[i]);
    }
}

// The noop kernel's compute pipeline and its draw's graphics pipeline,
// into an RGBA8 target.
static void MakePipelines(mrhiDevice* device, mrhiShaderId* shaderOut,
                          mrhiComputePipelineId* computeOut, mrhiGraphicsPipelineId* graphicsOut)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_noopContainer;
    shaderDef.byteCount = sizeof(s_noopContainer);
    CHECK(mrhiCreateShader(device, &shaderDef, shaderOut) == mrhi_success, "the shader");
    mrhiComputePipelineDef compute = mrhiDefaultComputePipelineDef();
    compute.shader = *shaderOut;
    compute.entry = "cs";
    compute.entryLength = 2;
    mrhiGraphicsPipelineDef graphics = mrhiDefaultGraphicsPipelineDef();
    graphics.shader = *shaderOut;
    graphics.vertexEntry = "vs";
    graphics.vertexEntryLength = 2;
    graphics.fragmentEntry = "fs";
    graphics.fragmentEntryLength = 2;
    graphics.colorTargets[0].format = mrhi_formatRgba8Unorm;
    graphics.colorTargetCount = 1;
    mrhiRequestId request = {0};
    mrhiDeviceNotification record;
    CHECK(mrhiCreateComputePipeline(device, &compute, computeOut, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success,
          "the compute pipeline");
    CHECK(mrhiCreateGraphicsPipeline(device, &graphics, graphicsOut, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success,
          "the graphics pipeline");
}

// A frame dispatching and drawing before and after a native pass with no
// list of the program's: the passes after it record into a new list,
// which has no root signature until the library sets each again, as the
// debug layer checks.
static void CheckRoots(mrhiDevice* device)
{
    mrhiShaderId shader = {0};
    mrhiComputePipelineId compute = {0};
    mrhiGraphicsPipelineId graphics = {0};
    MakePipelines(device, &shader, &compute, &graphics);
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = SIZE;
    targetDef.height = SIZE;
    targetDef.usage = mrhi_textureRenderTarget;
    mrhiTextureId texture = {0};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId target = {0};
    CHECK(mrhiCreateTexture(device, &targetDef, &texture) == mrhi_success &&
              mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &target) == mrhi_success,
          "a frame with a target");
    // A dispatch and a draw, the native pass, then a dispatch and a draw.
    mrhiPassId passes[5] = {{0}};
    for (uint32_t i = 0; i < 5; ++i)
    {
        mrhiPassDef def = mrhiDefaultPassDef();
        def.neverCull = true;
        def.native = i == 2;
        if (i % 3 == 1)
        {
            def.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = mrhi_loadClear};
            def.colorTargetCount = 1;
        }
        CHECK(mrhiAddPass(device, &def, &passes[i]) == mrhi_success, "a pass");
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < 5; ++i)
    {
        bool recorded = mrhiPass_Begin(device, passes[i]) == mrhi_success;
        if (i % 3 == 0)
        {
            recorded = recorded &&
                       mrhiPass_SetComputePipeline(device, passes[i], compute) == mrhi_success &&
                       mrhiPass_Dispatch(device, passes[i], 1, 1, 1) == mrhi_success;
        }
        else if (i % 3 == 1)
        {
            recorded = recorded &&
                       mrhiPass_SetGraphicsPipeline(device, passes[i], graphics) == mrhi_success &&
                       mrhiPass_Draw(device, passes[i], 3, 1, 0, 0) == mrhi_success;
        }
        CHECK(recorded && mrhiPass_End(device, passes[i]) == mrhi_success, "a pass recorded");
    }
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "submitted and finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, graphics) == mrhi_success &&
              mrhiDestroyComputePipeline(device, compute) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "the target, pipelines and shader ended");
}

static void CheckDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    // The compressed formats the adapter has, for the zeroing checks.
    mrhiFeatures granted = {0};
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &granted) == mrhi_success, "its features");
    deviceDef.features.textureCompressionBc = granted.textureCompressionBc;
    deviceDef.features.textureCompressionEtc2 = granted.textureCompressionEtc2;
    deviceDef.features.textureCompressionAstc = granted.textureCompressionAstc;
    deviceDef.features.sharedTextures = granted.sharedTextures;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    if (device == nullptr)
    {
        return;
    }
    void* native = nullptr;
    void* queue = nullptr;
    void* unused[5] = {0};
    CHECK(mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success && native != nullptr &&
              queue != nullptr,
          "the device's native objects");
    CHECK(mrhiDevice_GetVulkanDevice(device, &unused[0], &unused[1], &unused[2], &unused[3],
                                     &unused[4]) == mrhi_errorUnsupported,
          "no Vulkan objects");
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = SIZE;
    textureDef.height = SIZE;
    textureDef.usage = mrhi_textureCopySource | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    void* resource = nullptr;
    CHECK(mrhiCreateTexture(device, &textureDef, &texture) == mrhi_success &&
              mrhiTexture_GetD3d12Texture(device, texture, &resource) == mrhi_success &&
              resource != nullptr,
          "the texture's resource");
    Native recorded = {0};
    bool made = native != nullptr && resource != nullptr &&
                Record((ID3D12Device*)native, (ID3D12Resource*)resource, &recorded);
    CHECK(made, "the program's list");
    if (made)
    {
        CheckFrame(device, texture, recorded.list);
    }
    if (native != nullptr && granted.sharedTextures)
    {
        CheckSharedNative(device, (ID3D12Device*)native);
        CheckSharedLayout(device, (ID3D12Device*)native);
    }
    CheckRoots(device);
    CheckGuardedDispatch(device);
    CheckGuardedTables(device);
    CheckGuardedIndices(device);
    if (native != nullptr && queue != nullptr)
    {
        CheckDirtyTextures(device, (ID3D12Device*)native, (ID3D12CommandQueue*)queue,
                           &deviceDef.features);
    }
    Release(&recorded);
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "the texture ended");
    mrhiDestroyDevice(device);
}

// The references that D3D12's own device has left once a device is
// destroyed, with an object of each kind alive or with none.
static ULONG LeftAfter(mrhiInstance* instance, mrhiAdapterId adapter, bool alive)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success,
          "a device");
    if (native == nullptr)
    {
        mrhiDestroyDevice(device);
        return 0;
    }
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 65536;
    bufferDef.usage = mrhi_bufferStorage;
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = SIZE;
    textureDef.height = SIZE;
    textureDef.usage = mrhi_textureSampled;
    mrhiViewDef viewDef = mrhiDefaultViewDef();
    mrhiSamplerDef samplerDef = mrhiDefaultSamplerDef();
    mrhiQuerySetDef queriesDef = mrhiDefaultQuerySetDef();
    queriesDef.kind = mrhi_queryOcclusion;
    queriesDef.count = 1;
    mrhiBufferId buffer = {0};
    mrhiTextureId texture = {0};
    mrhiViewId view = {0};
    mrhiSamplerId sampler = {0};
    mrhiQuerySetId queries = {0};
    if (alive)
    {
        CHECK(mrhiCreateBuffer(device, &bufferDef, &buffer) == mrhi_success &&
                  mrhiCreateTexture(device, &textureDef, &texture) == mrhi_success &&
                  mrhiCreateSampler(device, &samplerDef, &sampler) == mrhi_success &&
                  mrhiCreateQuerySet(device, &queriesDef, &queries) == mrhi_success,
              "an object of each kind");
        viewDef.texture = texture;
        CHECK(mrhiCreateView(device, &viewDef, &view) == mrhi_success, "and a view");
    }
    ID3D12Device_AddRef((ID3D12Device*)native);
    mrhiDestroyDevice(device);
    return ID3D12Device_Release((ID3D12Device*)native);
}

// A device destroyed while an object of each kind is alive leaves none of
// them behind, each of which would keep D3D12's own device. The debug layer
// may keep a reference of its own either way.
static void CheckLeftAlive(mrhiInstance* instance, mrhiAdapterId adapter)
{
    ULONG none = LeftAfter(instance, adapter, false);
    CHECK(LeftAfter(instance, adapter, true) == none, "nothing left behind");
}

// Blocks an allocator was given back, handed out again as they are to who
// asks for as many bytes.
typedef struct Lent
{
    void* blocks[32];
    size_t sizes[32];
    uint32_t count;
    uint32_t again;
} Lent;

static void* Lend(size_t size, size_t alignment, void* context)
{
    (void)alignment;
    Lent* lent = context;
    for (uint32_t i = 0; i < lent->count; ++i)
    {
        if (lent->sizes[i] == size)
        {
            void* block = lent->blocks[i];
            --lent->count;
            lent->blocks[i] = lent->blocks[lent->count];
            lent->sizes[i] = lent->sizes[lent->count];
            ++lent->again;
            return block;
        }
    }
    return malloc(size);
}

static void TakeBack(void* block, size_t size, size_t alignment, void* context)
{
    (void)alignment;
    Lent* lent = context;
    if (block == nullptr || lent->count == 32)
    {
        free(block);
        return;
    }
    lent->blocks[lent->count] = block;
    lent->sizes[lent->count++] = size;
}

// The word a dispatch of the split_tables container writes, its input's
// plus one, from buffers and tables of a device of its own.
static uint32_t DispatchOnce(mrhiInstance* instance, const mrhiDeviceDef* def, uint32_t value)
{
    mrhiDevice* device = nullptr;
    mrhiRequestId request = {0};
    mrhiInstanceNotification opened;
    CHECK(mrhiCreateDevice(instance, def, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &opened) == mrhi_success &&
              opened.outcome == mrhi_success,
          "a device of lent memory");
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_split_tablesContainer;
    shaderDef.byteCount = sizeof(s_split_tablesContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef pipelineDef = mrhiDefaultComputePipelineDef();
    pipelineDef.shader = shader;
    pipelineDef.entry = "cs";
    pipelineDef.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiDeviceNotification record;
    CHECK(mrhiCreateComputePipeline(device, &pipelineDef, &pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a pipeline");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 256;
    bufferDef.usage = mrhi_bufferStorage | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId buffers[2] = {{0}};
    mrhiResourceId in = {0};
    mrhiResourceId out = {0};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiCreateBuffer(device, &bufferDef, &buffers[0]) == mrhi_success &&
              mrhiCreateBuffer(device, &bufferDef, &buffers[1]) == mrhi_success &&
              mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, buffers[0], &in) == mrhi_success &&
              mrhiImportBuffer(device, buffers[1], &out) == mrhi_success,
          "a frame of two buffers");
    const mrhiAccess uses[4] = {
        Whole(in, mrhi_accessCopyDestination), Whole(in, mrhi_accessStorageRead),
        Whole(out, mrhi_accessStorageWrite), Whole(out, mrhi_accessCopySource)};
    static const uint32_t first[4] = {0, 1, 3, 4};
    mrhiPassId passes[3] = {{0}};
    for (uint32_t i = 0; i < 3; ++i)
    {
        mrhiPassDef passDef = mrhiDefaultPassDef();
        passDef.accesses = &uses[first[i]];
        passDef.accessCount = first[i + 1] - first[i];
        passDef.neverCull = true;
        CHECK(mrhiAddPass(device, &passDef, &passes[i]) == mrhi_success, "a pass");
    }
    const mrhiBinding input = {.resource = in, .size = 4};
    const mrhiBinding output = {.resource = out, .size = 4};
    mrhiRequestId result = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, passes[0]) == mrhi_success &&
              mrhiPass_WriteBuffer(device, passes[0], in, 0, &value, 4) == mrhi_success &&
              mrhiPass_End(device, passes[0]) == mrhi_success &&
              mrhiPass_Begin(device, passes[1]) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, passes[1], pipeline) == mrhi_success &&
              mrhiPass_SetBindings(device, passes[1], 0, &input, 1) == mrhi_success &&
              mrhiPass_SetBindings(device, passes[1], 2, &output, 1) == mrhi_success &&
              mrhiPass_Dispatch(device, passes[1], 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, passes[1]) == mrhi_success &&
              mrhiPass_Begin(device, passes[2]) == mrhi_success &&
              mrhiPass_ReadBuffer(device, passes[2], out, 0, 4, &result) == mrhi_success &&
              mrhiPass_End(device, passes[2]) == mrhi_success,
          "recorded");
    Finish(device);
    uint32_t got = 0;
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, result, &got, sizeof(got), &taken) == mrhi_success,
          "the word read back");
    mrhiDestroyDevice(device);
    return got;
}

// Two devices one after the other in the same memory, which the second
// finds as the first left it: its first resources have the numbers the
// first's had, and its tables bind its own.
static void CheckLentMemory(mrhiInstance* instance, mrhiAdapterId adapter)
{
    Lent lent = {0};
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.allocator = (mrhiAllocator){.alloc = Lend, .free = TakeBack, .context = &lent};
    CHECK(DispatchOnce(instance, &def, 10) == 11, "the first device's word");
    lent.again = 0;
    CHECK(DispatchOnce(instance, &def, 20) == 21 && lent.again > 0, "the second device's");
    for (uint32_t i = 0; i < lent.count; ++i)
    {
        free(lent.blocks[i]);
    }
}

// The references D3D12's own device has.
static ULONG CountOf(ID3D12Device* native)
{
    ID3D12Device_AddRef(native);
    return ID3D12Device_Release(native);
}

// Searches for the best so many adapters, 0 for all: how many are listed.
static size_t SearchFor(mrhiInstance* instance, uint32_t most, mrhiAdapterId adapters[8])
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.maxAdapters = most;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    size_t count = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiInstance_GetAdapters(instance, adapters, 8, &count) == mrhi_success,
          "a search");
    return count;
}

// Opens an adapter, giving D3D12's own device: NULL on failure.
static mrhiDevice* OpenOn(mrhiInstance* instance, mrhiAdapterId adapter, ID3D12Device** nativeOut)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.diagnostics = 4;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    mrhiDevice* device = nullptr;
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success,
          "opened");
    *nativeOut = (ID3D12Device*)native;
    return device;
}

// A search for the best adapter holds the device it made there, so that
// opening it does not make it again, and lets go of it once a device is
// opened or the instance ends. A search for all holds none.
static void CheckHeld(mrhiInstance* lasting, mrhiAdapterId known)
{
    ULONG none = LeftAfter(lasting, known, false);
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "another instance");
    mrhiAdapterId adapters[8];
    CHECK(SearchFor(instance, 1, adapters) == 1, "one adapter");
    ID3D12Device* own = nullptr;
    mrhiDevice* device = OpenOn(instance, adapters[0], &own);
    if (own == nullptr)
    {
        mrhiDestroyDevice(device);
        mrhiDestroyInstance(instance);
        return;
    }
    ID3D12Device_AddRef(own);
    ULONG open = CountOf(own);
    (void)SearchFor(instance, 0, adapters);
    CHECK(CountOf(own) == open, "nothing held by a search for all");
    CHECK(SearchFor(instance, 1, adapters) == 1 && CountOf(own) == open + 1, "held by one for one");
    CHECK(SearchFor(instance, 1, adapters) == 1 && CountOf(own) == open + 1, "once, however many");
    mrhiDestroyDevice(device);
    ID3D12Device* again = nullptr;
    device = OpenOn(instance, adapters[0], &again);
    CHECK(again == own && CountOf(own) == open, "the same one opened, and held no more");
    CHECK(SearchFor(instance, 1, adapters) == 1, "held again");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    CHECK(ID3D12Device_Release(own) == none, "and gone with the instance");
}

// The software adapter of a listing: a null id when it has none.
static mrhiAdapterId SoftwareOf(mrhiInstance* instance, const mrhiAdapterId* adapters, size_t count)
{
    for (size_t i = 0; i < count; ++i)
    {
        mrhiAdapterInfo info;
        if (mrhiAdapter_GetInfo(instance, adapters[i], &info) == mrhi_success &&
            info.kind == mrhi_adapterSoftware)
        {
            return adapters[i];
        }
    }
    return (mrhiAdapterId){0};
}

// Loses a device, as a driver that hangs does, without a word to the library.
static void Remove(ID3D12Device* native)
{
    ID3D12Device5* removable = nullptr;
    if (native != nullptr &&
        SUCCEEDED(ID3D12Device_QueryInterface(native, &IID_ID3D12Device5, (void**)&removable)))
    {
        ID3D12Device5_RemoveDevice(removable);
        ID3D12Device5_Release(removable);
        CHECK(ID3D12Device_GetDeviceRemovedReason(native) != S_OK, "a lost device");
    }
}

// Loses the device of an adapter and gives it up.
static void Lose(mrhiInstance* instance, mrhiAdapterId adapter)
{
    ID3D12Device* native = nullptr;
    mrhiDevice* device = OpenOn(instance, adapter, &native);
    Remove(native);
    mrhiDestroyDevice(device);
}

// A frame whose one pass writes an indirect dispatch's counts, or dispatches by
// them: what its submission answers.
static mrhiResult SubmitCounts(mrhiDevice* device, mrhiBufferId counts,
                               mrhiComputePipelineId pipeline, bool dispatches)
{
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId resource = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, counts, &resource) == mrhi_success,
          "a frame with the counts");
    const mrhiAccess access =
        Whole(resource, dispatches ? mrhi_accessIndirect : mrhi_accessCopyDestination);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.accessCount = 1;
    def.accesses = &access;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success,
          "its pass");
    if (dispatches)
    {
        CHECK(mrhiPass_SetComputePipeline(device, pass, pipeline) == mrhi_success &&
                  mrhiPass_DispatchIndirect(device, pass, resource, 0) == mrhi_success,
              "dispatched by them");
    }
    else
    {
        const uint32_t one[3] = {1, 1, 1};
        CHECK(mrhiPass_WriteBuffer(device, pass, resource, 0, one, sizeof(one)) == mrhi_success,
              "written");
    }
    CHECK(mrhiPass_End(device, pass) == mrhi_success, "the pass ended");
    mrhiRequestId token = {0};
    return mrhiDevice_SubmitFrame(device, &token);
}

// What a compute pipeline's creation answers on a device lost a moment before,
// or the program's own build of one made in time.
static mrhiResult PipelineOfLost(mrhiDevice* device, ID3D12Device* native, bool built)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_noopContainer;
    shaderDef.byteCount = sizeof(s_noopContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader in time");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    def.build = built ? mrhi_buildByProgram : mrhi_buildAtCreation;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    if (!built)
    {
        Remove(native);
        return mrhiCreateComputePipeline(device, &def, &pipeline, &request);
    }
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline in time");
    Remove(native);
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_success, "its build ran");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        if (record.kind == mrhi_devicePipelineReady)
        {
            return record.outcome;
        }
    }
    return mrhi_empty;
}

// What one call answers on a device lost a moment before, which the library has
// not polled since.
static mrhiResult AnswerOfLost(mrhiDevice* device, ID3D12Device* native, int call)
{
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 65536;
    bufferDef.usage = mrhi_bufferIndirect | mrhi_bufferCopyDestination;
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 1024;
    textureDef.height = 1024;
    textureDef.usage = mrhi_textureSampled;
    mrhiQuerySetDef queriesDef = mrhiDefaultQuerySetDef();
    queriesDef.kind = mrhi_queryOcclusion;
    queriesDef.count = 1;
    mrhiBufferId buffer = {0};
    mrhiTextureId texture = {0};
    mrhiQuerySetId queries = {0};
    if (call < 4)
    {
        Remove(native);
        return call == 0   ? mrhiCreateBuffer(device, &bufferDef, &buffer)
               : call == 1 ? mrhiCreateTexture(device, &textureDef, &texture)
               : call == 2 ? mrhiCreateQuerySet(device, &queriesDef, &queries)
                           : mrhiDevice_ReserveMemory(device, 1 << 26, 1 << 26);
    }
    mrhiShaderId shader = {0};
    if (call == 4)
    {
        return PipelineOfLost(device, native, false);
    }
    if (call == 5)
    {
        return PipelineOfLost(device, native, true);
    }
    // The first dispatch by counts makes the buffer they are guarded in.
    const mrhiComputePipelineId pipeline =
        GuardedPipeline(device, s_noopContainer, sizeof(s_noopContainer), &shader);
    CHECK(mrhiCreateBuffer(device, &bufferDef, &buffer) == mrhi_success &&
              SubmitCounts(device, buffer, pipeline, false) == mrhi_success,
          "a frame before the loss");
    Remove(native);
    return SubmitCounts(device, buffer, pipeline, true);
}

// A call that meets the loss before a poll does says so, and not that memory or
// a budget ran out, which would have a program let go of what it holds. On the
// software adapter alone.
static void CheckLostAnswers(void)
{
    static const char* const kCalls[] = {
        "a buffer",   "a texture",          "a query set", "memory made ahead",
        "a pipeline", "a pipeline's build", "a frame"};
    const mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance to lose devices of");
    mrhiAdapterId adapters[8];
    const mrhiAdapterId adapter = SoftwareOf(instance, adapters, SearchFor(instance, 0, adapters));
    for (int call = 0; adapter.index1 != 0 && call < 7; ++call)
    {
        ID3D12Device* native = nullptr;
        mrhiDevice* device = OpenOn(instance, adapter, &native);
        if (native != nullptr)
        {
            CHECK(AnswerOfLost(device, native, call) == mrhi_errorDeviceLost, kCalls[call]);
            CHECK(mrhiDevice_GetState(device) == mrhi_deviceLost, "and the device is lost");
            mrhiDiagnostic record;
            CHECK(mrhiDevice_TakeDiagnostic(device, &record) == mrhi_empty, "no budget named");
            // The reason D3D12 has, whichever call found the loss.
            char message[MRHI_LOSS_MESSAGE_BYTES + 1] = {0};
            (void)snprintf(message, sizeof(message), "HRESULT 0x%08lX",
                           (unsigned long)ID3D12Device_GetDeviceRemovedReason(native));
            mrhiDeviceLossReport report = {0};
            CHECK(mrhiDevice_GetLossReport(device, &report) == mrhi_success &&
                      report.reason == mrhi_lossRemoved && report.messageLength > 18 &&
                      memcmp(report.message + report.messageLength - 18, message, 18) == 0,
                  "the reason of the loss");
        }
        mrhiDestroyDevice(device);
    }
    mrhiDestroyInstance(instance);
}

// A device lost while a search holds it is made anew when its own instance
// opens it; and a search for all keeps no other instance from recovering.
// On the software adapter alone.
static void CheckLostHeld(void)
{
    const mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* searching = nullptr;
    mrhiInstance* other = nullptr;
    CHECK(mrhiCreateInstance(&def, &searching) == mrhi_success &&
              mrhiCreateInstance(&def, &other) == mrhi_success,
          "two instances");
    mrhiAdapterId adapters[8];
    mrhiAdapterId there = SoftwareOf(other, adapters, SearchFor(other, 0, adapters));
    mrhiAdapterId here = SoftwareOf(searching, adapters, SearchFor(searching, 0, adapters));
    if (there.index1 != 0 && here.index1 != 0)
    {
        ID3D12Device* native = nullptr;
        Lose(other, there);
        mrhiDestroyDevice(OpenOn(other, there, &native));
        CHECK(native != nullptr, "opened again beside another's search for all");
        here = SoftwareOf(searching, adapters, SearchFor(searching, 8, adapters));
        Lose(other, there);
        mrhiDevice* device = OpenOn(searching, here, &native);
        CHECK(native != nullptr && ID3D12Device_GetDeviceRemovedReason(native) == S_OK,
              "a held one that was lost is made anew");
        mrhiDestroyDevice(device);
    }
    mrhiDestroyInstance(other);
    mrhiDestroyInstance(searching);
}

int main(void)
{
    // Before the watch, which holds a device on every adapter.
    CheckLostHeld();
    CheckLostAnswers();
    // Before the library opens a device that stays, as the debug layer needs.
    mrhiTestWatchD3d12(true);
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
    if (found)
    {
        CheckDevice(instance, adapter);
        CheckLentMemory(instance, adapter);
        CheckLeftAlive(instance, adapter);
        CheckHeld(instance, adapter);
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
