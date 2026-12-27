// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Devices on the test driver: made at once and ready later, the grants
// checked against the adapter and the floor, and the order of
// destruction.

#include "test_harness.h"

#include "maul-rhi/test.h"

#include <stdlib.h>
#include <string.h>

static int s_allocations;

static void* CountingAlloc(size_t size, size_t alignment, void* context)
{
    (void)alignment;
    (void)context;
    ++s_allocations;
    return malloc(size);
}

static void CountingFree(void* memory, size_t size, size_t alignment, void* context)
{
    (void)size;
    (void)alignment;
    (void)context;
    --s_allocations;
    free(memory);
}

static mrhiTestAdapter s_adapter;
static mrhiTestDriverDef s_driver;
// The allocator Create gives its instance.
static mrhiAllocator s_instanceAllocator;

// One adapter that grants 16-bit floats, 16384 texels and 64-byte offset
// alignments.
static void SetAdapter(mrhiResult openOutcome)
{
    s_adapter = (mrhiTestAdapter){
        .info = {.driver = mrhi_driverTest, .kind = mrhi_adapterDiscrete},
        .features = {.shaderF16 = true},
        .limits = mrhiDefaultLimits(),
        .openOutcome = openOutcome,
    };
    s_adapter.limits.textureDimension2d = 16384;
    s_adapter.limits.uniformOffsetAlignment = 64;
    s_adapter.limits.storageOffsetAlignment = 64;
    s_driver = (mrhiTestDriverDef){
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = &s_adapter,
        .adapterCount = 1,
    };
}

// An instance of the adapter as it stands; found, with its id in
// adapterOut.
static mrhiInstance* Find(uint32_t notifications, mrhiAdapterId* adapterOut)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    def.limits.notifications = notifications;
    def.allocator = s_instanceAllocator;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    mrhiRequestId id;
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_RequestAdapters(instance, &request, &id) == mrhi_success, "the search");
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success, "its answer");
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, adapterOut, 1, &count) == mrhi_success && count == 1,
          "one");
    return instance;
}

static mrhiInstance* Create(uint32_t notifications, mrhiResult openOutcome,
                            mrhiAdapterId* adapterOut)
{
    SetAdapter(openOutcome);
    return Find(notifications, adapterOut);
}

static mrhiDeviceDef Def(mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    return def;
}

// Drains one record and checks it answers the request.
static mrhiResult Ready(mrhiInstance* instance, mrhiRequestId request)
{
    mrhiInstanceNotification record = {0};
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success, "a record");
    CHECK(record.kind == mrhi_instanceDeviceReady, "a device ready record");
    CHECK(record.request.index1 == request.index1, "its request");
    mrhiInstanceNotification more;
    CHECK(mrhiInstance_TakeNotification(instance, &more) == mrhi_empty, "exactly one");
    return record.outcome;
}

// How the last device ended, checked against what it should say.
static void CheckRefusal(mrhiInstance* instance, const mrhiDeviceRefusal* wanted, const char* what)
{
    mrhiDeviceRefusal told;
    CHECK(mrhiInstance_GetDeviceRefusal(instance, &told) == mrhi_success, "how it ended");
    CHECK(told.result == wanted->result && told.part == wanted->part && told.size == wanted->size &&
              told.nativeResult == wanted->nativeResult,
          what);
}

// A device the driver refuses tells which part was refused, how much of it
// and the system's answer, until the next one; one that fails as it opens
// tells its outcome; and a def the library refuses changes nothing.
static void TestDeviceRefusal(void)
{
    const mrhiDeviceRefusal none = {0};
    const mrhiDeviceRefusal heap = {mrhi_errorCapacity, mrhi_refusedDescriptors, 4096, -9};
    const mrhiDeviceRefusal failed = {.result = mrhi_errorPlatform, .part = mrhi_refusedOpen};
    mrhiAdapterId adapter;
    SetAdapter(mrhi_success);
    s_adapter.deviceRefusal = heap;
    mrhiInstance* instance = Find(64, &adapter);
    CheckRefusal(instance, &none, "nothing before the first");
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorCapacity &&
              device == nullptr,
          "refused");
    CheckRefusal(instance, &heap, "as the driver tells");
    def.cookie = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no def");
    CheckRefusal(instance, &heap, "a def refused changes nothing");
    mrhiDeviceRefusal told;
    CHECK(mrhiInstance_GetDeviceRefusal(nullptr, &told) == mrhi_errorInvalid &&
              mrhiInstance_GetDeviceRefusal(instance, nullptr) == mrhi_errorInvalid,
          "a NULL argument");
    mrhiDestroyInstance(instance);
    s_adapter.deviceRefusal.part = INT32_MAX;
    instance = Find(64, &adapter);
    def = Def(adapter);
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorCapacity, "refused");
    const mrhiDeviceRefusal unlisted = {mrhi_errorCapacity, mrhi_refusedNone, 4096, -9};
    CheckRefusal(instance, &unlisted, "a part the contract does not list");
    mrhiDestroyInstance(instance);
    instance = Create(64, mrhi_errorPlatform, &adapter);
    def = Def(adapter);
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    CheckRefusal(instance, &none, "nothing while it opens");
    mrhiDestroyDevice(device);
    CheckRefusal(instance, &none, "nor of one the program destroyed as it opened");
    CHECK(Ready(instance, request) == mrhi_errorStale, "which its request says");
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made again");
    CHECK(Ready(instance, request) == mrhi_errorPlatform, "and fails");
    CheckRefusal(instance, &failed, "the outcome of its opening");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

// Of two devices opening at once the last alone tells how it ended: the
// first, which fails, does not speak for it.
static void TestRefusalOfTwo(void)
{
    SetAdapter(mrhi_success);
    mrhiTestAdapter adapters[2] = {s_adapter, s_adapter};
    adapters[1].info.kind = mrhi_adapterIntegrated;
    adapters[1].openOutcome = mrhi_errorPlatform;
    s_driver.adapters = adapters;
    s_driver.adapterCount = 2;
    mrhiInstanceDef instanceDef = mrhiDefaultInstanceDef();
    instanceDef.next = &s_driver.chain;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&instanceDef, &instance) == mrhi_success, "the instance");
    mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_RequestAdapters(instance, &search, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success,
          "the search");
    mrhiAdapterId found[2];
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, found, 2, &count) == mrhi_success && count == 2,
          "both");
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, found[0], &info) == mrhi_success, "its info");
    const int fails = info.kind == mrhi_adapterIntegrated ? 0 : 1;
    mrhiDevice* devices[2] = {nullptr, nullptr};
    for (int i = 0; i < 2; ++i)
    {
        mrhiDeviceDef def = Def(found[i == 0 ? fails : 1 - fails]);
        CHECK(mrhiCreateDevice(instance, &def, &devices[i], &request) == mrhi_success, "made");
    }
    int failures = 0;
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success, "answered");
        failures += record.outcome == mrhi_errorPlatform;
    }
    CHECK(failures == 1, "the first failed");
    const mrhiDeviceRefusal none = {0};
    CheckRefusal(instance, &none, "the last one stands");
    mrhiDestroyDevice(devices[0]);
    mrhiDestroyDevice(devices[1]);
    mrhiDestroyInstance(instance);
}

// A program asks before its first frame whether the device runs indirect
// work: a driver that lacks what the library needs for it says so for what
// is asked for, and nothing else.
static void TestPrepareIndirect(void)
{
    CHECK(mrhiDevice_PrepareIndirect(nullptr, true, true) == mrhi_errorInvalid, "no device");
    for (int refused = 0; refused < 4; ++refused)
    {
        mrhiAdapterId adapter;
        SetAdapter(mrhi_success);
        s_adapter.refuseDispatches = (refused & 1) != 0;
        s_adapter.refuseDraws = (refused & 2) != 0;
        mrhiInstance* instance = Find(64, &adapter);
        mrhiDeviceDef def = Def(adapter);
        mrhiDevice* device = nullptr;
        mrhiRequestId request;
        CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
        CHECK(mrhiDevice_PrepareIndirect(device, true, true) == mrhi_errorState,
              "not while it opens");
        CHECK(Ready(instance, request) == mrhi_success, "ready");
        const mrhiResult dispatches = (refused & 1) != 0 ? mrhi_errorUnsupported : mrhi_success;
        const mrhiResult draws = (refused & 2) != 0 ? mrhi_errorUnsupported : mrhi_success;
        const mrhiResult both = refused != 0 ? mrhi_errorUnsupported : mrhi_success;
        CHECK(mrhiDevice_PrepareIndirect(device, true, false) == dispatches &&
                  mrhiDevice_PrepareIndirect(device, false, true) == draws &&
                  mrhiDevice_PrepareIndirect(device, true, true) == both &&
                  mrhiDevice_PrepareIndirect(device, false, false) == mrhi_success,
              "what is asked for");
        CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
        CHECK(mrhiDevice_SimulateLoss(device) == mrhi_success &&
                  mrhiDevice_PrepareIndirect(device, true, true) == mrhi_errorDeviceLost,
              "not of a lost device");
        mrhiDestroyDevice(device);
        mrhiDestroyInstance(instance);
    }
}

// The driver is asked for the blocks a program wants ahead, and tells how
// the memory stands: the test driver has 16 blocks of 64 MiB.
static void TestMemory(void)
{
    const uint64_t mib = (uint64_t)1 << 20;
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    mrhiDeviceMemory memory;
    CHECK(mrhiDevice_ReserveMemory(device, 1, 1) == mrhi_errorState &&
              mrhiDevice_GetMemory(device, &memory) == mrhi_errorState && memory.budgetBytes == 0,
          "not while it opens");
    CHECK(Ready(instance, request) == mrhi_success, "ready");
    CHECK(mrhiDevice_ReserveMemory(device, 65 * mib, 1) == mrhi_success &&
              mrhiDevice_GetMemory(device, &memory) == mrhi_success &&
              memory.bufferBlockBytes == 128 * mib && memory.textureBlockBytes == 64 * mib &&
              memory.usedBytes == 192 * mib && memory.budgetBytes == 1024 * mib,
          "whole blocks of each kind");
    CHECK(mrhiDevice_ReserveMemory(device, 512 * mib, 1024 * mib) == mrhi_errorCapacity &&
              mrhiDevice_GetMemory(device, &memory) == mrhi_success &&
              memory.bufferBlockBytes == 512 * mib && memory.textureBlockBytes == 512 * mib,
          "as many as there are, kept");
    CHECK(mrhiDevice_ReserveMemory(device, 0, 0) == mrhi_success &&
              mrhiDevice_GetMemory(device, &memory) == mrhi_success && memory.usedBytes == 0,
          "given back");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

static void TestOpensLater(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    def.features.shaderF16 = true;
    def.limits.textureDimension2d = 16384;
    def.budgets.frameUploadBytes = 3u << 20;
    def.budgets.diagnostics = 5;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    CHECK(device != nullptr && request.index1 != 0, "a device and a request");
    CHECK(mrhiDevice_GetState(device) == mrhi_deviceOpening, "opening until the drain");
    mrhiDeviceBudgets own;
    CHECK(mrhiDevice_GetBudgets(device, &own) == mrhi_success &&
              memcmp(&own, &def.budgets, sizeof(own)) == 0,
          "its budgets as asked, while opening");
    CHECK(Ready(instance, request) == mrhi_success, "ready");
    CHECK(mrhiDevice_GetState(device) == mrhi_deviceReady, "ready after it");
    mrhiFeatures features;
    mrhiLimits limits;
    CHECK(mrhiDevice_GetFeatures(device, &features) == mrhi_success && features.shaderF16,
          "the features granted");
    CHECK(mrhiDevice_GetLimits(device, &limits) == mrhi_success &&
              limits.textureDimension2d == 16384,
          "the limits granted");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

static void TestFailedOpening(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_errorPlatform, &adapter);
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    CHECK(Ready(instance, request) == mrhi_errorPlatform, "the driver's failure");
    CHECK(mrhiDevice_GetState(device) == mrhi_deviceFailed, "failed");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

static void TestGrants(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDevice* device = (mrhiDevice*)&adapter;
    mrhiRequestId request;
    mrhiDeviceDef def = Def(adapter);
    def.features.subgroups = true;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorUnsupported,
          "a feature the adapter lacks");
    CHECK(device == nullptr, "no device after a refusal");
    def = Def(adapter);
    def.limits.textureDimension2d = 32768;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorUnsupported,
          "a limit beyond the adapter");
    def = Def(adapter);
    def.limits.uniformOffsetAlignment = 32;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorUnsupported,
          "an alignment finer than the adapter's");
    CHECK(mrhiInstance_GetMisuse(instance) == 0, "unsupported asks are not misuse");
    def = Def(adapter);
    def.limits.textureDimension2d = 4096;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "a limit below the floor");
    def = Def((mrhiAdapterId){adapter.index1, adapter.generation + 1});
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorStale,
          "a stale adapter");
    CHECK(mrhiInstance_GetMisuse(instance) == 1, "only the invalid ask is misuse");
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_empty, "refusals queue nothing");
    mrhiDestroyInstance(instance);
}

// An alignment limit is a power of two, as WebGPU requires: a device
// asking for another would hand its driver offsets the adapter cannot
// take.
static void TestAlignmentLimits(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiDeviceDef def = Def(adapter);
    def.limits.uniformOffsetAlignment = 96;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "a uniform alignment that is not a power of two");
    def = Def(adapter);
    def.limits.storageOffsetAlignment = 192;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "a storage alignment that is not a power of two");
    CHECK(mrhiInstance_GetMisuse(instance) == 2, "each is misuse");
    def = Def(adapter);
    def.limits.uniformOffsetAlignment = 64;
    def.limits.storageOffsetAlignment = 128;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success,
          "powers of two within the adapter's");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

static void TestDestroyWhileOpening(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    mrhiDestroyDevice(device);
    CHECK(Ready(instance, request) == mrhi_errorStale, "answered once, as stale");
    mrhiDestroyInstance(instance);
}

// Each device opening takes a request of its own.
static void TestOwnRequests(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* first = nullptr;
    mrhiDevice* second = nullptr;
    mrhiRequestId firstRequest;
    mrhiRequestId secondRequest;
    CHECK(mrhiCreateDevice(instance, &def, &first, &firstRequest) == mrhi_success &&
              mrhiCreateDevice(instance, &def, &second, &secondRequest) == mrhi_success,
          "two devices");
    CHECK(firstRequest.index1 != secondRequest.index1, "each with its own request");
    mrhiDestroyDevice(second);
    mrhiDestroyDevice(first);
    mrhiInstanceNotification record;
    while (mrhiInstance_TakeNotification(instance, &record) == mrhi_success)
    {
    }
    mrhiDestroyInstance(instance);
}

static void TestInstanceOutlivesDevices(void)
{
    mrhiAdapterId adapter;
    s_instanceAllocator = (mrhiAllocator){CountingAlloc, CountingFree, nullptr};
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    s_instanceAllocator = (mrhiAllocator){0};
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    CHECK(Ready(instance, request) == mrhi_success, "ready");
    mrhiDestroyInstance(instance);
    CHECK(mrhiInstance_GetMisuse(instance) == 1, "refused while a device exists");
    CHECK(mrhiDevice_GetState(device) == mrhi_deviceReady, "the device is untouched");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    CHECK(s_allocations == 0, "the instance is destroyed once its devices are");
}

static void TestQueueRoom(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(1, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* first = nullptr;
    mrhiDevice* second = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &first, &request) == mrhi_success, "one");
    CHECK(mrhiCreateDevice(instance, &def, &second, &request) == mrhi_errorCapacity,
          "no room for a second answer");
    CHECK(second == nullptr, "no second device");
    mrhiDestroyDevice(first);
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success, "the stale answer");
    mrhiDestroyInstance(instance);
}

static void TestInvalidDefs(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(nullptr, &def, &device, &request) == mrhi_errorInvalid, "no instance");
    CHECK(mrhiCreateDevice(instance, nullptr, &device, &request) == mrhi_errorInvalid, "no def");
    CHECK(mrhiCreateDevice(instance, &def, nullptr, &request) == mrhi_errorInvalid, "no out");
    CHECK(mrhiCreateDevice(instance, &def, &device, nullptr) == mrhi_errorInvalid, "no request");
    def.cookie = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no cookie");
    def = Def(adapter);
    def.label = "\xC0\xAF";
    def.labelLength = 2;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "an overlong label");
    def = Def(adapter);
    static char longLabel[MRHI_MAX_LABEL_BYTES + 1];
    memset(longLabel, 'd', sizeof(longLabel));
    def.label = longLabel;
    def.labelLength = MRHI_MAX_LABEL_BYTES + 1;
    uint64_t misuse = mrhiInstance_GetMisuse(instance);
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorLimit &&
              mrhiInstance_GetMisuse(instance) == misuse + 1,
          "a label past the bound, counted");
    def = Def(adapter);
    def.budgets.notifications = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "zero");
    def.budgets.notifications = 1;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "only the record kept for the loss notice");
    def = Def(adapter);
    def.budgets.samplers = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no samplers");
    def = Def(adapter);
    def.budgets.buffers = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no buffers");
    def = Def(adapter);
    def.budgets.textures = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no textures");
    def = Def(adapter);
    def.budgets.views = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no views");
    def = Def(adapter);
    def.budgets.surfaces = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no surfaces");
    def = Def(adapter);
    def.budgets.frameResources = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "no frame resources");
    def = Def(adapter);
    def.budgets.framePasses = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no passes");
    def = Def(adapter);
    def.budgets.frameAccesses = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no accesses");
    def = Def(adapter);
    def.budgets.frameBarriers = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no barriers");
    def = Def(adapter);
    def.budgets.shaders = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no shaders");
    def = Def(adapter);
    def.budgets.pipelines = 0;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "no pipelines");
    def = Def(adapter);
    def.budgets.frameCommandBytes = 4095;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "less than a chunk of commands");
    def = Def(adapter);
    def.budgets.readbackBytes = 1000;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "a readback ring off 512 bytes");
    def = Def(adapter);
    mrhiChain critical = {.next = nullptr, .type = 0x7000u};
    def.next = &critical;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorUnsupported,
          "an unknown critical extension");
    mrhiChain untyped = {.next = nullptr, .type = mrhi_structNone};
    def.next = &untyped;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid, "untyped");
    def = Def(adapter);
    def.allocator.free = CountingFree;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorInvalid,
          "an allocator with one function");
    CHECK(mrhiInstance_GetMisuse(instance) == 23, "each invalid or limit call counted");
    mrhiDestroyInstance(instance);
}

static void TestDeviceAllocatorAndMisuse(void)
{
    mrhiAdapterId adapter;
    mrhiInstance* instance = Create(64, mrhi_success, &adapter);
    mrhiDeviceDef def = Def(adapter);
    def.allocator = (mrhiAllocator){CountingAlloc, CountingFree, nullptr};
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "made");
    CHECK(s_allocations == 2, "the device's own allocator, for the core and the driver");
    CHECK(mrhiDevice_GetFeatures(device, nullptr) == mrhi_errorInvalid, "no out");
    CHECK(mrhiDevice_GetLimits(device, nullptr) == mrhi_errorInvalid, "no out");
    CHECK(mrhiDevice_GetBudgets(device, nullptr) == mrhi_errorInvalid, "no out");
    mrhiDeviceBudgets own;
    CHECK(mrhiDevice_GetBudgets(nullptr, &own) == mrhi_errorInvalid, "no device");
    CHECK(mrhiDevice_GetMemory(device, nullptr) == mrhi_errorInvalid, "no out");
    CHECK(mrhiDevice_ReserveMemory(nullptr, 1, 1) == mrhi_errorInvalid, "no device");
    CHECK(mrhiDevice_GetMisuse(device) == 4 && mrhiDevice_GetMisuse(nullptr) == 0, "counted");
    CHECK(mrhiDevice_GetState(nullptr) == mrhi_deviceFailed, "no device");
    mrhiDestroyDevice(device);
    CHECK(s_allocations == 0, "returned");
    mrhiDestroyDevice(nullptr);
    mrhiDestroyInstance(instance);
}

static int s_asked;

// Refuses every block, counting the asks.
static void* RefusingAlloc(size_t size, size_t alignment, void* context)
{
    (void)size;
    (void)alignment;
    (void)context;
    ++s_asked;
    return nullptr;
}

static void RefusingFree(void* memory, size_t size, size_t alignment, void* context)
{
    (void)memory;
    (void)size;
    (void)alignment;
    (void)context;
}

// A device of the def on the refusing allocator: its status, with the
// allocator's asks in s_asked.
static mrhiResult CreateRefused(mrhiInstance* instance, mrhiDeviceDef def)
{
    def.allocator = (mrhiAllocator){RefusingAlloc, RefusingFree, nullptr};
    s_asked = 0;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    return mrhiCreateDevice(instance, &def, &device, &request);
}

// A device whose frame counts pass 32 bits is refused rather than given
// fewer than its budgets need, before its allocator is asked for a
// block. Its accesses and the library's use of each fresh resource are
// counted in 32 bits, as its barriers are: 2^32 - 1 accesses beside
// 1024 resources are invalid, though 2^32 - 1025 are not. And, at 2^27
// layers and the 14 mips of 8192 texels, a resource of 2^26 accesses
// is cut into 2 times 14 by 2^27 boxes, twice over.
static void TestCountsPast32Bits(void)
{
    SetAdapter(mrhi_success);
    s_adapter.limits.textureArrayLayers = 1u << 27;
    mrhiAdapterId adapter;
    mrhiInstance* instance = Find(64, &adapter);
    mrhiDeviceDef def = Def(adapter);
    def.budgets.frameAccesses = UINT32_MAX;
    CHECK(CreateRefused(instance, def) == mrhi_errorInvalid && s_asked == 0,
          "accesses past 32 bits with the library's");
    def.budgets.frameAccesses = UINT32_MAX - def.budgets.frameResources;
    CHECK(CreateRefused(instance, def) == mrhi_errorCapacity,
          "the most accesses, refused only for memory");
    def = Def(adapter);
    def.limits.textureArrayLayers = 1u << 27;
    def.budgets.frameAccesses = 1u << 26;
    CHECK(CreateRefused(instance, def) == mrhi_errorCapacity && s_asked == 0, "the boxes");
    mrhiDestroyInstance(instance);
}

#if SIZE_MAX == UINT32_MAX
// Where size_t is 32 bits, a device whose tables pass it is refused
// before its allocator is asked for a block: no product of two budgets
// wraps to a smaller table the device would then index past. On an
// adapter of 2^16 vertex buffers: 2 frames of 2^31 staging bytes, and
// 2^16 pipelines' and 2^16 passes' vertex buffers.
static void TestLayoutPastSizeT(void)
{
    SetAdapter(mrhi_success);
    s_adapter.limits.vertexBuffers = 1u << 16;
    mrhiAdapterId adapter;
    mrhiInstance* instance = Find(64, &adapter);
    mrhiDeviceDef def = Def(adapter);
    def.limits.framesInFlight = 2;
    def.budgets.frameUploadBytes = 1u << 31;
    CHECK(CreateRefused(instance, def) == mrhi_errorCapacity && s_asked == 0,
          "the staging of 2^32 bytes");
    def = Def(adapter);
    def.limits.vertexBuffers = 1u << 16;
    def.budgets.pipelines = 1u << 16;
    CHECK(CreateRefused(instance, def) == mrhi_errorCapacity && s_asked == 0,
          "the pipelines' vertex facts");
    def = Def(adapter);
    def.limits.vertexBuffers = 1u << 16;
    def.budgets.pipelines = 1;
    // With the library's own pass, 2^16.
    def.budgets.framePasses = (1u << 16) - 1;
    CHECK(CreateRefused(instance, def) == mrhi_errorCapacity && s_asked == 0,
          "the passes' vertex buffer sizes");
    mrhiDestroyInstance(instance);
}
#endif

int main(void)
{
    TestOpensLater();
    TestMemory();
    TestPrepareIndirect();
    TestDeviceRefusal();
    TestRefusalOfTwo();
    TestFailedOpening();
    TestGrants();
    TestAlignmentLimits();
    TestDestroyWhileOpening();
    TestOwnRequests();
    TestInstanceOutlivesDevices();
    TestQueueRoom();
    TestInvalidDefs();
    TestDeviceAllocatorAndMisuse();
    TestCountsPast32Bits();
#if SIZE_MAX == UINT32_MAX
    TestLayoutPastSizeT();
#endif
    return s_failures == 0 ? 0 : 1;
}
