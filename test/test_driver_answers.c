// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A driver's answers the core keeps in range on every build, with or
// without the validation layer: the test driver handed in from outside
// with one answer broken at a time. A poll that claims more events than
// the room it was given, a pipeline cache too large for its envelope, a
// memory alignment that would place resources over each other, a
// refused submission naming a code that is not a budget, an adapter of
// an unknown kind or with a name that is too long or not UTF-8, another
// adapter found where the table holds one, a
// pipeline answer for no pipeline compiling, and presentable surface caps
// that miss a floor.

#include "driver_test.h"
#include "test_container.h"
#include "test_harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/surface.h"

#include <string.h>

static mrhiTestAdapter s_adapter;
// What the driver lists its adapter as.
static mrhiAdapterInfo s_info = {.driver = mrhi_driverTest, .kind = mrhi_adapterDiscrete};
// The handle the driver lists it under; 0 for its own.
static uint64_t s_handle;
// The adapters the next instance keeps; 0 for the default.
static uint32_t s_adapterLimit;
static mrhiInstanceDriver s_made;
static mrhiInstanceDriverVtable s_vtable;
static const mrhiDeviceDriverVtable* s_deviceInner;
static mrhiDeviceDriverVtable s_deviceVtable;

// Set to make the next poll claim more events than its room, once:
// SIZE_MAX of them when s_claimAll is set, one past the room otherwise.
static bool s_claiming;
static bool s_claimAll;
// Set to have no frame finish.
static bool s_holding;
// Set to make the next device poll report s_injected alone, once.
static bool s_injecting;
static mrhiDriverEvent s_injected;
// The cache size the driver gives when asked for it; 0 for its own.
static size_t s_cacheBytes;
// Whether the driver gives s_alignment for a buffer's memory, and
// whether it keeps a texture on chip: 0 bytes at an alignment of 0.
static bool s_giveAlignment;
static uint64_t s_alignment;
static bool s_onChip;
// Whether a texture takes bytes that tell every field of its def, and how
// often the driver was asked.
static bool s_telling;
static uint32_t s_asked;
// Whether its next answer is a failure: a size of all ones, or an alignment
// that is no power of two.
static bool s_failing;
static bool s_huge;
// Whether the driver says that it has memory for uploads, and what it then
// gives: a region each, a function that gives none, or no function.
typedef enum Uploads
{
    uploadsTheCore,
    uploadsGiven,
    uploadsWithheld,
    uploadsNoFunction,
} Uploads;
#define UPLOAD_BYTES  2048
#define UPLOAD_FRAMES 3
static Uploads s_uploads;
static uint8_t s_regions[UPLOAD_FRAMES][UPLOAD_BYTES];
// The region of the last frame submitted, and whether its bytes were said
// to be there.
static uint32_t s_submittedRegion;
static bool s_submittedThere;
// The code a refused submission names; 0 to submit.
static mrhiDiagnosticCode s_budget;
// The caps the driver gives for its one surface of its own source.
static mrhiSurfaceCaps s_surfaceCaps;

// A source struct the driver defines, for a surface it makes itself.
#define OWN_SOURCE (MRHI_STRUCT_DRIVER_DEFINED | 1u)

// The claim: the room filled with answers to a tag nothing asked, the
// driver's own events left for the next poll, and a count past the room.
static size_t Claim(mrhiDriverEvent* events, size_t capacity, uint64_t unasked)
{
    s_claiming = false;
    for (size_t i = 0; i < capacity; ++i)
    {
        events[i] = (mrhiDriverEvent){unasked, mrhi_success};
    }
    return s_claimAll ? SIZE_MAX : capacity + 1;
}

static size_t PollInstance(void* self, mrhiDriverEvent* events, size_t capacity)
{
    return s_claiming ? Claim(events, capacity, UINT64_MAX)
                      : s_made.vtable->poll(self, events, capacity);
}

// Device tags at most UINT32_MAX are frames; none has that token.
static size_t PollDevice(void* self, mrhiDriverEvent* events, size_t capacity)
{
    if (s_holding)
    {
        return 0;
    }
    if (s_injecting && capacity > 0)
    {
        s_injecting = false;
        events[0] = s_injected;
        return 1;
    }
    return s_claiming ? Claim(events, capacity, UINT32_MAX)
                      : s_deviceInner->poll(self, events, capacity);
}

static size_t ExportCache(void* self, void* bytes, size_t capacity)
{
    if (s_cacheBytes != 0 && bytes == nullptr)
    {
        return s_cacheBytes;
    }
    return s_deviceInner->exportPipelineCache(self, bytes, capacity);
}

static void BufferMemory(const void* self, const mrhiBufferDef* def, uint64_t* bytesOut,
                         uint64_t* alignmentOut)
{
    s_deviceInner->bufferMemory(self, def, bytesOut, alignmentOut);
    if (s_giveAlignment)
    {
        *alignmentOut = s_alignment;
    }
}

// Bytes that differ between any two of a test's defs.
static uint64_t Tell(const mrhiTextureDef* def)
{
    const uint32_t fields[] = {def->kind,           def->format,         def->width,
                               def->height,         def->depthOrLayers,  def->mipLevels,
                               def->sampleCount,    def->usage,          def->viewFormats[0],
                               def->viewFormats[1], def->viewFormats[2], def->viewFormats[3]};
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
    {
        hash = (hash ^ fields[i]) * 16777619u;
    }
    return (uint64_t)256 * (1 + hash % (1u << 20));
}

static void TextureMemory(const void* self, const mrhiTextureDef* def, uint64_t* bytesOut,
                          uint64_t* alignmentOut)
{
    s_deviceInner->textureMemory(self, def, bytesOut, alignmentOut);
    ++s_asked;
    if (s_telling)
    {
        *bytesOut = Tell(def);
    }
    if (s_failing)
    {
        s_failing = false;
        *bytesOut = s_huge ? UINT64_MAX : *bytesOut;
        *alignmentOut = s_huge ? *alignmentOut : 3;
    }
    if (s_onChip)
    {
        *bytesOut = 0;
        *alignmentOut = 0;
    }
}

static uint8_t* UploadRegion(void* self, uint32_t region)
{
    (void)self;
    return s_uploads == uploadsGiven && region < UPLOAD_FRAMES ? s_regions[region] : nullptr;
}

static mrhiResult SubmitFrame(void* self, const mrhiDriverFrame* frame, uint64_t tag,
                              mrhiDiagnosticCode* budgetOut)
{
    s_submittedRegion = frame->stagingRegion;
    s_submittedThere =
        frame->stagingRegion < UPLOAD_FRAMES && frame->staging == s_regions[frame->stagingRegion];
    if (s_budget != 0)
    {
        *budgetOut = s_budget;
        return mrhi_errorCapacity;
    }
    return s_deviceInner->submitFrame(self, frame, tag, budgetOut);
}

static mrhiResult CreateSurface(void* self, const mrhiChain* source, const mrhiSurfaceDef* def,
                                uint64_t* handleOut)
{
    (void)self;
    (void)def;
    *handleOut = 1;
    return source->type == OWN_SOURCE ? mrhi_success : mrhi_errorUnsupported;
}

static void DestroySurface(void* self, uint64_t handle)
{
    (void)self;
    (void)handle;
}

static void GetSurfaceCaps(const void* self, uint64_t surface, uint64_t adapter,
                           mrhiSurfaceCaps* capsOut)
{
    (void)self;
    (void)surface;
    (void)adapter;
    *capsOut = s_surfaceCaps;
}

static mrhiResult CreateDevice(void* self, uint64_t adapter, const mrhiDeviceDef* def, uint64_t tag,
                               mrhiDeviceDriver* deviceOut, mrhiDeviceRefusal* refusalOut)
{
    mrhiResult status = s_made.vtable->createDevice(self, adapter, def, tag, deviceOut, refusalOut);
    if (status == mrhi_success)
    {
        s_deviceInner = deviceOut->vtable;
        s_deviceVtable = *deviceOut->vtable;
        s_deviceVtable.poll = PollDevice;
        s_deviceVtable.exportPipelineCache = ExportCache;
        s_deviceVtable.bufferMemory = BufferMemory;
        s_deviceVtable.textureMemory = TextureMemory;
        s_deviceVtable.submitFrame = SubmitFrame;
        s_deviceVtable.uploadRegion = s_uploads == uploadsNoFunction ? nullptr : UploadRegion;
        deviceOut->vtable = &s_deviceVtable;
    }
    return status;
}

// The test driver lists its adapter under the handle a test names.
// What the driver tells of adapters it left out, where its count is not 0.
static mrhiDriverLeftOut s_leftOut;

static size_t GetAdapters(void* self, const mrhiDriverSearch* search, mrhiDriverAdapter* adapters,
                          size_t capacity, mrhiDriverLeftOut* leftOut)
{
    size_t total = s_made.vtable->getAdapters(self, search, adapters, capacity, leftOut);
    if (s_leftOut.count != 0)
    {
        *leftOut = s_leftOut;
    }
    if (s_handle != 0 && total > 0 && capacity > 0)
    {
        adapters[0].handle = s_handle;
    }
    for (size_t i = 0; i < total && i < capacity; ++i)
    {
        adapters[i].mapsUploads = s_uploads != uploadsTheCore;
    }
    return total;
}

// The test driver knows its adapter by its own handle alone.
static void GetFormatCaps(const void* self, uint64_t adapter, mrhiFormat format,
                          mrhiFormatCaps* capsOut)
{
    s_made.vtable->getFormatCaps(self, s_handle != 0 ? 1 : adapter, format, capsOut);
}

// An instance on the test driver as an outside driver's code makes it,
// its poll, listing and devices changed.
static mrhiInstance* Start(void)
{
    s_adapter = (mrhiTestAdapter){
        .info = s_info,
        .limits = mrhiDefaultLimits(),
    };
    s_adapter.limits.framesInFlight = UPLOAD_FRAMES;
    mrhiTestDriverDef test = {
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = &s_adapter,
        .adapterCount = 1,
    };
    mrhiAllocator allocator = {0};
    CHECK(mrhiCreateTestDriver(&allocator, &test, 16, &s_made) == mrhi_success, "a driver");
    s_vtable = *s_made.vtable;
    s_vtable.poll = PollInstance;
    s_vtable.getAdapters = GetAdapters;
    s_vtable.getFormatCaps = GetFormatCaps;
    s_vtable.createDevice = CreateDevice;
    s_vtable.createSurface = CreateSurface;
    s_vtable.destroySurface = DestroySurface;
    s_vtable.getSurfaceCaps = GetSurfaceCaps;
    mrhiExternalDriverDef external = {
        .chain = {.next = nullptr, .type = mrhi_structExternalDriver},
        .vtable = &s_vtable,
        .driver = s_made.self,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &external.chain;
    def.limits.adapters = s_adapterLimit != 0 ? s_adapterLimit : def.limits.adapters;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    return instance;
}

// Lists the instance's one adapter.
static mrhiAdapterId FindAdapter(mrhiInstance* instance)
{
    mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    search.allowSoftware = true;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &search, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.request.index1 == request.index1 && record.outcome == mrhi_success &&
              mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success && count == 1,
          "one adapter");
    return adapter;
}

// The pipelines each device holds at once: one, so that the slot in use
// is the budget's last.
#define PIPELINES 1

static mrhiDevice* Open(mrhiInstance* instance)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = FindAdapter(instance);
    def.budgets.diagnostics = 8;
    def.budgets.pipelines = PIPELINES;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    return device;
}

// A poll that claims one event past its room, or SIZE_MAX of them,
// while a search and a frame wait: the core reads only the room, and
// both are answered at the next poll as the driver moved them.
static void TestPollClaims(void)
{
    for (int all = 0; all < 2; ++all)
    {
        s_claimAll = all == 1;
        mrhiInstance* instance = Start();
        s_claiming = true;
        FindAdapter(instance);
        CHECK(!s_claiming, "the search waited through the claim");
        mrhiDevice* device = Open(instance);
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        mrhiRequestId token = {0};
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                  mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
              "a frame submitted");
        s_claiming = true;
        mrhiDeviceNotification record;
        CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success && !s_claiming &&
                  record.kind == mrhi_deviceFrameDone && record.request.index1 == token.index1 &&
                  record.outcome == mrhi_success,
              "the frame answered after the claim");
        CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_empty &&
                  mrhiDevice_GetState(device) == mrhi_deviceReady,
              "and nothing else");
        mrhiDestroyDevice(device);
        mrhiDestroyInstance(instance);
    }
    s_claimAll = false;
}

// A cache whose size cannot hold the envelope's 64-byte header with it
// fails as the driver's; the largest that can is taken.
static void TestCacheSize(void)
{
    mrhiInstance* instance = Start();
    mrhiDevice* device = Open(instance);
    const size_t given[] = {SIZE_MAX, SIZE_MAX - 63, SIZE_MAX - 64};
    const mrhiResult expected[] = {mrhi_errorPlatform, mrhi_errorPlatform, mrhi_success};
    for (size_t i = 0; i < sizeof(given) / sizeof(given[0]); ++i)
    {
        s_cacheBytes = given[i];
        size_t size = 1;
        CHECK(mrhiDevice_GetPipelineCache(device, nullptr, 0, &size) == expected[i] &&
                  size == (expected[i] == mrhi_success ? SIZE_MAX : 0),
              "the cache's size");
    }
    s_cacheBytes = 0;
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

// A declared buffer whose memory alignment is zero or not a power of two
// fails the compile as the driver's, the frame staying open; a power of
// two places it, and so does no memory at all.
static void TestAlignments(void)
{
    mrhiInstance* instance = Start();
    mrhiDevice* device = Open(instance);
    const uint64_t given[] = {0, 3, 96, (UINT64_C(1) << 63) + 1, 1, 1u << 16, UINT64_C(1) << 63};
    for (size_t i = 0; i < sizeof(given) / sizeof(given[0]); ++i)
    {
        s_giveAlignment = true;
        s_alignment = given[i];
        bool power = given[i] != 0 && (given[i] & (given[i] - 1)) == 0;
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "begun");
        mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
        bufferDef.size = 256;
        mrhiResourceId buffer = {0};
        CHECK(mrhiDeclareBuffer(device, &bufferDef, &buffer) == mrhi_success, "declared");
        mrhiAccess access = {.resource = buffer, .kind = mrhi_accessCopyDestination};
        mrhiPassDef passDef = mrhiDefaultPassDef();
        passDef.neverCull = true;
        passDef.accesses = &access;
        passDef.accessCount = 1;
        mrhiPassId pass = {0};
        CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success, "a pass");
        CHECK(mrhiDevice_CompileFrame(device) == (power ? mrhi_success : mrhi_errorPlatform),
              "compiled only with a power of two");
        CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "the frame still open to drop");
    }
    s_giveAlignment = false;
    // A texture kept on chip takes no memory, so its alignment is not
    // read.
    s_onChip = true;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "begun");
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 4;
    textureDef.height = 4;
    mrhiResourceId texture = {0};
    CHECK(mrhiDeclareTexture(device, &textureDef, &texture) == mrhi_success, "declared");
    mrhiAccess access = {
        .resource = texture,
        .kind = mrhi_accessCopyDestination,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.neverCull = true;
    passDef.accesses = &access;
    passDef.accessCount = 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiDevice_DropFrame(device) == mrhi_success,
          "a texture on chip compiled");
    s_onChip = false;
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

// A submission refused for capacity names its budget with a submit code;
// any other code, or none the contract lists, is not recorded.
static void TestSubmitBudget(void)
{
    mrhiInstance* instance = Start();
    mrhiDevice* device = Open(instance);
    const mrhiDiagnosticCode given[] = {
        -1,
        INT32_MIN,
        INT32_MAX,
        mrhi_diagnosticNullArgument,
        mrhi_diagnosticSubmitMemory,
        mrhi_diagnosticSubmitDescriptors,
        mrhi_diagnosticSubmitScratch,
        mrhi_diagnosticSubmitCommandLists,
        mrhi_diagnosticSubmitKernel,
    };
    for (size_t i = 0; i < sizeof(given) / sizeof(given[0]); ++i)
    {
        s_budget = given[i];
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        mrhiRequestId token = {0};
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                  mrhiDevice_SubmitFrame(device, &token) == mrhi_errorCapacity,
              "refused for capacity");
        mrhiDiagnostic record = {0};
        mrhiResult taken = mrhiDevice_TakeDiagnostic(device, &record);
        CHECK(i < 4 ? taken == mrhi_empty : taken == mrhi_success && record.code == given[i],
              "only a submit code recorded");
    }
    s_budget = 0;
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

// An adapter listed with a kind the contract does not list (-1,
// INT32_MIN or one past the last) reads as mrhi_adapterUnknown, and the
// last kind as itself. Its name ends within its room before the first
// byte that is not well-formed UTF-8: a character the room cuts, a
// malformed byte or a NUL; a character that ends at the room's last byte
// is kept.
static void TestAdapterInfo(void)
{
    const mrhiAdapterKind kinds[] = {-1, INT32_MIN, mrhi_adapterSoftware + 1, mrhi_adapterSoftware};
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i)
    {
        s_info.kind = kinds[i];
        mrhiInstance* instance = Start();
        mrhiAdapterInfo info;
        CHECK(mrhiAdapter_GetInfo(instance, FindAdapter(instance), &info) == mrhi_success &&
                  info.kind == (i < 3 ? mrhi_adapterUnknown : mrhi_adapterSoftware),
              "the kind the program reads");
        mrhiDestroyInstance(instance);
    }
    s_info.kind = mrhi_adapterDiscrete;
    enum
    {
        ROOM = MRHI_ADAPTER_NAME_BYTES
    };
    // The offset and bytes put over a name of 'a's, its length, and the
    // length the program reads.
    static const struct
    {
        size_t at;
        const char* bytes;
        size_t count;
        size_t length;
        size_t read;
    } names[] = {
        {0, "", 0, ROOM + 1, ROOM},
        {0, "", 0, SIZE_MAX, ROOM},
        {ROOM - 1, "\xC3", 1, ROOM + 1, ROOM - 1},
        {ROOM - 2, "\xE2\x82", 2, ROOM, ROOM - 2},
        {2, "\xFF", 1, 5, 2},
        {2, "\0", 1, 5, 2},
        {ROOM - 2, "\xC3\xA9", 2, ROOM, ROOM},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    {
        memset(s_info.name, 'a', ROOM);
        memcpy(s_info.name + names[i].at, names[i].bytes, names[i].count);
        s_info.nameLength = names[i].length;
        mrhiInstance* instance = Start();
        mrhiAdapterInfo info;
        CHECK(mrhiAdapter_GetInfo(instance, FindAdapter(instance), &info) == mrhi_success &&
                  info.nameLength == names[i].read &&
                  memcmp(info.name, s_info.name, info.nameLength) == 0,
              "the name the program reads");
        mrhiDestroyInstance(instance);
    }
    s_info = (mrhiAdapterInfo){.driver = mrhi_driverTest, .kind = mrhi_adapterDiscrete};
}

// A driver that tells of adapters left out beyond the contract: more than
// there is room for, for reasons the contract does not list, of an unknown
// kind, with a version longer than its room. The program reads as many as
// there is room for, each with a reason and texts that hold.
static void TestLeftOutAnswers(void)
{
    s_leftOut.count = UINT32_MAX;
    for (uint32_t i = 0; i < MRHI_MAX_LEFT_OUT_ADAPTERS; ++i)
    {
        mrhiLeftOutAdapter* adapter = &s_leftOut.adapters[i];
        *adapter = (mrhiLeftOutAdapter){
            .info = {.kind = -1, .nameLength = 3, .driverVersionLength = SIZE_MAX},
            .reason = i % 2 == 0 ? 0 : INT32_MAX,
            .nativeResult = -5,
        };
        memcpy(adapter->info.name, "a\xFFz", 3);
        memset(adapter->info.driverVersion, '1', MRHI_ADAPTER_DRIVER_VERSION_BYTES);
    }
    mrhiInstance* instance = Start();
    (void)FindAdapter(instance);
    mrhiLeftOutAdapter told[MRHI_MAX_LEFT_OUT_ADAPTERS];
    size_t count = 0;
    CHECK(mrhiInstance_GetLeftOutAdapters(instance, told, MRHI_MAX_LEFT_OUT_ADAPTERS, &count) ==
                  mrhi_success &&
              count == MRHI_MAX_LEFT_OUT_ADAPTERS,
          "as many as there is room for");
    for (size_t i = 0; i < MRHI_MAX_LEFT_OUT_ADAPTERS && i < count; ++i)
    {
        CHECK(told[i].reason == mrhi_leftOutOpen && told[i].nativeResult == -5 &&
                  told[i].info.kind == mrhi_adapterUnknown && told[i].info.nameLength == 1 &&
                  told[i].info.driverVersionLength == MRHI_ADAPTER_DRIVER_VERSION_BYTES,
              "each held to the contract");
    }
    mrhiDestroyInstance(instance);
    s_leftOut.count = 0;
}

// A compute pipeline left compiling, and its request.
static mrhiRequestId StartPipeline(mrhiDevice* device, mrhiComputePipelineId* pipelineOut)
{
    Reset();
    s_sections[BINDINGS].size = 0;
    Assemble();
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_container;
    shaderDef.byteCount = s_size;
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    CHECK(mrhiCreateShader(device, &shaderDef, &def.shader) == mrhi_success, "a shader");
    def.entry = "cs";
    def.entryLength = 2;
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &def, pipelineOut, &request) == mrhi_success,
          "a pipeline compiling");
    CHECK(mrhiDestroyShader(device, def.shader) == mrhi_success, "its shader destroyed");
    return request;
}

// Whether the device's next answer is the pipeline request's, with the
// outcome, and nothing follows it.
static bool AnsweredOnce(mrhiDevice* device, mrhiRequestId request, mrhiResult outcome)
{
    mrhiDeviceNotification record;
    return mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
           record.kind == mrhi_devicePipelineReady && record.request.index1 == request.index1 &&
           record.outcome == outcome && mrhiDevice_TakeNotification(device, &record) == mrhi_empty;
}

// Pipeline answers that name no compiling pipeline: a slot past the
// budget, the slot of a pipeline already answered, and a compiling
// slot's other request. The core asked none of them, so each is left
// unanswered and the pipelines keep their own answers.
static void TestPipelineAnswers(void)
{
    mrhiInstance* instance = Start();
    mrhiDevice* device = Open(instance);
    mrhiComputePipelineId ready = {0};
    mrhiRequestId readyRequest = StartPipeline(device, &ready);
    CHECK(AnsweredOnce(device, readyRequest, mrhi_success), "a pipeline ready");
    const uint64_t unasked[] = {
        ((uint64_t)(PIPELINES + 1) << 32) | readyRequest.index1,
        ((uint64_t)UINT32_MAX << 32) | readyRequest.index1,
        ((uint64_t)ready.index1 << 32) | readyRequest.index1,
    };
    for (size_t i = 0; i < sizeof(unasked) / sizeof(unasked[0]); ++i)
    {
        s_injected = (mrhiDriverEvent){unasked[i], mrhi_errorPlatform};
        s_injecting = true;
        mrhiDeviceNotification record;
        CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_empty && !s_injecting,
              "an answer past the budget, or for a ready pipeline, ignored");
    }
    CHECK(mrhiDestroyComputePipeline(device, ready) == mrhi_success, "the ready one destroyed");
    mrhiComputePipelineId compiling = {0};
    mrhiRequestId request = StartPipeline(device, &compiling);
    s_injected = (mrhiDriverEvent){((uint64_t)compiling.index1 << 32) | (request.index1 + 1),
                                   mrhi_errorPlatform};
    s_injecting = true;
    CHECK(AnsweredOnce(device, request, mrhi_success) && !s_injecting,
          "another request's answer ignored, the pipeline's own taken");
    CHECK(mrhiDestroyComputePipeline(device, compiling) == mrhi_success, "destroyed");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
}

// Caps a driver reports as presentable without one of the floors: FIFO,
// opaque alpha, render target usage, a twin, views or images, or 8-bit
// sRGB in Rec. 709 (here 8-bit in Display P3, linear, or of extended
// range, or half floats only). The
// adapter reads as not presenting, its caps all zeros, and a search for
// adapters that present to the surface finds none; twin images alone,
// and an rgba8 sRGB color behind another, meet the floors.
static void TestSurfaceFloors(void)
{
    const mrhiSurfaceCaps floors = {
        .presentable = true,
        .colorCount = 1,
        .colors = {{.format = mrhi_formatBgra8Unorm}},
        .presentModes = mrhi_presentFifoBit | mrhi_presentMailboxBit,
        .alphaModes = mrhi_alphaOpaqueBit,
        .usages = mrhi_textureRenderTarget | mrhi_textureCopySource,
        .twinViews = true,
    };
    // Missing each floor in turn, and last two that meet them all: twin
    // images alone, and 8-bit sRGB as rgba8 behind another color.
    mrhiSurfaceCaps missing[10];
    for (size_t i = 0; i < 10; ++i)
    {
        missing[i] = floors;
    }
    missing[0].presentModes = mrhi_presentMailboxBit;
    missing[1].alphaModes = mrhi_alphaPremultipliedBit;
    missing[2].usages = mrhi_textureCopySource;
    missing[3].twinViews = false;
    missing[4].colors[0].primaries = mrhi_primariesDisplayP3;
    missing[5].colors[0] = (mrhiSurfaceColor){mrhi_formatRgba16Float, mrhi_primariesBt709,
                                              mrhi_transferLinear, mrhi_rangeExtended};
    missing[6].colors[0].transfer = mrhi_transferLinear;
    missing[7].colors[0].range = mrhi_rangeExtended;
    missing[8].twinViews = false;
    missing[8].twinImages = true;
    missing[9].colorCount = 2;
    missing[9].colors[0] = missing[5].colors[0];
    missing[9].colors[1] = (mrhiSurfaceColor){.format = mrhi_formatRgba8Unorm};
    mrhiInstance* instance = Start();
    mrhiAdapterId adapter = FindAdapter(instance);
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    mrhiChain own = {.next = nullptr, .type = OWN_SOURCE};
    def.next = &own;
    mrhiSurfaceId surface = {0};
    CHECK(mrhiCreateSurface(instance, &def, &surface) == mrhi_success, "a surface");
    const mrhiSurfaceCaps none = {0};
    mrhiSurfaceCaps caps;
    for (size_t i = 0; i < 10; ++i)
    {
        s_surfaceCaps = missing[i];
        bool presents = i >= 8;
        CHECK(mrhiSurface_GetCaps(instance, surface, adapter, &caps) == mrhi_success &&
                  caps.presentable == presents &&
                  (presents || memcmp(&caps, &none, sizeof(caps)) == 0),
              "presenting only with every floor");
    }
    s_surfaceCaps = floors;
    CHECK(mrhiSurface_GetCaps(instance, surface, adapter, &caps) == mrhi_success &&
              caps.presentable,
          "and with all of them");
    // Last, since the search's answer replaces the adapters listed.
    s_surfaceCaps = missing[0];
    mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    search.compatibleSurface = surface;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    size_t count = 1;
    CHECK(mrhiInstance_RequestAdapters(instance, &search, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiInstance_GetAdapters(instance, nullptr, 0, &count) == mrhi_success && count == 0,
          "no adapter found for a surface without a floor");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "destroyed");
    s_surfaceCaps = (mrhiSurfaceCaps){0};
    mrhiDestroyInstance(instance);
}

// A card whose driver was updated comes back under another handle. In a
// full table it takes the place of the one that is gone, whose id is stale.
static void TestAnotherAdapter(void)
{
    s_adapterLimit = 1;
    mrhiInstance* instance = Start();
    const mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    mrhiAdapterId ids[3] = {{0}};
    for (uint32_t i = 0; i < 3; ++i)
    {
        s_handle = 100 + i;
        mrhiRequestId request;
        mrhiInstanceNotification record;
        size_t count = 0;
        CHECK(mrhiInstance_RequestAdapters(instance, &search, &request) == mrhi_success &&
                  mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                  record.outcome == mrhi_success &&
                  mrhiInstance_GetAdapters(instance, &ids[i], 1, &count) == mrhi_success &&
                  count == 1,
              "one adapter");
        mrhiAdapterInfo info;
        CHECK(mrhiAdapter_GetInfo(instance, ids[i], &info) == mrhi_success, "known by its id");
        CHECK(i == 0 || mrhiAdapter_GetInfo(instance, ids[i - 1], &info) == mrhi_errorStale,
              "the one before is gone");
    }
    s_handle = 0;
    s_adapterLimit = 0;
    mrhiDestroyInstance(instance);
}

// A declared texture of a test, and the one use a pass makes of it.
typedef struct Declared
{
    mrhiTextureDef def;
    mrhiTextureUsage usage;
} Declared;

#define MOST_DECLARED 80

// Adds a pass that writes a declared texture's first mip as its usage says.
static void Write(mrhiDevice* device, mrhiResourceId resource, mrhiTextureUsage usage)
{
    const mrhiAccess write = {
        .resource = resource,
        .kind = usage == mrhi_textureStorage ? mrhi_accessStorageWrite : mrhi_accessCopyDestination,
        .range = {.mipCount = 1, .layerCount = MRHI_REMAINING},
    };
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.neverCull = true;
    if (usage == mrhi_textureRenderTarget)
    {
        pass.colorTargets[0] = (mrhiColorTarget){.resource = resource, .load = mrhi_loadClear};
        pass.colorTargetCount = 1;
    }
    else
    {
        pass.accesses = &write;
        pass.accessCount = 1;
    }
    mrhiPassId id = {0};
    CHECK(mrhiAddPass(device, &pass, &id) == mrhi_success, "a pass");
}

// Compiles a frame that declares textures, the last first where asked, and
// checks what each takes: how often the driver was asked.
static uint32_t AskedFor(mrhiDevice* device, const Declared* declared, uint32_t count, bool back)
{
    mrhiResourceId resources[MOST_DECLARED] = {{0}};
    const mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t at = back ? count - 1 - i : i;
        CHECK(mrhiDeclareTexture(device, &declared[at].def, &resources[at]) == mrhi_success,
              "a texture");
        Write(device, resources[at], declared[at].usage);
    }
    s_asked = 0;
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < count; ++i)
    {
        mrhiResourcePlan plan = {0};
        mrhiTextureDef used = declared[i].def;
        // One that a single pass renders to is transient.
        used.usage = declared[i].usage |
                     (declared[i].usage == mrhi_textureRenderTarget ? mrhi_textureTransient : 0);
        CHECK(mrhiResource_GetPlan(device, resources[i], &plan) == mrhi_success &&
                  plan.memoryBytes == Tell(&used),
              "the bytes of its own def");
    }
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
    return s_asked;
}

// A driver that fails once is asked again for the next frame.
static void TestMeasuredFailure(void)
{
    s_telling = true;
    mrhiInstance* instance = Start();
    mrhiDevice* device = Open(instance);
    Declared texture = {.def = mrhiDefaultTextureDef(), .usage = mrhi_textureStorage};
    texture.def.format = mrhi_formatRgba8Unorm;
    texture.def.width = 64;
    texture.def.height = 64;
    for (int huge = 0; huge < 2; ++huge)
    {
        s_failing = true;
        s_huge = huge == 1;
        const mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        mrhiResourceId resource = {0};
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                  mrhiDeclareTexture(device, &texture.def, &resource) == mrhi_success,
              "a frame");
        Write(device, resource, texture.usage);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_errorPlatform, "a failure");
        CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
        CHECK(AskedFor(device, &texture, 1, false) == 1, "asked again");
        CHECK(AskedFor(device, &texture, 1, false) == 0, "and kept once it is right");
        // Another, which the driver has not been asked for.
        ++texture.def.width;
    }
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    s_telling = false;
}

// The driver is asked once for what a declared texture takes, however many
// frames declare a like one and in whatever order, and once for each that
// differs in anything; also past the most the core keeps.
static void TestMeasuredTextures(void)
{
    s_telling = true;
    mrhiInstance* instance = Start();
    mrhiDevice* device = Open(instance);
    Declared declared[MOST_DECLARED];
    for (uint32_t i = 0; i < MOST_DECLARED; ++i)
    {
        declared[i] = (Declared){.def = mrhiDefaultTextureDef(), .usage = mrhi_textureStorage};
        declared[i].def.format = mrhi_formatRgba8Unorm;
        declared[i].def.width = i < 12 ? 64 : 100 + i;
        declared[i].def.height = 64;
    }
    declared[1].def.width = 65;
    declared[2].def.height = 65;
    declared[3].def.kind = mrhi_texture2dArray;
    declared[3].def.depthOrLayers = 6;
    declared[4].def.kind = mrhi_textureCube;
    declared[4].def.depthOrLayers = 6;
    declared[5].def.kind = mrhi_texture2dArray;
    declared[5].def.depthOrLayers = 7;
    declared[6].def.mipLevels = 2;
    declared[7].def.format = mrhi_formatRgba16Float;
    declared[8].def.viewFormats[0] = mrhi_formatRgba8UnormSrgb;
    declared[9].usage = mrhi_textureCopyDestination;
    declared[10].usage = mrhi_textureRenderTarget;
    declared[11].usage = mrhi_textureRenderTarget;
    declared[11].def.sampleCount = 4;
    CHECK(AskedFor(device, declared, 12, false) == 12, "asked for each");
    CHECK(AskedFor(device, declared, 12, false) == 0 && AskedFor(device, declared, 12, true) == 0 &&
              AskedFor(device, declared + 3, 5, false) == 0,
          "and not again, in the same order, another, or without some");
    CHECK(AskedFor(device, declared, MOST_DECLARED, false) >= MOST_DECLARED - 12,
          "for more than are kept");
    CHECK(AskedFor(device, declared + 20, MOST_DECLARED - 20, false) == 0,
          "of which the last stay");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    s_telling = false;
}

// Begins a frame that writes a buffer full of a value.
static void Upload(mrhiDevice* device, mrhiBufferId buffer, uint8_t value)
{
    uint8_t bytes[UPLOAD_BYTES];
    memset(bytes, value, sizeof(bytes));
    const mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId resource = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &resource) == mrhi_success,
          "a frame");
    const mrhiAccess access = {.resource = resource, .kind = mrhi_accessCopyDestination};
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.neverCull = true;
    passDef.accesses = &access;
    passDef.accessCount = 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_WriteBuffer(device, pass, resource, 0, bytes, sizeof(bytes)) ==
                  mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "an upload");
}

// Submits the open frame, whose region must be the driver's: which it is.
static uint32_t SubmitUpload(mrhiDevice* device)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success && s_submittedThere,
          "handed over where it was written");
    return s_submittedRegion;
}

MRHI_NODISCARD static bool RegionHolds(uint32_t region, uint8_t value)
{
    bool same = true;
    for (uint32_t i = 0; same && i < UPLOAD_BYTES; ++i)
    {
        same = s_regions[region][i] == value;
    }
    return same;
}

// Uploads are written into the memory a driver gives. While a frame runs,
// nothing else is written to its region; one that was dropped or has
// finished gives its region back.
static void TestUploadRegions(void)
{
    s_uploads = uploadsGiven;
    mrhiInstance* instance = Start();
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = FindAdapter(instance);
    def.budgets.frameUploadBytes = UPLOAD_BYTES;
    def.limits.framesInFlight = UPLOAD_FRAMES;
    mrhiDevice* device = nullptr;
    mrhiRequestId request = {0};
    mrhiInstanceNotification opened;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &opened) == mrhi_success &&
              opened.outcome == mrhi_success,
          "a device");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = UPLOAD_BYTES;
    bufferDef.usage = mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, &bufferDef, &buffer) == mrhi_success, "a buffer");
    uint32_t regions[UPLOAD_FRAMES];
    s_holding = true;
    for (uint32_t i = 0; i < UPLOAD_FRAMES; ++i)
    {
        Upload(device, buffer, (uint8_t)(100 + i));
        CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
        Upload(device, buffer, (uint8_t)(1 + i));
        regions[i] = SubmitUpload(device);
        for (uint32_t j = 0; j <= i; ++j)
        {
            CHECK(RegionHolds(regions[j], (uint8_t)(1 + j)), "each running frame's own bytes");
        }
    }
    const mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_errorCapacity,
          "no region while all frames run");
    s_holding = false;
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    Upload(device, buffer, 9);
    CHECK(RegionHolds(SubmitUpload(device), 9), "a finished frame's region again");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    s_uploads = uploadsTheCore;
}

// A driver that says it has memory for uploads and gives none is refused.
static void TestUploadsWithheld(void)
{
    for (int no = 0; no < 2; ++no)
    {
        s_uploads = no == 0 ? uploadsWithheld : uploadsNoFunction;
        mrhiInstance* instance = Start();
        mrhiDeviceDef def = mrhiDefaultDeviceDef();
        def.adapter = FindAdapter(instance);
        mrhiDevice* device = nullptr;
        mrhiRequestId request = {0};
        CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_errorPlatform &&
                  device == nullptr,
              "refused");
        def.budgets.frameUploadBytes = 0;
        CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success,
              "but for a device that uploads nothing, which is not asked");
        mrhiDestroyDevice(device);
        mrhiDestroyInstance(instance);
    }
    s_uploads = uploadsTheCore;
}

int main(void)
{
    TestPollClaims();
    TestCacheSize();
    TestAlignments();
    TestMeasuredTextures();
    TestMeasuredFailure();
    TestUploadRegions();
    TestUploadsWithheld();
    TestSubmitBudget();
    TestAdapterInfo();
    TestLeftOutAnswers();
    TestAnotherAdapter();
    TestPipelineAnswers();
    TestSurfaceFloors();
    return s_failures == 0 ? 0 : 1;
}
