// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// D3D12 refusing what a program makes on an open device, for want of memory
// as a graphics card's driver does for a program too large for its compiler,
// and for another reason (refused_calls.h): the suite wraps the device's
// calls that make an object, patching the runtime's table in this process,
// and puts them back at the end. A command list or an allocator that finds no
// memory as a frame resets or closes it refuses that frame alone, and the
// device is lost where D3D12 fails it for another reason. Under the debug layer, whose errors fail
// the suite. Skipped where there is no D3D12 adapter, unless
// MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "refused_calls.h"
#include "test_harness.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

// What every wrapped call answers; S_OK to have the runtime answer.
static HRESULT s_answer;
// The runtime's own calls.
static ID3D12DeviceVtbl s_own;

static void Refuse(Refusing refusing)
{
    s_answer = refusing == RefusingMemory  ? E_OUTOFMEMORY
               : refusing == RefusingOther ? E_INVALIDARG
                                           : S_OK;
}

static HRESULT STDMETHODCALLTYPE Heap(ID3D12Device* device, const D3D12_HEAP_DESC* desc, REFIID id,
                                      void** out)
{
    return s_answer != S_OK ? s_answer : s_own.CreateHeap(device, desc, id, out);
}

static HRESULT STDMETHODCALLTYPE Placed(ID3D12Device* device, ID3D12Heap* heap, UINT64 offset,
                                        const D3D12_RESOURCE_DESC* desc,
                                        D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
                                        REFIID id, void** out)
{
    return s_answer != S_OK
               ? s_answer
               : s_own.CreatePlacedResource(device, heap, offset, desc, state, clear, id, out);
}

static HRESULT STDMETHODCALLTYPE Committed(ID3D12Device* device,
                                           const D3D12_HEAP_PROPERTIES* properties,
                                           D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* desc,
                                           D3D12_RESOURCE_STATES state,
                                           const D3D12_CLEAR_VALUE* clear, REFIID id, void** out)
{
    return s_answer != S_OK ? s_answer
                            : s_own.CreateCommittedResource(device, properties, flags, desc, state,
                                                            clear, id, out);
}

static HRESULT STDMETHODCALLTYPE Queries(ID3D12Device* device, const D3D12_QUERY_HEAP_DESC* desc,
                                         REFIID id, void** out)
{
    return s_answer != S_OK ? s_answer : s_own.CreateQueryHeap(device, desc, id, out);
}

static HRESULT STDMETHODCALLTYPE Root(ID3D12Device* device, UINT node, const void* bytes,
                                      SIZE_T size, REFIID id, void** out)
{
    return s_answer != S_OK ? s_answer
                            : s_own.CreateRootSignature(device, node, bytes, size, id, out);
}

static HRESULT STDMETHODCALLTYPE Compute(ID3D12Device* device,
                                         const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, REFIID id,
                                         void** out)
{
    return s_answer != S_OK ? s_answer : s_own.CreateComputePipelineState(device, desc, id, out);
}

static HRESULT STDMETHODCALLTYPE Graphics(ID3D12Device* device,
                                          const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc, REFIID id,
                                          void** out)
{
    return s_answer != S_OK ? s_answer : s_own.CreateGraphicsPipelineState(device, desc, id, out);
}

static void Write(void* table, const void* value, size_t size)
{
    DWORD old = 0;
    CHECK(VirtualProtect(table, size, PAGE_READWRITE, &old) != 0, "the table writable");
    memcpy(table, value, size);
    CHECK(VirtualProtect(table, size, old, &old) != 0, "the table as before");
}

// The calls a frame makes of its lists, one of which answers s_answer while
// the others go to the runtime, whose own tables follow.
typedef enum ListCall
{
    ListClose,
    ListReset,
    AllocatorReset,
    ListCalls,
} ListCall;
static ListCall s_call;
static ID3D12GraphicsCommandListVtbl s_ownList;
static ID3D12CommandAllocatorVtbl s_ownAllocator;

static HRESULT STDMETHODCALLTYPE CloseList(ID3D12GraphicsCommandList* list)
{
    return s_answer != S_OK && s_call == ListClose ? s_answer : s_ownList.Close(list);
}

static HRESULT STDMETHODCALLTYPE ResetList(ID3D12GraphicsCommandList* list,
                                           ID3D12CommandAllocator* allocator,
                                           ID3D12PipelineState* state)
{
    return s_answer != S_OK && s_call == ListReset ? s_answer
                                                   : s_ownList.Reset(list, allocator, state);
}

static HRESULT STDMETHODCALLTYPE ResetAllocator(ID3D12CommandAllocator* allocator)
{
    return s_answer != S_OK && s_call == AllocatorReset ? s_answer
                                                        : s_ownAllocator.Reset(allocator);
}

// Frames whose lists D3D12 does not end or begin, on a device that the last
// of them loses.
static void CheckRefusedLists(mrhiDevice* device)
{
    static const char* const kCalls[ListCalls] = {"a list closed", "a list reset",
                                                  "an allocator reset"};
    for (int call = 0; call < ListCalls; ++call)
    {
        s_call = (ListCall)call;
        // Each of the frames in flight has lists of its own.
        for (int frame = 0; frame < 3; ++frame)
        {
            Refuse(RefusingMemory);
            CHECK(RefusedFrame(device, 65536, mrhi_diagnosticSubmitCommandLists) ==
                      mrhi_errorMemory,
                  kCalls[call]);
            Refuse(RefusingNone);
            CHECK(mrhiDevice_GetState(device) == mrhi_deviceReady, "the device goes on");
            CHECK(RefusedFrame(device, 65536, 0) == mrhi_success, "and runs the next frame");
        }
    }
    s_call = ListClose;
    Refuse(RefusingOther);
    CHECK(RefusedFrame(device, 65536, 0) == mrhi_errorDeviceLost, "lost by any other failure");
    Refuse(RefusingNone);
}

static mrhiDevice* OpenDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.diagnostics = 8;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    return device;
}

// Runs a check on a device whose lists' and allocators' calls are wrapped.
static void WithLists(mrhiInstance* instance, mrhiAdapterId adapter, ID3D12Device* native)
{
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    CHECK(SUCCEEDED(ID3D12Device_CreateCommandAllocator(native, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                        &IID_ID3D12CommandAllocator,
                                                        (void**)&allocator)) &&
              SUCCEEDED(ID3D12Device_CreateCommandList(
                  native, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr,
                  &IID_ID3D12GraphicsCommandList, (void**)&list)),
          "a list to find the tables by");
    if (list != nullptr)
    {
        ID3D12GraphicsCommandListVtbl* lists = (ID3D12GraphicsCommandListVtbl*)list->lpVtbl;
        ID3D12CommandAllocatorVtbl* allocators = (ID3D12CommandAllocatorVtbl*)allocator->lpVtbl;
        s_ownList = *lists;
        s_ownAllocator = *allocators;
        ID3D12GraphicsCommandListVtbl wrappedList = s_ownList;
        ID3D12CommandAllocatorVtbl wrappedAllocator = s_ownAllocator;
        wrappedList.Close = CloseList;
        wrappedList.Reset = ResetList;
        wrappedAllocator.Reset = ResetAllocator;
        mrhiDevice* device = OpenDevice(instance, adapter);
        Write(lists, &wrappedList, sizeof(wrappedList));
        Write(allocators, &wrappedAllocator, sizeof(wrappedAllocator));
        CheckRefusedLists(device);
        Write(lists, &s_ownList, sizeof(s_ownList));
        Write(allocators, &s_ownAllocator, sizeof(s_ownAllocator));
        mrhiDestroyDevice(device);
        ID3D12GraphicsCommandList_Release(list);
    }
    if (allocator != nullptr)
    {
        ID3D12CommandAllocator_Release(allocator);
    }
}

static void Run(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDevice* device = OpenDevice(instance, adapter);
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success, "its own device");
    if (native != nullptr)
    {
        ID3D12DeviceVtbl* table = (ID3D12DeviceVtbl*)((ID3D12Device*)native)->lpVtbl;
        s_own = *table;
        ID3D12DeviceVtbl wrapped = s_own;
        wrapped.CreateHeap = Heap;
        wrapped.CreatePlacedResource = Placed;
        wrapped.CreateCommittedResource = Committed;
        wrapped.CreateQueryHeap = Queries;
        wrapped.CreateRootSignature = Root;
        wrapped.CreateComputePipelineState = Compute;
        wrapped.CreateGraphicsPipelineState = Graphics;
        Write(table, &wrapped, sizeof(wrapped));
        CheckRefusedCalls(device, Refuse);
        Write(table, &s_own, sizeof(s_own));
        WithLists(instance, adapter, native);
    }
    mrhiDestroyDevice(device);
}

int main(void)
{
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
    bool found = mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
                 mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                 mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success &&
                 count >= 1;
    if (found)
    {
        Run(instance, adapter);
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
