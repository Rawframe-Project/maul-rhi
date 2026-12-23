// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Frames whose passes follow passes on other queues, most of them passes
// their own queue has waited for already, for the suites that count what a
// driver submits for them. Each pass that reads a buffer reads back the
// word the last pass to write it left, so a wait left out where one is
// needed shows in the words, on a GPU that runs the queues at once.

#ifndef MAUL_RHI_TEST_CROSSED_FRAME_H
#define MAUL_RHI_TEST_CROSSED_FRAME_H

#include "test_harness.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/resources.h"

#include <string.h>

#define CROSSED_BUFFERS 4
#define CROSSED_PASSES  48

// What a pass that writes every buffer writes.
#define CROSSED_ALL 255

// A pass that writes a buffer, or all of them, or reads up to two, by their
// number plus one, 0 for none.
typedef struct CrossedPass
{
    mrhiPassClass passClass;
    uint8_t writes;
    uint8_t reads[2];
} CrossedPass;

// The buffers, the word each holds, and the words the frame's passes read
// with those they should.
typedef struct CrossedFrame
{
    mrhiBufferId buffers[CROSSED_BUFFERS];
    uint32_t words[CROSSED_BUFFERS];
    uint32_t written;
    mrhiRequestId requests[CROSSED_PASSES * 2];
    uint32_t wanted[CROSSED_PASSES * 2];
    uint32_t requestCount;
} CrossedFrame;

#define CROSSED_UP(b)      {.passClass = mrhi_passTransfer, .writes = (b)}
#define CROSSED_COMPUTE(b) {.passClass = mrhi_passAsyncCompute, .writes = (b)}
#define CROSSED_DRAW(a, b)                                                                         \
    {                                                                                              \
        .passClass = mrhi_passGraphics, .reads = {(a), (b) }                                       \
    }

// A game's frame: two uploads at its start, which most of its passes read
// from, and two more between them.
static const CrossedPass kGameFrame[] = {
    CROSSED_UP(1),      CROSSED_UP(2),      CROSSED_DRAW(2, 3), CROSSED_UP(3),
    CROSSED_DRAW(3, 0), CROSSED_DRAW(2, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0),
    CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0),
    CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(2, 0),
    CROSSED_DRAW(2, 0), CROSSED_DRAW(2, 0), CROSSED_DRAW(3, 0), CROSSED_DRAW(3, 0),
    CROSSED_DRAW(3, 0), CROSSED_DRAW(4, 0), CROSSED_UP(4),      CROSSED_DRAW(4, 0),
    CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(4, 0),
    CROSSED_DRAW(4, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0),
    CROSSED_DRAW(3, 0), CROSSED_DRAW(3, 0), CROSSED_DRAW(1, 0), CROSSED_DRAW(1, 0),
    CROSSED_DRAW(1, 0), CROSSED_DRAW(4, 0), CROSSED_DRAW(4, 0), CROSSED_DRAW(4, 0),
};

// Three queues: a wait for one of them meets none for another. The first
// pass to read the first upload comes after the second compute pass ended
// its queue's list, and its queue has waited for that upload's list: it
// opens a list that waits for nothing.
static const CrossedPass kThreeQueues[] = {
    CROSSED_UP(3),      CROSSED_UP(1),      CROSSED_COMPUTE(2),
    CROSSED_DRAW(1, 2), CROSSED_DRAW(2, 0), CROSSED_COMPUTE(2),
    CROSSED_DRAW(3, 0), CROSSED_DRAW(2, 0), CROSSED_DRAW(1, 2),
};

// One upload of all that the frame reads, as at a game's start: each pass
// is the first to read one of the buffers, so each names the upload's pass.
static const CrossedPass kOneUpload[] = {
    CROSSED_UP(CROSSED_ALL), CROSSED_DRAW(1, 0), CROSSED_DRAW(2, 0),
    CROSSED_DRAW(3, 0),      CROSSED_DRAW(4, 0),
};

static void MakeCrossed(mrhiDevice* device, CrossedFrame* crossed)
{
    *crossed = (CrossedFrame){0};
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    def.usage = mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    // Imported once, so that a frame counted holds no clear of the
    // library's.
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "the clearing frame");
    for (uint32_t b = 0; b < CROSSED_BUFFERS; ++b)
    {
        mrhiResourceId resource = {0};
        CHECK(mrhiCreateBuffer(device, &def, &crossed->buffers[b]) == mrhi_success &&
                  mrhiImportBuffer(device, crossed->buffers[b], &resource) == mrhi_success,
              "a buffer");
    }
}

static mrhiPassId AddCrossed(mrhiDevice* device, const CrossedPass* pass,
                             const mrhiResourceId* resources)
{
    mrhiAccess accesses[CROSSED_BUFFERS];
    uint32_t count = 0;
    for (uint32_t b = 0; b < CROSSED_BUFFERS; ++b)
    {
        bool writes = pass->writes == b + 1 || pass->writes == CROSSED_ALL;
        if (writes || pass->reads[0] == b + 1 || pass->reads[1] == b + 1)
        {
            accesses[count++] = (mrhiAccess){
                .resource = resources[b],
                .kind = writes ? mrhi_accessCopyDestination : mrhi_accessCopySource,
                .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
            };
        }
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = pass->passClass;
    def.neverCull = true;
    def.accesses = accesses;
    def.accessCount = count;
    mrhiPassId id = {0};
    CHECK(mrhiAddPass(device, &def, &id) == mrhi_success, "a pass");
    return id;
}

// Records a frame of the passes, for the suite to submit.
static void RecordCrossed(mrhiDevice* device, CrossedFrame* crossed, const CrossedPass* passes,
                          uint32_t count)
{
    CHECK(count <= CROSSED_PASSES, "room for the passes");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId resources[CROSSED_BUFFERS] = {{0}};
    for (uint32_t b = 0; b < CROSSED_BUFFERS; ++b)
    {
        CHECK(mrhiImportBuffer(device, crossed->buffers[b], &resources[b]) == mrhi_success,
              "imported");
    }
    mrhiPassId ids[CROSSED_PASSES];
    for (uint32_t p = 0; p < count; ++p)
    {
        ids[p] = AddCrossed(device, &passes[p], resources);
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    crossed->requestCount = 0;
    for (uint32_t p = 0; p < count; ++p)
    {
        const CrossedPass* pass = &passes[p];
        bool recorded = mrhiPass_Begin(device, ids[p]) == mrhi_success;
        for (uint32_t b = 0; b < CROSSED_BUFFERS; ++b)
        {
            if (pass->writes != b + 1 && pass->writes != CROSSED_ALL)
            {
                continue;
            }
            const uint32_t word = ++crossed->written;
            crossed->words[b] = word;
            recorded = recorded && mrhiPass_WriteBuffer(device, ids[p], resources[b], 0, &word,
                                                        4) == mrhi_success;
        }
        for (uint32_t i = 0; i < 2 && pass->reads[i] != 0; ++i)
        {
            uint32_t at = crossed->requestCount++;
            crossed->wanted[at] = crossed->words[pass->reads[i] - 1];
            recorded =
                recorded && mrhiPass_ReadBuffer(device, ids[p], resources[pass->reads[i] - 1], 0, 4,
                                                &crossed->requests[at]) == mrhi_success;
        }
        CHECK(recorded && mrhiPass_End(device, ids[p]) == mrhi_success, "recorded");
    }
}

// Whether every pass of the frame, finished, read what it should.
static bool CrossedRead(mrhiDevice* device, const CrossedFrame* crossed)
{
    bool right = true;
    for (uint32_t i = 0; i < crossed->requestCount; ++i)
    {
        uint32_t word = 0;
        size_t size = 0;
        right = mrhiRequest_TakeReadback(device, crossed->requests[i], &word, sizeof(word),
                                         &size) == mrhi_success &&
                size == sizeof(word) && word == crossed->wanted[i] && right;
    }
    return right;
}

static void EndCrossed(mrhiDevice* device, const CrossedFrame* crossed)
{
    for (uint32_t b = 0; b < CROSSED_BUFFERS; ++b)
    {
        CHECK(mrhiDestroyBuffer(device, crossed->buffers[b]) == mrhi_success, "destroyed");
    }
}

#endif // MAUL_RHI_TEST_CROSSED_FRAME_H
