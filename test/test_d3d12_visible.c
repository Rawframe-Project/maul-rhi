// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The D3D12 driver on a graphics card whose own driver bounds the
// descriptors that shaders see, of all heaps together: the suite wraps the
// device's CreateDescriptorHeap, patching the runtime's table in this
// process, and puts it back at the end. A device takes one such heap of each
// kind, whatever frames it runs at once, and those share its places: one
// frame may take most of them, and one that finds them taken waits for the
// frames before it, each dispatch still writing through its own view, also
// one of a table that did not fit before the last place, and none ever
// written past it. Where
// the card gives fewer than it asks for, it opens with fewer: frames that fit
// run, one that needs more is refused by name, also inside an open query, and
// the next runs. Where the card gives less than a
// device can do with, it does not open, and the instance tells which heap
// was refused. Without the debug layer, which makes such heaps of its own
// through the same table. Skipped where there is no D3D12 adapter, unless
// MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "guarded_run.h"
#include "test_harness.h"
#include "test_threads.h"

#include "maul-rhi/capabilities.h"
#include "maul-rhi/d3d12.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "shaders/late_loads_container.h"
#include "shaders/relay_container.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef HRESULT(STDMETHODCALLTYPE* HeapFn)(ID3D12Device*, const D3D12_DESCRIPTOR_HEAP_DESC*, REFIID,
                                           void**);
typedef void(STDMETHODCALLTYPE* ReadFn)(ID3D12Device*, ID3D12Resource*,
                                        const D3D12_SHADER_RESOURCE_VIEW_DESC*,
                                        D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* WriteFn)(ID3D12Device*, ID3D12Resource*, ID3D12Resource*,
                                         const D3D12_UNORDERED_ACCESS_VIEW_DESC*,
                                         D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* CopyFn)(ID3D12Device*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*,
                                        const UINT*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*,
                                        const UINT*, D3D12_DESCRIPTOR_HEAP_TYPE);

// The kinds of heap shaders see: views and samplers.
#define KINDS 2

// The frames that run at once.
#define AT_ONCE 3

static ID3D12DeviceVtbl* s_table;
static HeapFn s_heap;
static ReadFn s_read;
static WriteFn s_write;
static CopyFn s_copy;
// The descriptors of a kind the card gives in all, those it gave, the heaps
// they lie in, and those last asked for and refused.
static uint64_t s_most[KINDS];
static uint64_t s_given[KINDS];
static uint32_t s_heaps[KINDS];
static uint64_t s_refused;

// The places that a heap of views has past those the driver asked for, which
// it does not know of, where they start and end, and the views written there.
#define PAST 8
static SIZE_T s_pastStart;
static SIZE_T s_pastEnd;
static uint32_t s_past;

static HRESULT STDMETHODCALLTYPE Heap(ID3D12Device* device, const D3D12_DESCRIPTOR_HEAP_DESC* desc,
                                      REFIID riid, void** out)
{
    if ((desc->Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) == 0)
    {
        return s_heap(device, desc, riid, out);
    }
    int kind = desc->Type == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER ? 1 : 0;
    if (s_given[kind] + desc->NumDescriptors > s_most[kind])
    {
        s_refused = desc->NumDescriptors;
        *out = nullptr;
        return E_OUTOFMEMORY;
    }
    s_given[kind] += desc->NumDescriptors;
    ++s_heaps[kind];
    if (kind == 1)
    {
        return s_heap(device, desc, riid, out);
    }
    D3D12_DESCRIPTOR_HEAP_DESC more = *desc;
    more.NumDescriptors += PAST;
    HRESULT result = s_heap(device, &more, riid, out);
    if (SUCCEEDED(result))
    {
        D3D12_CPU_DESCRIPTOR_HANDLE start;
        (void)ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart((ID3D12DescriptorHeap*)*out,
                                                                      &start);
        const SIZE_T step = ID3D12Device_GetDescriptorHandleIncrementSize(device, desc->Type);
        s_pastStart = start.ptr + step * desc->NumDescriptors;
        s_pastEnd = s_pastStart + step * PAST;
    }
    return result;
}

static void CountPast(D3D12_CPU_DESCRIPTOR_HANDLE at)
{
    s_past += at.ptr >= s_pastStart && at.ptr < s_pastEnd ? 1 : 0;
}

static void STDMETHODCALLTYPE Read(ID3D12Device* device, ID3D12Resource* resource,
                                   const D3D12_SHADER_RESOURCE_VIEW_DESC* desc,
                                   D3D12_CPU_DESCRIPTOR_HANDLE at)
{
    CountPast(at);
    s_read(device, resource, desc, at);
}

static void STDMETHODCALLTYPE Write(ID3D12Device* device, ID3D12Resource* resource,
                                    ID3D12Resource* counter,
                                    const D3D12_UNORDERED_ACCESS_VIEW_DESC* desc,
                                    D3D12_CPU_DESCRIPTOR_HANDLE at)
{
    CountPast(at);
    s_write(device, resource, counter, desc, at);
}

// The driver copies views one by one, without a list of sizes.
static void STDMETHODCALLTYPE Copy(ID3D12Device* device, UINT toCount,
                                   const D3D12_CPU_DESCRIPTOR_HANDLE* to, const UINT* toSizes,
                                   UINT fromCount, const D3D12_CPU_DESCRIPTOR_HANDLE* from,
                                   const UINT* fromSizes, D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    for (UINT i = 0; i < toCount; ++i)
    {
        CountPast(to[i]);
    }
    s_copy(device, toCount, to, toSizes, fromCount, from, fromSizes, type);
}

static void PatchEntry(void* entry, const void* method, size_t size)
{
    DWORD old = 0;
    CHECK(VirtualProtect(entry, size, PAGE_READWRITE, &old) != 0, "the table's page writable");
    memcpy(entry, method, size);
    CHECK(VirtualProtect(entry, size, old, &old) != 0, "the table's page as before");
}

static void Patch(HeapFn heap, ReadFn read, WriteFn write, CopyFn copy)
{
    PatchEntry(&s_table->CreateDescriptorHeap, &heap, sizeof(heap));
    PatchEntry(&s_table->CreateShaderResourceView, &read, sizeof(read));
    PatchEntry(&s_table->CreateUnorderedAccessView, &write, sizeof(write));
    PatchEntry(&s_table->CopyDescriptors, &copy, sizeof(copy));
}

// Opens a device on a card that gives that many views and samplers: nullptr
// when it does not open, with what the call answered in statusOut.
static mrhiDevice* Open(mrhiInstance* instance, mrhiAdapterId adapter, uint64_t views,
                        uint64_t samplers, mrhiResult* statusOut)
{
    s_most[0] = views;
    s_most[1] = samplers;
    memset(s_given, 0, sizeof(s_given));
    memset(s_heaps, 0, sizeof(s_heaps));
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.diagnostics = 8;
    def.budgets.frameCommandBytes = 1u << 20;
    def.limits.framesInFlight = AT_ONCE;
    mrhiFeatures features = {0};
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "its features");
    def.features.pipelineStatisticsQuery = features.pipelineStatisticsQuery;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    *statusOut = mrhiCreateDevice(instance, &def, &device, &opened);
    mrhiInstanceNotification record;
    CHECK(*statusOut != mrhi_success ||
              (mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
               record.outcome == mrhi_success),
          "ready where it opened");
    return device;
}

// A pipeline whose dispatches each write a word into the part of a buffer
// that their table gives them, and the views that table holds: that part's
// alone, or two of another buffer beside it.
typedef struct Kernel
{
    mrhiShaderId shader;
    mrhiComputePipelineId pipeline;
    uint32_t views;
    uint32_t word;
} Kernel;

static Kernel MakeKernel(mrhiDevice* device, bool wide)
{
    Kernel kernel = {.views = wide ? 3 : 1, .word = wide ? 1 : 301};
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = wide ? s_relayContainer : s_late_loadsContainer;
    shaderDef.byteCount = wide ? sizeof(s_relayContainer) : sizeof(s_late_loadsContainer);
    CHECK(mrhiCreateShader(device, &shaderDef, &kernel.shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = kernel.shader;
    def.entry = wide ? "in_place" : "cs";
    def.entryLength = wide ? 8 : 2;
    mrhiRequestId request = {0};
    mrhiDeviceNotification record;
    CHECK(mrhiCreateComputePipeline(device, &def, &kernel.pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "its pipeline");
    return kernel;
}

static void DropKernel(mrhiDevice* device, const Kernel* kernel)
{
    CHECK(mrhiDestroyComputePipeline(device, kernel->pipeline) == mrhi_success &&
              mrhiDestroyShader(device, kernel->shader) == mrhi_success,
          "destroyed");
}

// A frame of dispatches submitted: its token and the request of what they
// wrote.
typedef struct TableFrame
{
    mrhiRequestId token;
    mrhiRequestId output;
    uint32_t tables;
    uint32_t word;
} TableFrame;

// More tables than the card that gives few has places for, and few enough
// for the least a frame gets.
#define MANY_TABLES 1000
#define FEW_TABLES  32

// The bytes of the other buffer of a table of three views.
#define STEPS_BYTES 16

// Submits a frame of dispatches, each writing its part of a buffer through a
// table of its own; inside a statistics query of a set, unless that is none.
static mrhiResult SubmitTables(mrhiDevice* device, const Kernel* kernel, uint32_t tables,
                               mrhiQuerySetId statistics, TableFrame* frameOut)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = (uint64_t)tables * RUN_APART;
    mrhiBufferDef stepsDef = mrhiDefaultBufferDef();
    stepsDef.size = STEPS_BYTES;
    mrhiResourceId output = {0};
    mrhiResourceId steps = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &output) == mrhi_success &&
              (kernel->views == 1 || mrhiDeclareBuffer(device, &stepsDef, &steps) == mrhi_success),
          "a frame");
    const uint32_t buffers = kernel->views > 1 ? 2 : 1;
    const mrhiAccess filled[2] = {RunAccess(output, mrhi_accessCopyDestination),
                                  RunAccess(steps, mrhi_accessCopyDestination)};
    mrhiPassId fill = RunPass(device, filled, buffers);
    const mrhiAccess uses[2] = {RunAccess(output, mrhi_accessStorageReadWrite),
                                RunAccess(steps, mrhi_accessStorageRead)};
    mrhiPassId pass = RunPass(device, uses, buffers);
    const mrhiAccess source = RunAccess(output, mrhi_accessCopySource);
    mrhiPassId read = RunPass(device, &source, 1);
    const bool counted = statistics.index1 != 0;
    bool dispatched =
        mrhiDevice_CompileFrame(device) == mrhi_success &&
        mrhiPass_Begin(device, fill) == mrhi_success &&
        mrhiPass_ClearBuffer(device, fill, output, 0, def.size) == mrhi_success &&
        (kernel->views == 1 ||
         mrhiPass_ClearBuffer(device, fill, steps, 0, STEPS_BYTES) == mrhi_success) &&
        mrhiPass_End(device, fill) == mrhi_success &&
        mrhiPass_Begin(device, pass) == mrhi_success &&
        mrhiPass_SetComputePipeline(device, pass, kernel->pipeline) == mrhi_success &&
        (!counted || mrhiPass_BeginStatisticsQuery(device, pass, statistics, 0) == mrhi_success);
    for (uint32_t i = 0; i < tables; ++i)
    {
        const mrhiBinding part = {.slot = kernel->views > 1 ? 1 : 0,
                                  .resource = output,
                                  .offset = (uint64_t)i * RUN_APART,
                                  .size = kernel->views > 1 ? RUN_APART : 32};
        const mrhiBinding table[3] = {
            part,
            {.slot = 0, .resource = steps, .size = STEPS_BYTES},
            {.slot = 2, .resource = steps, .size = STEPS_BYTES},
        };
        dispatched = dispatched &&
                     mrhiPass_SetBindings(device, pass, 0, table, kernel->views) == mrhi_success &&
                     mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success;
    }
    CHECK(dispatched && (!counted || mrhiPass_EndStatisticsQuery(device, pass) == mrhi_success) &&
              mrhiPass_End(device, pass) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, output, 0, def.size, &frameOut->output) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "a table for each dispatch");
    frameOut->tables = tables;
    frameOut->word = kernel->word;
    return mrhiDevice_SubmitFrame(device, &frameOut->token);
}

// Waits for a frame, and checks that each dispatch wrote its own part.
static void FinishTables(mrhiDevice* device, const TableFrame* frame)
{
    static uint32_t got[MANY_TABLES][RUN_APART / sizeof(uint32_t)];
    size_t taken = 0;
    CHECK(mrhiRequest_WaitFrame(device, frame->token, UINT64_C(10000000000)) == mrhi_success,
          "it finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
    CHECK(mrhiRequest_TakeReadback(device, frame->output, got, sizeof(got), &taken) ==
                  mrhi_success &&
              taken == (size_t)frame->tables * RUN_APART,
          "what they wrote");
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < frame->tables; ++i)
    {
        wrong += got[i][0] != frame->word ? 1 : 0;
    }
    CHECK(wrong == 0, "each its own part");
}

static mrhiResult RunTables(mrhiDevice* device, const Kernel* kernel, uint32_t tables,
                            mrhiQuerySetId statistics)
{
    TableFrame frame = {0};
    mrhiResult status = SubmitTables(device, kernel, tables, statistics, &frame);
    if (status == mrhi_success)
    {
        FinishTables(device, &frame);
    }
    return status;
}

// Many frames, always as many at once as may run, of different sizes, whose
// tables go around the ring of places again and again. Every other frame's
// hold three views, so that some do not fit before the ring's end.
static void CheckAround(mrhiDevice* device, const Kernel* kernel, const Kernel* wide,
                        uint32_t places)
{
    enum
    {
        FRAMES = 24,
    };
    TableFrame frames[AT_ONCE] = {0};
    for (uint32_t f = 0; f < FRAMES + AT_ONCE; ++f)
    {
        TableFrame* frame = &frames[f % AT_ONCE];
        if (f >= AT_ONCE)
        {
            FinishTables(device, frame);
        }
        if (f < FRAMES)
        {
            // One in four takes nearly all there are.
            uint32_t tables = f % 4 == 3 ? places : 20 + 37 * f % 150;
            CHECK(SubmitTables(device, f % 2 == 0 ? wide : kernel, tables, (mrhiQuerySetId){0},
                               frame) == mrhi_success,
                  "a frame whose tables fit");
        }
    }
    CHECK(s_past == 0, "no view past the last place");
}

// The fence that holds the queue, and whether it has let it go.
typedef struct Gate
{
    ID3D12Fence* fence;
    volatile LONG open;
} Gate;

static void OpenGate(void* given)
{
    Gate* gate = given;
    // A frame that does not wait is seen by its early end; one that waits
    // passes however long this takes.
    Sleep(200); // hygiene: never fails a frame that waits
    (void)InterlockedExchange(&gate->open, 1);
    (void)ID3D12Fence_Signal(gate->fence, 1);
}

// Two frames that together need more places than there are, the first held:
// the second is submitted only once the first has given its own back.
static void CheckWaits(mrhiDevice* device, const Kernel* kernel, uint32_t places)
{
    void* native = nullptr;
    void* queue = nullptr;
    Gate gate = {0};
    CHECK(mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success &&
              SUCCEEDED(ID3D12Device_CreateFence((ID3D12Device*)native, 0, D3D12_FENCE_FLAG_NONE,
                                                 &IID_ID3D12Fence, (void**)&gate.fence)) &&
              SUCCEEDED(ID3D12CommandQueue_Wait((ID3D12CommandQueue*)queue, gate.fence, 1)),
          "the queue held");
    if (gate.fence == nullptr)
    {
        return;
    }
    TableFrame frames[2] = {0};
    TestThread thread;
    TestWork work = {OpenGate, &gate};
    CHECK(SubmitTables(device, kernel, places * 2 / 3, (mrhiQuerySetId){0}, &frames[0]) ==
              mrhi_success,
          "a frame held");
    CHECK(InterlockedCompareExchange(&gate.open, 0, 0) == 0, "which waited for nothing");
    if (TestThreadStart(&thread, &work))
    {
        CHECK(SubmitTables(device, kernel, places * 2 / 3, (mrhiQuerySetId){0}, &frames[1]) ==
                  mrhi_success,
              "and one after it");
        CHECK(InterlockedCompareExchange(&gate.open, 0, 0) == 1, "which waited for the first");
        TestThreadJoin(thread);
        FinishTables(device, &frames[0]);
        FinishTables(device, &frames[1]);
    }
    ID3D12Fence_Release(gate.fence);
}

static void Nothing(void)
{
}

static void CheckFrames(mrhiDevice* device, bool bounded, bool statistics)
{
    const Kernel kernel = MakeKernel(device, false);
    const Kernel wide = MakeKernel(device, true);
    // The clear before the tables takes a place of its own.
    const uint32_t places = bounded ? (uint32_t)s_given[0] - 1 : MANY_TABLES;
    mrhiQuerySetId counted = {0};
    if (statistics)
    {
        mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
        def.kind = mrhi_queryPipelineStatistics;
        def.count = 1;
        CHECK(mrhiCreateQuerySet(device, &def, &counted) == mrhi_success, "a query set");
    }
    CHECK(RunTables(device, &kernel, FEW_TABLES, counted) == mrhi_success, "a small frame");
    CHECK(RunTables(device, &kernel, places, counted) == mrhi_success, "one that takes them all");
    CheckAround(device, &kernel, &wide, places);
    // Refused outside a query and inside one, which its list then ends with.
    for (int inside = 0; bounded && inside < (statistics ? 2 : 1); ++inside)
    {
        const mrhiQuerySetId set = inside != 0 ? counted : (mrhiQuerySetId){0};
        mrhiDiagnostic said = {0};
        CHECK(RunTables(device, &kernel, places + 1, set) == mrhi_errorCapacity, "one too large");
        CHECK(mrhiDevice_TakeDiagnostic(device, &said) == mrhi_success &&
                  said.code == mrhi_diagnosticSubmitDescriptors,
              "refused by name");
        CHECK(RunTables(device, &kernel, FEW_TABLES, set) == mrhi_success, "and a small one again");
    }
    if (bounded)
    {
        CheckWaits(device, &kernel, places);
    }
    CHECK(!statistics || mrhiDestroyQuerySet(device, counted) == mrhi_success, "destroyed");
    DropKernel(device, &wide);
    DropKernel(device, &kernel);
    CheckGuardedRun(device, Nothing);
}

static void Run(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiResult status = mrhi_success;
    mrhiFeatures features = {0};
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "its features");
    const bool statistics = features.pipelineStatisticsQuery;
    mrhiDevice* device = Open(instance, adapter, UINT64_MAX, UINT64_MAX, &status);
    CHECK(device != nullptr && s_heaps[0] == 1 && s_heaps[1] == 1, "one heap of each kind");
    // The frames of a device without heaps get every sampler there may be.
    CHECK(s_given[1] == D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE, "all samplers for the frames");
    if (device != nullptr)
    {
        CheckFrames(device, false, statistics);
        mrhiDestroyDevice(device);
    }
    const uint64_t views = s_given[0];
    const uint64_t samplers = s_given[1];
    device = Open(instance, adapter, MANY_TABLES, 100, &status);
    CHECK(device != nullptr && s_given[0] <= MANY_TABLES && s_given[0] < views &&
              s_given[1] <= 100 && s_given[1] < samplers,
          "a device with fewer");
    if (device != nullptr)
    {
        CheckFrames(device, true, statistics);
        mrhiDestroyDevice(device);
    }
    // None at all, of views and then of samplers.
    for (int kind = 0; kind < KINDS; ++kind)
    {
        device = Open(instance, adapter, kind == 0 ? 0 : UINT64_MAX, kind == 1 ? 0 : UINT64_MAX,
                      &status);
        mrhiDeviceRefusal told;
        CHECK(device == nullptr && status == mrhi_errorCapacity, "no device");
        CHECK(mrhiInstance_GetDeviceRefusal(instance, &told) == mrhi_success &&
                  told.part == mrhi_refusedDescriptors && told.size == s_refused &&
                  told.nativeResult == E_OUTOFMEMORY,
              "for want of descriptors, the least it asked for");
    }
}

static ID3D12DeviceVtbl* TableOf(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success,
          "a device as it is");
    ID3D12DeviceVtbl* table =
        native != nullptr ? (ID3D12DeviceVtbl*)((ID3D12Device*)native)->lpVtbl : nullptr;
    mrhiDestroyDevice(device);
    return table;
}

int main(void)
{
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
    s_table = found ? TableOf(instance, adapter) : nullptr;
    if (s_table != nullptr)
    {
        s_heap = s_table->CreateDescriptorHeap;
        s_read = s_table->CreateShaderResourceView;
        s_write = s_table->CreateUnorderedAccessView;
        s_copy = s_table->CopyDescriptors;
        Patch(Heap, Read, Write, Copy);
        Run(instance, adapter);
        Patch(s_heap, s_read, s_write, s_copy);
    }
    else
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_D3D12");
        CHECK(required == nullptr || required[0] == '\0', "D3D12 where required");
        printf("skip: no D3D12 adapter\n");
    }
    mrhiDestroyInstance(instance);
    return s_failures == 0 ? 0 : 1;
}
