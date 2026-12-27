// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The D3D12 driver's buffer transitions, seen from D3D12's side: the
// suite wraps the lists' ResourceBarrier, patching the runtime's table in
// this process, and puts it back at the end. D3D12 takes a buffer from
// the common state to its first use, and on to other reads, by itself, so
// a buffer a list only reads, or uses in one way, has no transition,
// sealed or not. One that is written and read has one at each change, on
// the graphics, compute and copy queues alike, even where a pass before
// declared a use it never made, so that the state D3D12 holds is not the
// one the driver names. A sealed buffer unsealed and written has
// one before the write, for the reads heaps made undeclared. A list that follows another starts
// again from the common state. Each frame's words are read back. A pass of
// indirect draws that read the vertex's number has no barrier, copy or
// dispatch between two draws, seen through the lists' other methods, and
// neither has one of indirect dispatches that share nothing written, while
// one whose dispatches do has a barrier before each. All
// under the debug layer, whose errors fail the suite. Skipped without it, as
// the lists' calls may not be seen then; and where there is no D3D12 adapter,
// unless MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "guarded_run.h"
#include "test_harness.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "shaders/triangle_container.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef void(STDMETHODCALLTYPE* BarrierFn)(ID3D12GraphicsCommandList*, UINT,
                                           const D3D12_RESOURCE_BARRIER*);

typedef void(STDMETHODCALLTYPE* CopyFn)(ID3D12GraphicsCommandList*, ID3D12Resource*, UINT64,
                                        ID3D12Resource*, UINT64, UINT64);
typedef void(STDMETHODCALLTYPE* DispatchFn)(ID3D12GraphicsCommandList*, UINT, UINT, UINT);
typedef void(STDMETHODCALLTYPE* IndirectFn)(ID3D12GraphicsCommandList*, ID3D12CommandSignature*,
                                            UINT, ID3D12Resource*, UINT64, ID3D12Resource*, UINT64);

static ID3D12GraphicsCommandListVtbl* s_listTable;
static BarrierFn s_barrier;
static CopyFn s_copy;
static DispatchFn s_dispatch;
static IndirectFn s_indirect;
// The indirect draws or dispatches a frame recorded, how many a pass has,
// the barriers, copies and dispatches since the last of them, those that
// lay between two of one pass, all dispatches, and what came before each of
// the first draws or dispatches.
static uint32_t s_draws;
static uint32_t s_perPass;
static uint32_t s_since;
static uint32_t s_between;
static uint32_t s_dispatches;
static uint32_t s_before[RUN_ALL];

// The single draws of a pass, half from each of two buffers, and the calls
// they take with the two multi-draws after them: one for all the single
// ones, whose records the driver writes again one after another.
#define DRAWS      8
#define PASS_CALLS 3

// The buffers' transitions recorded in a frame, by the kind of list.
static uint32_t s_moved[4];

static void STDMETHODCALLTYPE Barrier(ID3D12GraphicsCommandList* list, UINT count,
                                      const D3D12_RESOURCE_BARRIER* barriers)
{
    ++s_since;
    for (UINT i = 0; i < count; ++i)
    {
        if (barriers[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
        {
            continue;
        }
        D3D12_RESOURCE_DESC desc;
        (void)ID3D12Resource_GetDesc(barriers[i].Transition.pResource, &desc);
        D3D12_COMMAND_LIST_TYPE type = ID3D12GraphicsCommandList_GetType(list);
        s_moved[type] += desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? 1 : 0;
    }
    s_barrier(list, count, barriers);
}

static void STDMETHODCALLTYPE Copy(ID3D12GraphicsCommandList* list, ID3D12Resource* destination,
                                   UINT64 to, ID3D12Resource* source, UINT64 from, UINT64 bytes)
{
    ++s_since;
    s_copy(list, destination, to, source, from, bytes);
}

static void STDMETHODCALLTYPE Dispatch(ID3D12GraphicsCommandList* list, UINT x, UINT y, UINT z)
{
    ++s_since;
    ++s_dispatches;
    s_dispatch(list, x, y, z);
}

static void STDMETHODCALLTYPE Indirect(ID3D12GraphicsCommandList* list,
                                       ID3D12CommandSignature* signature, UINT most,
                                       ID3D12Resource* arguments, UINT64 at, ID3D12Resource* counts,
                                       UINT64 countAt)
{
    s_between += s_draws % s_perPass != 0 ? s_since : 0;
    if (s_draws < RUN_ALL)
    {
        s_before[s_draws] = s_since;
    }
    s_since = 0;
    ++s_draws;
    s_indirect(list, signature, most, arguments, at, counts, countAt);
}

// Writes an entry of the table, which lies in the runtime's read-only
// data.
static void Patch(void* entry, const void* method, size_t size)
{
    DWORD old = 0;
    if (VirtualProtect(entry, size, PAGE_READWRITE, &old))
    {
        memcpy(entry, method, size);
        (void)VirtualProtect(entry, size, old, &old);
    }
}

#define PATCH(entry, method)                                                                       \
    do                                                                                             \
    {                                                                                              \
        typeof(s_listTable->entry) value = (method);                                               \
        Patch(&s_listTable->entry, &value, sizeof(value));                                         \
    } while (0)

// Wraps the table every kind of list shares, from a list made for it.
static void Hook(mrhiDevice* device)
{
    static const D3D12_COMMAND_LIST_TYPE kTypes[3] = {D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                                      D3D12_COMMAND_LIST_TYPE_COPY};
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success, "the native device");
    for (uint32_t i = 0; i < 3 && native != nullptr; ++i)
    {
        ID3D12CommandAllocator* allocator = nullptr;
        ID3D12GraphicsCommandList* list = nullptr;
        CHECK(SUCCEEDED(ID3D12Device_CreateCommandAllocator((ID3D12Device*)native, kTypes[i],
                                                            &IID_ID3D12CommandAllocator,
                                                            (void**)&allocator)) &&
                  SUCCEEDED(ID3D12Device_CreateCommandList(
                      (ID3D12Device*)native, 0, kTypes[i], allocator, nullptr,
                      &IID_ID3D12GraphicsCommandList, (void**)&list)),
              "a list of each kind");
        if (list != nullptr)
        {
            ID3D12GraphicsCommandListVtbl* table = (ID3D12GraphicsCommandListVtbl*)list->lpVtbl;
            CHECK(s_listTable == nullptr || s_listTable == table, "one table for every kind");
            s_listTable = table;
            (void)ID3D12GraphicsCommandList_Close(list);
            (void)ID3D12GraphicsCommandList_Release(list);
        }
        if (allocator != nullptr)
        {
            (void)ID3D12CommandAllocator_Release(allocator);
        }
    }
    if (s_listTable != nullptr)
    {
        s_barrier = s_listTable->ResourceBarrier;
        s_copy = s_listTable->CopyBufferRegion;
        s_dispatch = s_listTable->Dispatch;
        s_indirect = s_listTable->ExecuteIndirect;
        PATCH(ResourceBarrier, Barrier);
        PATCH(CopyBufferRegion, Copy);
        PATCH(Dispatch, Dispatch);
        PATCH(ExecuteIndirect, Indirect);
    }
}

// What a pass does with the buffer, beside what it declares.
typedef enum Act
{
    Act_None,
    Act_Write,
    Act_Clear,
    Act_Read,
} Act;

typedef struct Step
{
    mrhiPassClass passClass;
    mrhiAccessKind kinds[2];
    Act act;
} Step;

#define STEPS 6

// A frame's passes, up to the first that declares nothing, and the transitions its
// direct, compute and copy lists take.
typedef struct Frame
{
    const char* name;
    Step steps[STEPS];
    uint32_t direct;
    uint32_t compute;
    uint32_t copy;
} Frame;

#define COPIED  mrhi_accessCopySource
#define WRITTEN mrhi_accessCopyDestination
#define VERTEX  mrhi_accessVertex
#define INDEX   mrhi_accessIndex
#define DRAW    mrhi_passGraphics
#define MOVE    mrhi_passTransfer
#define BESIDE  mrhi_passAsyncCompute

static const Frame kFrames[] = {
    {"reads of several kinds, apart and together",
     {{DRAW, {VERTEX}, Act_None},
      {DRAW, {COPIED}, Act_Read},
      {DRAW, {INDEX, VERTEX}, Act_None},
      {DRAW, {COPIED, INDEX}, Act_Read}},
     0,
     0,
     0},
    {"written, then read", {{DRAW, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}}, 1, 0, 0},
    {"written, then read in two ways",
     {{DRAW, {WRITTEN}, Act_Write}, {DRAW, {VERTEX}, Act_None}, {DRAW, {COPIED}, Act_Read}},
     2,
     0,
     0},
    {"declared for two reads, used for one, then written",
     {{DRAW, {VERTEX, COPIED}, Act_Read}, {DRAW, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}},
     2,
     0,
     0},
    {"declared for reads never made, then written",
     {{DRAW, {VERTEX, INDEX}, Act_None}, {DRAW, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}},
     2,
     0,
     0},
    {"declared for a write never made, then read",
     {{DRAW, {WRITTEN}, Act_None}, {DRAW, {COPIED}, Act_Read}},
     1,
     0,
     0},
    {"written and read on the copy queue",
     {{MOVE, {WRITTEN}, Act_Write}, {MOVE, {COPIED}, Act_Read}},
     0,
     0,
     1},
    {"written in a transfer pass, read on the graphics queue, where both run",
     {{MOVE, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}},
     1,
     0,
     0},
    {"written on the compute queue, read on the graphics queue",
     {{BESIDE, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}},
     0,
     0,
     0},
    {"cleared on the compute queue, read on the graphics queue",
     {{BESIDE, {WRITTEN}, Act_Clear}, {DRAW, {COPIED}, Act_Read}},
     0,
     2,
     0},
    {"written on the graphics queue, cleared on the compute queue, read on the first",
     {{DRAW, {WRITTEN}, Act_Write}, {BESIDE, {WRITTEN}, Act_Clear}, {DRAW, {COPIED}, Act_Read}},
     0,
     2,
     0},
};

#define WORDS 16

// Runs a frame over the buffer, and checks its transitions and the words
// each read finds. Every frame writes words of its own. To unseal, the
// frame has a pass that declares nothing before it unseals the buffer.
static void Run(mrhiDevice* device, mrhiBufferId object, const Frame* shape, bool unseal,
                uint32_t* word)
{
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId buffer = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportBuffer(device, object, &buffer) == mrhi_success,
          "a frame of the buffer");
    mrhiPassDef unaware = mrhiDefaultPassDef();
    unaware.neverCull = true;
    mrhiPassId before = {0};
    CHECK(!unseal || (mrhiAddPass(device, &unaware, &before) == mrhi_success &&
                      mrhiResource_Unseal(device, buffer) == mrhi_success),
          "unsealed after a pass");
    mrhiPassId passes[STEPS] = {{0}};
    uint32_t count = 0;
    for (; count < STEPS && shape->steps[count].kinds[0] != 0; ++count)
    {
        const Step* step = &shape->steps[count];
        mrhiAccess accesses[2];
        mrhiPassDef def = mrhiDefaultPassDef();
        def.passClass = step->passClass;
        def.neverCull = true;
        def.accesses = accesses;
        for (; def.accessCount < 2 && step->kinds[def.accessCount] != 0; ++def.accessCount)
        {
            accesses[def.accessCount] = (mrhiAccess){
                .resource = buffer,
                .kind = step->kinds[def.accessCount],
                .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
            };
        }
        CHECK(mrhiAddPass(device, &def, &passes[count]) == mrhi_success, shape->name);
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiRequestId reads[STEPS] = {{0}};
    uint32_t found[STEPS] = {0};
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t words[WORDS];
        mrhiPassId pass = passes[i];
        bool done = mrhiPass_Begin(device, pass) == mrhi_success;
        switch (shape->steps[i].act)
        {
        case Act_Write:
            ++*word;
            for (uint32_t w = 0; w < WORDS; ++w)
            {
                words[w] = *word;
            }
            done = done && mrhiPass_WriteBuffer(device, pass, buffer, 0, words, sizeof(words)) ==
                               mrhi_success;
            break;
        case Act_Clear:
            *word = 0;
            done = done &&
                   mrhiPass_ClearBuffer(device, pass, buffer, 0, sizeof(words)) == mrhi_success;
            break;
        case Act_Read:
            found[i] = *word;
            done = done && mrhiPass_ReadBuffer(device, pass, buffer, 0, sizeof(words), &reads[i]) ==
                               mrhi_success;
            break;
        case Act_None:
            break;
        }
        CHECK(done && mrhiPass_End(device, pass) == mrhi_success, shape->name);
    }
    memset(s_moved, 0, sizeof(s_moved));
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "the frame finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
    uint32_t direct = s_moved[D3D12_COMMAND_LIST_TYPE_DIRECT];
    uint32_t compute = s_moved[D3D12_COMMAND_LIST_TYPE_COMPUTE];
    uint32_t copy = s_moved[D3D12_COMMAND_LIST_TYPE_COPY];
    if (direct != shape->direct || compute != shape->compute || copy != shape->copy)
    {
        printf("%s: %u graphics, %u compute, %u copy transitions\n", shape->name, direct, compute,
               copy);
        CHECK(false, "the transitions the frame needs");
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t got[WORDS] = {0};
        size_t taken = 0;
        CHECK(shape->steps[i].act != Act_Read ||
                  (mrhiRequest_TakeReadback(device, reads[i], got, sizeof(got), &taken) ==
                       mrhi_success &&
                   taken == sizeof(got) && got[0] == found[i] && got[WORDS - 1] == found[i]),
              shape->name);
    }
}

static void CheckBuffer(mrhiDevice* device)
{
    static const Frame kFirst = {"the first frame", {{DRAW, {WRITTEN}, Act_Write}}, 0, 0, 0};
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = WORDS * sizeof(uint32_t);
    def.usage =
        mrhi_bufferVertex | mrhi_bufferIndex | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, &def, &buffer) == mrhi_success, "a buffer");
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId resource = {0};
    mrhiRequestId token = {0};
    // The library clears a new buffer in the first frame that has it.
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &resource) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "a new buffer cleared");
    uint32_t word = 0;
    Run(device, buffer, &kFirst, false, &word);
    for (uint32_t i = 0; i < 2 * sizeof(kFrames) / sizeof(kFrames[0]); ++i)
    {
        Run(device, buffer, &kFrames[i % (sizeof(kFrames) / sizeof(kFrames[0]))], false, &word);
    }
    mrhiFeatures features;
    CHECK(mrhiDevice_GetFeatures(device, &features) == mrhi_success, "the features");
    if (!features.bindlessSampling)
    {
        CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success, "the buffer ended");
        return;
    }
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &resource) == mrhi_success &&
              mrhiResource_Seal(device, resource) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "sealed");
    static const Frame kSealed = {
        "sealed", {{DRAW, {VERTEX}, Act_None}, {DRAW, {INDEX, VERTEX}, Act_None}}, 0, 0, 0};
    Run(device, buffer, &kSealed, false, &word);
    // The pass before may have read it through a heap, which nothing
    // declares, so the write after it waits for that read.
    static const Frame kUnsealed = {"unsealed after a pass, then written",
                                    {{DRAW, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}},
                                    2,
                                    0,
                                    0};
    Run(device, buffer, &kUnsealed, true, &word);
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success, "the buffer ended");
}

// Whether the triangle's pipeline, whose vertex entry reads the vertex's
// number, was made.
static bool MakeTriangle(mrhiDevice* device, mrhiShaderId* shaderOut,
                         mrhiGraphicsPipelineId* pipelineOut)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_triangleContainer;
    shaderDef.byteCount = sizeof(s_triangleContainer);
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    def.colorTargetCount = 1;
    mrhiRequestId request = {0};
    mrhiDeviceNotification record;
    bool made = mrhiCreateShader(device, &shaderDef, shaderOut) == mrhi_success;
    def.shader = *shaderOut;
    return made &&
           mrhiCreateGraphicsPipeline(device, &def, pipelineOut, &request) == mrhi_success &&
           mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
           record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success;
}

static void ClearCounts(void)
{
    s_draws = 0;
    s_since = 0;
    s_between = 0;
    s_dispatches = 0;
}

// Two passes of indirect dispatches: those of the first share nothing and
// take no barrier, those of the second each wait for the one before by one,
// and the driver's own work comes before a pass's first.
static void CheckDispatches(mrhiDevice* device)
{
    s_perPass = RUN_DISPATCHES;
    CheckGuardedRun(device, ClearCounts);
    CHECK(s_draws == RUN_ALL, "every dispatch recorded");
    CheckRunWaits(s_before);
}

static mrhiResourceId Import(mrhiDevice* device, mrhiBufferId buffer)
{
    mrhiResourceId resource = {0};
    CHECK(mrhiImportBuffer(device, buffer, &resource) == mrhi_success, "a buffer imported");
    return resource;
}

// Submits the open frame and waits for it.
static void FinishFrame(mrhiDevice* device)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "the frame finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
}

static mrhiBufferId MakeArguments(mrhiDevice* device, const mrhiBufferDef* def)
{
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, def, &buffer) == mrhi_success, "a buffer of arguments");
    return buffer;
}

static void WriteArguments(mrhiDevice* device, mrhiPassId pass, const mrhiResourceId* buffers,
                           const void* bytes, size_t size)
{
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_WriteBuffer(device, pass, buffers[0], 0, bytes, size) == mrhi_success &&
              mrhiPass_WriteBuffer(device, pass, buffers[1], 0, bytes, size) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "written");
}

// Two passes of indirect draws and multi-draws from two buffers, whose
// vertex entry reads the vertex's number: the driver's own work for a
// pass's draws comes before the first. It writes the records of every draw
// again, in dispatches; those of sealed buffers, written a frame before,
// as well.
static void CheckDraws(mrhiDevice* device, bool sealed)
{
    mrhiShaderId shader = {0};
    mrhiGraphicsPipelineId pipeline = {0};
    CHECK(MakeTriangle(device, &shader, &pipeline), "a pipeline reading the vertex's number");
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    static const uint32_t kArguments[DRAWS][4] = {{3, 1, 0, 0}, {3, 1, 0, 0}, {3, 1, 0, 0},
                                                  {3, 1, 0, 0}, {3, 1, 0, 0}, {3, 1, 0, 0},
                                                  {3, 1, 0, 0}, {3, 1, 0, 0}};
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = sizeof(kArguments);
    bufferDef.usage = mrhi_bufferIndirect | mrhi_bufferCopyDestination;
    const mrhiBufferId lasting[2] = {MakeArguments(device, &bufferDef),
                                     MakeArguments(device, &bufferDef)};
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 8;
    targetDef.height = 8;
    mrhiResourceId buffers[2] = {{0}};
    mrhiResourceId target = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    buffers[0] = Import(device, lasting[0]);
    buffers[1] = Import(device, lasting[1]);
    mrhiAccess accesses[2];
    for (uint32_t i = 0; i < 2; ++i)
    {
        accesses[i] = (mrhiAccess){
            .resource = buffers[i],
            .kind = mrhi_accessCopyDestination,
            .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
        };
    }
    mrhiPassDef writeDef = mrhiDefaultPassDef();
    writeDef.passClass = mrhi_passTransfer;
    writeDef.accesses = accesses;
    writeDef.accessCount = 2;
    mrhiPassId write = {0};
    CHECK(mrhiAddPass(device, &writeDef, &write) == mrhi_success, "a pass writing them");
    if (sealed)
    {
        CHECK(mrhiResource_Seal(device, buffers[0]) == mrhi_success &&
                  mrhiResource_Seal(device, buffers[1]) == mrhi_success &&
                  mrhiDevice_CompileFrame(device) == mrhi_success,
              "sealed at the frame's end");
        WriteArguments(device, write, buffers, kArguments, sizeof(kArguments));
        FinishFrame(device);
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "the next frame");
        buffers[0] = Import(device, lasting[0]);
        buffers[1] = Import(device, lasting[1]);
        accesses[0].resource = buffers[0];
        accesses[1].resource = buffers[1];
    }
    CHECK(mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success, "a target");
    accesses[0].kind = mrhi_accessIndirect;
    accesses[1].kind = mrhi_accessIndirect;
    mrhiPassDef drawDef = mrhiDefaultPassDef();
    drawDef.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = mrhi_loadClear};
    drawDef.colorTargetCount = 1;
    drawDef.accesses = accesses;
    drawDef.accessCount = 2;
    drawDef.neverCull = true;
    mrhiPassId draws[2] = {{0}};
    CHECK(mrhiAddPass(device, &drawDef, &draws[0]) == mrhi_success &&
              mrhiAddPass(device, &drawDef, &draws[1]) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "two passes drawing from them");
    if (!sealed)
    {
        WriteArguments(device, write, buffers, kArguments, sizeof(kArguments));
    }
    for (uint32_t p = 0; p < 2; ++p)
    {
        static const float kRed[4] = {1.0f, 0.0f, 0.0f, 1.0f};
        bool drawn = mrhiPass_Begin(device, draws[p]) == mrhi_success &&
                     mrhiPass_SetGraphicsPipeline(device, draws[p], pipeline) == mrhi_success &&
                     mrhiPass_SetRootBlock(device, draws[p], 0, kRed, sizeof(kRed)) == mrhi_success;
        for (uint32_t i = 0; i < DRAWS; ++i)
        {
            uint64_t at = i * sizeof(kArguments[0]);
            drawn = drawn &&
                    mrhiPass_DrawIndirect(device, draws[p], buffers[i % 2], at) == mrhi_success;
        }
        drawn = drawn &&
                mrhiPass_DrawIndirectCount(device, draws[p], buffers[0], 0, (mrhiResourceId){0}, 0,
                                           DRAWS) == mrhi_success &&
                mrhiPass_DrawIndirectCount(device, draws[p], buffers[1], 0, (mrhiResourceId){0}, 0,
                                           DRAWS) == mrhi_success;
        CHECK(drawn && mrhiPass_End(device, draws[p]) == mrhi_success, "drawn");
    }
    ClearCounts();
    s_perPass = PASS_CALLS;
    FinishFrame(device);
    CHECK(s_draws == 2 * PASS_CALLS, "the single draws of a pass in one call");
    CHECK(s_listTable == nullptr || s_dispatches >= 2, "each pass's records written again");
    if (s_between != 0)
    {
        printf("%u barriers, copies and dispatches between draws\n", s_between);
        CHECK(false, "a pass's own work before its first draw");
    }
    CHECK(mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success &&
              mrhiDestroyBuffer(device, lasting[0]) == mrhi_success &&
              mrhiDestroyBuffer(device, lasting[1]) == mrhi_success,
          "destroyed");
}

static mrhiDevice* OpenDevice(mrhiInstance* instance)
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    size_t count = 0;
    if (mrhiInstance_RequestAdapters(instance, &request, &searched) != mrhi_success ||
        mrhiInstance_TakeNotification(instance, &record) != mrhi_success ||
        mrhiInstance_GetAdapters(instance, &def.adapter, 1, &count) != mrhi_success || count == 0)
    {
        return nullptr;
    }
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, def.adapter, &features) == mrhi_success,
          "the adapter's features");
    def.features.bindlessSampling = features.bindlessSampling;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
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
    if (!mrhiTestD3d12Layer() && mrhiTestD3d12Errors() == 0)
    {
        printf("skip: no debug layer (MAUL_RHI_D3D12_DEBUG), which shows the calls counted\n");
        return 77; // hygiene: its counts need the layer; CI fails any skipped test
    }
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiDevice* device = instance != nullptr ? OpenDevice(instance) : nullptr;
    if (device != nullptr)
    {
        Hook(device);
        CheckBuffer(device);
        CheckDraws(device, false);
        mrhiFeatures features;
        CHECK(mrhiDevice_GetFeatures(device, &features) == mrhi_success, "the features");
        if (features.bindlessSampling)
        {
            CheckDraws(device, true);
        }
        CheckDispatches(device);
        if (s_listTable != nullptr)
        {
            PATCH(ResourceBarrier, s_barrier);
            PATCH(CopyBufferRegion, s_copy);
            PATCH(Dispatch, s_dispatch);
            PATCH(ExecuteIndirect, s_indirect);
        }
        mrhiDestroyDevice(device);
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
