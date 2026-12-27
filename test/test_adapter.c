// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Adapter requests on the test driver: one answer per request, the
// preference's order, stable and stale ids, and the named limits.

#include "test_harness.h"

#include "maul-rhi/test.h"

#include <string.h>

static mrhiTestAdapter Adapter(mrhiAdapterKind kind, const char* name)
{
    mrhiTestAdapter adapter = {
        .info = {.driver = mrhi_driverTest, .kind = kind, .vendorId = 0x1234},
        .limits = mrhiDefaultLimits(),
    };
    adapter.info.nameLength = strlen(name);
    memcpy(adapter.info.name, name, adapter.info.nameLength);
    return adapter;
}

// A software, an integrated and a discrete adapter, in that order.
static mrhiTestAdapter s_adapters[3];
static mrhiTestDriverDef s_driver;

static mrhiInstance* Create(uint32_t notifications, uint32_t adapters, bool testDriver)
{
    s_adapters[0] = Adapter(mrhi_adapterSoftware, "soft");
    s_adapters[1] = Adapter(mrhi_adapterIntegrated, "igpu");
    s_adapters[2] = Adapter(mrhi_adapterDiscrete, "dgpu");
    s_driver = (mrhiTestDriverDef){
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = s_adapters,
        .adapterCount = 3,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = testDriver ? &s_driver.chain : nullptr;
    def.limits.notifications = notifications;
    def.limits.adapters = adapters;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    return instance;
}

// Requests adapters and drains the answer; returns its outcome.
static mrhiResult FindBy(mrhiInstance* instance, const mrhiAdapterRequestDef* def)
{
    mrhiRequestId request = {0};
    CHECK(mrhiInstance_RequestAdapters(instance, def, &request) == mrhi_success, "the request");
    mrhiInstanceNotification record = {0};
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success, "an answer");
    CHECK(record.kind == mrhi_instanceAdaptersFound, "an adapters record");
    CHECK(record.request.index1 == request.index1 && request.index1 != 0, "its request");
    mrhiInstanceNotification more;
    CHECK(mrhiInstance_TakeNotification(instance, &more) == mrhi_empty, "exactly one answer");
    return record.outcome;
}

static mrhiResult Find(mrhiInstance* instance, mrhiPowerPreference preference, bool software)
{
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    def.preference = preference;
    def.allowSoftware = software;
    return FindBy(instance, &def);
}

// The first letter of each listed adapter's name, in order.
static void Listing(mrhiInstance* instance, char* letters)
{
    mrhiAdapterId ids[4];
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, ids, 4, &count) == mrhi_success, "the listing");
    for (size_t i = 0; i < count && i < 4; ++i)
    {
        mrhiAdapterInfo info;
        CHECK(mrhiAdapter_GetInfo(instance, ids[i], &info) == mrhi_success, "an adapter's facts");
        letters[i] = info.name[0];
    }
    letters[count < 4 ? count : 4] = '\0';
}

static void TestPreferenceOrders(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    char letters[5];
    CHECK(Find(instance, mrhi_powerDefault, true) == mrhi_success, "default");
    Listing(instance, letters);
    CHECK(strcmp(letters, "sid") == 0, "the driver's order");
    CHECK(Find(instance, mrhi_powerHigh, true) == mrhi_success, "high");
    Listing(instance, letters);
    CHECK(strcmp(letters, "dis") == 0, "discrete first, software last");
    CHECK(Find(instance, mrhi_powerLow, true) == mrhi_success, "low");
    Listing(instance, letters);
    CHECK(strcmp(letters, "ids") == 0, "integrated first, software last");
    CHECK(Find(instance, mrhi_powerDefault, false) == mrhi_success, "no software");
    Listing(instance, letters);
    CHECK(strcmp(letters, "id") == 0, "software left out");
    mrhiDestroyInstance(instance);
}

// The letters of a search for the best adapters of a preference that have
// 64-bit integers in shaders, or of any.
static const char* Best(mrhiInstance* instance, mrhiPowerPreference preference, bool software,
                        bool int64, uint32_t most)
{
    static char letters[5];
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    def.preference = preference;
    def.allowSoftware = software;
    def.features.shaderInt64 = int64;
    def.maxAdapters = most;
    CHECK(FindBy(instance, &def) == mrhi_success, "a search");
    Listing(instance, letters);
    return letters;
}

// A search with a number lists the best, whether the driver orders its
// adapters or the core does, and one that does not suit leaves its place
// to the next.
static void TestTheBest(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    mrhiDestroyInstance(instance);
    s_adapters[1].features.shaderInt64 = true;
    s_adapters[2].limits.textureDimension2d = 16384;
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    CHECK(strcmp(Best(instance, mrhi_powerHigh, true, false, 1), "d") == 0, "the discrete one");
    CHECK(strcmp(Best(instance, mrhi_powerLow, true, false, 1), "i") == 0, "the integrated one");
    CHECK(strcmp(Best(instance, mrhi_powerHigh, true, false, 2), "di") == 0, "the best two");
    CHECK(strcmp(Best(instance, mrhi_powerHigh, true, false, 3), "dis") == 0,
          "as many as there are");
    CHECK(strcmp(Best(instance, mrhi_powerHigh, true, false, UINT32_MAX), "dis") == 0,
          "and no more");
    CHECK(strcmp(Best(instance, mrhi_powerDefault, true, false, 1), "s") == 0,
          "the driver's first");
    CHECK(strcmp(Best(instance, mrhi_powerDefault, false, false, 1), "i") == 0,
          "the next, when it is software");
    CHECK(strcmp(Best(instance, mrhi_powerDefault, false, false, 2), "id") == 0, "the next two");
    CHECK(strcmp(Best(instance, mrhi_powerHigh, true, true, 1), "i") == 0,
          "the next, when the best lacks a feature");
    CHECK(strcmp(Best(instance, mrhi_powerDefault, true, true, 1), "i") == 0, "in either order");
    CHECK(strcmp(Best(instance, mrhi_powerDefault, true, true, 0), "i") == 0,
          "all that have it are one");
    mrhiAdapterRequestDef larger = mrhiDefaultAdapterRequestDef();
    larger.preference = mrhi_powerLow;
    larger.limits.textureDimension2d = 16384;
    larger.maxAdapters = 1;
    CHECK(FindBy(instance, &larger) == mrhi_success, "larger textures");
    char letters[5];
    Listing(instance, letters);
    CHECK(strcmp(letters, "d") == 0, "the next, when the best lacks a limit");
    larger.limits.textureDimension2d = 1;
    mrhiRequestId request;
    uint64_t misuse = mrhiInstance_GetMisuse(instance);
    CHECK(mrhiInstance_RequestAdapters(instance, &larger, &request) == mrhi_errorInvalid &&
              mrhiInstance_GetMisuse(instance) == misuse + 1,
          "limits below the floor, counted as misuse");
    mrhiDestroyInstance(instance);
    // One found and more known is no lack of room for a search for one.
    instance = Create(64, 1, true);
    CHECK(strcmp(Best(instance, mrhi_powerDefault, true, false, 1), "s") == 0, "one of one");
    CHECK(Find(instance, mrhi_powerDefault, true) == mrhi_errorCapacity, "all find no room");
    // With room for the first alone, a better one or the next goes unread.
    mrhiAdapterRequestDef one = mrhiDefaultAdapterRequestDef();
    one.maxAdapters = 1;
    one.preference = mrhi_powerHigh;
    CHECK(FindBy(instance, &one) == mrhi_errorCapacity, "the best may be another");
    one.preference = mrhi_powerDefault;
    one.limits.textureDimension2d = 16384;
    CHECK(FindBy(instance, &one) == mrhi_errorCapacity, "the next may have what the first lacks");
    size_t count = 1;
    CHECK(mrhiInstance_GetAdapters(instance, nullptr, 0, &count) == mrhi_success && count == 0,
          "and the first is not listed");
    one.limits = mrhiDefaultLimits();
    one.maxAdapters = 2;
    CHECK(FindBy(instance, &one) == mrhi_errorCapacity, "room for one of two");
    one.maxAdapters = UINT32_MAX;
    CHECK(FindBy(instance, &one) == mrhi_errorCapacity, "or of any number");
    mrhiDestroyInstance(instance);
}

static void TestIdsStayAndGoStale(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    CHECK(Find(instance, mrhi_powerDefault, true) == mrhi_success, "the first search");
    mrhiAdapterId first[3];
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, first, 3, &count) == mrhi_success && count == 3,
          "three");
    CHECK(Find(instance, mrhi_powerHigh, false) == mrhi_success, "the second search");
    mrhiAdapterId second[3];
    CHECK(mrhiInstance_GetAdapters(instance, second, 3, &count) == mrhi_success && count == 2,
          "two");
    CHECK(memcmp(&second[0], &first[2], sizeof(mrhiAdapterId)) == 0, "the discrete id stays");
    CHECK(memcmp(&second[1], &first[1], sizeof(mrhiAdapterId)) == 0, "the integrated id stays");
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, first[0], &info) == mrhi_errorStale, "software is stale");
    CHECK(Find(instance, mrhi_powerDefault, true) == mrhi_success, "the third search");
    mrhiAdapterId third[3];
    CHECK(mrhiInstance_GetAdapters(instance, third, 3, &count) == mrhi_success && count == 3,
          "three");
    CHECK(third[0].index1 == first[0].index1 && third[0].generation != first[0].generation,
          "a found-again adapter is a new generation");
    CHECK(mrhiAdapter_GetInfo(instance, first[0], &info) == mrhi_errorStale,
          "its old id stays stale once the slot is back in use");
    CHECK(mrhiAdapter_GetInfo(instance, (mrhiAdapterId){0, 1}, &info) == mrhi_errorStale, "null");
    CHECK(mrhiAdapter_GetInfo(instance, (mrhiAdapterId){17, 1}, &info) == mrhi_errorStale,
          "past the table");
    CHECK(mrhiAdapter_GetInfo(instance, (mrhiAdapterId){UINT32_MAX, 1}, &info) == mrhi_errorStale,
          "far past the table");
    CHECK(mrhiAdapter_GetInfo(instance, (mrhiAdapterId){16, 1}, &info) == mrhi_errorStale,
          "a slot never used");
    mrhiDestroyInstance(instance);
}

static void TestAnswerComesAtTheDrain(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    mrhiRequestId a = {0};
    mrhiRequestId b = {0};
    mrhiRequestId c = {0};
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &a) == mrhi_success, "a");
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &b) == mrhi_success, "b");
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &c) == mrhi_success, "c");
    CHECK(a.index1 != b.index1 && b.index1 != c.index1, "requests have their own ids");
    size_t count = 1;
    CHECK(mrhiInstance_GetAdapters(instance, nullptr, 0, &count) == mrhi_success && count == 0,
          "nothing listed before the answer");
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.request.index1 == a.index1,
          "a answers first");
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.request.index1 == b.index1,
          "then b");
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.request.index1 == c.index1,
          "then c");
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_empty, "then nothing");
    CHECK(mrhiInstance_GetAdapters(instance, nullptr, 0, &count) == mrhi_success && count == 3,
          "the count without an array");
    mrhiDestroyInstance(instance);
}

static void TestManyRequestsAtOnce(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request;
    for (int i = 0; i < 20; ++i)
    {
        CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "a request");
    }
    mrhiInstanceNotification record;
    int answers = 0;
    while (mrhiInstance_TakeNotification(instance, &record) == mrhi_success)
    {
        CHECK(record.request.index1 == (uint32_t)answers + 1, "in order");
        ++answers;
    }
    CHECK(answers == 20, "every request answered once");
    mrhiDestroyInstance(instance);
}

static void TestTheFloor(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    s_adapters[0].limits.textureDimension2d = 4096;
    s_adapters[1].limits.uniformOffsetAlignment = 512;
    s_adapters[2].limits.uniformOffsetAlignment = 64;
    s_adapters[2].limits.textureDimension2d = 16384;
    mrhiInstance* again = nullptr;
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    CHECK(mrhiCreateInstance(&def, &again) == mrhi_success, "an instance of weak adapters");
    CHECK(Find(again, mrhi_powerDefault, true) == mrhi_success, "found");
    char letters[5];
    Listing(again, letters);
    CHECK(strcmp(letters, "d") == 0, "only the adapter at or above the floor");
    mrhiAdapterId id;
    size_t count = 0;
    mrhiLimits limits;
    CHECK(mrhiInstance_GetAdapters(again, &id, 1, &count) == mrhi_success && count == 1, "one");
    CHECK(mrhiAdapter_GetLimits(again, id, &limits) == mrhi_success &&
              limits.textureDimension2d == 16384 && limits.uniformOffsetAlignment == 64,
          "its own limits");
    mrhiDestroyInstance(again);
    mrhiDestroyInstance(instance);
}

// An adapter's alignments are powers of two, which the CTS's
// minUniformBufferOffsetAlignment:validate,powerOf2 and
// minStorageBufferOffsetAlignment:validate,powerOf2 expect of every
// adapter: one reporting another is not listed.
static void TestAlignmentsArePowersOfTwo(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    s_adapters[0].limits.uniformOffsetAlignment = 96;
    s_adapters[1].limits.storageOffsetAlignment = 0;
    s_adapters[2].limits.uniformOffsetAlignment = 64;
    s_adapters[2].limits.storageOffsetAlignment = 128;
    mrhiInstance* again = nullptr;
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    CHECK(mrhiCreateInstance(&def, &again) == mrhi_success, "an instance of odd adapters");
    CHECK(Find(again, mrhi_powerDefault, true) == mrhi_success, "found");
    char letters[5];
    Listing(again, letters);
    CHECK(strcmp(letters, "d") == 0, "only the adapter of powers of two");
    mrhiDestroyInstance(again);
    mrhiDestroyInstance(instance);
}

static void TestFeaturesAreMaskedByTheApi(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    mrhiDestroyInstance(instance);
    s_adapters[2].info.driver = mrhi_driverWebGpu;
    s_adapters[2].features = (mrhiFeatures){.shaderInt64 = true, .timestampQuery = true};
    s_adapters[1].info.driver = mrhi_driverD3d12;
    s_adapters[1].features = (mrhiFeatures){.textureCompressionAstc = true, .multiview = true};
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    CHECK(Find(instance, mrhi_powerHigh, false) == mrhi_success, "found");
    mrhiAdapterId ids[2];
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, ids, 2, &count) == mrhi_success && count == 2, "two");
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, ids[0], &features) == mrhi_success, "web features");
    CHECK(!features.shaderInt64 && features.timestampQuery, "no 64-bit integers in WGSL");
    CHECK(mrhiAdapter_GetFeatures(instance, ids[1], &features) == mrhi_success, "d3d12 features");
    CHECK(!features.textureCompressionAstc && features.multiview, "no ASTC on D3D12");
    CHECK(mrhiAdapter_GetFeatures(instance, (mrhiAdapterId){0, 0}, &features) == mrhi_errorStale,
          "a null id");
    uint64_t misuse = mrhiInstance_GetMisuse(instance);
    CHECK(mrhiAdapter_GetFeatures(instance, ids[0], nullptr) == mrhi_errorInvalid &&
              mrhiInstance_GetMisuse(instance) == misuse + 1,
          "no out, counted as misuse");
    mrhiLimits limits;
    CHECK(mrhiAdapter_GetLimits(instance, (mrhiAdapterId){0, 0}, &limits) == mrhi_errorStale,
          "a null id's limits");
    CHECK(mrhiAdapter_GetLimits(nullptr, ids[0], &limits) == mrhi_errorInvalid, "no instance");
    mrhiDestroyInstance(instance);
}

static void TestDefaultLimits(void)
{
    mrhiLimits floor = mrhiDefaultLimits();
    CHECK(floor.textureDimension2d == 8192 && floor.bindingTables == 4, "WebGPU's defaults");
    CHECK(floor.rootBlockBytes == 64 && floor.heapSize == 0 && floor.framesInFlight == 2,
          "the contract's own");
    CHECK(floor.storageBindingBytes == 134217728 && floor.bufferBytes == 268435456, "64-bit");
}

static void TestLimits(void)
{
    mrhiInstance* instance = Create(2, 2, true);
    CHECK(Find(instance, mrhi_powerHigh, true) == mrhi_errorCapacity, "three adapters, room for 2");
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, nullptr, 0, &count) == mrhi_success && count == 2,
          "two kept");
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request;
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "one");
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "two");
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_errorCapacity,
          "no room for a third answer");
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_success, "a drain");
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "room again");
    mrhiDestroyInstance(instance);
}

// Without the test driver, an instance lists the native driver's
// adapters, where the host has any, and never a test adapter.
static void TestWithoutTheTestDriver(void)
{
    mrhiInstance* instance = Create(64, 16, false);
    CHECK(Find(instance, mrhi_powerDefault, true) == mrhi_success, "answered");
    mrhiAdapterId ids[16];
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, ids, 16, &count) == mrhi_success && count <= 16,
          "listed");
    for (size_t i = 0; i < count; ++i)
    {
        mrhiAdapterInfo info;
        CHECK(mrhiAdapter_GetInfo(instance, ids[i], &info) == mrhi_success &&
                  info.driver != mrhi_driverTest,
              "a native adapter");
    }
    mrhiDestroyInstance(instance);
}

static void TestInvalidRequests(void)
{
    mrhiInstance* instance = Create(64, 16, true);
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request;
    mrhiInstanceNotification record;
    size_t count;
    CHECK(mrhiInstance_RequestAdapters(nullptr, &def, &request) == mrhi_errorInvalid,
          "no instance");
    CHECK(mrhiInstance_RequestAdapters(instance, nullptr, &request) == mrhi_errorInvalid, "no def");
    CHECK(mrhiInstance_RequestAdapters(instance, &def, nullptr) == mrhi_errorInvalid, "no out");
    def.preference = 3;
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_errorInvalid,
          "a bad preference");
    def = mrhiDefaultAdapterRequestDef();
    def.cookie = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_errorInvalid, "no cookie");
    def = mrhiDefaultAdapterRequestDef();
    mrhiChain critical = {.next = nullptr, .type = 0x7000u};
    def.next = &critical;
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_errorUnsupported,
          "an unknown critical extension");
    mrhiChain untyped = {.next = nullptr, .type = mrhi_structNone};
    def.next = &untyped;
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_errorInvalid,
          "an untyped node");
    CHECK(mrhiInstance_TakeNotification(instance, nullptr) == mrhi_errorInvalid, "no record");
    CHECK(mrhiInstance_TakeNotification(instance, &record) == mrhi_empty, "refusals queue nothing");
    CHECK(mrhiInstance_GetAdapters(instance, nullptr, 1, &count) == mrhi_errorInvalid,
          "a NULL array");
    CHECK(mrhiInstance_GetAdapters(instance, nullptr, 0, nullptr) == mrhi_errorInvalid, "no count");
    // A failure clears the ids and the count the caller filled.
    mrhiAdapterId listed[2];
    memset(listed, 0xA5, sizeof(listed));
    count = 99;
    CHECK(mrhiInstance_GetAdapters(nullptr, listed, 2, &count) == mrhi_errorInvalid && count == 0 &&
              listed[0].index1 == 0 && listed[0].generation == 0 && listed[1].index1 == 0 &&
              listed[1].generation == 0,
          "no instance, with the outputs cleared");
    CHECK(mrhiInstance_GetMisuse(instance) == 8, "each invalid call on the instance counted once");
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, (mrhiAdapterId){3, 9}, &info) == mrhi_errorStale, "stale");
    CHECK(mrhiAdapter_GetInfo(instance, (mrhiAdapterId){3, 9}, nullptr) == mrhi_errorInvalid,
          "no out");
    CHECK(mrhiInstance_GetMisuse(instance) == 9, "stale ids and unknown extensions are not misuse");
    CHECK(mrhiInstance_GetMisuse(nullptr) == 0, "no instance");
    mrhiDestroyInstance(instance);
}

// The adapters the last answer left out, checked against their names' first
// letters and their reasons.
static void CheckLeftOut(mrhiInstance* instance, const char* letters,
                         const mrhiLeftOutReason* reasons, const char* what)
{
    mrhiLeftOutAdapter told[MRHI_MAX_LEFT_OUT_ADAPTERS];
    size_t count = 0;
    CHECK(mrhiInstance_GetLeftOutAdapters(instance, told, MRHI_MAX_LEFT_OUT_ADAPTERS, &count) ==
              mrhi_success,
          "those left out");
    bool same = count == strlen(letters);
    for (size_t i = 0; same && i < count; ++i)
    {
        same = told[i].info.name[0] == letters[i] && told[i].reason == reasons[i];
    }
    CHECK(same, what);
}

// Adapters below the floor are told of, with why: one the driver leaves out,
// with its driver's version and the system's answer, one whose limits and one
// whose formats are too low. What the request excludes is not told of: a
// software adapter, a feature, a limit. A search that ends early tells of
// those it saw, and each answer replaces the one before.
static void TestLeftOut(void)
{
    mrhiInstance* instance = Create(64, 16, false);
    CheckLeftOut(instance, "", nullptr, "none before a search");
    mrhiDestroyInstance(instance);
    mrhiTestAdapter adapters[6] = {
        Adapter(mrhi_adapterDiscrete, "old"),    Adapter(mrhi_adapterDiscrete, "small"),
        Adapter(mrhi_adapterDiscrete, "format"), Adapter(mrhi_adapterIntegrated, "good"),
        Adapter(mrhi_adapterSoftware, "raster"), Adapter(mrhi_adapterSoftware, "lava"),
    };
    adapters[0].leftOut = mrhi_leftOutVersion;
    adapters[0].leftOutResult = -7;
    memcpy(adapters[0].info.driverVersion, "9.18", 4);
    adapters[0].info.driverVersionLength = 4;
    adapters[1].limits.textureDimension2d = 1;
    adapters[2].limitedFormat = mrhi_formatRgba8Unorm;
    adapters[4].limits.textureDimension2d = 1;
    adapters[5].leftOut = mrhi_leftOutVersion;
    s_driver = (mrhiTestDriverDef){
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = adapters,
        .adapterCount = 6,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    char letters[5] = {0};
    CHECK(Find(instance, mrhi_powerDefault, true) == mrhi_success, "answered");
    Listing(instance, letters);
    CHECK(strcmp(letters, "g") == 0, "the one that holds");
    // Those the driver leaves out come before those the core does.
    const mrhiLeftOutReason reasons[5] = {mrhi_leftOutVersion, mrhi_leftOutVersion,
                                          mrhi_leftOutLimit, mrhi_leftOutFormat, mrhi_leftOutLimit};
    CheckLeftOut(instance, "olsfr", reasons, "each of the others, with why");
    mrhiLeftOutAdapter first[1];
    size_t count = 0;
    CHECK(mrhiInstance_GetLeftOutAdapters(instance, first, 1, &count) == mrhi_success &&
              count == 5 && first[0].nativeResult == -7 && first[0].info.vendorId == 0x1234 &&
              first[0].info.driverVersionLength == 4 &&
              memcmp(first[0].info.driverVersion, "9.18", 4) == 0,
          "the system's answer and the driver's version, in less room than there are");
    CHECK(mrhiInstance_GetLeftOutAdapters(instance, nullptr, 0, &count) == mrhi_success &&
              count == 5,
          "the count alone");
    CHECK(mrhiInstance_GetLeftOutAdapters(instance, nullptr, 1, &count) == mrhi_errorInvalid &&
              mrhiInstance_GetLeftOutAdapters(instance, first, 1, nullptr) == mrhi_errorInvalid &&
              mrhiInstance_GetMisuse(instance) == 2,
          "no array, no count");
    CHECK(Find(instance, mrhi_powerDefault, false) == mrhi_success, "answered");
    const mrhiLeftOutReason cards[3] = {mrhi_leftOutVersion, mrhi_leftOutLimit, mrhi_leftOutFormat};
    CheckLeftOut(instance, "osf", cards, "no software one where none is allowed");
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.features.shaderF16 = true;
    CHECK(FindBy(instance, &request) == mrhi_success, "answered");
    CheckLeftOut(instance, "olsfr", reasons, "one without a feature asked for is not told of");
    request = mrhiDefaultAdapterRequestDef();
    request.preference = mrhi_powerDefault;
    request.maxAdapters = 1;
    CHECK(FindBy(instance, &request) == mrhi_success, "answered");
    CheckLeftOut(instance, "osf", cards, "those before the one that was enough");
    mrhiDestroyInstance(instance);
}

// An instance whose driver lists an adapter of a kind, then a discrete
// one, so that ranking them compares the kind.
static mrhiInstance* CreateListing(mrhiAdapterKind kind)
{
    s_adapters[0] = Adapter(kind, "neg");
    s_adapters[1] = Adapter(mrhi_adapterDiscrete, "dgpu");
    s_driver = (mrhiTestDriverDef){
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = s_adapters,
        .adapterCount = 2,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_driver.chain;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    return instance;
}

// Kinds are int32_t, so a check against a kind's last value alone would
// let a negative one through: a request's preference refuses -1 and
// INT32_MIN, and an adapter a driver lists with either ranks as no kind,
// read from no table.
static void TestNegativeKinds(void)
{
    static const int32_t negative[] = {-1, INT32_MIN};
    mrhiInstance* instance = Create(64, 16, true);
    for (size_t i = 0; i < sizeof(negative) / sizeof(negative[0]); ++i)
    {
        mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
        def.preference = negative[i];
        mrhiRequestId request;
        CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_errorInvalid,
              "a negative preference");
    }
    mrhiDestroyInstance(instance);
    for (size_t i = 0; i < sizeof(negative) / sizeof(negative[0]); ++i)
    {
        instance = CreateListing(negative[i]);
        char letters[5];
        CHECK(Find(instance, mrhi_powerHigh, true) == mrhi_success &&
                  Find(instance, mrhi_powerLow, true) == mrhi_success,
              "ranked under each preference");
        Listing(instance, letters);
        CHECK(strlen(letters) == 2, "both listed");
        mrhiDestroyInstance(instance);
    }
}

static void TestTestDriverDef(void)
{
    mrhiTestDriverDef driver = {
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = nullptr,
        .adapterCount = 1,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &driver.chain;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_errorInvalid && instance == nullptr,
          "adapters without an array");
}

int main(void)
{
    TestPreferenceOrders();
    TestTheBest();
    TestIdsStayAndGoStale();
    TestAnswerComesAtTheDrain();
    TestManyRequestsAtOnce();
    TestLimits();
    TestTheFloor();
    TestAlignmentsArePowersOfTwo();
    TestFeaturesAreMaskedByTheApi();
    TestDefaultLimits();
    TestWithoutTheTestDriver();
    TestInvalidRequests();
    TestLeftOut();
    TestNegativeKinds();
    TestTestDriverDef();
    return s_failures == 0 ? 0 : 1;
}
