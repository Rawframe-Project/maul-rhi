// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// What a program is told of each kind of object a native driver's API
// refuses, for a suite that wraps that API: mrhi_errorMemory where the API
// says that there was no memory, and mrhi_errorPlatform where it says
// anything else, never that a limit of the program's was reached. Each call
// then runs as if nothing had been.

#ifndef MAUL_RHI_TEST_REFUSED_CALLS_H
#define MAUL_RHI_TEST_REFUSED_CALLS_H

#include "test_harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "shaders/noop_container.h"

// What the wrapped API answers every call that makes something.
typedef enum Refusing
{
    RefusingNone,
    RefusingMemory,
    RefusingOther,
} Refusing;

// A pipeline's outcome: the call's, or the answer it was given.
static mrhiResult PipelineOutcome(mrhiDevice* device, mrhiResult status)
{
    mrhiDeviceNotification record = {0};
    if (status != mrhi_success)
    {
        return status;
    }
    CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady,
          "the pipeline's answer");
    return record.outcome;
}

static mrhiShaderId RefusedShader(mrhiDevice* device, mrhiResult* statusOut)
{
    mrhiShaderDef def = mrhiDefaultShaderDef();
    def.bytes = s_noopContainer;
    def.byteCount = sizeof(s_noopContainer);
    mrhiShaderId shader = {0};
    *statusOut = mrhiCreateShader(device, &def, &shader);
    return shader;
}

static mrhiResult RefusedBuffer(mrhiDevice* device)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 65536;
    def.usage = mrhi_bufferStorage;
    mrhiBufferId buffer = {0};
    mrhiResult status = mrhiCreateBuffer(device, &def, &buffer);
    CHECK(status != mrhi_success || mrhiDestroyBuffer(device, buffer) == mrhi_success, "a buffer");
    return status;
}

// One that lies with others, and one the drivers give memory of its own.
static mrhiResult RefusedTexture(mrhiDevice* device, mrhiTextureUsage usage)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.usage = usage;
    mrhiTextureId texture = {0};
    mrhiResult status = mrhiCreateTexture(device, &def, &texture);
    CHECK(status != mrhi_success || mrhiDestroyTexture(device, texture) == mrhi_success,
          "a texture");
    return status;
}

static mrhiResult RefusedQueries(mrhiDevice* device)
{
    mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
    def.kind = mrhi_queryOcclusion;
    def.count = 8;
    mrhiQuerySetId set = {0};
    mrhiResult status = mrhiCreateQuerySet(device, &def, &set);
    CHECK(status != mrhi_success || mrhiDestroyQuerySet(device, set) == mrhi_success,
          "a query set");
    return status;
}

static mrhiResult RefusedCompute(mrhiDevice* device, mrhiShaderId shader, mrhiPipelineBuild build)
{
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    def.build = build;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    mrhiResult status = mrhiCreateComputePipeline(device, &def, &pipeline, &request);
    if (build == mrhi_buildByProgram)
    {
        CHECK(status == mrhi_success && mrhiComputePipeline_Build(device, pipeline) == mrhi_success,
              "built by the program, whatever comes of it");
    }
    status = PipelineOutcome(device, status);
    CHECK(pipeline.index1 == 0 || mrhiDestroyComputePipeline(device, pipeline) == mrhi_success,
          "a compute pipeline");
    return status;
}

static mrhiResult RefusedGraphics(mrhiDevice* device, mrhiShaderId shader)
{
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = shader;
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    def.colorTargetCount = 1;
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    mrhiResult status =
        PipelineOutcome(device, mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request));
    CHECK(pipeline.index1 == 0 || mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success,
          "a graphics pipeline");
    return status;
}

// A frame that declares a buffer: one refused for memory names what found
// none in a diagnostic, and one refused for another reason names nothing.
static mrhiResult RefusedFrame(mrhiDevice* device, uint64_t size, mrhiDiagnosticCode what)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success,
          "a frame with a buffer");
    const mrhiAccess use = {
        .resource = buffer,
        .kind = mrhi_accessCopyDestination,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.accesses = &use;
    passDef.accessCount = 1;
    passDef.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_ClearBuffer(device, pass, buffer, 0, 256) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "that clears it");
    mrhiRequestId token = {0};
    mrhiResult status = mrhiDevice_SubmitFrame(device, &token);
    mrhiDiagnostic said = {0};
    bool named = mrhiDevice_TakeDiagnostic(device, &said) == mrhi_success;
    CHECK(named == (status == mrhi_errorMemory) && (!named || said.code == what),
          "what found no memory named, and nothing else");
    if (status == mrhi_success)
    {
        mrhiDeviceNotification record = {0};
        CHECK(mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success &&
                  mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
                  record.outcome == mrhi_success,
              "and finished");
    }
    return status;
}

// Makes one of each on a device with a diagnostic queue, while the wrapped
// API refuses them for memory, for another reason and not at all.
static void CheckRefusedCalls(mrhiDevice* device, void (*refuse)(Refusing))
{
    static const struct
    {
        Refusing refusing;
        mrhiResult wanted;
    } kCases[] = {
        {RefusingMemory, mrhi_errorMemory},
        {RefusingOther, mrhi_errorPlatform},
        {RefusingNone, mrhi_success},
    };
    mrhiResult status = mrhi_success;
    const mrhiShaderId shader = RefusedShader(device, &status);
    CHECK(status == mrhi_success, "a shader before");
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); ++i)
    {
        const mrhiResult wanted = kCases[i].wanted;
        refuse(kCases[i].refusing);
        CHECK(RefusedBuffer(device) == wanted, "a buffer's answer");
        CHECK(RefusedTexture(device, mrhi_textureSampled) == wanted, "a texture's");
        CHECK(RefusedTexture(device, mrhi_textureRenderTarget) == wanted, "a target's");
        CHECK(RefusedQueries(device) == wanted, "a query set's");
        const mrhiShaderId other = RefusedShader(device, &status);
        CHECK(status == wanted, "a shader's");
        CHECK(status != mrhi_success || mrhiDestroyShader(device, other) == mrhi_success,
              "destroyed");
        CHECK(RefusedCompute(device, shader, mrhi_buildAtCreation) == wanted,
              "a compute pipeline's");
        CHECK(RefusedCompute(device, shader, mrhi_buildByProgram) == wanted,
              "one's that the program builds");
        CHECK(RefusedGraphics(device, shader) == wanted, "a graphics pipeline's");
        CHECK(RefusedFrame(device, UINT64_C(4) << 20, mrhi_diagnosticSubmitMemory) == wanted,
              "a frame's");
        const uint64_t ahead = UINT64_C(1) << 20;
        status = mrhiDevice_ReserveMemory(device, ahead, ahead);
        // A card may have none to spare for one that is not refused.
        CHECK(status == wanted || (wanted == mrhi_success && status == mrhi_errorMemory),
              "that of memory made ahead");
        CHECK(mrhiDevice_ReserveMemory(device, 0, 0) == mrhi_success, "given back");
    }
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "destroyed");
}

#endif // MAUL_RHI_TEST_REFUSED_CALLS_H
