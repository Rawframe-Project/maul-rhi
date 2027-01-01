// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Shared textures on test driver devices, two devices of one instance
// standing for two processes: the feature and the shape refused at
// creation; exports refused outside the maker's turn; every field of a
// description refused as hostile input; the two sides taking turns, each
// refused a frame's import outside its own and ready only once the other
// side's frame has finished on the GPU; a hand-over refused for what is
// not an imported shared texture, and a dropped one changing nothing; a
// consumer handing back a texture it never drew; a producer at twice the
// consumer's rate never waiting on a ring of three or four, and waiting
// on a ring of two; either side's texture outliving the other's; and an
// export opened once at a time, never ready again once its turn passed,
// nor while a frame of its earlier texture still hands it back.

#include "test_harness.h"

#include "maul-rhi/test.h"

// Two instances, each with one adapter: the first's devices share with
// each other, the second's adapter is another adapter.
static mrhiTestAdapter s_adapters[2];
static mrhiTestDriverDef s_drivers[2];
static mrhiInstance* s_instances[2];

// Makes an instance whose adapter grants shared textures or not, and
// holds its devices' frames until a wait or not.
static void MakeInstance(uint32_t at, bool feature, bool hold)
{
    s_adapters[at] = (mrhiTestAdapter){
        .info = {.driver = mrhi_driverTest, .kind = mrhi_adapterDiscrete},
        .limits = mrhiDefaultLimits(),
        .holdFrames = hold,
    };
    s_adapters[at].features.sharedTextures = feature;
    s_drivers[at] = (mrhiTestDriverDef){
        .chain = {.next = nullptr, .type = mrhi_structTestDriver},
        .adapters = &s_adapters[at],
        .adapterCount = 1,
    };
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &s_drivers[at].chain;
    CHECK(mrhiCreateInstance(&def, &s_instances[at]) == mrhi_success, "the instance");
    mrhiAdapterRequestDef search = mrhiDefaultAdapterRequestDef();
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_RequestAdapters(s_instances[at], &search, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(s_instances[at], &record) == mrhi_success,
          "the adapter found");
}

// Opens a device on an instance's adapter, asking for shared textures or
// not. Its frames neither upload nor read back, use no pipeline, and
// record no commands but the library's clears: with the default budgets,
// the four devices a test holds at once would pass the web's 16 MiB heap.
static mrhiDevice* Open(uint32_t at, bool feature)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.features.sharedTextures = feature;
    def.budgets.diagnostics = 4;
    def.budgets.frameCommandBytes = 64 * 1024;
    def.budgets.frameUploadBytes = 0;
    def.budgets.readbackBytes = 0;
    def.budgets.readbacks = 0;
    def.budgets.pipelines = 1;
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(s_instances[at], &def.adapter, 1, &count) == mrhi_success &&
              count == 1,
          "one adapter");
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(s_instances[at], &def, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(s_instances[at], &record) == mrhi_success,
          "the device ready");
    return device;
}

static void DestroyInstances(void)
{
    for (uint32_t i = 0; i < 2; ++i)
    {
        mrhiDestroyInstance(s_instances[i]);
        s_instances[i] = nullptr;
    }
}

// The usages a producer makes its shared textures with.
#define PRODUCED                                                                                   \
    (mrhi_textureSampled | mrhi_textureCopyDestination | mrhi_textureRenderTarget |                \
     mrhi_textureShared)

static mrhiTextureDef SharedDef(void)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatBgra8Unorm;
    def.width = 64;
    def.height = 32;
    def.usage = PRODUCED;
    return def;
}

static mrhiTextureId MakeShared(mrhiDevice* device)
{
    mrhiTextureDef def = SharedDef();
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a shared texture");
    return texture;
}

static mrhiTextureId MakePlain(mrhiDevice* device)
{
    mrhiTextureDef def = SharedDef();
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a texture");
    return texture;
}

static mrhiSharedTexture Export(mrhiDevice* device, mrhiTextureId texture)
{
    mrhiSharedTexture shared = {0};
    CHECK(mrhiTexture_ExportShared(device, texture, &shared) == mrhi_success, "exported");
    return shared;
}

// Opens a description on a device: the answer, with the null id on any
// refusal.
static mrhiResult Import(mrhiDevice* device, const mrhiSharedTexture* shared,
                         mrhiTextureId* textureOut)
{
    mrhiSharedTextureDef def = mrhiDefaultSharedTextureDef();
    def.label = "viewport";
    def.labelLength = sizeof("viewport") - 1;
    def.shared = *shared;
    *textureOut = (mrhiTextureId){.index1 = 99, .generation = 99};
    mrhiResult status = mrhiImportSharedTexture(device, &def, textureOut);
    CHECK(status == mrhi_success || (textureOut->index1 == 0 && textureOut->generation == 0),
          "the null id on a refusal");
    return status;
}

static mrhiTextureId Opened(mrhiDevice* device, const mrhiSharedTexture* shared)
{
    mrhiTextureId texture = {0};
    CHECK(Import(device, shared, &texture) == mrhi_success, "opened");
    return texture;
}

static bool Ready(mrhiDevice* device, mrhiTextureId texture)
{
    bool ready = true;
    CHECK(mrhiTexture_IsSharedReady(device, texture, &ready) == mrhi_success, "asked");
    return ready;
}

// Whether the device's newest diagnostic is a code, taking them all.
static bool Diagnosed(mrhiDevice* device, mrhiDiagnosticCode code)
{
    mrhiDiagnostic diagnostic = {0};
    mrhiDiagnosticCode newest = 0;
    while (mrhiDevice_TakeDiagnostic(device, &diagnostic) == mrhi_success)
    {
        newest = diagnostic.code;
    }
    return newest == code;
}

static void Begin(mrhiDevice* device)
{
    mrhiFrameDef def = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &def) == mrhi_success, "begun");
}

static mrhiRequestId Submit(mrhiDevice* device)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
    return token;
}

// Takes in the frames the device's GPU finished, as a program's loop does.
static void Poll(mrhiDevice* device)
{
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
}

static mrhiResourceId Bring(mrhiDevice* device, mrhiTextureId texture)
{
    mrhiResourceId resource = {0};
    CHECK(mrhiImportTexture(device, texture, &resource) == mrhi_success, "imported");
    return resource;
}

// Adds a kept pass making one access to all of a resource: a
// graphics pass samples it, a transfer pass copies.
static void Use(mrhiDevice* device, mrhiResourceId resource, mrhiAccessKind kind)
{
    const mrhiAccess access = {
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = kind == mrhi_accessSampled ? mrhi_passGraphics : mrhi_passTransfer;
    def.neverCull = true;
    def.accesses = &access;
    def.accessCount = 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
}

// One frame on a device that makes an access to a shared texture, or none
// for kind -1, and hands it over.
static mrhiRequestId Turn(mrhiDevice* device, mrhiTextureId texture, mrhiAccessKind kind)
{
    Begin(device);
    mrhiResourceId resource = Bring(device, texture);
    if (kind >= 0)
    {
        Use(device, resource, kind);
    }
    CHECK(mrhiResource_HandOver(device, resource) == mrhi_success, "handed over");
    return Submit(device);
}

enum
{
    NO_ACCESS = -1,
};

// The compiled frame's last barrier, at the frame's end.
static mrhiBarrier LastBarrier(mrhiDevice* device)
{
    mrhiBarrier barriers[8];
    size_t count = 0;
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiDevice_GetFrameBarriers(device, barriers, 8, &count) == mrhi_success &&
              count > 0 && count <= 8,
          "compiled");
    return count > 0 && count <= 8 ? barriers[count - 1] : (mrhiBarrier){0};
}

static void TestCreation(void)
{
    MakeInstance(0, false, false);
    MakeInstance(1, true, false);
    mrhiDevice* bare = Open(0, false);
    mrhiDevice* unasked = Open(1, false);
    mrhiDevice* device = Open(1, true);
    mrhiTextureDef def = SharedDef();
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(bare, &def, &texture) == mrhi_errorUnsupported &&
              mrhiCreateTexture(unasked, &def, &texture) == mrhi_errorUnsupported,
          "not without the feature");
    mrhiTextureDef bad = def;
    bad.mipLevels = 2;
    CHECK(mrhiCreateTexture(device, &bad, &texture) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticTextureShared),
          "one mip");
    bad = def;
    bad.kind = mrhi_texture2dArray;
    bad.depthOrLayers = 2;
    CHECK(mrhiCreateTexture(device, &bad, &texture) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticTextureShared),
          "one layer");
    bad = def;
    bad.kind = mrhi_texture3d;
    CHECK(mrhiCreateTexture(device, &bad, &texture) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticTextureShared),
          "2D");
    bad = def;
    bad.format = mrhi_formatR32Float;
    CHECK(mrhiCreateTexture(device, &bad, &texture) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticTextureShared),
          "a format a viewport shows");
    bad = def;
    bad.viewFormats[0] = mrhi_formatBgra8UnormSrgb;
    CHECK(mrhiCreateTexture(device, &bad, &texture) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticTextureShared),
          "no view formats");
    bad = def;
    bad.usage |= mrhi_textureTransient;
    CHECK(mrhiCreateTexture(device, &bad, &texture) == mrhi_errorInvalid, "not transient");
    static const mrhiFormat formats[] = {mrhi_formatRgba8Unorm, mrhi_formatRgba8UnormSrgb,
                                         mrhi_formatBgra8Unorm, mrhi_formatBgra8UnormSrgb,
                                         mrhi_formatRgba16Float};
    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); ++i)
    {
        mrhiTextureDef good = def;
        good.format = formats[i];
        CHECK(mrhiCreateTexture(device, &good, &texture) == mrhi_success &&
                  mrhiDestroyTexture(device, texture) == mrhi_success,
              "each shown format");
    }
    mrhiDestroyDevice(device);
    mrhiDestroyDevice(unasked);
    mrhiDestroyDevice(bare);
    DestroyInstances();
}

static void TestExport(void)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* maker = Open(0, true);
    mrhiDevice* opener = Open(0, true);
    mrhiTextureId texture = MakeShared(maker);
    mrhiTextureId plain = MakePlain(maker);
    mrhiSharedTexture shared = {.width = 1};
    CHECK(mrhiTexture_ExportShared(nullptr, texture, &shared) == mrhi_errorInvalid &&
              shared.width == 0,
          "no device, and zeros");
    CHECK(mrhiTexture_ExportShared(maker, texture, nullptr) == mrhi_errorInvalid &&
              Diagnosed(maker, mrhi_diagnosticNullArgument),
          "nowhere to describe it");
    CHECK(mrhiTexture_ExportShared(maker, plain, &shared) == mrhi_errorState,
          "a texture made without the shared usage");
    mrhiTextureId gone = MakeShared(maker);
    CHECK(mrhiDestroyTexture(maker, gone) == mrhi_success &&
              mrhiTexture_ExportShared(maker, gone, &shared) == mrhi_errorStale,
          "a texture the device no longer has");
    CHECK(Ready(maker, texture), "the maker's turn first");
    shared = Export(maker, texture);
    CHECK(shared.driver == mrhi_driverTest && shared.format == mrhi_formatBgra8Unorm &&
              shared.width == 64 && shared.height == 32 && shared.usage == PRODUCED &&
              shared.bytes == 64 * 32 * 4 && shared.memory != 0 && shared.timeline != 0 &&
              shared.turn == 0,
          "described in the maker's first turn");
    mrhiTextureId opened = Opened(opener, &shared);
    CHECK(mrhiTexture_ExportShared(opener, opened, &shared) == mrhi_errorState,
          "the opener does not export");
    (void)Turn(maker, texture, mrhi_accessCopyDestination);
    CHECK(mrhiTexture_ExportShared(maker, texture, &shared) == mrhi_errorState,
          "not once handed over");
    (void)Turn(opener, opened, mrhi_accessCopySource);
    shared = Export(maker, texture);
    CHECK(shared.turn == 2, "again once back, in its next turn");
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
    DestroyInstances();
}

// A description with one field changed.
static mrhiSharedTexture Changed(mrhiSharedTexture shared, int field)
{
    switch (field)
    {
    case 0:
        shared.driver = mrhi_driverExternal + 1;
        break;
    case 1:
        shared.driver = -1;
        break;
    case 2:
        shared.format = 0x7FFF;
        break;
    case 3:
        shared.format = mrhi_formatR32Float;
        break;
    case 4:
        shared.usage |= 1u << 30;
        break;
    case 5:
        shared.usage &= ~(mrhiTextureUsage)mrhi_textureShared;
        break;
    case 6:
        shared.usage |= mrhi_textureTransient;
        break;
    case 7:
        shared.width = 0;
        break;
    case 8:
        shared.height = 0;
        break;
    case 9:
        shared.bytes = 0;
        break;
    case 10:
        shared.memory = 0;
        break;
    case 11:
        shared.timeline = 0;
        break;
    case 12:
        shared.turn = 1;
        break;
    case 13:
        shared.turn = (UINT64_C(1) << 62) + 2;
        break;
    case 14:
        shared.id = 0;
        break;
    default:
        shared.turn = UINT64_MAX - 1;
        break;
    }
    return shared;
}

static void TestHostileDescriptions(void)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* maker = Open(0, true);
    mrhiDevice* opener = Open(0, true);
    mrhiDevice* bare = Open(0, false);
    mrhiDevice* elsewhere = Open(1, true);
    mrhiTextureId texture = MakeShared(maker);
    const mrhiSharedTexture shared = Export(maker, texture);
    mrhiTextureId opened = {0};
    // A description comes from the other process: a malformed one is bad
    // data, never this program's misuse.
    uint64_t misuse = mrhiDevice_GetMisuse(opener);
    for (int field = 0; field <= 15; ++field)
    {
        mrhiSharedTexture bad = Changed(shared, field);
        CHECK(Import(opener, &bad, &opened) == mrhi_errorFormat &&
                  Diagnosed(opener, mrhi_diagnosticSharedTextureDef),
              "a malformed description");
    }
    mrhiSharedTexture other = shared;
    other.driver = mrhi_driverVulkan;
    CHECK(Import(opener, &other, &opened) == mrhi_errorUnsupported, "another driver's");
    other = shared;
    other.width = s_adapters[0].limits.textureDimension2d + 1;
    CHECK(Import(opener, &other, &opened) == mrhi_errorUnsupported, "past the device's limits");
    CHECK(Import(bare, &shared, &opened) == mrhi_errorUnsupported, "a device without the feature");
    CHECK(Import(elsewhere, &shared, &opened) == mrhi_errorUnsupported, "another adapter's");
    other = shared;
    other.adapter[MRHI_SHARED_ADAPTER_BYTES - 1] ^= 1;
    CHECK(Import(opener, &other, &opened) == mrhi_errorUnsupported, "an adapter of other bytes");
    other = shared;
    other.memory = shared.memory + 7;
    other.timeline = other.memory;
    CHECK(Import(opener, &other, &opened) == mrhi_errorFormat &&
              Diagnosed(opener, mrhi_diagnosticSharedTextureDef),
          "handles that name nothing");
    other = shared;
    other.timeline = shared.memory + 1;
    CHECK(Import(opener, &other, &opened) == mrhi_errorFormat, "handles of two textures");
    other = shared;
    other.bytes += 4;
    CHECK(Import(opener, &other, &opened) == mrhi_errorPlatform, "memory other than described");
    other = shared;
    other.width = 32;
    CHECK(Import(opener, &other, &opened) == mrhi_errorPlatform, "a size other than the memory's");
    CHECK(mrhiDevice_GetMisuse(opener) == misuse, "no misuse for what the other process sent");
    mrhiSharedTextureDef def = mrhiDefaultSharedTextureDef();
    def.shared = shared;
    CHECK(mrhiImportSharedTexture(nullptr, &def, &opened) == mrhi_errorInvalid, "no device");
    CHECK(mrhiImportSharedTexture(opener, nullptr, &opened) == mrhi_errorInvalid &&
              mrhiImportSharedTexture(opener, &def, nullptr) == mrhi_errorInvalid,
          "no def, nowhere to put it");
    def.cookie = 0;
    CHECK(mrhiImportSharedTexture(opener, &def, &opened) == mrhi_errorInvalid,
          "a def without its cookie");
    mrhiDeviceObjects objects = {0};
    CHECK(mrhiDevice_GetObjects(opener, &objects) == mrhi_success && objects.textures == 0,
          "no refused one counts as the device's");
    opened = Opened(opener, &shared);
    CHECK(mrhiDevice_GetObjects(opener, &objects) == mrhi_success && objects.textures == 1,
          "the opened one does");
    mrhiTextureId twice = {0};
    misuse = mrhiDevice_GetMisuse(opener);
    CHECK(Import(opener, &shared, &twice) == mrhi_errorState &&
              Diagnosed(opener, mrhi_diagnosticSharedOpen) &&
              mrhiDevice_GetMisuse(opener) == misuse,
          "an export the device has open already, which counts no misuse");
    CHECK(Import(elsewhere, &shared, &twice) == mrhi_errorUnsupported, "still another adapter's");
    mrhiSharedTexture next = Export(maker, texture);
    CHECK(next.id != shared.id && mrhiDestroyTexture(opener, Opened(opener, &next)) == mrhi_success,
          "another export of the same texture");
    CHECK(mrhiDestroyTexture(opener, opened) == mrhi_success &&
              mrhiDestroyTexture(opener, Opened(opener, &shared)) == mrhi_success,
          "the export again once its texture is gone");
    mrhiDestroyDevice(elsewhere);
    mrhiDestroyDevice(bare);
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
    DestroyInstances();
}

// Two rounds of turns, with frames held until waited for, as a GPU still
// running them would.
static void TestTurns(void)
{
    MakeInstance(0, true, true);
    MakeInstance(1, true, false);
    mrhiDevice* maker = Open(0, true);
    mrhiDevice* opener = Open(0, true);
    mrhiTextureId texture = MakeShared(maker);
    mrhiSharedTexture shared = Export(maker, texture);
    mrhiTextureId opened = Opened(opener, &shared);
    CHECK(Ready(maker, texture) && !Ready(opener, opened), "the maker's turn first");

    mrhiResourceId resource = {0};
    Begin(opener);
    CHECK(mrhiImportTexture(opener, opened, &resource) == mrhi_errorState &&
              Diagnosed(opener, mrhi_diagnosticSharedTurn),
          "the opener's frame refused it in the maker's turn");
    CHECK(mrhiDevice_DropFrame(opener) == mrhi_success, "dropped");

    Begin(maker);
    resource = Bring(maker, texture);
    Use(maker, resource, mrhi_accessCopyDestination);
    CHECK(mrhiResource_HandOver(maker, resource) == mrhi_success &&
              mrhiResource_HandOver(maker, resource) == mrhi_success,
          "handed over, twice");
    mrhiBarrier last = LastBarrier(maker);
    CHECK(last.pass.index1 == 0 && last.before == mrhi_stateCopyDestination &&
              last.after == mrhi_stateSampled,
          "left sampled at the frame's end");
    CHECK(mrhiResource_HandOver(maker, resource) == mrhi_errorState, "not once compiled");
    mrhiRequestId token = Submit(maker);
    CHECK(!Ready(maker, texture), "the maker's turn over");
    Begin(maker);
    CHECK(mrhiImportTexture(maker, texture, &resource) == mrhi_errorState &&
              Diagnosed(maker, mrhi_diagnosticSharedTurn),
          "the maker's next frame refused it");
    CHECK(mrhiDevice_DropFrame(maker) == mrhi_success, "dropped");
    Poll(maker);
    CHECK(!Ready(opener, opened), "not the opener's while the maker's frame runs");
    CHECK(mrhiRequest_WaitFrame(maker, token, 1) == mrhi_success && Ready(opener, opened),
          "the opener's once it finished");

    // The opener keeps its turn over a frame, and a dropped hand-over
    // changes nothing.
    Begin(opener);
    Use(opener, Bring(opener, opened), mrhi_accessCopySource);
    token = Submit(opener);
    CHECK(mrhiRequest_WaitFrame(opener, token, 1) == mrhi_success && Ready(opener, opened) &&
              !Ready(maker, texture),
          "kept without a hand-over");
    Begin(opener);
    resource = Bring(opener, opened);
    CHECK(mrhiResource_HandOver(opener, resource) == mrhi_success &&
              mrhiDevice_DropFrame(opener) == mrhi_success && Ready(opener, opened) &&
              !Ready(maker, texture),
          "kept by a dropped frame's hand-over");

    Begin(opener);
    resource = Bring(opener, opened);
    Use(opener, resource, mrhi_accessCopySource);
    CHECK(mrhiResource_HandOver(opener, resource) == mrhi_success, "handed back");
    last = LastBarrier(opener);
    CHECK(last.pass.index1 == 0 && last.before == mrhi_stateCopySource &&
              last.after == mrhi_stateSampled,
          "left sampled on the opener's side too");
    token = Submit(opener);
    CHECK(!Ready(opener, opened) && !Ready(maker, texture), "neither's while it runs");
    CHECK(mrhiRequest_WaitFrame(opener, token, 1) == mrhi_success && Ready(maker, texture),
          "the maker's again");

    token = Turn(maker, texture, mrhi_accessCopyDestination);
    CHECK(mrhiRequest_WaitFrame(maker, token, 1) == mrhi_success && Ready(opener, opened) &&
              !Ready(maker, texture),
          "a second round");
    Poll(maker);
    Poll(opener);
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
    DestroyInstances();
}

static void TestRefusals(void)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* device = Open(0, true);
    mrhiTextureId texture = MakeShared(device);
    mrhiTextureId plain = MakePlain(device);
    bool ready = true;
    CHECK(mrhiTexture_IsSharedReady(nullptr, texture, &ready) == mrhi_errorInvalid && !ready,
          "no device, and false");
    CHECK(mrhiTexture_IsSharedReady(device, texture, nullptr) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticNullArgument),
          "nowhere to answer");
    CHECK(mrhiTexture_IsSharedReady(device, plain, &ready) == mrhi_errorState,
          "a texture that is not shared");
    mrhiTextureId gone = MakeShared(device);
    CHECK(mrhiDestroyTexture(device, gone) == mrhi_success &&
              mrhiTexture_IsSharedReady(device, gone, &ready) == mrhi_errorStale,
          "a texture the device no longer has");

    mrhiResourceId resource = {0};
    CHECK(mrhiResource_HandOver(nullptr, resource) == mrhi_errorInvalid, "no device");
    CHECK(mrhiResource_HandOver(device, resource) == mrhi_errorState, "no frame open");
    Begin(device);
    mrhiResourceId earlier = Bring(device, texture);
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
    Begin(device);
    CHECK(mrhiResource_HandOver(device, earlier) == mrhi_errorStale, "another frame's resource");
    CHECK(mrhiResource_HandOver(device, Bring(device, plain)) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticHandOver),
          "a texture that is not shared");
    mrhiTextureDef def = SharedDef();
    def.usage = 0;
    mrhiResourceId declared = {0};
    CHECK(mrhiDeclareTexture(device, &def, &declared) == mrhi_success &&
              mrhiResource_HandOver(device, declared) == mrhi_errorInvalid &&
              Diagnosed(device, mrhi_diagnosticHandOver),
          "a texture the frame made");
    gone = MakeShared(device);
    resource = Bring(device, gone);
    CHECK(mrhiDestroyTexture(device, gone) == mrhi_success &&
              mrhiResource_HandOver(device, resource) == mrhi_errorStale,
          "a texture destroyed in the frame");
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
    mrhiDestroyDevice(device);
    DestroyInstances();
}

// The consumer hands back a texture it never drew, in a frame that does
// nothing else, and with a draw of another in the same frame.
static void TestHandBackUndrawn(void)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* producer = Open(0, true);
    mrhiDevice* consumer = Open(0, true);
    mrhiTextureId made[2] = {MakeShared(producer), MakeShared(producer)};
    mrhiSharedTexture shared[2] = {Export(producer, made[0]), Export(producer, made[1])};
    mrhiTextureId opened[2] = {Opened(consumer, &shared[0]), Opened(consumer, &shared[1])};
    (void)Turn(producer, made[0], mrhi_accessCopyDestination);
    (void)Turn(consumer, opened[0], NO_ACCESS);
    CHECK(Ready(producer, made[0]) && !Ready(consumer, opened[0]),
          "handed back by a frame without a pass");
    (void)Turn(producer, made[0], mrhi_accessCopyDestination);
    (void)Turn(producer, made[1], mrhi_accessCopyDestination);
    Begin(consumer);
    mrhiResourceId skipped = Bring(consumer, opened[0]);
    mrhiResourceId shown = Bring(consumer, opened[1]);
    Use(consumer, shown, mrhi_accessSampled);
    CHECK(mrhiResource_HandOver(consumer, skipped) == mrhi_success, "the older handed back");
    (void)Submit(consumer);
    CHECK(Ready(producer, made[0]) && !Ready(producer, made[1]) && Ready(consumer, opened[1]),
          "the older back, the newer kept");
    Poll(producer);
    Poll(consumer);
    mrhiDestroyDevice(consumer);
    mrhiDestroyDevice(producer);
    DestroyInstances();
}

// The textures a ring holds at most.
#define RING 4

// A producer at twice the consumer's rate, on a ring of textures: each
// producer frame writes a texture of its own and hands it over, and each
// consumer frame keeps the newest it has, draws it, and hands back the
// rest at once, drawn or not: whether the producer ever found none. On a
// ring of three or more it never does, and the consumer always draws the
// newest.
static bool Ring(uint32_t count)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* producer = Open(0, true);
    mrhiDevice* consumer = Open(0, true);
    mrhiTextureId made[RING];
    mrhiTextureId opened[RING];
    // When the producer last wrote each.
    uint32_t written[RING] = {0};
    for (uint32_t i = 0; i < count; ++i)
    {
        made[i] = MakeShared(producer);
        mrhiSharedTexture shared = Export(producer, made[i]);
        opened[i] = Opened(consumer, &shared);
    }
    bool waited = false;
    bool stale = false;
    for (uint32_t tick = 1; tick <= 48; ++tick)
    {
        Poll(producer);
        Poll(consumer);
        uint32_t free = count;
        for (uint32_t i = 0; i < count && free == count; ++i)
        {
            free = Ready(producer, made[i]) ? i : count;
        }
        waited = waited || free == count;
        if (free < count)
        {
            (void)Turn(producer, made[free], mrhi_accessCopyDestination);
            written[free] = tick;
        }
        if (tick % 2 != 0)
        {
            continue;
        }
        // The consumer's frame: the newest it has is the one the producer
        // just wrote.
        uint32_t newest = count;
        for (uint32_t i = 0; i < count; ++i)
        {
            bool mine = Ready(consumer, opened[i]);
            newest = mine && (newest == count || written[i] > written[newest]) ? i : newest;
        }
        stale = stale || newest == count || written[newest] != tick;
        Begin(consumer);
        for (uint32_t i = 0; i < count; ++i)
        {
            if (!Ready(consumer, opened[i]))
            {
                continue;
            }
            mrhiResourceId resource = Bring(consumer, opened[i]);
            if (i == newest)
            {
                Use(consumer, resource, mrhi_accessSampled);
            }
            else
            {
                CHECK(mrhiResource_HandOver(consumer, resource) == mrhi_success, "handed back");
            }
        }
        (void)Submit(consumer);
    }
    CHECK(waited || !stale, "the consumer always drew the newest");
    Poll(producer);
    Poll(consumer);
    mrhiDestroyDevice(consumer);
    mrhiDestroyDevice(producer);
    DestroyInstances();
    return waited;
}

static void TestRing(void)
{
    CHECK(Ring(2), "a ring of two makes the producer wait");
    CHECK(!Ring(3) && !Ring(4), "a ring of three or four never does");
}

// Either side's texture outlives the other's: the opener's turn goes on
// after the maker destroyed its texture, and the maker's after the opener
// destroyed its own.
static void TestLifetime(void)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* maker = Open(0, true);
    mrhiDevice* opener = Open(0, true);
    mrhiTextureId texture = MakeShared(maker);
    mrhiSharedTexture shared = Export(maker, texture);
    mrhiTextureId opened = Opened(opener, &shared);
    (void)Turn(maker, texture, mrhi_accessCopyDestination);
    Poll(maker);
    CHECK(mrhiDestroyTexture(maker, texture) == mrhi_success && Ready(opener, opened),
          "the opener's after the maker's is gone");
    (void)Turn(opener, opened, mrhi_accessCopySource);
    Poll(opener);
    CHECK(mrhiDestroyTexture(opener, opened) == mrhi_success, "the opener's gone too");

    texture = MakeShared(maker);
    shared = Export(maker, texture);
    opened = Opened(opener, &shared);
    CHECK(mrhiDestroyTexture(opener, opened) == mrhi_success, "the opener's gone first");
    (void)Turn(maker, texture, mrhi_accessCopyDestination);
    Poll(maker);
    CHECK(!Ready(maker, texture), "never back once the opener is gone");
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
    DestroyInstances();
}

// An export opened again once its first texture is gone: it takes up the
// turn the first left, and once that turn has passed it is never ready,
// so that no stale texture takes a turn beside the live one.
static void TestReopened(void)
{
    MakeInstance(0, true, false);
    MakeInstance(1, true, false);
    mrhiDevice* maker = Open(0, true);
    mrhiDevice* opener = Open(0, true);
    mrhiTextureId texture = MakeShared(maker);
    const mrhiSharedTexture shared = Export(maker, texture);
    mrhiTextureId first = Opened(opener, &shared);
    (void)Turn(maker, texture, mrhi_accessCopyDestination);
    CHECK(Ready(opener, first) && mrhiDestroyTexture(opener, first) == mrhi_success,
          "the opener's turn, its texture gone");
    mrhiTextureId again = Opened(opener, &shared);
    CHECK(Ready(opener, again), "taken up by the export opened again");
    (void)Turn(opener, again, mrhi_accessCopySource);
    CHECK(Ready(maker, texture) && mrhiDestroyTexture(opener, again) == mrhi_success,
          "handed back");
    mrhiTextureId stale = Opened(opener, &shared);
    CHECK(!Ready(opener, stale), "not in the maker's turn");
    (void)Turn(maker, texture, mrhi_accessCopyDestination);
    mrhiResourceId resource = {0};
    Begin(opener);
    CHECK(!Ready(opener, stale) && mrhiImportTexture(opener, stale, &resource) == mrhi_errorState,
          "never in a later turn");
    CHECK(mrhiDevice_DropFrame(opener) == mrhi_success, "dropped");
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
    DestroyInstances();
}

// An export opened again while the frame that hands its first texture
// back still runs, frames held until waited for: not ready until that
// frame has finished, and then the maker's, so that no frame reads it
// while the maker writes.
static void TestReopenedWhileHandingBack(void)
{
    MakeInstance(0, true, true);
    MakeInstance(1, true, false);
    mrhiDevice* maker = Open(0, true);
    mrhiDevice* opener = Open(0, true);
    mrhiTextureId texture = MakeShared(maker);
    const mrhiSharedTexture shared = Export(maker, texture);
    mrhiTextureId first = Opened(opener, &shared);
    mrhiRequestId token = Turn(maker, texture, mrhi_accessCopyDestination);
    CHECK(mrhiRequest_WaitFrame(maker, token, 1) == mrhi_success && Ready(opener, first),
          "the opener's turn");
    token = Turn(opener, first, mrhi_accessCopySource);
    CHECK(mrhiDestroyTexture(opener, first) == mrhi_success, "destroyed while handing back");
    mrhiTextureId again = Opened(opener, &shared);
    CHECK(!Ready(opener, again), "not ready while the hand-back runs");
    mrhiResourceId resource = {0};
    Begin(opener);
    CHECK(mrhiImportTexture(opener, again, &resource) == mrhi_errorState &&
              Diagnosed(opener, mrhi_diagnosticSharedTurn),
          "a frame refused it");
    CHECK(mrhiDevice_DropFrame(opener) == mrhi_success, "dropped");
    CHECK(mrhiRequest_WaitFrame(opener, token, 1) == mrhi_success && !Ready(opener, again) &&
              Ready(maker, texture),
          "the maker's once it finished");
    Poll(maker);
    Poll(opener);
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
    DestroyInstances();
}

int main(void)
{
    TestCreation();
    TestExport();
    TestHostileDescriptions();
    TestTurns();
    TestRefusals();
    TestHandBackUndrawn();
    TestRing();
    TestLifetime();
    TestReopened();
    TestReopenedWhileHandingBack();
    return s_failures == 0 ? 0 : 1;
}
