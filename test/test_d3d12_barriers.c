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
// again from the common state. Each frame's words are read back, under the debug layer, whose
// errors fail the suite. Skipped where there is no D3D12 adapter, unless MAUL_RHI_REQUIRE_D3D12 is
// set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "test_harness.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/resources.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef void(STDMETHODCALLTYPE* BarrierFn)(ID3D12GraphicsCommandList*, UINT,
                                           const D3D12_RESOURCE_BARRIER*);

static ID3D12GraphicsCommandListVtbl* s_listTable;
static BarrierFn s_barrier;
// The buffers' transitions recorded in a frame, by the kind of list.
static uint32_t s_moved[4];

static void STDMETHODCALLTYPE Barrier(ID3D12GraphicsCommandList* list, UINT count,
                                      const D3D12_RESOURCE_BARRIER* barriers)
{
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

// Writes the table's entry, which lies in the runtime's read-only data.
static void Patch(BarrierFn barrier)
{
    DWORD old = 0;
    void* entry = &s_listTable->ResourceBarrier;
    if (VirtualProtect(entry, sizeof(barrier), PAGE_READWRITE, &old))
    {
        memcpy(entry, &barrier, sizeof(barrier));
        (void)VirtualProtect(entry, sizeof(barrier), old, &old);
    }
}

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
        Patch(Barrier);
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
    {"written on the copy queue, read on the graphics queue",
     {{MOVE, {WRITTEN}, Act_Write}, {DRAW, {COPIED}, Act_Read}},
     0,
     0,
     0},
    {"cleared on the compute queue, read on the graphics queue",
     {{MOVE, {WRITTEN}, Act_Clear}, {DRAW, {COPIED}, Act_Read}},
     0,
     2,
     0},
    {"written on the graphics queue, cleared on the compute queue, read on the first",
     {{DRAW, {WRITTEN}, Act_Write}, {MOVE, {WRITTEN}, Act_Clear}, {DRAW, {COPIED}, Act_Read}},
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
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiDevice* device = instance != nullptr ? OpenDevice(instance) : nullptr;
    if (device != nullptr)
    {
        Hook(device);
        CheckBuffer(device);
        if (s_listTable != nullptr)
        {
            Patch(s_barrier);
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
