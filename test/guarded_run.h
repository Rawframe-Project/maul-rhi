// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Passes of many indirect dispatches on a native driver, for a suite that
// counts what the driver records between two of them: each writes a part
// of its own, every third has too many workgroups and writes nothing, and
// what they wrote is read back. In the first pass each binds its part, so
// that none waits for another. In the second each binds the next one's too,
// so that every one waits for the one before it. Their counts lie in two
// buffers, which take memory a smaller one held earlier in the frame, past
// its end.

#ifndef MAUL_RHI_TEST_GUARDED_RUN_H
#define MAUL_RHI_TEST_GUARDED_RUN_H

#include "test_harness.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "shaders/late_loads_container.h"

// The passes, the dispatches of each, and the bytes between two outputs.
#define RUN_PASSES     2
#define RUN_DISPATCHES 8
#define RUN_APART      256

// The dispatches of both passes.
#define RUN_ALL (RUN_PASSES * RUN_DISPATCHES)

// The bytes the passes write.
#define RUN_OUTPUT (RUN_ALL * RUN_APART)

// The place of a dispatch's counts in its buffer, past the small buffer.
#define RUN_SMALL     256
#define RUN_COUNTS(i) (RUN_SMALL + UINT64_C(12) * (i))
#define RUN_BYTES     RUN_COUNTS(RUN_DISPATCHES)

static mrhiAccess RunAccess(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

static mrhiPassId RunPass(mrhiDevice* device, const mrhiAccess* accesses, uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

// Runs the frame, after calling a function that clears the suite's counts.
static void CheckGuardedRun(mrhiDevice* device, void (*clear)(void))
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_late_loadsContainer;
    shaderDef.byteCount = sizeof(s_late_loadsContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef pipelineDef = mrhiDefaultComputePipelineDef();
    pipelineDef.shader = shader;
    pipelineDef.entry = "cs";
    pipelineDef.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    mrhiDeviceNotification record;
    CHECK(mrhiCreateComputePipeline(device, &pipelineDef, &pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success,
          "its pipeline");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef smallDef = mrhiDefaultBufferDef();
    smallDef.size = RUN_SMALL;
    mrhiBufferDef countsDef = mrhiDefaultBufferDef();
    countsDef.size = RUN_BYTES;
    mrhiBufferDef outputDef = mrhiDefaultBufferDef();
    outputDef.size = RUN_OUTPUT + RUN_APART;
    mrhiResourceId small[2] = {{0}};
    mrhiResourceId counts[2] = {{0}};
    mrhiResourceId output = {0};
    CHECK(mrhiDeclareBuffer(device, &smallDef, &small[0]) == mrhi_success &&
              mrhiDeclareBuffer(device, &smallDef, &small[1]) == mrhi_success &&
              mrhiDeclareBuffer(device, &countsDef, &counts[0]) == mrhi_success &&
              mrhiDeclareBuffer(device, &countsDef, &counts[1]) == mrhi_success &&
              mrhiDeclareBuffer(device, &outputDef, &output) == mrhi_success,
          "the buffers");
    const mrhiAccess early[2] = {RunAccess(small[0], mrhi_accessCopyDestination),
                                 RunAccess(small[1], mrhi_accessCopyDestination)};
    mrhiPassId first = RunPass(device, early, 2);
    const mrhiAccess writes[3] = {RunAccess(counts[0], mrhi_accessCopyDestination),
                                  RunAccess(counts[1], mrhi_accessCopyDestination),
                                  RunAccess(output, mrhi_accessCopyDestination)};
    mrhiPassId write = RunPass(device, writes, 3);
    const mrhiAccess uses[3] = {RunAccess(counts[0], mrhi_accessIndirect),
                                RunAccess(counts[1], mrhi_accessIndirect),
                                RunAccess(output, mrhi_accessStorageReadWrite)};
    mrhiPassId passes[RUN_PASSES];
    for (uint32_t p = 0; p < RUN_PASSES; ++p)
    {
        passes[p] = RunPass(device, uses, 3);
    }
    const mrhiAccess source = RunAccess(output, mrhi_accessCopySource);
    mrhiPassId read = RunPass(device, &source, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    uint32_t values[RUN_DISPATCHES][3];
    for (uint32_t i = 0; i < RUN_DISPATCHES; ++i)
    {
        values[i][0] = i % 3 == 2 ? 70000 : 1;
        values[i][1] = 1;
        values[i][2] = 1;
    }
    bool written = mrhiPass_Begin(device, first) == mrhi_success &&
                   mrhiPass_ClearBuffer(device, first, small[0], 0, RUN_SMALL) == mrhi_success &&
                   mrhiPass_ClearBuffer(device, first, small[1], 0, RUN_SMALL) == mrhi_success &&
                   mrhiPass_End(device, first) == mrhi_success &&
                   mrhiPass_Begin(device, write) == mrhi_success &&
                   mrhiPass_ClearBuffer(device, write, output, 0, outputDef.size) == mrhi_success;
    for (uint32_t b = 0; b < 2; ++b)
    {
        written = written && mrhiPass_WriteBuffer(device, write, counts[b], RUN_COUNTS(0), values,
                                                  sizeof(values)) == mrhi_success;
    }
    CHECK(written && mrhiPass_End(device, write) == mrhi_success, "the counts written");
    for (uint32_t p = 0; p < RUN_PASSES; ++p)
    {
        bool dispatched = mrhiPass_Begin(device, passes[p]) == mrhi_success &&
                          mrhiPass_SetComputePipeline(device, passes[p], pipeline) == mrhi_success;
        for (uint32_t i = 0; i < RUN_DISPATCHES; ++i)
        {
            const mrhiBinding binding = {
                .slot = 0,
                .resource = output,
                .offset = (p * RUN_DISPATCHES + i) * (uint64_t)RUN_APART,
                .size = p == 0 ? 32 : RUN_APART + 32,
            };
            dispatched = dispatched &&
                         mrhiPass_SetBindings(device, passes[p], 0, &binding, 1) == mrhi_success &&
                         mrhiPass_DispatchIndirect(device, passes[p], counts[i % 2],
                                                   RUN_COUNTS(i)) == mrhi_success;
        }
        CHECK(dispatched && mrhiPass_End(device, passes[p]) == mrhi_success, "dispatched");
    }
    mrhiRequestId result = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, output, 0, RUN_OUTPUT, &result) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "the output read");
    clear();
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "the frame finished");
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
    static uint32_t s_got[RUN_ALL][RUN_APART / sizeof(uint32_t)];
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, result, s_got, sizeof(s_got), &taken) == mrhi_success &&
              taken == sizeof(s_got),
          "read back");
    for (uint32_t i = 0; i < RUN_ALL; ++i)
    {
        // The entry's first word, or the zero of a dispatch that did not run.
        uint32_t wanted = i % RUN_DISPATCHES % 3 == 2 ? 0 : 301;
        CHECK(s_got[i][0] == wanted, "each dispatch's own output");
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Checks how many barriers, copies and dispatches a driver recorded right
// before each of the run's dispatches: none in the first pass and one, the
// barrier it waits by, in the second. A pass's first may have any.
[[maybe_unused]] static void CheckRunWaits(const uint32_t before[RUN_ALL])
{
    for (uint32_t i = 0; i < RUN_ALL; ++i)
    {
        uint32_t wanted = i / RUN_DISPATCHES;
        if (i % RUN_DISPATCHES != 0 && before[i] != wanted)
        {
            printf("dispatch %u of pass %u: %u barriers, copies and dispatches before it\n",
                   i % RUN_DISPATCHES, i / RUN_DISPATCHES, before[i]);
            CHECK(false, "one barrier before a dispatch that waits, none before another");
        }
    }
}

#endif // MAUL_RHI_TEST_GUARDED_RUN_H
