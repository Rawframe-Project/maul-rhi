// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A frame that Direct3D 12 has too few places for, found inside an open
// occlusion or pipeline statistics query: more samplers in one frame than a
// list may see. The frame is refused by name, and the device goes on: the
// same query is written by the next frame. Skipped where there is no D3D12
// adapter, unless MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS

#include "d3d12_debug.h"
#include "test_harness.h"

#include "maul-rhi/capabilities.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "shaders/conformance_container.h"

#include <stdio.h>
#include <stdlib.h>

// The samplers of the suite, no two alike: a list sees 2,048 at most.
#define SAMPLERS 2100
#define FEW      8

// The bytes of a statistics query's eleven counters.
#define RESULT_BYTES 88

typedef struct Scene
{
    mrhiDevice* device;
    mrhiGraphicsPipelineId pipeline;
    mrhiSamplerId samplers[SAMPLERS];
} Scene;

static Scene s_scene;

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

static mrhiPassId Pass(mrhiDevice* device, const mrhiAccess* accesses, uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

static void MakeScene(mrhiDevice* device)
{
    s_scene.device = device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_conformanceContainer;
    shaderDef.byteCount = sizeof(s_conformanceContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = shader;
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    mrhiRequestId request = {0};
    mrhiDeviceNotification record;
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &s_scene.pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success,
          "a pipeline");
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "the shader destroyed");
    bool made = true;
    for (uint32_t i = 0; i < SAMPLERS; ++i)
    {
        mrhiSamplerDef samplerDef = mrhiDefaultSamplerDef();
        samplerDef.lodMax = 1.0f + (float)i / 256.0f;
        made = made && mrhiCreateSampler(device, &samplerDef, &s_scene.samplers[i]) == mrhi_success;
    }
    CHECK(made, "samplers, no two alike");
}

// Draws count triangles inside a query of the set, each with a sampler of its
// own, and reads the query's first value: the submission's status.
static mrhiResult DrawInside(mrhiQuerySetId set, bool statistics, uint32_t count,
                             uint64_t* valueOut)
{
    mrhiDevice* device = s_scene.device;
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 1;
    textureDef.height = 1;
    mrhiResourceId color = {0};
    mrhiResourceId data = {0};
    mrhiResourceId image = {0};
    mrhiResourceId target = {0};
    mrhiResourceId result = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &color) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &data) == mrhi_success &&
              mrhiDeclareTexture(device, &textureDef, &image) == mrhi_success,
          "a frame");
    bufferDef.size = RESULT_BYTES;
    textureDef.width = 8;
    textureDef.height = 8;
    CHECK(mrhiDeclareTexture(device, &textureDef, &target) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &result) == mrhi_success,
          "its target and result");
    const mrhiAccess filled[3] = {Whole(color, mrhi_accessCopyDestination),
                                  Whole(data, mrhi_accessCopyDestination),
                                  Whole(image, mrhi_accessCopyDestination)};
    mrhiPassId fill = Pass(device, filled, 3);
    const mrhiAccess uses[3] = {Whole(color, mrhi_accessUniform),
                                Whole(data, mrhi_accessStorageReadWrite),
                                Whole(image, mrhi_accessSampled)};
    mrhiPassDef drawDef = mrhiDefaultPassDef();
    drawDef.colorTargets[0] =
        (mrhiColorTarget){.resource = target, .load = mrhi_loadClear, .store = mrhi_storeKeep};
    drawDef.colorTargetCount = 1;
    drawDef.accesses = uses;
    drawDef.accessCount = 3;
    drawDef.neverCull = true;
    drawDef.occlusionQuerySet = statistics ? (mrhiQuerySetId){0} : set;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_success, "a pass that draws");
    const mrhiAccess resolved = Whole(result, mrhi_accessQueryResolve);
    mrhiPassId resolve = Pass(device, &resolved, 1);
    const mrhiAccess copied = Whole(result, mrhi_accessCopySource);
    mrhiPassId read = Pass(device, &copied, 1);
    static const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    static const uint8_t texel[4] = {255, 255, 255, 255};
    const mrhiBinding buffers[2] = {
        {.slot = 0, .resource = color, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = data, .size = MRHI_WHOLE_SIZE},
    };
    bool drawn =
        mrhiDevice_CompileFrame(device) == mrhi_success &&
        mrhiPass_Begin(device, fill) == mrhi_success &&
        mrhiPass_WriteBuffer(device, fill, color, 0, white, sizeof(white)) == mrhi_success &&
        mrhiPass_ClearBuffer(device, fill, data, 0, MRHI_WHOLE_SIZE) == mrhi_success &&
        mrhiPass_WriteTexture(device, fill, &(mrhiTextureCopy){.resource = image}, texel,
                              sizeof(texel), &(mrhiTexelLayout){.bytesPerRow = 4},
                              &(mrhiExtent3d){1, 1, 1}) == mrhi_success &&
        mrhiPass_End(device, fill) == mrhi_success &&
        mrhiPass_Begin(device, draw) == mrhi_success &&
        (statistics ? mrhiPass_BeginStatisticsQuery(device, draw, set, 0)
                    : mrhiPass_BeginOcclusionQuery(device, draw, 0)) == mrhi_success &&
        mrhiPass_SetGraphicsPipeline(device, draw, s_scene.pipeline) == mrhi_success &&
        mrhiPass_SetRootBlock(device, draw, 0, white, sizeof(white)) == mrhi_success &&
        mrhiPass_SetBindings(device, draw, 0, buffers, 2) == mrhi_success;
    for (uint32_t i = 0; i < count && drawn; ++i)
    {
        const mrhiBinding table[2] = {
            {.slot = 0, .resource = image, .range = {.mipCount = 1, .layerCount = 1}},
            {.slot = 1, .sampler = s_scene.samplers[i]},
        };
        drawn = mrhiPass_SetBindings(device, draw, 1, table, 2) == mrhi_success &&
                mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success;
    }
    mrhiRequestId token = {0};
    mrhiRequestId value = {0};
    CHECK(drawn &&
              (statistics ? mrhiPass_EndStatisticsQuery(device, draw)
                          : mrhiPass_EndOcclusionQuery(device, draw)) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, set, 0, 1, result, 0) == mrhi_success &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, result, 0, sizeof(*valueOut), &value) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "drawn inside a query");
    mrhiResult status = mrhiDevice_SubmitFrame(device, &token);
    if (status == mrhi_success)
    {
        size_t taken = 0;
        mrhiDeviceNotification record;
        CHECK(mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
              "it finished");
        while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
        {
            CHECK(record.outcome == mrhi_success, "an answer a success");
        }
        CHECK(mrhiRequest_TakeReadback(device, value, valueOut, sizeof(*valueOut), &taken) ==
                      mrhi_success &&
                  taken == sizeof(*valueOut),
              "the query's result");
    }
    return status;
}

static void CheckRefusedInside(bool statistics)
{
    mrhiDevice* device = s_scene.device;
    mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
    def.kind = statistics ? mrhi_queryPipelineStatistics : mrhi_queryOcclusion;
    def.count = 1;
    mrhiQuerySetId set = {0};
    CHECK(mrhiCreateQuerySet(device, &def, &set) == mrhi_success, "a query set");
    uint64_t value = 0;
    CHECK(DrawInside(set, statistics, FEW, &value) == mrhi_success && value != 0, "a small frame");
    mrhiResult status = DrawInside(set, statistics, SAMPLERS, &value);
    mrhiDiagnostic said = {0};
    CHECK(status == mrhi_errorCapacity, "refused for its size, the device not lost");
    CHECK(mrhiDevice_TakeDiagnostic(device, &said) == mrhi_success &&
              said.code == mrhi_diagnosticSubmitDescriptors,
          "by name");
    value = 0;
    CHECK(DrawInside(set, statistics, FEW, &value) == mrhi_success && value != 0,
          "and the next frame's query counts");
    CHECK(mrhiDestroyQuerySet(device, set) == mrhi_success, "destroyed");
}

static mrhiDevice* Open(mrhiInstance* instance, mrhiAdapterId adapter, bool* statisticsOut)
{
    mrhiFeatures features = {0};
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "its features");
    *statisticsOut = features.pipelineStatisticsQuery;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.pipelineStatisticsQuery = features.pipelineStatisticsQuery;
    def.budgets.diagnostics = 8;
    def.budgets.samplers = SAMPLERS;
    def.budgets.frameCommandBytes = 4u << 20;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    return device;
}

int main(void)
{
    // Before the library opens a device, as the debug layer needs.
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
    if (instance != nullptr &&
        mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
        mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
        mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success && count >= 1)
    {
        // A device of its own for each, so that one lost leaves the other.
        for (int statistics = 0; statistics < 2; ++statistics)
        {
            bool counted = false;
            mrhiDevice* device = Open(instance, adapter, &counted);
            if (device != nullptr && (statistics == 0 || counted))
            {
                MakeScene(device);
                CheckRefusedInside(statistics == 1);
            }
            mrhiDestroyDevice(device);
        }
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
