// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Graphics cards below the D3D12 driver's floor: the suite wraps the
// device's CheckFeatureSupport, patching the runtime's table in this
// process, so that every card answers as one with an old shader model, one
// without a storage format, or one that refuses either question, and puts it
// back at the end. A search then finds none, and tells of each by its name,
// with the version of its driver, why it was left out, and Windows' answer
// where there is one; as they are, it finds them and leaves none out.
// Skipped where there is no D3D12 adapter, unless MAUL_RHI_REQUIRE_D3D12 is
// set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "test_harness.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef HRESULT(STDMETHODCALLTYPE* CheckFn)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* HeapFn)(ID3D12Device*, const D3D12_DESCRIPTOR_HEAP_DESC*, REFIID,
                                           void**);
typedef HRESULT(STDMETHODCALLTYPE* QueueFn)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID,
                                            void**);
typedef HRESULT(STDMETHODCALLTYPE* BufferFn)(ID3D12Device*, const D3D12_HEAP_PROPERTIES*,
                                             D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*,
                                             D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*,
                                             REFIID, void**);

static ID3D12DeviceVtbl* s_table;
static CheckFn s_check;
// The adapter the last whole search found first.
static mrhiAdapterId s_found;
// What the cards answer: as they are where 0.
static mrhiLeftOutReason s_lacking;
static HRESULT s_refusal;

static HRESULT STDMETHODCALLTYPE Check(ID3D12Device* device, D3D12_FEATURE feature, void* data,
                                       UINT size)
{
    const D3D12_FEATURE asked =
        s_lacking == mrhi_leftOutFormat ? D3D12_FEATURE_FORMAT_SUPPORT : D3D12_FEATURE_SHADER_MODEL;
    if (feature == asked && FAILED(s_refusal))
    {
        return s_refusal;
    }
    HRESULT result = s_check(device, feature, data, size);
    if (feature == D3D12_FEATURE_SHADER_MODEL && s_lacking == mrhi_leftOutShaderModel)
    {
        ((D3D12_FEATURE_DATA_SHADER_MODEL*)data)->HighestShaderModel = D3D_SHADER_MODEL_5_1;
    }
    if (feature == D3D12_FEATURE_FORMAT_SUPPORT && s_lacking == mrhi_leftOutFormat)
    {
        ((D3D12_FEATURE_DATA_FORMAT_SUPPORT*)data)->Support2 = D3D12_FORMAT_SUPPORT2_NONE;
    }
    return result;
}

static HeapFn s_heap;
static QueueFn s_queue;
static BufferFn s_buffer;
// The bytes of the readback buffer the suite's devices ask for, which tell
// it from the buffers the debug layer makes through the same table: that
// ends the process where one of its own is refused.
#define READBACK_BYTES (2049 * 512)

// The part of a device D3D12 refuses, mrhi_refusedNone for none, and how
// much of it the first call refused asked for: 0 before one.
static mrhiRefusedPart s_refused;
static uint64_t s_size;

static HRESULT STDMETHODCALLTYPE Heap(ID3D12Device* device, const D3D12_DESCRIPTOR_HEAP_DESC* desc,
                                      REFIID riid, void** out)
{
    if (s_refused == mrhi_refusedDescriptors)
    {
        s_size = s_size == 0 ? desc->NumDescriptors : s_size;
        return E_OUTOFMEMORY;
    }
    return s_heap(device, desc, riid, out);
}

static HRESULT STDMETHODCALLTYPE Queue(ID3D12Device* device, const D3D12_COMMAND_QUEUE_DESC* desc,
                                       REFIID riid, void** out)
{
    // The direct queue goes, so that the driver's later ones are reached.
    if (s_refused == mrhi_refusedQueue && desc->Type != D3D12_COMMAND_LIST_TYPE_DIRECT)
    {
        return E_OUTOFMEMORY;
    }
    return s_queue(device, desc, riid, out);
}

static HRESULT STDMETHODCALLTYPE Buffer(ID3D12Device* device, const D3D12_HEAP_PROPERTIES* heap,
                                        D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* desc,
                                        D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
                                        REFIID riid, void** out)
{
    if (s_refused == mrhi_refusedMemory && desc->Width == READBACK_BYTES)
    {
        s_size = desc->Width;
        return E_OUTOFMEMORY;
    }
    return s_buffer(device, heap, flags, desc, state, clear, riid, out);
}

static void PatchEntry(void* entry, const void* method, size_t size)
{
    DWORD old = 0;
    CHECK(VirtualProtect(entry, size, PAGE_READWRITE, &old) != 0, "the table's page writable");
    memcpy(entry, method, size);
    CHECK(VirtualProtect(entry, size, old, &old) != 0, "the table's page as before");
}

static void Patch(CheckFn check, HeapFn heap, QueueFn queue, BufferFn buffer)
{
    PatchEntry(&s_table->CheckFeatureSupport, &check, sizeof(check));
    PatchEntry(&s_table->CreateDescriptorHeap, &heap, sizeof(heap));
    PatchEntry(&s_table->CreateCommandQueue, &queue, sizeof(queue));
    PatchEntry(&s_table->CreateCommittedResource, &buffer, sizeof(buffer));
}

// Searches for every adapter: how many suit.
static size_t Search(mrhiInstance* instance, mrhiAdapterId* firstOut)
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    size_t count = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiInstance_GetAdapters(instance, firstOut, 1, &count) == mrhi_success,
          "a search");
    return count;
}

// The adapters the last search left out.
static size_t Told(mrhiInstance* instance, mrhiLeftOutAdapter told[MRHI_MAX_LEFT_OUT_ADAPTERS])
{
    size_t count = 0;
    CHECK(mrhiInstance_GetLeftOutAdapters(instance, told, MRHI_MAX_LEFT_OUT_ADAPTERS, &count) ==
              mrhi_success,
          "those left out");
    return count;
}

// A search on cards that lack something, or refuse the question for it with a
// result: none is found, and as many as there are are
// told of, the first as the adapter found before.
static void CheckLacking(mrhiInstance* instance, const mrhiAdapterInfo* first, size_t present,
                         mrhiLeftOutReason lacking, HRESULT refusal)
{
    s_lacking = lacking;
    s_refusal = refusal;
    mrhiAdapterId none;
    CHECK(Search(instance, &none) == 0, "no adapter suits");
    mrhiLeftOutAdapter told[MRHI_MAX_LEFT_OUT_ADAPTERS];
    size_t count = Told(instance, told);
    CHECK(count == present, "each is told of");
    for (size_t i = 0; i < count && i < MRHI_MAX_LEFT_OUT_ADAPTERS; ++i)
    {
        CHECK(told[i].reason == lacking && told[i].nativeResult == refusal, "with why");
    }
    CHECK(count > 0 && told[0].info.vendorId == first->vendorId &&
              told[0].info.deviceId == first->deviceId &&
              told[0].info.nameLength == first->nameLength &&
              memcmp(told[0].info.name, first->name, first->nameLength) == 0 &&
              told[0].info.driverVersionLength == first->driverVersionLength &&
              memcmp(told[0].info.driverVersion, first->driverVersion,
                     first->driverVersionLength) == 0,
          "by its name and its driver's version");
    s_lacking = 0;
    s_refusal = S_OK;
}

// Whether a version has four numbers with points between them.
static bool HasFourNumbers(const mrhiAdapterInfo* info)
{
    uint32_t points = 0;
    bool number = false;
    for (size_t i = 0; i < info->driverVersionLength; ++i)
    {
        char letter = info->driverVersion[i];
        if (letter == '.' && number)
        {
            ++points;
            number = false;
            continue;
        }
        if (letter < '0' || letter > '9')
        {
            return false;
        }
        number = true;
    }
    return points == 3 && number;
}

static void Run(mrhiInstance* instance, mrhiAdapterId adapter, size_t present)
{
    mrhiAdapterInfo info;
    mrhiLeftOutAdapter told[MRHI_MAX_LEFT_OUT_ADAPTERS];
    CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success, "its info");
    CHECK(HasFourNumbers(&info), "its driver's version");
    printf("%.*s, driver %.*s\n", (int)info.nameLength, info.name, (int)info.driverVersionLength,
           info.driverVersion);
    size_t before = Told(instance, told);
    CheckLacking(instance, &info, present + before, mrhi_leftOutShaderModel, S_OK);
    CheckLacking(instance, &info, present + before, mrhi_leftOutShaderModel, E_INVALIDARG);
    CheckLacking(instance, &info, present + before, mrhi_leftOutFormat, S_OK);
    CheckLacking(instance, &info, present + before, mrhi_leftOutFormat, E_INVALIDARG);
    mrhiAdapterId again;
    CHECK(Search(instance, &again) == present && Told(instance, told) == before,
          "as they are, found again");
    s_found = again;
}

// Opens a device with a part refused, and reads how it ended.
static void CheckDeviceRefused(mrhiInstance* instance, mrhiAdapterId adapter, mrhiRefusedPart part)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request = {0};
    def.budgets.readbackBytes = READBACK_BYTES;
    s_size = 0;
    s_refused = part;
    mrhiResult status = mrhiCreateDevice(instance, &def, &device, &request);
    s_refused = mrhi_refusedNone;
    mrhiDeviceRefusal told;
    CHECK(mrhiInstance_GetDeviceRefusal(instance, &told) == mrhi_success && told.result == status,
          "how it ended");
    if (part == mrhi_refusedNone)
    {
        mrhiInstanceNotification record;
        CHECK(status == mrhi_success && told.part == mrhi_refusedNone && told.nativeResult == S_OK,
              "one that opens tells of nothing");
        CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                  record.outcome == mrhi_success,
              "and is ready");
        mrhiDestroyDevice(device);
        return;
    }
    CHECK(status == mrhi_errorCapacity && device == nullptr, "refused");
    CHECK(told.part == part && told.size == s_size && told.nativeResult == E_OUTOFMEMORY,
          "which part, how much of it and Windows' answer");
    CHECK((told.size > 0) == (part != mrhi_refusedQueue), "a size where the part has one");
}

int main(void)
{
    // Before the library opens a device, as the debug layer needs.
    mrhiTestWatchD3d12(true);
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    size_t present = instance != nullptr ? Search(instance, &deviceDef.adapter) : 0;
    mrhiDevice* device = nullptr;
    void* native = nullptr;
    void* queue = nullptr;
    if (present > 0)
    {
        mrhiRequestId opened = {0};
        mrhiInstanceNotification record;
        CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &opened) == mrhi_success &&
                  mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                  record.outcome == mrhi_success &&
                  mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success,
              "a device");
    }
    if (native != nullptr)
    {
        s_table = (ID3D12DeviceVtbl*)((ID3D12Device*)native)->lpVtbl;
        s_check = s_table->CheckFeatureSupport;
        s_heap = s_table->CreateDescriptorHeap;
        s_queue = s_table->CreateCommandQueue;
        s_buffer = s_table->CreateCommittedResource;
        Patch(Check, Heap, Queue, Buffer);
        Run(instance, deviceDef.adapter, present);
        CheckDeviceRefused(instance, s_found, mrhi_refusedDescriptors);
        CheckDeviceRefused(instance, s_found, mrhi_refusedQueue);
        CheckDeviceRefused(instance, s_found, mrhi_refusedMemory);
        CheckDeviceRefused(instance, s_found, mrhi_refusedNone);
        Patch(s_check, s_heap, s_queue, s_buffer);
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
