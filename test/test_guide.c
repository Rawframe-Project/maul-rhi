// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The C snippets of docs/user/, each as written there (tools/check_guide.py
// checks it), run on the first adapter the native drivers list: the device
// opened by OpenDevice, memory made ahead by LoadAhead, a triangle drawn and read back by
// DrawAndRead, the pixels checked. Skips without an adapter unless MAUL_RHI_REQUIRE_VULKAN is set,
// as the samples do; not built for the web, where the snippets' waits are a later frame's.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"
#include "shaders/triangle_container.h"

#include <stdio.h>
#include <stdlib.h>

// Opens a device on the best adapter, software rasterizers allowed.
// The caller destroys what it got, the device first: *deviceOut when
// not NULL, then *instanceOut when not NULL.
static bool OpenDevice(mrhiInstance** instanceOut, mrhiDevice** deviceOut)
{
    *instanceOut = NULL;
    *deviceOut = NULL;
    mrhiInstanceDef instanceDef = mrhiDefaultInstanceDef();
    if (mrhiCreateInstance(&instanceDef, instanceOut) != mrhi_success)
    {
        return false;
    }
    mrhiInstance* instance = *instanceOut;

    // Natively each answer is queued by the time the call returns; on
    // the web it comes between the page's tasks, so a page looks again
    // on a later frame.
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    request.maxAdapters = 1;
    mrhiRequestId searched;
    mrhiInstanceNotification record;
    mrhiAdapterId adapter;
    size_t count = 0;
    if (mrhiInstance_RequestAdapters(instance, &request, &searched) != mrhi_success ||
        mrhiInstance_TakeNotification(instance, &record) != mrhi_success ||
        record.outcome != mrhi_success ||
        mrhiInstance_GetAdapters(instance, &adapter, 1, &count) != mrhi_success || count == 0)
    {
        return false;
    }

    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    mrhiRequestId opened;
    if (mrhiCreateDevice(instance, &deviceDef, deviceOut, &opened) != mrhi_success)
    {
        return false;
    }
    // mrhi_instanceDeviceReady answers the opening.
    return mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
           record.kind == mrhi_instanceDeviceReady && record.outcome == mrhi_success;
}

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

// Draws a triangle in a color its pipeline's root block takes into a
// 64x64 target the frame alone holds, and reads the target back: the
// pixels answer *pixelsOut once the frame *tokenOut has finished.
static bool DrawAndRead(mrhiDevice* device, mrhiGraphicsPipelineId pipeline, const float color[4],
                        mrhiRequestId* pixelsOut, mrhiRequestId* tokenOut)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    if (mrhiDevice_BeginFrame(device, &frame) != mrhi_success)
    {
        return false;
    }

    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 64;
    targetDef.height = 64;
    mrhiResourceId target = {0};
    bool built = mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success;

    mrhiPassDef drawDef = mrhiDefaultPassDef();
    drawDef.colorTargets[0] =
        (mrhiColorTarget){.resource = target, .load = mrhi_loadClear, .store = mrhi_storeKeep};
    drawDef.colorTargetCount = 1;
    mrhiPassId draw = {0};
    built = built && mrhiAddPass(device, &drawDef, &draw) == mrhi_success;

    const mrhiAccess read = {.resource = target,
                             .kind = mrhi_accessCopySource,
                             .range = {.mipCount = 1, .layerCount = 1}};
    mrhiPassDef readDef = mrhiDefaultPassDef();
    readDef.passClass = mrhi_passTransfer;
    readDef.accesses = &read;
    readDef.accessCount = 1;
    readDef.neverCull = true;
    mrhiPassId reading = {0};
    built = built && mrhiAddPass(device, &readDef, &reading) == mrhi_success &&
            mrhiDevice_CompileFrame(device) == mrhi_success;

    const mrhiTextureCopy source = {.resource = target};
    const mrhiExtent3d extent = {64, 64, 1};
    bool recorded =
        built && mrhiPass_Begin(device, draw) == mrhi_success &&
        mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success &&
        mrhiPass_SetRootBlock(device, draw, 0, color, 4 * sizeof(float)) == mrhi_success &&
        mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
        mrhiPass_End(device, draw) == mrhi_success &&
        mrhiPass_Begin(device, reading) == mrhi_success &&
        mrhiPass_ReadTexture(device, reading, &source, &extent, pixelsOut) == mrhi_success &&
        mrhiPass_End(device, reading) == mrhi_success;
    if (!recorded)
    {
        // Nothing of the frame runs.
        (void)mrhiDevice_DropFrame(device);
        return false;
    }
    return mrhiDevice_SubmitFrame(device, tokenOut) == mrhi_success;
}

// Once, after the program's first frame compiled: what each of its
// transients holds until a pass writes it.
static void ListFills(mrhiDevice* device, const mrhiResourceId* transients,
                      const char* const* names, uint32_t count)
{
    static const char* const fills[] = {"nothing", "loud values", "zeros"};
    for (uint32_t i = 0; i < count; ++i)
    {
        mrhiResourcePlan plan;
        if (mrhiResource_GetPlan(device, transients[i], &plan) == mrhi_success)
        {
            printf("%s: %s\n", names[i], fills[plan.fill]);
        }
    }
}

// A frame with one buffer, whose fill the guide's ListFills prints.
static bool ListOne(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 16;
    mrhiResourceId buffer = {0};
    bool open = mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success &&
                mrhiDevice_CompileFrame(device) == mrhi_success;
    const char* name = "a buffer of no pass";
    ListFills(device, &buffer, &name, 1);
    return mrhiDevice_DropFrame(device) == mrhi_success && open;
}

// The pipeline of the samples' triangle, which draws in its root block's
// color.
static mrhiGraphicsPipelineId MakePipeline(Sample* sample, mrhiShaderId shader)
{
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = shader;
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    return SampleGraphics(sample, &def);
}

int main(void)
{
    Sample sample = {0};
    if (!OpenDevice(&sample.instance, &sample.device))
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_VULKAN");
        bool require = required != nullptr && required[0] != '\0';
        printf("%s: the guide's OpenDevice found no device\n", require ? "FAIL" : "skip");
        if (sample.device != nullptr)
        {
            mrhiDestroyDevice(sample.device);
        }
        if (sample.instance != nullptr)
        {
            mrhiDestroyInstance(sample.instance);
        }
        // hygiene: no device is a skip, and CI requires one
        return require ? 1 : SAMPLE_SKIPPED;
    }
    SampleCheck(&sample, LoadAhead(sample.device), "the guide's LoadAhead");
    mrhiDeviceObjects before;
    mrhiBufferDef forgotten = mrhiDefaultBufferDef();
    forgotten.size = 2048;
    forgotten.usage = mrhi_bufferStorage;
    mrhiBufferId buffer = {0};
    SampleCheck(&sample,
                mrhiDevice_GetObjects(sample.device, &before) == mrhi_success &&
                    !LeftBehind(sample.device, &before) &&
                    mrhiCreateBuffer(sample.device, &forgotten, &buffer) == mrhi_success &&
                    LeftBehind(sample.device, &before) &&
                    mrhiDestroyBuffer(sample.device, buffer) == mrhi_success &&
                    !LeftBehind(sample.device, &before),
                "the guide's LeftBehind");
    mrhiShaderId shader = SampleShader(&sample, s_triangleContainer, sizeof(s_triangleContainer));
    mrhiGraphicsPipelineId pipeline = MakePipeline(&sample, shader);
    static const float color[4] = {1.0f, 0.6f, 0.2f, 1.0f};
    mrhiRequestId pixels = {0};
    mrhiRequestId token = {0};
    static uint8_t image[64 * 64 * 4];
    if (SampleCheck(&sample, DrawAndRead(sample.device, pipeline, color, &pixels, &token),
                    "the guide's DrawAndRead") &&
        SampleWait(&sample, token) && SampleTake(&sample, pixels, image, sizeof(image)))
    {
        static const uint8_t triangle[4] = {255, 153, 51, 255};
        static const uint8_t cleared[4] = {0, 0, 0, 0};
        SampleCheck(&sample, SampleNear(&image[(32 * 64 + 32) * 4], triangle, 1),
                    "the triangle in its color");
        SampleCheck(&sample, SampleNear(&image[(4 * 64 + 4) * 4], cleared, 0),
                    "the target cleared around it");
    }
    SampleCheck(&sample, ListOne(sample.device), "the guide's ListFills");
    SampleCheck(&sample,
                mrhiDestroyGraphicsPipeline(sample.device, pipeline) == mrhi_success &&
                    mrhiDestroyShader(sample.device, shader) == mrhi_success,
                "the pipeline and shader destroyed");
    return SampleClose(&sample);
}
