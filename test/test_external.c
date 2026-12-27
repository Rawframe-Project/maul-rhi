// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// External drivers: the test driver handed to an instance through
// mrhiExternalDriverDef as a program would hand its own. Its adapters
// are reported as external; the handshake refuses another SPI version,
// a short vtable or a missing function, of the instance driver and of
// its devices, and a device of no vtable; a refused driver stays the
// program's, and an accepted one is destroyed with the instance (the
// sanitizers see either mistake); a search the driver refuses owes no
// answer, and a cache export whose size changes fails; its own surface
// sources reach it unexamined.

#include "driver_test.h"
#include "test_harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/surface.h"

#include <string.h>

static mrhiTestAdapter s_adapter;
static mrhiInstanceDriver s_made;
static mrhiInstanceDriverVtable s_vtable;

// A test driver as an outside driver's code makes it, with a copy of
// its vtable for the test to change.
static mrhiExternalDriverDef MakeDriver(void)
{
    s_adapter = (mrhiTestAdapter){
        .info = {.driver = mrhi_driverTest, .kind = mrhi_adapterDiscrete},
        .limits = mrhiDefaultLimits(),
    };
    mrhiTestDriverDef def = {
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = &s_adapter,
        .adapterCount = 1,
    };
    mrhiAllocator allocator = {0};
    CHECK(mrhiCreateTestDriver(&allocator, &def, 16, &s_made) == mrhi_success, "a driver");
    s_vtable = *s_made.vtable;
    return (mrhiExternalDriverDef){
        .chain = {.next = nullptr, .type = mrhi_structExternalDriver},
        .vtable = &s_vtable,
        .driver = s_made.self,
    };
}

static mrhiResult Create(const mrhiExternalDriverDef* external, mrhiInstance** instanceOut)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &external->chain;
    return mrhiCreateInstance(&def, instanceOut);
}

// Lists the instance's one adapter.
static mrhiAdapterId FindAdapter(mrhiInstance* instance)
{
    mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request;
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &search, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success && count == 1,
          "one adapter");
    return adapter;
}

static void TestAccepted(void)
{
    mrhiExternalDriverDef external = MakeDriver();
    mrhiInstance* instance = nullptr;
    CHECK(Create(&external, &instance) == mrhi_success, "taken");
    mrhiAdapterId adapter = FindAdapter(instance);
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success &&
              info.driver == mrhi_driverExternal && info.kind == mrhi_adapterDiscrete,
          "reported as external");
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device on it");
    mrhiDestroyDevice(device);
    // The instance destroys the driver.
    mrhiDestroyInstance(instance);
}

static void TestRefused(void)
{
    mrhiExternalDriverDef external = MakeDriver();
    mrhiInstance* instance = nullptr;
    s_vtable.spiVersion = MRHI_SPI_VERSION - 1;
    CHECK(Create(&external, &instance) == mrhi_errorVersion && instance == nullptr,
          "another SPI version");
    s_vtable.spiVersion = MRHI_SPI_VERSION + 1;
    CHECK(Create(&external, &instance) == mrhi_errorVersion, "a later one");
    s_vtable = *s_made.vtable;
    s_vtable.size = sizeof(s_vtable) - 1;
    CHECK(Create(&external, &instance) == mrhi_errorInvalid, "a short vtable");
    s_vtable = *s_made.vtable;
    s_vtable.getSurfaceCaps = nullptr;
    CHECK(Create(&external, &instance) == mrhi_errorInvalid, "a missing function");
    s_vtable = *s_made.vtable;
    external.vtable = nullptr;
    CHECK(Create(&external, &instance) == mrhi_errorInvalid, "no vtable");
    external.vtable = &s_vtable;
    mrhiTestDriverDef test = {.chain = {.next = nullptr, .type = mrhi_structTestDriver}};
    external.chain.next = &test.chain;
    CHECK(Create(&external, &instance) == mrhi_errorUnsupported, "beside the test driver");
    // Still the program's.
    s_made.vtable->destroy(s_made.self);
}

// The test driver's device vtable, copied for the test to change, and
// the mismatch the next device gets.
static mrhiDeviceDriverVtable s_deviceVtable;
static int s_breaking;

static mrhiResult CreateBrokenDevice(void* self, uint64_t adapter, const mrhiDeviceDef* def,
                                     uint64_t tag, mrhiDeviceDriver* deviceOut,
                                     mrhiDeviceRefusal* refusalOut)
{
    // A device of no vtable, which the core can neither use nor destroy.
    if (s_breaking == 3)
    {
        *deviceOut = (mrhiDeviceDriver){0};
        return mrhi_success;
    }
    mrhiResult status = s_made.vtable->createDevice(self, adapter, def, tag, deviceOut, refusalOut);
    if (status == mrhi_success)
    {
        s_deviceVtable = *deviceOut->vtable;
        s_deviceVtable.spiVersion += s_breaking == 0 ? 1u : 0u;
        s_deviceVtable.size -= s_breaking == 1 ? 1u : 0u;
        s_deviceVtable.waitFrame = s_breaking == 2 ? nullptr : s_deviceVtable.waitFrame;
        deviceOut->vtable = &s_deviceVtable;
    }
    return status;
}

static void TestDeviceHandshake(void)
{
    mrhiExternalDriverDef external = MakeDriver();
    s_vtable.createDevice = CreateBrokenDevice;
    mrhiInstance* instance = nullptr;
    CHECK(Create(&external, &instance) == mrhi_success, "taken");
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = FindAdapter(instance);
    const mrhiResult expected[4] = {mrhi_errorVersion, mrhi_errorInvalid, mrhi_errorInvalid,
                                    mrhi_errorInvalid};
    for (s_breaking = 0; s_breaking < 4; ++s_breaking)
    {
        // The refused device is destroyed through its vtable's first
        // function.
        mrhiDevice* device = nullptr;
        mrhiRequestId request;
        CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &request) == expected[s_breaking] &&
                  device == nullptr,
              "refused");
    }
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_empty,
          "the refused devices' answers dropped");
    mrhiDestroyInstance(instance);
}

static mrhiResult RefuseSearch(void* self, const mrhiDriverSearch* search, uint64_t tag)
{
    (void)self;
    (void)search;
    (void)tag;
    return mrhi_errorCapacity;
}

// A cache export of eight bytes for the call that sizes it, and of another
// size for the one that writes it.
static size_t s_exports;
static size_t s_grown = 8;

static size_t GrowingExport(void* self, void* bytes, size_t capacity)
{
    (void)self;
    size_t size = ++s_exports > 1 ? s_grown : 8;
    if (bytes != nullptr)
    {
        memset(bytes, 0xA5, size < capacity ? size : capacity);
    }
    return size;
}

static mrhiResult CreateGrowingDevice(void* self, uint64_t adapter, const mrhiDeviceDef* def,
                                      uint64_t tag, mrhiDeviceDriver* deviceOut,
                                      mrhiDeviceRefusal* refusalOut)
{
    mrhiResult status = s_made.vtable->createDevice(self, adapter, def, tag, deviceOut, refusalOut);
    if (status == mrhi_success)
    {
        s_deviceVtable = *deviceOut->vtable;
        s_deviceVtable.exportPipelineCache = GrowingExport;
        deviceOut->vtable = &s_deviceVtable;
    }
    return status;
}

static bool Zeros(const uint8_t* bytes, size_t count)
{
    bool zeros = true;
    for (size_t i = 0; i < count; ++i)
    {
        zeros = zeros && bytes[i] == 0;
    }
    return zeros;
}

// A driver that refuses a search answers the program's call with its
// status and owes no answer. One whose cache grows while the library
// exports it, as a build on another thread may have it, is taken as it
// stands where it fits, and else its new size is told; one whose cache
// shrinks fails the export. Both clear what was written.
static void TestDriverFailures(void)
{
    mrhiExternalDriverDef external = MakeDriver();
    s_vtable.requestAdapters = RefuseSearch;
    mrhiInstance* instance = nullptr;
    CHECK(Create(&external, &instance) == mrhi_success, "taken");
    mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request = {1, 1};
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_RequestAdapters(instance, &search, &request) == mrhi_errorCapacity &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_empty,
          "the driver's refusal, and no answer owed");
    mrhiDestroyInstance(instance);
    external = MakeDriver();
    s_vtable.createDevice = CreateGrowingDevice;
    CHECK(Create(&external, &instance) == mrhi_success, "taken");
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = FindAdapter(instance);
    mrhiDevice* device = nullptr;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success,
          "a device");
    uint8_t bytes[256];
    size_t whole = 0;
    size_t size = 0;
    s_exports = 0;
    CHECK(mrhiDevice_GetPipelineCache(device, nullptr, 0, &whole) == mrhi_success, "its size");
    s_exports = 0;
    s_grown = 9;
    CHECK(mrhiDevice_GetPipelineCache(device, bytes, sizeof(bytes), &size) == mrhi_success &&
              s_exports == 2 && size == whole + 1 && bytes[whole] == 0xA5,
          "a cache that grew within the room is taken whole");
    s_exports = 0;
    memset(bytes, 0x5A, sizeof(bytes));
    CHECK(mrhiDevice_GetPipelineCache(device, bytes, whole, &size) == mrhi_errorCapacity &&
              size == whole + 1 && Zeros(bytes, whole),
          "one that grew past it tells its size, its bytes cleared");
    s_exports = 0;
    s_grown = 7;
    memset(bytes, 0x5A, sizeof(bytes));
    CHECK(mrhiDevice_GetPipelineCache(device, bytes, sizeof(bytes), &size) == mrhi_errorPlatform &&
              size == 0 && Zeros(bytes, sizeof(bytes)),
          "one that shrank fails, its bytes and size cleared");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

// A source struct an outside driver defines: a type with bit 30 set.
#define OWN_SOURCE (MRHI_STRUCT_DRIVER_DEFINED | 1u)

typedef struct OwnSource
{
    mrhiChain chain;
    uint32_t presentingAdapters;
} OwnSource;

// The outside driver reads its own source, here by making the test
// driver's from it, and refuses any other it cannot use.
static mrhiResult CreateOwnSurface(void* self, const mrhiChain* source, const mrhiSurfaceDef* def,
                                   uint64_t* handleOut)
{
    if (source->type != OWN_SOURCE)
    {
        return mrhi_errorUnsupported;
    }
    const OwnSource* own = (const OwnSource*)source;
    mrhiSurfaceSourceTest test = {
        .chain = {.next = nullptr, .type = mrhi_structSurfaceSourceTest},
        .presentingAdapters = own->presentingAdapters,
    };
    return s_made.vtable->createSurface(self, &test.chain, def, handleOut);
}

static mrhiResult MakeSurface(mrhiInstance* instance, const mrhiChain* source,
                              mrhiSurfaceId* surfaceOut)
{
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = source;
    return mrhiCreateSurface(instance, &def, surfaceOut);
}

// Driver-defined sources: an outside driver's instance hands its own to
// it unexamined; every other instance refuses them as unknown critical
// structs.
static void TestOwnSources(void)
{
    mrhiExternalDriverDef external = MakeDriver();
    s_vtable.createSurface = CreateOwnSurface;
    mrhiInstance* instance = nullptr;
    CHECK(Create(&external, &instance) == mrhi_success, "taken");
    mrhiAdapterId adapter = FindAdapter(instance);
    OwnSource own = {.chain = {.next = nullptr, .type = OWN_SOURCE}, .presentingAdapters = 1};
    mrhiSurfaceId surface = {0};
    CHECK(MakeSurface(instance, &own.chain, &surface) == mrhi_success, "its own source");
    mrhiSurfaceCaps caps;
    CHECK(mrhiSurface_GetCaps(instance, surface, adapter, &caps) == mrhi_success &&
              caps.presentable,
          "presenting there");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "destroyed");
    own.chain.type = MRHI_STRUCT_DRIVER_DEFINED | 2u;
    CHECK(MakeSurface(instance, &own.chain, &surface) == mrhi_errorUnsupported,
          "one the driver cannot use");
    uint64_t misuse = mrhiInstance_GetMisuse(instance);
    own.chain.type = OWN_SOURCE | 0x80000000u;
    CHECK(MakeSurface(instance, &own.chain, &surface) == mrhi_errorInvalid,
          "a hint, skipped: no source");
    own.chain.type = OWN_SOURCE;
    OwnSource second = {.chain = {.next = nullptr, .type = OWN_SOURCE | 2u}};
    own.chain.next = &second.chain;
    CHECK(MakeSurface(instance, &own.chain, &surface) == mrhi_errorInvalid, "two sources");
    CHECK(mrhiInstance_GetMisuse(instance) == misuse + 2, "both counted");
    mrhiDestroyInstance(instance);
    // The test driver's own instance knows no driver-defined struct.
    mrhiTestDriverDef test = {
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = &s_adapter,
        .adapterCount = 1,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &test.chain;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "a test driver instance");
    own.chain.next = nullptr;
    CHECK(MakeSurface(instance, &own.chain, &surface) == mrhi_errorUnsupported,
          "refused as unknown");
    mrhiDestroyInstance(instance);
}

int main(void)
{
    TestAccepted();
    TestRefused();
    TestDeviceHandshake();
    TestDriverFailures();
    TestOwnSources();
    return s_failures == 0 ? 0 : 1;
}
