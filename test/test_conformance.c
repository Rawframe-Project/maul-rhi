// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The conformance suite: the same checks, through the public API only, on
// every driver: the test driver, and each adapter of the build's native
// driver. A host without native adapters skips them, unless
// MAUL_RHI_REQUIRE_VULKAN (or _WEBGPU, _METAL or _D3D12, for the build's
// driver) is set and not empty. The checks are named cases in the
// requirements' ten categories: --list prints them, the mustpass list of the
// SPI version, and --case runs one; every run ends with each case's outcome.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "test_harness.h"

#include "maul-rhi/capabilities.h"
#include "maul-rhi/device.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/heap.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "maul-rhi/surface.h"
#include "maul-rhi/test.h"
#include "shaders/bindless_container.h"
#include "shaders/conformance_container.h"
#include "shaders/constants_container.h"
#include "shaders/culled_container.h"
#include "shaders/culling_container.h"
#include "shaders/depth_heap_container.h"
#include "shaders/depth_read_container.h"
#include "shaders/discards_container.h"
#include "shaders/dual_container.h"
#include "shaders/exact_kernel_container.h"
#include "shaders/f16_container.h"
#include "shaders/free_container.h"
#include "shaders/free_kernel_container.h"
#include "shaders/instanced_container.h"
#include "shaders/int64_container.h"
#include "shaders/late_loads_container.h"
#include "shaders/lone_table_container.h"
#include "shaders/multiview_container.h"
#include "shaders/names_container.h"
#include "shaders/noop_container.h"
#include "shaders/relay_container.h"
#include "shaders/samplers_container.h"
#include "shaders/sized_container.h"
#include "shaders/split_tables_container.h"
#include "shaders/storage_container.h"
#include "shaders/subgroups_container.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

// On the web, built with Emscripten or with a plain WebAssembly
// toolchain, the suite runs in a page with a canvas.
#ifdef __EMSCRIPTEN__
#include <emscripten/em_js.h>
#define MRHI_TEST_WEB
// clang-format off Resizes the runner's canvas as a page would, or as
// a worker resizes the OffscreenCanvas it was given.
EM_JS(void, ResizeCanvas, (int width), {
    const canvases = Module.mrhiCanvases || {};
    (canvases['#mrhi-canvas'] || document.querySelector('#mrhi-canvas')).width = width;
});
// clang-format on
#elif defined(__wasi__)
#define MRHI_TEST_WEB
// Without Emscripten the runner's page gives it (web_runner.cjs).
__attribute__((import_module("env"), import_name("mrhiTestResizeCanvas"))) void
mrhiTestResizeCanvas(int width);
static void ResizeCanvas(int width)
{
    mrhiTestResizeCanvas(width);
}
#endif
#ifdef MRHI_TEST_WEB
#include "web_sleep.h"
#endif

#ifdef MRHI_TEST_XCB
#include <xcb/xcb.h>
#endif
#ifdef MRHI_TEST_ANDROID
#include "android_activity.h"
#endif
#ifdef MAUL_RHI_METAL_DRIVER
#include "metal_layer.h"
#endif
#ifdef MAUL_RHI_D3D12_DRIVER
#include "d3d12_debug.h"
#endif
// Threads for threads.recording and api.built_pipelines: Windows's or
// POSIX's; the web builds have none. POSIX's close for a shared texture's file descriptors.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif !defined(MRHI_TEST_WEB)
#include <pthread.h>
#include <unistd.h>
#endif
// The deallocation of a shared texture's mach ports, and the host clock
// present times are given in: mach_absolute_time on Apple systems,
// QueryPerformanceCounter on Windows, CLOCK_MONOTONIC elsewhere.
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_time.h>
#elif !defined(_WIN32)
#include <time.h>
#endif

// A label from a string literal, for a def's label and labelLength.
#define LABEL(def, text) ((def).label = (text), (def).labelLength = sizeof(text) - 1)

// The limits every adapter reaches at least, as the floor has them.
#define AT_LEAST(X)                                                                                \
    X(textureDimension2d)                                                                          \
    X(textureDimension3d)                                                                          \
    X(textureArrayLayers)                                                                          \
    X(bindingTables)                                                                               \
    X(bindingsPerTable)                                                                            \
    X(sampledTexturesPerStage)                                                                     \
    X(samplersPerStage)                                                                            \
    X(storageBuffersPerStage)                                                                      \
    X(storageTexturesPerStage)                                                                     \
    X(uniformBuffersPerStage)                                                                      \
    X(uniformBindingBytes)                                                                         \
    X(storageBindingBytes)                                                                         \
    X(vertexBuffers)                                                                               \
    X(tablesPlusVertexBuffers)                                                                     \
    X(bufferBytes)                                                                                 \
    X(vertexAttributes)                                                                            \
    X(vertexStride)                                                                                \
    X(interStageVariables)                                                                         \
    X(colorAttachments)                                                                            \
    X(colorBytesPerSample)                                                                         \
    X(workgroupStorageBytes)                                                                       \
    X(workgroupInvocations)                                                                        \
    X(workgroupSizeX)                                                                              \
    X(workgroupSizeY)                                                                              \
    X(workgroupSizeZ)                                                                              \
    X(workgroupsPerDimension)                                                                      \
    X(rootBlockBytes)                                                                              \
    X(framesInFlight)

#define CHECK_AT_LEAST(field) CHECK(limits.field >= floor.field, "the floor's " #field);

// The next instance notification. Native drivers answer at the next
// poll; a browser settles its promises only when the page runs its event
// loop, so on the web the suite sleeps (JSPI) until one arrives.
static mrhiResult NextInstance(mrhiInstance* instance, mrhiInstanceNotification* recordOut)
{
    mrhiResult status = mrhiInstance_TakeNotification(instance, recordOut);
#ifdef MRHI_TEST_WEB
    for (int slept = 0; status == mrhi_empty && slept < 10000; ++slept)
    {
        // hygiene: the browser answers only while its event loop runs
        mrhiWebSleep();
        status = mrhiInstance_TakeNotification(instance, recordOut);
    }
#endif
    return status;
}

// The next device notification, waited for on the web as NextInstance
// waits.
static mrhiResult NextDevice(mrhiDevice* device, mrhiDeviceNotification* recordOut)
{
    mrhiResult status = mrhiDevice_TakeNotification(device, recordOut);
#ifdef MRHI_TEST_WEB
    for (int slept = 0; status == mrhi_empty && slept < 10000; ++slept)
    {
        // hygiene: the browser answers only while its event loop runs
        mrhiWebSleep();
        status = mrhiDevice_TakeNotification(device, recordOut);
    }
#endif
    return status;
}

// The device's queue waited on: a device that owes nothing answers empty
// at once, whatever the deadline; a frame submitted is then the next
// record a wait finds, left in the queue. On the web the wait never
// blocks, so it times out until the page has yielded and the frame's
// completion settled.
static void CheckNotificationWait(mrhiDevice* device)
{
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    CHECK(mrhiDevice_WaitNotification(device, UINT64_C(10000000000)) == mrhi_empty,
          "nothing owed, at once");
    mrhiFrameDef def = mrhiDefaultFrameDef();
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_BeginFrame(device, &def) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "a frame submitted");
    mrhiResult status = mrhiDevice_WaitNotification(device, UINT64_C(10000000000));
#ifdef MRHI_TEST_WEB
    for (int slept = 0; status == mrhi_timeout && slept < 10000; ++slept)
    {
        // hygiene: the browser answers only while its event loop runs
        mrhiWebSleep();
        status = mrhiDevice_WaitNotification(device, 0);
    }
#endif
    CHECK(status == mrhi_success, "woken by the frame's end");
    CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_deviceFrameDone && record.request.index1 == token.index1 &&
              record.outcome == mrhi_success,
          "the frame's answer");
}

// Waits for a frame; a browser never blocks, so on the web the suite
// sleeps until it has finished.
static mrhiResult WaitFor(mrhiDevice* device, mrhiRequestId token)
{
    mrhiResult status = mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000));
#ifdef MRHI_TEST_WEB
    for (int slept = 0; status == mrhi_timeout && slept < 10000; ++slept)
    {
        // hygiene: the browser answers only while its event loop runs
        mrhiWebSleep();
        status = mrhiRequest_WaitFrame(device, token, 0);
    }
#endif
    return status;
}

static mrhiInstance* Create(const mrhiChain* driver)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = driver;
    mrhiInstance* instance = nullptr;
    return mrhiCreateInstance(&def, &instance) == mrhi_success ? instance : nullptr;
}

// Whether an adapter's name, which no NUL ends, holds a text.
static bool NameHolds(const mrhiAdapterInfo* info, const char* text)
{
    size_t length = strlen(text);
    for (size_t at = 0; at + length <= info->nameLength; ++at)
    {
        if (memcmp(info->name + at, text, length) == 0)
        {
            return true;
        }
    }
    return false;
}

// Whether the suite runs on an adapter: on every one, or with
// MAUL_RHI_ADAPTER set on the one whose name holds it, so that a run can
// leave a card alone. The test driver's always run.
static bool IsChosen(mrhiInstance* instance, mrhiAdapterId adapter)
{
    const char* asked = getenv("MAUL_RHI_ADAPTER");
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success, "its info");
    return asked == nullptr || asked[0] == '\0' || info.driver == mrhi_driverTest ||
           NameHolds(&info, asked);
}

static void PrintName(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success, "its name");
    printf("adapter: %.*s, driver %.*s\n", (int)info.nameLength, info.name,
           (int)info.driverVersionLength, info.driverVersion);
}

// Searches for adapters, software ones included, and lists those the
// suite runs on.
static size_t Search(mrhiInstance* instance, mrhiAdapterId* ids, size_t capacity)
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId id;
    CHECK(mrhiInstance_RequestAdapters(instance, &request, &id) == mrhi_success, "a search");
    mrhiInstanceNotification record;
    CHECK(NextInstance(instance, &record) == mrhi_success &&
              record.kind == mrhi_instanceAdaptersFound && record.outcome == mrhi_success,
          "answered at the next poll");
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(instance, ids, capacity, &count) == mrhi_success &&
              count <= capacity,
          "listed");
    size_t chosen = 0;
    for (size_t i = 0; i < count; ++i)
    {
        if (IsChosen(instance, ids[i]))
        {
            ids[chosen++] = ids[i];
        }
    }
    return chosen;
}

static void CheckLimits(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiLimits limits;
    CHECK(mrhiAdapter_GetLimits(instance, adapter, &limits) == mrhi_success, "limits");
    mrhiLimits floor = mrhiDefaultLimits();
    AT_LEAST(CHECK_AT_LEAST)
    CHECK(limits.uniformOffsetAlignment <= floor.uniformOffsetAlignment &&
              limits.storageOffsetAlignment <= floor.storageOffsetAlignment,
          "the floor's alignments");
}

// Whether a format belongs to the family from first to last.
static bool In(mrhiFormat format, mrhiFormat first, mrhiFormat last)
{
    return format >= first && format <= last;
}

// Each format's caps hang together and agree with the features: a
// granted compressed family samples and filters, and one not granted
// does nothing.
static void CheckFormats(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "features");
    for (mrhiFormat format = mrhi_formatRgba8Unorm; format <= mrhi_formatAstc12x12UnormSrgb;
         ++format)
    {
        mrhiFormatCaps caps;
        CHECK(mrhiAdapter_GetFormatCaps(instance, adapter, format, &caps) == mrhi_success, "caps");
        CHECK(!caps.filtering || caps.sampling, "filtering samples");
        CHECK(!caps.blending || caps.rendering, "blending renders");
        CHECK(!caps.rendering || (caps.sampleCounts & 1) != 0, "a target has one sample");
        bool granted = true;
        if (In(format, mrhi_formatBc1RgbaUnorm, mrhi_formatBc7RgbaUnormSrgb))
        {
            granted = features.textureCompressionBc;
        }
        else if (In(format, mrhi_formatEtc2Rgb8Unorm, mrhi_formatEacRg11Snorm))
        {
            granted = features.textureCompressionEtc2;
        }
        else if (In(format, mrhi_formatAstc4x4Unorm, mrhi_formatAstc12x12UnormSrgb))
        {
            granted = features.textureCompressionAstc;
        }
        else
        {
            continue;
        }
        CHECK(granted == (caps.sampling && caps.filtering), "a family as granted");
    }
    mrhiFormatCaps caps;
    CHECK(mrhiAdapter_GetFormatCaps(instance, adapter, mrhi_formatR32Float, &caps) ==
                  mrhi_success &&
              (!features.float32Filterable || caps.filtering),
          "float32Filterable filters");
    CHECK(mrhiAdapter_GetFormatCaps(instance, adapter, mrhi_formatRg11b10Ufloat, &caps) ==
                  mrhi_success &&
              (!features.rg11b10Renderable || caps.rendering),
          "rg11b10Renderable renders");
}

static mrhiBufferId MakeBuffer(mrhiDevice* device, uint64_t size)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    def.usage = mrhi_bufferStorage | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, &def, &buffer) == mrhi_success, "a buffer");
    return buffer;
}

static mrhiTextureId MakeTexture(mrhiDevice* device, mrhiTextureKind kind, mrhiFormat format,
                                 uint32_t layers)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.kind = kind;
    def.format = format;
    def.width = 64;
    def.height = 64;
    def.depthOrLayers = layers;
    def.mipLevels = 7;
    def.usage = mrhi_textureSampled | mrhi_textureRenderTarget | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a texture");
    return texture;
}

static mrhiViewId MakeView(mrhiDevice* device, mrhiTextureId texture, mrhiTextureKind kind,
                           mrhiTextureAspect aspect)
{
    mrhiViewDef def = mrhiDefaultViewDef();
    def.texture = texture;
    def.kind = kind;
    def.aspect = aspect;
    LABEL(def, "view");
    mrhiViewId view = {0};
    CHECK(mrhiCreateView(device, &def, &view) == mrhi_success, "a view");
    return view;
}

// A 64 by 64 by 4 volume, sampled and copied to.
static mrhiTextureId MakeVolume(mrhiDevice* device)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.kind = mrhi_texture3d;
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.depthOrLayers = 4;
    def.mipLevels = 3;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a volume");
    return texture;
}

static mrhiQuerySetId MakeQuerySet(mrhiDevice* device, mrhiQueryKind kind, uint32_t count);
static bool IsNear(const uint8_t* pixel, const uint8_t* expected);

// Objects of every kind: many buffers over more than one block, one
// larger than half a block, textures and views of each shape and
// aspect, a
// comparing anisotropic sampler, query sets (timestamps where granted,
// and refused as unsupported where not); some destroyed, the rest left
// for the device's end.
static void CheckObjects(mrhiDevice* device, bool timestamps)
{
    mrhiBufferId buffers[80];
    for (int i = 0; i < 80; ++i)
    {
        buffers[i] = MakeBuffer(device, 1u << 20);
    }
    mrhiBufferId large = MakeBuffer(device, 40u << 20);
    // Sizes off every alignment, so each next offset must be aligned.
    for (uint64_t size = 4; size < 4096; size = size * 3 + 4)
    {
        (void)MakeBuffer(device, size);
    }
    for (int i = 0; i < 80; i += 2)
    {
        CHECK(mrhiDestroyBuffer(device, buffers[i]) == mrhi_success, "a buffer destroyed");
    }
    CHECK(mrhiDestroyBuffer(device, large) == mrhi_success, "the large one destroyed");
    mrhiTextureId color = MakeTexture(device, mrhi_texture2d, mrhi_formatRgba8Unorm, 1);
    mrhiTextureId depth = MakeTexture(device, mrhi_texture2d, mrhi_formatDepthStencil, 1);
    mrhiTextureId cube = MakeTexture(device, mrhi_textureCube, mrhi_formatRgba16Float, 6);
    (void)MakeView(device, color, mrhi_texture2d, mrhi_aspectAll);
    mrhiViewId depthView = MakeView(device, depth, mrhi_texture2d, mrhi_aspectDepthOnly);
    (void)MakeView(device, depth, mrhi_texture2d, mrhi_aspectStencilOnly);
    (void)MakeView(device, depth, mrhi_texture2d, mrhi_aspectAll);
    (void)MakeView(device, cube, mrhi_textureCube, mrhi_aspectAll);
    mrhiTextureId array = MakeTexture(device, mrhi_texture2dArray, mrhi_formatRgba8Unorm, 4);
    (void)MakeView(device, array, mrhi_texture2dArray, mrhi_aspectAll);
    mrhiTextureId cubes = MakeTexture(device, mrhi_textureCubeArray, mrhi_formatRgba8Unorm, 12);
    (void)MakeView(device, cubes, mrhi_textureCubeArray, mrhi_aspectAll);
    // A cube array of layers out of sixes, seen as a cube and an array of
    // one cube from its second layer, and as a 2D array of all of them.
    mrhiTextureId seven = MakeTexture(device, mrhi_textureCubeArray, mrhi_formatRgba8Unorm, 7);
    for (mrhiTextureKind kind = mrhi_texture2dArray; kind <= mrhi_textureCubeArray; ++kind)
    {
        mrhiViewDef def = mrhiDefaultViewDef();
        def.texture = seven;
        def.kind = kind;
        def.baseLayer = kind == mrhi_texture2dArray ? 0 : 1;
        def.layerCount = kind == mrhi_texture2dArray ? 7 : 6;
        mrhiViewId view = {0};
        CHECK(mrhiCreateView(device, &def, &view) == mrhi_success, "a view of 7 layers");
    }
    (void)MakeView(device, MakeVolume(device), mrhi_texture3d, mrhi_aspectAll);
    mrhiQuerySetId occlusion = MakeQuerySet(device, mrhi_queryOcclusion, 8);
    CHECK(mrhiDestroyQuerySet(device, occlusion) == mrhi_success, "a query set destroyed");
    if (timestamps)
    {
        (void)MakeQuerySet(device, mrhi_queryTimestamp, 8);
    }
    else
    {
        mrhiQuerySetDef refused = mrhiDefaultQuerySetDef();
        refused.kind = mrhi_queryTimestamp;
        refused.count = 8;
        mrhiQuerySetId none = {0};
        CHECK(mrhiCreateQuerySet(device, &refused, &none) == mrhi_errorUnsupported &&
                  none.index1 == 0,
              "a timestamp set refused without timestampQuery");
    }
    CHECK(mrhiDestroyView(device, depthView) == mrhi_success, "a view destroyed");
    CHECK(mrhiDestroyTexture(device, depth) == mrhi_success, "a texture destroyed");
    mrhiSamplerDef def = mrhiDefaultSamplerDef();
    def.magFilter = mrhi_filterLinear;
    def.minFilter = mrhi_filterLinear;
    def.mipFilter = mrhi_filterLinear;
    def.maxAnisotropy = 16;
    def.compare = mrhi_compareLess;
    mrhiSamplerId sampler = {0};
    CHECK(mrhiCreateSampler(device, &def, &sampler) == mrhi_success, "a sampler");
    // Past what any device takes, which the driver clamps.
    def.maxAnisotropy = 1024;
    CHECK(mrhiCreateSampler(device, &def, &sampler) == mrhi_success, "a sampler of 1024");
}

// A frame whose transients take memory the driver measures: a target
// and two buffers, in a pass never culled.
static void CheckFrameMemory(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiTextureDef texture = mrhiDefaultTextureDef();
    texture.format = mrhi_formatRgba8Unorm;
    texture.width = 64;
    texture.height = 64;
    mrhiResourceId target = {0};
    CHECK(mrhiDeclareTexture(device, &texture, &target) == mrhi_success, "a target");
    mrhiBufferDef buffer = mrhiDefaultBufferDef();
    buffer.size = 1000;
    mrhiResourceId buffers[2] = {{0}};
    CHECK(mrhiDeclareBuffer(device, &buffer, &buffers[0]) == mrhi_success &&
              mrhiDeclareBuffer(device, &buffer, &buffers[1]) == mrhi_success,
          "two buffers");
    mrhiAccess writes[2];
    for (int i = 0; i < 2; ++i)
    {
        writes[i] = (mrhiAccess){.resource = buffers[i], .kind = mrhi_accessStorageWrite};
    }
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.colorTargets[0] =
        (mrhiColorTarget){.resource = target, .load = mrhi_loadClear, .store = mrhi_storeKeep};
    pass.colorTargetCount = 1;
    pass.accesses = writes;
    pass.accessCount = 2;
    pass.neverCull = true;
    mrhiPassId id = {0};
    CHECK(mrhiAddPass(device, &pass, &id) == mrhi_success, "a pass");
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiFrameUsage usage = {0};
    // The target is transient, which a tile GPU keeps on chip.
    CHECK(mrhiDevice_GetFrameUsage(device, &usage) == mrhi_success &&
              usage.frameMemoryBytes >= 2000,
          "the transients' memory");
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
}

// A target with its twin among its view formats, only ever rendered to:
// made on every API, and not transient, since a pass may render it
// through the twin and WebGPU refuses view formats on a transient
// attachment.
static void CheckTransientTwin(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiTextureDef texture = mrhiDefaultTextureDef();
    texture.format = mrhi_formatRgba8UnormSrgb;
    texture.viewFormats[0] = mrhi_formatRgba8Unorm;
    texture.width = 16;
    texture.height = 16;
    mrhiResourceId target = {0};
    CHECK(mrhiDeclareTexture(device, &texture, &target) == mrhi_success, "a target with a twin");
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.colorTargets[0] =
        (mrhiColorTarget){.resource = target, .load = mrhi_loadClear, .store = mrhi_storeKeep};
    pass.colorTargetCount = 1;
    pass.neverCull = true;
    mrhiPassId id = {0};
    CHECK(mrhiAddPass(device, &pass, &id) == mrhi_success, "a pass");
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiResourcePlan plan = {0};
    CHECK(mrhiResource_GetPlan(device, target, &plan) == mrhi_success && !plan.transient,
          "not transient");
    CHECK(mrhiPass_Begin(device, id) == mrhi_success && mrhiPass_End(device, id) == mrhi_success,
          "recorded");
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              WaitFor(device, token) == mrhi_success,
          "finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "a success");
    }
}

static mrhiPassId CopyPass(mrhiDevice* device, const mrhiAccess* accesses, uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

// Waits for a frame submitted, and takes the device's notifications: the
// frame done and its readbacks answered.
static void Settle(mrhiDevice* device, mrhiRequestId token, uint32_t readbacks)
{
    CHECK(WaitFor(device, token) == mrhi_success, "finished");
    mrhiDeviceNotification record;
    uint32_t done = 0;
    uint32_t answered = 0;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "a success");
        done += record.kind == mrhi_deviceFrameDone ? 1 : 0;
        answered += record.kind == mrhi_deviceReadbackReady ? 1 : 0;
    }
    CHECK(done == 1 && answered == readbacks, "the frame and its readbacks answered");
}

// Submits the open frame and settles it.
static void Finish(mrhiDevice* device, uint32_t readbacks)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
    Settle(device, token, readbacks);
}

// The dispatches of a pass that keeps the device at work while the next
// frame is recorded and submitted.
#define BUSY_DISPATCHES 400
// The same where the next frame's work runs on another queue, which has
// little to do before it: a few dispatches that each take long on the device,
// as thousands of short ones take the processor and the validation layers
// longer than the device. On a software adapter they take fewer steps: the
// slowest would take a second for those of a GPU, and Windows ends a device
// whose work takes two.
#define LONG_DISPATCHES     2
#define LONG_STEPS          500000
#define LONG_STEPS_SOFTWARE 25000

// Submits the open frame without waiting for it.
static mrhiRequestId Submit(mrhiDevice* device)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
    return token;
}

// Waits for two frames, the earlier first, and drains their answers.
static void SettleTwo(mrhiDevice* device, const mrhiRequestId* tokens)
{
    CHECK(WaitFor(device, tokens[0]) == mrhi_success && WaitFor(device, tokens[1]) == mrhi_success,
          "both finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "a success");
    }
}

// Whether the device's driver runs work: the test driver moves no
// bytes, so only its answers are checked.
static bool s_runs;

// Whether the device's adapter is a software one.
static bool s_software;

// A named case: its runs, over adapters and devices, and the failures
// counted in them.
typedef struct Case
{
    const char* name;
    int runs;
    int failures;
} Case;

// The cases, by category: the order --list prints and the mustpass
// list records.
static Case s_cases[] = {
    {"api.adapters", 0, 0},
    {"api.devices", 0, 0},
    {"api.objects", 0, 0},
    {"api.memory", 0, 0},
    {"api.prepare_indirect", 0, 0},
    {"api.pipelines", 0, 0},
    {"api.built_pipelines", 0, 0},
    {"api.cache_import", 0, 0},
    {"api.queries", 0, 0},
    {"api.queries_dropped", 0, 0},
    {"api.pass_timestamps", 0, 0},
    {"api.resolve_read", 0, 0},
    {"api.statistics", 0, 0},
    {"api.notification_wait", 0, 0},
    {"api.shared_textures", 0, 0},
    {"capabilities.limits", 0, 0},
    {"capabilities.formats", 0, 0},
    {"capabilities.feature_formats", 0, 0},
    {"capabilities.multiview", 0, 0},
    {"capabilities.shader_f16", 0, 0},
    {"capabilities.subgroups", 0, 0},
    {"capabilities.shader_int64", 0, 0},
    {"capabilities.unclipped_depth", 0, 0},
    {"capabilities.indirect_first_instance", 0, 0},
    {"capabilities.dual_source_blending", 0, 0},
    {"capabilities.required", 0, 0},
    {"binding.draws", 0, 0},
    {"binding.vertex_slots", 0, 0},
    {"binding.vertex_sets", 0, 0},
    {"binding.discard", 0, 0},
    {"binding.indirect_runs", 0, 0},
    {"binding.culling", 0, 0},
    {"binding.culled_draw", 0, 0},
    {"binding.render_state", 0, 0},
    {"binding.root_block", 0, 0},
    {"binding.compute_split", 0, 0},
    {"binding.constants", 0, 0},
    {"binding.names", 0, 0},
    {"binding.late_loads", 0, 0},
    {"binding.free_math", 0, 0},
    {"binding.many_tables", 0, 0},
    {"binding.kept_tables", 0, 0},
    {"binding.sampler_tables", 0, 0},
    {"binding.sampler_tables_full", 0, 0},
    {"binding.sampler_tables_turn", 0, 0},
    {"binding.heaps", 0, 0},
    {"binding.heap_depth", 0, 0},
    {"binding.dispatch_past_limit", 0, 0},
    {"hazards.aliasing", 0, 0},
    {"hazards.pass_classes", 0, 0},
    {"hazards.frames", 0, 0},
    {"hazards.transient_twin", 0, 0},
    {"hazards.frame_memory", 0, 0},
    {"hazards.read_states", 0, 0},
    {"hazards.dispatches", 0, 0},
    {"hazards.depth_reads", 0, 0},
    {"hazards.lone_usages", 0, 0},
    {"transfers.round_trip", 0, 0},
    {"transfers.order", 0, 0},
    {"transfers.clear", 0, 0},
    {"transfers.zeroed_buffers", 0, 0},
    {"transfers.zeroed_textures", 0, 0},
    {"transfers.filled_transients", 0, 0},
    {"swapchain.foreign_sources", 0, 0},
    {"swapchain.present", 0, 0},
    {"swapchain.present_timing", 0, 0},
    {"swapchain.present_target", 0, 0},
    {"loss.simulated", 0, 0},
    {"threads.recording", 0, 0},
    {"limits.retirement", 0, 0},
    {"validation.clean", 0, 0},
};

// The one case --case runs, or NULL for all.
static const char* s_only;

// The case named, when it is to run: NULL for one --case leaves out. A
// name missing from the table fails.
static Case* BeginCase(const char* name)
{
    for (size_t i = 0; i < sizeof(s_cases) / sizeof(s_cases[0]); ++i)
    {
        if (strcmp(s_cases[i].name, name) == 0)
        {
            return s_only == nullptr || strcmp(s_only, name) == 0 ? &s_cases[i] : nullptr;
        }
    }
    CHECK(false, "a listed case");
    return nullptr;
}

// The D3D12 debug layer's errors so far, which validation.clean counts:
// a case they come in is named, as a case waits for its own work and
// the GPU-based validation reports when that work is done.
#ifdef MAUL_RHI_D3D12_DRIVER
#define DEBUG_ERRORS() mrhiTestD3d12Errors()
#else
#define DEBUG_ERRORS() 0u
#endif

// By case, the times it, or a part of it, was left out on a device with
// every feature its adapter grants, and why, the last time.
#define CASES (sizeof(s_cases) / sizeof(s_cases[0]))
static int s_skips[CASES];
static const char* s_skipped[CASES];

// Whether the device the cases run on has every feature its adapter
// grants, so that a case or part left out for a feature is a skip.
static bool s_full;

// Counts and prints a case, or a part of it, left out on such a device
// of a native adapter for a feature the adapter lacks; the test driver
// grants only some features, on purpose.
static void Skip(const char* name, const char* why)
{
    Case* skip = BeginCase(name);
    if (skip != nullptr && s_full && s_runs)
    {
        s_skips[skip - s_cases] += 1;
        s_skipped[skip - s_cases] = why;
        printf("case %s: skipped %s\n", name, why);
    }
}

// Tells the browser's runner which case begins, which it names where the
// suite stands still (test/web_runner.cjs).
static void Tell(const char* name)
{
#ifdef MRHI_TEST_WEB
    printf("mrhi-test: case %s\n", name);
#else
    (void)name;
#endif
}

// Runs a call as a case, counting its failures against it.
#define RUN(name, call)                                                                            \
    do                                                                                             \
    {                                                                                              \
        Case* run_ = BeginCase(name);                                                              \
        if (run_ != nullptr)                                                                       \
        {                                                                                          \
            int before_ = s_failures;                                                              \
            uint32_t errors_ = DEBUG_ERRORS();                                                     \
            Tell(name);                                                                            \
            call;                                                                                  \
            run_->runs += 1;                                                                       \
            run_->failures += s_failures - before_;                                                \
            if (DEBUG_ERRORS() != errors_)                                                         \
            {                                                                                      \
                printf("the D3D12 debug layer's errors above came in case %s\n", name);            \
            }                                                                                      \
        }                                                                                          \
    } while (0)

static bool Taken(mrhiDevice* device, mrhiRequestId request, const uint8_t* expected, size_t size)
{
    static uint8_t bytes[4096];
    size_t taken = 0;
    return mrhiRequest_TakeReadback(device, request, bytes, sizeof(bytes), &taken) ==
               mrhi_success &&
           taken == size && (!s_runs || memcmp(bytes, expected, size) == 0);
}

// Bytes and texels uploaded to device objects, copied through a
// transient buffer, and from the texture into a layer of an array, and
// read back; then read again in a frame that
// destroys the buffer after recording, which it must keep until the
// frame finishes.
// Reads a buffer back whole in a frame of its own, after an upload of
// pattern when it is not NULL: whether the bytes taken are expected.
static bool ReadsAs(mrhiDevice* device, mrhiBufferId buffer, const uint8_t* pattern,
                    const uint8_t* expected, size_t bytes)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId b = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &b) == mrhi_success,
          "a frame with the buffer");
    mrhiAccess write = Whole(b, mrhi_accessCopyDestination);
    mrhiPassId upload = pattern != nullptr ? CopyPass(device, &write, 1) : (mrhiPassId){0};
    mrhiAccess read = Whole(b, mrhi_accessCopySource);
    mrhiPassId back = CopyPass(device, &read, 1);
    mrhiRequestId request = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    CHECK(pattern == nullptr ||
              (mrhiPass_Begin(device, upload) == mrhi_success &&
               mrhiPass_WriteBuffer(device, upload, b, 0, pattern, bytes) == mrhi_success &&
               mrhiPass_End(device, upload) == mrhi_success),
          "the pattern uploaded");
    CHECK(mrhiPass_Begin(device, back) == mrhi_success &&
              mrhiPass_ReadBuffer(device, back, b, 0, bytes, &request) == mrhi_success &&
              mrhiPass_End(device, back) == mrhi_success,
          "read back");
    Finish(device, 1);
    static uint8_t taken[4096];
    size_t size = 0;
    return bytes <= sizeof(taken) &&
           mrhiRequest_TakeReadback(device, request, taken, sizeof(taken), &size) == mrhi_success &&
           size == bytes && (!s_runs || memcmp(taken, expected, bytes) == 0);
}

// A new buffer reads as zeros in its first frame, on every driver: one
// that has never been written, and one made, after a buffer of its size
// was filled and destroyed, where an allocator may give it the same
// memory.
static void CheckZeroedBuffers(mrhiDevice* device)
{
    enum
    {
        BYTES = 4096,
    };
    static uint8_t zeros[BYTES];
    static uint8_t pattern[BYTES];
    for (size_t i = 0; i < BYTES; ++i)
    {
        pattern[i] = (uint8_t)(0xA5 ^ i);
    }
    mrhiBufferId first = MakeBuffer(device, BYTES);
    CHECK(ReadsAs(device, first, nullptr, zeros, BYTES), "a new buffer reads as zeros");
    CHECK(ReadsAs(device, first, pattern, pattern, BYTES), "then holds what was written");
    CHECK(mrhiDestroyBuffer(device, first) == mrhi_success, "destroyed");
    // A frame of its own, so that the destroyed buffer's memory is free.
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "an empty frame");
    Finish(device, 0);
    mrhiBufferId again = MakeBuffer(device, BYTES);
    CHECK(ReadsAs(device, again, nullptr, zeros, BYTES),
          "a buffer made where a filled one was reads as zeros");
    CHECK(mrhiDestroyBuffer(device, again) == mrhi_success, "the objects ended");
}

// A texture of the zeroed textures case: what it is, and its def.
typedef struct ZeroedTexture
{
    const char* what;
    mrhiFormat format;
    mrhiTextureKind kind;
    uint32_t size;
    uint32_t depthOrLayers;
    uint32_t mips;
    mrhiTextureUsage usage;
    // Its height when it is not as tall as it is wide, and whether it is
    // larger than a driver's zeros, so that only the first and the last
    // row of blocks of its first mip are read.
    uint32_t height;
    bool large;
} ZeroedTexture;

static mrhiTextureId MakeZeroed(mrhiDevice* device, const ZeroedTexture* z)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = z->format;
    def.kind = z->kind;
    def.width = z->size;
    def.height = z->height != 0 ? z->height : z->size;
    def.depthOrLayers = z->depthOrLayers;
    def.mipLevels = z->mips;
    def.usage = z->usage | mrhi_textureCopySource;
    LABEL(def, "zeroed texture");
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, z->what);
    return texture;
}

// Reads every mip and layer of a texture, or every depth slice of a
// volume, in a frame that does nothing else, or the first and the last
// row of blocks of a large texture: whether each reads as zeros.
static bool ReadsZeros(mrhiDevice* device, mrhiTextureId texture, const ZeroedTexture* z)
{
    enum
    {
        READS = 48,
    };
    static const uint8_t zeros[4096];
    bool depth = z->format == mrhi_formatDepth32Float;
    bool volume = z->kind == mrhi_texture3d;
    // BC1 is 4 by 4 texels in 8 bytes; the others, 4 bytes a texel.
    uint32_t block = z->format == mrhi_formatBc1RgbaUnorm ? 4 : 1;
    uint32_t bytes = block == 1 ? 4 : 8;
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &t) == mrhi_success,
          "a frame reading it");
    mrhiAccess whole = {
        .resource = t,
        .kind = mrhi_accessCopySource,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
    mrhiPassId read = CopyPass(device, &whole, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "compiled");
    mrhiRequestId requests[READS];
    size_t sizes[READS];
    uint32_t count = 0;
    uint32_t height = z->height != 0 ? z->height : z->size;
    for (uint32_t row = 0; z->large && row < 2; ++row, ++count)
    {
        const mrhiTextureCopy source = {.resource = t, .y = row * (height - block)};
        const mrhiExtent3d extent = {z->size, block, 1};
        sizes[count] = (size_t)(z->size / block) * bytes;
        CHECK(mrhiPass_ReadTexture(device, read, &source, &extent, &requests[count]) ==
                  mrhi_success,
              "a row of blocks read");
    }
    for (uint32_t mip = 0; !z->large && mip < z->mips; ++mip)
    {
        uint32_t size = z->size >> mip;
        uint32_t layers = volume ? 1 : z->depthOrLayers;
        uint32_t slices = z->depthOrLayers >> mip > 0 ? z->depthOrLayers >> mip : 1;
        mrhiExtent3d extent = {size, size, volume ? slices : 1};
        for (uint32_t layer = 0; layer < layers && count < READS; ++layer, ++count)
        {
            const mrhiTextureCopy source = {
                .resource = t,
                .mip = mip,
                .z = layer,
                .aspect = depth ? mrhi_aspectDepthOnly : mrhi_aspectAll,
            };
            sizes[count] = (size_t)(size / block) * (size / block) * bytes * extent.depthOrLayers;
            CHECK(mrhiPass_ReadTexture(device, read, &source, &extent, &requests[count]) ==
                      mrhi_success,
                  "a mip and layer read");
        }
    }
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, count);
    bool zeroed = true;
    for (uint32_t i = 0; i < count; ++i)
    {
        zeroed = Taken(device, requests[i], zeros, sizes[i]) && zeroed;
    }
    return zeroed;
}

// Makes a color or depth target, clears it to ones and destroys it, then
// makes a texture where an allocator may give it the same memory:
// whether that reads as zeros.
static bool ReadsZerosWhereOnesWere(mrhiDevice* device, const ZeroedTexture* target,
                                    const ZeroedTexture* remade)
{
    mrhiTextureId filled = MakeZeroed(device, target);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, filled, &t) == mrhi_success,
          "a frame filling a target");
    mrhiPassDef def = mrhiDefaultPassDef();
    if (target->format == mrhi_formatDepth32Float)
    {
        def.depthTarget = (mrhiDepthTarget){
            .resource = t,
            .depthLoad = mrhi_loadClear,
            .depthStore = mrhi_storeKeep,
            .clearDepth = 1.0f,
        };
    }
    else
    {
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = t,
            .load = mrhi_loadClear,
            .store = mrhi_storeKeep,
            .clear = {1.0f, 1.0f, 1.0f, 1.0f},
        };
        def.colorTargetCount = 1;
    }
    mrhiPassId fill = {0};
    CHECK(mrhiAddPass(device, &def, &fill) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, fill) == mrhi_success &&
              mrhiPass_End(device, fill) == mrhi_success,
          "cleared to ones");
    Finish(device, 0);
    CHECK(mrhiDestroyTexture(device, filled) == mrhi_success, "destroyed");
    // A frame of its own, so that the destroyed texture's memory is free.
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "an empty frame");
    Finish(device, 0);
    mrhiTextureId again = MakeZeroed(device, remade);
    bool zeroed = ReadsZeros(device, again, remade);
    CHECK(mrhiDestroyTexture(device, again) == mrhi_success, "the objects ended");
    return zeroed;
}

// A new texture reads as zeros in every mip and layer, on every driver,
// whichever way the driver clears it: one only sampled, a render target,
// storage textures, a depth target and a depth texture only sampled,
// volumes, one a render target, BC1 blocks where the device has them,
// in more layers than a driver's batch of copies takes at once,
// and textures larger than a driver's zeros, read at their first and
// last rows of blocks; and a render target, depth textures and a large
// texture made, after a target of their size was cleared to ones and
// destroyed, where an allocator may give them the same memory.
static void CheckZeroedTextures(mrhiDevice* device, const mrhiFeatures* granted)
{
    const ZeroedTexture textures[] = {
        {"sampled mips and layers", mrhi_formatRgba8Unorm, mrhi_texture2dArray, 16, 2, 3,
         mrhi_textureSampled, 0, false},
        {"a render target", mrhi_formatRgba8Unorm, mrhi_texture2d, 16, 1, 1,
         mrhi_textureRenderTarget, 0, false},
        {"a storage texture", mrhi_formatR32Float, mrhi_texture2d, 16, 1, 1, mrhi_textureStorage, 0,
         false},
        {"storage mips and layers", mrhi_formatR32Float, mrhi_texture2dArray, 16, 2, 2,
         mrhi_textureStorage, 0, false},
        {"a depth target", mrhi_formatDepth32Float, mrhi_texture2d, 16, 1, 1,
         mrhi_textureRenderTarget, 0, false},
        {"a depth texture only sampled", mrhi_formatDepth32Float, mrhi_texture2d, 16, 1, 1,
         mrhi_textureSampled, 0, false},
        {"a volume", mrhi_formatRgba8Unorm, mrhi_texture3d, 8, 4, 1, mrhi_textureSampled, 0, false},
        {"a volume render target", mrhi_formatRgba8Unorm, mrhi_texture3d, 8, 4, 2,
         mrhi_textureRenderTarget, 0, false},
        {"BC1 blocks", mrhi_formatBc1RgbaUnorm, mrhi_texture2d, 16, 1, 2, mrhi_textureSampled, 0,
         false},
        {"rows past the zeros", mrhi_formatRgba8Unorm, mrhi_texture2d, 1024, 1, 1,
         mrhi_textureSampled, 512, true},
        {"BC1 rows past the zeros", mrhi_formatBc1RgbaUnorm, mrhi_texture2d, 512, 1, 1,
         mrhi_textureSampled, 0, true},
        {"BC1 layers past a batch of copies", mrhi_formatBc1RgbaUnorm, mrhi_texture2dArray, 16, 40,
         1, mrhi_textureSampled, 0, false},
    };
    for (size_t i = 0; i < sizeof(textures) / sizeof(textures[0]); ++i)
    {
        const ZeroedTexture* z = &textures[i];
        if (z->format == mrhi_formatBc1RgbaUnorm && !granted->textureCompressionBc)
        {
            continue;
        }
        mrhiTextureId texture = MakeZeroed(device, z);
        CHECK(ReadsZeros(device, texture, z), z->what);
        CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "ended");
    }
    CHECK(ReadsZerosWhereOnesWere(device, &textures[1], &textures[1]),
          "a texture made where a filled one was reads as zeros");
    CHECK(ReadsZerosWhereOnesWere(device, &textures[4], &textures[4]) &&
              ReadsZerosWhereOnesWere(device, &textures[4], &textures[5]),
          "depth textures made where a filled one was read as zeros");
    const ZeroedTexture large = {"a large target",
                                 mrhi_formatRgba8Unorm,
                                 mrhi_texture2d,
                                 1024,
                                 1,
                                 1,
                                 mrhi_textureRenderTarget,
                                 512,
                                 true};
    CHECK(ReadsZerosWhereOnesWere(device, &large, &textures[9]),
          "a large texture made where a filled target was reads as zeros");
}

static void CheckRoundTrip(mrhiDevice* device)
{
    uint8_t pattern[1024];
    for (size_t i = 0; i < sizeof(pattern); ++i)
    {
        pattern[i] = (uint8_t)(i * 7 + 3);
    }
    mrhiBufferId buffer = MakeBuffer(device, sizeof(pattern));
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 16;
    textureDef.height = 16;
    textureDef.usage = mrhi_textureCopySource | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &textureDef, &texture) == mrhi_success, "a texture");
    textureDef.kind = mrhi_texture2dArray;
    textureDef.width = 4;
    textureDef.height = 4;
    textureDef.depthOrLayers = 3;
    mrhiTextureId array = {0};
    CHECK(mrhiCreateTexture(device, &textureDef, &array) == mrhi_success, "an array");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId b = {0};
    mrhiResourceId t = {0};
    mrhiResourceId x = {0};
    mrhiResourceId y = {0};
    mrhiResourceId l = {0};
    mrhiBufferDef transient = mrhiDefaultBufferDef();
    transient.size = 256;
    CHECK(mrhiImportBuffer(device, buffer, &b) == mrhi_success &&
              mrhiImportTexture(device, texture, &t) == mrhi_success &&
              mrhiImportTexture(device, array, &l) == mrhi_success &&
              mrhiDeclareBuffer(device, &transient, &x) == mrhi_success &&
              mrhiDeclareBuffer(device, &transient, &y) == mrhi_success,
          "the resources");
    mrhiAccess writes[2] = {Whole(b, mrhi_accessCopyDestination),
                            Whole(t, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, writes, 2);
    mrhiAccess moves[5] = {Whole(b, mrhi_accessCopySource), Whole(x, mrhi_accessCopyDestination),
                           Whole(y, mrhi_accessCopyDestination), Whole(t, mrhi_accessCopySource),
                           Whole(l, mrhi_accessCopyDestination)};
    mrhiPassId move = CopyPass(device, moves, 5);
    mrhiAccess reads[4] = {Whole(x, mrhi_accessCopySource), Whole(y, mrhi_accessCopySource),
                           Whole(t, mrhi_accessCopySource), Whole(l, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 4);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const mrhiTextureCopy texels = {.resource = t};
    const mrhiTexelLayout layout = {.bytesPerRow = 64, .rowsPerImage = 16};
    const mrhiExtent3d extent = {16, 16, 1};
    mrhiRequestId fromX = {0};
    mrhiRequestId fromY = {0};
    mrhiRequestId fromT = {0};
    mrhiRequestId empty = {0};
    mrhiRequestId emptyTexels = {0};
    mrhiRequestId fromL = {0};
    const mrhiTextureCopy corner = {.resource = t, .x = 4, .y = 4};
    const mrhiTextureCopy layer = {.resource = l, .z = 2};
    const mrhiExtent3d square = {4, 4, 1};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, b, 0, pattern, sizeof(pattern)) ==
                  mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &texels, pattern, sizeof(pattern), &layout,
                                    &extent) == mrhi_success &&
              // Empty writes copy nothing, as WebGPU allows.
              mrhiPass_WriteBuffer(device, upload, b, 0, nullptr, 0) == mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &texels, nullptr, 0, &layout,
                                    &(mrhiExtent3d){0, 1, 1}) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
    CHECK(mrhiPass_Begin(device, move) == mrhi_success &&
              mrhiPass_CopyBuffer(device, move, b, 256, x, 0, 256) == mrhi_success &&
              mrhiPass_CopyBuffer(device, move, b, 768, y, 0, 256) == mrhi_success &&
              // Zero bytes copy nothing, as WebGPU allows.
              mrhiPass_CopyBuffer(device, move, b, 0, y, 0, 0) == mrhi_success &&
              mrhiPass_CopyTexture(device, move, &corner, &layer, &square) == mrhi_success &&
              mrhiPass_End(device, move) == mrhi_success,
          "copied");
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, x, 0, 256, &fromX) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, y, 0, 256, &fromY) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &texels, &extent, &fromT) == mrhi_success &&
              // Empty reads are answered with no bytes.
              mrhiPass_ReadBuffer(device, read, x, 0, 0, &empty) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &texels, &(mrhiExtent3d){0, 1, 1}, &emptyTexels) ==
                  mrhi_success &&
              mrhiPass_ReadTexture(device, read, &layer, &square, &fromL) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 6);
    CHECK(Taken(device, empty, pattern, 0) && Taken(device, emptyTexels, pattern, 0),
          "no bytes from empty reads");
    CHECK(Taken(device, fromX, pattern + 256, 256), "the buffer's bytes, through a transient");
    CHECK(Taken(device, fromY, pattern + 768, 256), "a second transient apart from the first");
    CHECK(Taken(device, fromT, pattern, sizeof(pattern)), "the texture's texels");
    uint8_t square16[64];
    for (int row = 0; row < 4; ++row)
    {
        memcpy(square16 + 16 * row, pattern + 64 * (4 + row) + 16, 16);
    }
    CHECK(Taken(device, fromL, square16, sizeof(square16)),
          "a corner of the texture, copied into an array's third layer");
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "another frame");
    CHECK(mrhiImportBuffer(device, buffer, &b) == mrhi_success, "imported again");
    // Two ranges cleared first, one to the buffer's end.
    mrhiAccess cleared = Whole(b, mrhi_accessCopyDestination);
    mrhiPassId clear = CopyPass(device, &cleared, 1);
    mrhiAccess again = Whole(b, mrhi_accessCopySource);
    read = CopyPass(device, &again, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, clear) == mrhi_success &&
              mrhiPass_ClearBuffer(device, clear, b, 576, 128) == mrhi_success &&
              mrhiPass_ClearBuffer(device, clear, b, 1008, MRHI_WHOLE_SIZE) == mrhi_success &&
              mrhiPass_ClearBuffer(device, clear, b, 1024, MRHI_WHOLE_SIZE) == mrhi_success &&
              mrhiPass_End(device, clear) == mrhi_success,
          "cleared");
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, b, 512, 512, &fromX) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read again");
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success, "destroyed while recorded");
    Finish(device, 1);
    uint8_t expected[512];
    memcpy(expected, pattern + 512, sizeof(expected));
    memset(expected + 64, 0, 128);
    memset(expected + 496, 0, 16);
    CHECK(Taken(device, fromX, expected, sizeof(expected)),
          "kept across frames and until the end, the cleared ranges zero");
}

// Blocks made ahead hold what was asked for, buffers and textures then take
// their place in them, and they can be given back. A driver that has no
// blocks reports none, and a card may be short of memory.
static void CheckMemory(mrhiDevice* device)
{
    const uint64_t asked = 65 * ((uint64_t)1 << 20);
    mrhiDeviceMemory before;
    mrhiDeviceMemory ahead;
    mrhiDeviceMemory placed;
    CHECK(mrhiDevice_GetMemory(device, &before) == mrhi_success, "the memory told");
    mrhiResult status = mrhiDevice_ReserveMemory(device, asked, asked);
    CHECK(status == mrhi_success || status == mrhi_errorMemory, "made ahead");
    CHECK(mrhiDevice_GetMemory(device, &ahead) == mrhi_success, "told again");
    bool blocks = ahead.bufferBlockBytes != 0 || ahead.textureBlockBytes != 0;
    CHECK(!blocks || status != mrhi_success ||
              (ahead.bufferBlockBytes >= asked && ahead.textureBlockBytes >= asked),
          "blocks of each kind for all that was asked");
    mrhiBufferId buffer = MakeBuffer(device, 65536);
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 256;
    def.height = 256;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a texture");
    CHECK(mrhiDevice_GetMemory(device, &placed) == mrhi_success &&
              placed.bufferUsedBytes <= placed.bufferBlockBytes &&
              placed.textureUsedBytes <= placed.textureBlockBytes &&
              placed.frameUsedBytes <= placed.frameBlockBytes,
          "no more in the blocks than they hold");
    CHECK(ahead.frameBlockBytes == before.frameBlockBytes &&
              placed.frameBlockBytes == before.frameBlockBytes,
          "what frames have told apart");
    CHECK(status != mrhi_success || (placed.bufferBlockBytes == ahead.bufferBlockBytes &&
                                     placed.textureBlockBytes == ahead.textureBlockBytes),
          "no block made for what fits those there");
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success &&
              mrhiDestroyTexture(device, texture) == mrhi_success,
          "destroyed");
    CHECK(mrhiDevice_ReserveMemory(device, 0, 0) == mrhi_success &&
              mrhiDevice_GetMemory(device, &placed) == mrhi_success &&
              placed.bufferBlockBytes <= ahead.bufferBlockBytes &&
              placed.textureBlockBytes <= ahead.textureBlockBytes,
          "given back");
}

// Whether a device runs indirect work is known before its first pipeline:
// nothing asked for is there, both are where each is, and an answer stays.
static void CheckPrepareIndirect(mrhiDevice* device)
{
    CHECK(mrhiDevice_PrepareIndirect(device, false, false) == mrhi_success, "nothing asked for");
    mrhiResult dispatches = mrhiDevice_PrepareIndirect(device, true, false);
    mrhiResult draws = mrhiDevice_PrepareIndirect(device, false, true);
    CHECK(dispatches == mrhi_success || dispatches == mrhi_errorUnsupported, "dispatches");
    CHECK(draws == mrhi_success || draws == mrhi_errorUnsupported, "draws");
    mrhiResult both = dispatches != mrhi_success ? dispatches : draws;
    CHECK(mrhiDevice_PrepareIndirect(device, true, true) == both &&
              mrhiDevice_PrepareIndirect(device, true, false) == dispatches &&
              mrhiDevice_PrepareIndirect(device, false, true) == draws,
          "the same when asked again");
}

// The writes of one pass take effect in their order: a large clear and a
// large copy, still under way on a GPU when the small ones after them
// begin, and each kind of copy over what one before it wrote.
#define ORDER_BYTES ((uint64_t)1 << 22)
#define ORDER_SIZE  1024

static void CheckTransferOrder(mrhiDevice* device)
{
    uint8_t first[256];
    uint8_t second[256];
    for (size_t i = 0; i < sizeof(first); ++i)
    {
        first[i] = (uint8_t)(i * 5 + 1);
        second[i] = (uint8_t)(255 - i * 3);
    }
    mrhiBufferId buffers[2] = {MakeBuffer(device, ORDER_BYTES), MakeBuffer(device, ORDER_BYTES)};
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = ORDER_SIZE;
    def.height = ORDER_SIZE;
    def.usage = mrhi_textureCopySource | mrhi_textureCopyDestination;
    mrhiTextureId textures[2] = {0};
    CHECK(mrhiCreateTexture(device, &def, &textures[0]) == mrhi_success, "a texture");
    def.width = 8;
    def.height = 4;
    CHECK(mrhiCreateTexture(device, &def, &textures[1]) == mrhi_success, "a small one");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId target = {0};
    mrhiResourceId source = {0};
    mrhiResourceId image = {0};
    mrhiResourceId small = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, buffers[0], &target) == mrhi_success &&
              mrhiImportBuffer(device, buffers[1], &source) == mrhi_success &&
              mrhiImportTexture(device, textures[0], &image) == mrhi_success &&
              mrhiImportTexture(device, textures[1], &small) == mrhi_success,
          "the resources");
    mrhiAccess fills[2] = {Whole(source, mrhi_accessCopyDestination),
                           Whole(small, mrhi_accessCopyDestination)};
    mrhiPassId fill = CopyPass(device, fills, 2);
    mrhiAccess writes[4] = {
        Whole(target, mrhi_accessCopyDestination), Whole(image, mrhi_accessCopyDestination),
        Whole(source, mrhi_accessCopySource), Whole(small, mrhi_accessCopySource)};
    mrhiPassId write = CopyPass(device, writes, 4);
    mrhiAccess reads[2] = {Whole(target, mrhi_accessCopySource),
                           Whole(image, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const mrhiTexelLayout rows = {.bytesPerRow = 32, .rowsPerImage = 4};
    const mrhiTextureCopy smallAt = {.resource = small};
    const mrhiExtent3d smallSize = {8, 4, 1};
    CHECK(mrhiPass_Begin(device, fill) == mrhi_success &&
              mrhiPass_WriteBuffer(device, fill, source, 0, second, sizeof(second)) ==
                  mrhi_success &&
              mrhiPass_WriteTexture(device, fill, &smallAt, second, 128, &rows, &smallSize) ==
                  mrhi_success &&
              mrhiPass_End(device, fill) == mrhi_success,
          "the sources");
    // The buffer's last 256 bytes: zeros, then the first pattern, then
    // each quarter but the second written over.
    const uint64_t tail = ORDER_BYTES - 256;
    const mrhiBufferCopy into = {.resource = target, .offset = tail + 192, .bytesPerRow = 256};
    // The texture's last texels: zeros, then the first pattern, then the
    // right half from the small texture.
    const mrhiTextureCopy whole = {.resource = image};
    const mrhiTextureCopy corner = {.resource = image, .x = ORDER_SIZE - 8, .y = ORDER_SIZE - 4};
    const mrhiTextureCopy half = {.resource = image, .x = ORDER_SIZE - 4, .y = ORDER_SIZE - 4};
    const mrhiBufferCopy zeros = {
        .resource = source, .bytesPerRow = 4 * ORDER_SIZE, .rowsPerImage = ORDER_SIZE};
    CHECK(mrhiPass_Begin(device, write) == mrhi_success &&
              mrhiPass_ClearBuffer(device, write, target, 0, MRHI_WHOLE_SIZE) == mrhi_success &&
              mrhiPass_WriteBuffer(device, write, target, tail, first, sizeof(first)) ==
                  mrhi_success &&
              mrhiPass_CopyBuffer(device, write, source, 0, target, tail, 64) == mrhi_success &&
              mrhiPass_ClearBuffer(device, write, target, tail + 128, 64) == mrhi_success &&
              mrhiPass_CopyTextureToBuffer(device, write, &smallAt, &into,
                                           &(mrhiExtent3d){8, 1, 1}) == mrhi_success &&
              mrhiPass_CopyBufferToTexture(device, write, &zeros, &whole,
                                           &(mrhiExtent3d){ORDER_SIZE, ORDER_SIZE, 1}) ==
                  mrhi_success &&
              mrhiPass_WriteTexture(device, write, &corner, first, 128, &rows, &smallSize) ==
                  mrhi_success &&
              mrhiPass_CopyTexture(device, write, &smallAt, &half, &(mrhiExtent3d){4, 4, 1}) ==
                  mrhi_success &&
              mrhiPass_End(device, write) == mrhi_success,
          "written over");
    mrhiRequestId bytes = {0};
    mrhiRequestId texels = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, target, tail, 256, &bytes) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &corner, &smallSize, &texels) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 2);
    uint8_t expected[256];
    memcpy(expected, first, sizeof(expected));
    memcpy(expected, second, 64);
    memset(expected + 128, 0, 64);
    memcpy(expected + 192, second, 32);
    CHECK(Taken(device, bytes, expected, sizeof(expected)), "the buffer's last writes");
    memcpy(expected, first, 128);
    for (size_t row = 0; row < 4; ++row)
    {
        memcpy(expected + 32 * row + 16, second + 32 * row, 16);
    }
    CHECK(Taken(device, texels, expected, 128), "the texture's last writes");
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiDestroyBuffer(device, buffers[i]) == mrhi_success &&
                  mrhiDestroyTexture(device, textures[i]) == mrhi_success,
              "destroyed");
    }
}

// A texture of a format for the feature format check.
static mrhiTextureId MakeFormatTexture(mrhiDevice* device, mrhiFormat format, uint32_t size,
                                       mrhiTextureUsage usage)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = format;
    def.width = size;
    def.height = size;
    def.usage = usage | mrhi_textureCopySource;
    LABEL(def, "feature format");
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a texture of a feature");
    return texture;
}

// What formats' features grant: BC1 blocks uploaded and read back
// unchanged, and an rg11b10ufloat target cleared to 1, 0.5 and 0.25,
// which pack exactly.
static void CheckFeatureFormats(mrhiDevice* device, const mrhiFeatures* granted)
{
    if (!granted->textureCompressionBc && !granted->rg11b10Renderable)
    {
        return;
    }
    uint8_t blocks[32];
    for (size_t i = 0; i < sizeof(blocks); ++i)
    {
        blocks[i] = (uint8_t)(i * 13 + 5);
    }
    mrhiTextureId compressed = {0};
    mrhiTextureId packed = {0};
    if (granted->textureCompressionBc)
    {
        compressed = MakeFormatTexture(device, mrhi_formatBc1RgbaUnorm, 8,
                                       mrhi_textureSampled | mrhi_textureCopyDestination);
    }
    if (granted->rg11b10Renderable)
    {
        packed = MakeFormatTexture(device, mrhi_formatRg11b10Ufloat, 4, mrhi_textureRenderTarget);
    }
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a feature format frame");
    mrhiResourceId c = {0};
    mrhiResourceId p = {0};
    mrhiPassId upload = {0};
    mrhiPassId clear = {0};
    mrhiAccess reads[2];
    uint32_t readCount = 0;
    if (granted->textureCompressionBc)
    {
        CHECK(mrhiImportTexture(device, compressed, &c) == mrhi_success, "the BC texture");
        mrhiAccess write = Whole(c, mrhi_accessCopyDestination);
        upload = CopyPass(device, &write, 1);
        reads[readCount++] = Whole(c, mrhi_accessCopySource);
    }
    if (granted->rg11b10Renderable)
    {
        CHECK(mrhiImportTexture(device, packed, &p) == mrhi_success, "the rg11b10 target");
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = p,
            .load = mrhi_loadClear,
            .store = mrhi_storeKeep,
            .clear = {1.0f, 0.5f, 0.25f, 1.0f},
        };
        def.colorTargetCount = 1;
        CHECK(mrhiAddPass(device, &def, &clear) == mrhi_success, "a pass clearing rg11b10");
        reads[readCount++] = Whole(p, mrhi_accessCopySource);
    }
    mrhiPassId read = CopyPass(device, reads, readCount);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the feature formats compiled");
    const mrhiTextureCopy compressedCopy = {.resource = c};
    const mrhiTextureCopy packedCopy = {.resource = p};
    const mrhiTexelLayout layout = {.bytesPerRow = 16, .rowsPerImage = 8};
    const mrhiExtent3d compressedExtent = {8, 8, 1};
    const mrhiExtent3d packedExtent = {4, 4, 1};
    if (granted->textureCompressionBc)
    {
        CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
                  mrhiPass_WriteTexture(device, upload, &compressedCopy, blocks, sizeof(blocks),
                                        &layout, &compressedExtent) == mrhi_success &&
                  mrhiPass_End(device, upload) == mrhi_success,
              "BC blocks uploaded");
    }
    if (granted->rg11b10Renderable)
    {
        CHECK(mrhiPass_Begin(device, clear) == mrhi_success &&
                  mrhiPass_End(device, clear) == mrhi_success,
              "rg11b10 cleared");
    }
    mrhiRequestId fromC = {0};
    mrhiRequestId fromP = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              (!granted->textureCompressionBc ||
               mrhiPass_ReadTexture(device, read, &compressedCopy, &compressedExtent, &fromC) ==
                   mrhi_success) &&
              (!granted->rg11b10Renderable ||
               mrhiPass_ReadTexture(device, read, &packedCopy, &packedExtent, &fromP) ==
                   mrhi_success) &&
              mrhiPass_End(device, read) == mrhi_success,
          "the feature formats read");
    Finish(device, readCount);
    if (granted->textureCompressionBc)
    {
        CHECK(Taken(device, fromC, blocks, sizeof(blocks)), "BC blocks, unchanged");
        CHECK(mrhiDestroyTexture(device, compressed) == mrhi_success, "the BC texture destroyed");
    }
    if (granted->rg11b10Renderable)
    {
        // 1.0 and 0.5 as 6e5 floats, 0.25 as a 5e5 one.
        const uint32_t texel = 0x3C0u | 0x380u << 11 | 0x1A0u << 22;
        uint8_t texels[64];
        for (size_t i = 0; i < sizeof(texels); i += 4)
        {
            memcpy(texels + i, &texel, 4);
        }
        CHECK(Taken(device, fromP, texels, sizeof(texels)), "rg11b10 packed exactly");
        CHECK(mrhiDestroyTexture(device, packed) == mrhi_success, "the rg11b10 target destroyed");
    }
}

// Declared resources whose passes never meet share memory: two buffers,
// each uploaded to and copied out before the next takes the same bytes,
// then two targets, each cleared and copied out, over the same bytes
// again. Each copy holds only its own resource's contents.
static void CheckAliasing(mrhiDevice* device)
{
    uint8_t first[256];
    uint8_t second[256];
    for (size_t i = 0; i < sizeof(first); ++i)
    {
        first[i] = (uint8_t)(i * 5 + 1);
        second[i] = (uint8_t)(i * 11 + 7);
    }
    mrhiBufferId buffer = MakeBuffer(device, 1024);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId out = {0};
    mrhiResourceId buffers[2] = {{0}};
    mrhiResourceId targets[2] = {{0}};
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = sizeof(first);
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 4;
    targetDef.height = 4;
    CHECK(mrhiImportBuffer(device, buffer, &out) == mrhi_success, "the output");
    const uint8_t* uploads[2] = {first, second};
    mrhiPassId passes[8] = {{0}};
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiDeclareBuffer(device, &bufferDef, &buffers[i]) == mrhi_success, "a buffer");
        mrhiAccess write = Whole(buffers[i], mrhi_accessCopyDestination);
        passes[2 * i] = CopyPass(device, &write, 1);
        mrhiAccess copies[2] = {Whole(buffers[i], mrhi_accessCopySource),
                                Whole(out, mrhi_accessCopyDestination)};
        passes[2 * i + 1] = CopyPass(device, copies, 2);
    }
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiDeclareTexture(device, &targetDef, &targets[i]) == mrhi_success, "a target");
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = targets[i],
            .load = mrhi_loadClear,
            .store = mrhi_storeKeep,
            .clear =
                i == 0 ? (mrhiColor){1.0f, 0.0f, 0.0f, 1.0f} : (mrhiColor){0.0f, 0.0f, 1.0f, 1.0f},
        };
        def.colorTargetCount = 1;
        def.neverCull = true;
        CHECK(mrhiAddPass(device, &def, &passes[4 + 2 * i]) == mrhi_success, "a clearing pass");
        mrhiAccess copies[2] = {Whole(targets[i], mrhi_accessCopySource),
                                Whole(out, mrhi_accessCopyDestination)};
        passes[5 + 2 * i] = CopyPass(device, copies, 2);
    }
    mrhiAccess read = Whole(out, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiResourcePlan plans[4];
    const mrhiResourceId planned[4] = {buffers[0], buffers[1], targets[0], targets[1]};
    for (int i = 0; i < 4; ++i)
    {
        CHECK(mrhiResource_GetPlan(device, planned[i], &plans[i]) == mrhi_success, "a plan");
    }
    CHECK(plans[0].memoryBytes > 0 && plans[1].memoryOffset == plans[0].memoryOffset &&
              plans[3].memoryBytes > 0 && plans[3].memoryOffset == plans[2].memoryOffset,
          "each second resource placed over the first");
    const mrhiExtent3d row = {4, 1, 1};
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[2 * i]) == mrhi_success &&
                  mrhiPass_WriteBuffer(device, passes[2 * i], buffers[i], 0, uploads[i],
                                       sizeof(first)) == mrhi_success &&
                  mrhiPass_End(device, passes[2 * i]) == mrhi_success &&
                  mrhiPass_Begin(device, passes[2 * i + 1]) == mrhi_success &&
                  mrhiPass_CopyBuffer(device, passes[2 * i + 1], buffers[i], 0, out,
                                      (uint64_t)i * sizeof(first), sizeof(first)) == mrhi_success &&
                  mrhiPass_End(device, passes[2 * i + 1]) == mrhi_success,
              "a buffer uploaded and copied out");
    }
    for (int i = 0; i < 2; ++i)
    {
        const mrhiTextureCopy texels = {.resource = targets[i]};
        const mrhiBufferCopy bytes = {.resource = out, .offset = 512 + (uint64_t)i * 16};
        CHECK(mrhiPass_Begin(device, passes[4 + 2 * i]) == mrhi_success &&
                  mrhiPass_End(device, passes[4 + 2 * i]) == mrhi_success &&
                  mrhiPass_Begin(device, passes[5 + 2 * i]) == mrhi_success &&
                  mrhiPass_CopyTextureToBuffer(device, passes[5 + 2 * i], &texels, &bytes, &row) ==
                      mrhi_success &&
                  mrhiPass_End(device, passes[5 + 2 * i]) == mrhi_success,
              "a target cleared and copied out");
    }
    mrhiRequestId taken = {0};
    CHECK(mrhiPass_Begin(device, reading) == mrhi_success &&
              mrhiPass_ReadBuffer(device, reading, out, 0, 544, &taken) == mrhi_success &&
              mrhiPass_End(device, reading) == mrhi_success,
          "read");
    Finish(device, 1);
    uint8_t bytes[544];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, taken, bytes, sizeof(bytes), &size) == mrhi_success &&
              size == sizeof(bytes),
          "the bytes");
    static const uint8_t kRed[4] = {255, 0, 0, 255};
    static const uint8_t kBlue[4] = {0, 0, 255, 255};
    bool red = true;
    bool blue = true;
    for (int i = 0; i < 4; ++i)
    {
        red = red && memcmp(bytes + 512 + 4 * i, kRed, 4) == 0;
        blue = blue && memcmp(bytes + 528 + 4 * i, kBlue, 4) == 0;
    }
    CHECK(!s_runs || memcmp(bytes, first, sizeof(first)) == 0, "the first buffer's own bytes");
    CHECK(!s_runs || memcmp(bytes + 256, second, sizeof(second)) == 0,
          "the second buffer's own bytes over the first's memory");
    CHECK(!s_runs || red, "the first target's own texels");
    CHECK(!s_runs || blue, "the second target's own texels over the same memory");
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success, "destroyed");
}

// A device allowed one buffer replaces it every frame: a destroyed
// buffer retires when the next frame finishes, freeing room.
static void CheckRetirement(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.buffers = 1;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "a device");
    mrhiInstanceNotification record;
    CHECK(NextInstance(instance, &record) == mrhi_success, "ready");
    for (int i = 0; i < 4; ++i)
    {
        mrhiBufferId buffer = MakeBuffer(device, 256);
        CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success, "destroyed");
        mrhiFrameDef frame = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                  mrhiDevice_CompileFrame(device) == mrhi_success,
              "an empty frame");
        Finish(device, 0);
    }
    mrhiDestroyDevice(device);
}

// A pipeline cache a device exported, for the next device to import.
static uint8_t s_cache[1u << 20];
static size_t s_cacheBytes;

// While set, the scene's and the constants' pipelines are made for the
// program to build, and noted; those noted are built, on two threads,
// before their answers are awaited.
static bool s_builds;

typedef struct Unbuilt
{
    mrhiDevice* device;
    mrhiComputePipelineId compute[16];
    mrhiGraphicsPipelineId graphics[16];
    uint32_t computeCount;
    uint32_t graphicsCount;
    // Whether each thread's builds, every second of them, all held, and how
    // many threads are through.
    bool held[2];
    atomic_uint ended;
} Unbuilt;

static Unbuilt s_unbuilt;

static mrhiResult MakeCompute(mrhiDevice* device, const mrhiComputePipelineDef* def,
                              mrhiComputePipelineId* pipelineOut, mrhiRequestId* requestOut)
{
    mrhiComputePipelineDef made = *def;
    made.build = s_builds ? mrhi_buildByProgram : mrhi_buildAtCreation;
    mrhiResult status = mrhiCreateComputePipeline(device, &made, pipelineOut, requestOut);
    if (s_builds && status == mrhi_success && s_unbuilt.computeCount < 16)
    {
        s_unbuilt.device = device;
        s_unbuilt.compute[s_unbuilt.computeCount++] = *pipelineOut;
    }
    return status;
}

static mrhiResult MakeGraphics(mrhiDevice* device, const mrhiGraphicsPipelineDef* def,
                               mrhiGraphicsPipelineId* pipelineOut, mrhiRequestId* requestOut)
{
    mrhiGraphicsPipelineDef made = *def;
    made.build = s_builds ? mrhi_buildByProgram : mrhi_buildAtCreation;
    mrhiResult status = mrhiCreateGraphicsPipeline(device, &made, pipelineOut, requestOut);
    if (s_builds && status == mrhi_success && s_unbuilt.graphicsCount < 16)
    {
        s_unbuilt.device = device;
        s_unbuilt.graphics[s_unbuilt.graphicsCount++] = *pipelineOut;
    }
    return status;
}

// Builds every second pipeline noted, from the first or the second on. A
// thread may run it, so it counts no failure itself.
static void BuildHalf(uint32_t from)
{
    bool held = true;
    for (uint32_t i = from; i < s_unbuilt.computeCount; i += 2)
    {
        held = mrhiComputePipeline_Build(s_unbuilt.device, s_unbuilt.compute[i]) == mrhi_success &&
               held;
    }
    for (uint32_t i = from; i < s_unbuilt.graphicsCount; i += 2)
    {
        held =
            mrhiGraphicsPipeline_Build(s_unbuilt.device, s_unbuilt.graphics[i]) == mrhi_success &&
            held;
    }
    s_unbuilt.held[from] = held;
    atomic_fetch_add(&s_unbuilt.ended, 1);
}

#ifdef _WIN32
static DWORD WINAPI BuildThread(void* from)
{
    BuildHalf(*(const uint32_t*)from);
    return 0;
}
#elif !defined(MRHI_TEST_WEB)
static void* BuildThread(void* from)
{
    BuildHalf(*(const uint32_t*)from);
    return nullptr;
}
#endif

// Writes the device's pipeline cache until the threads that build are
// through: into
// room to spare it always succeeds, and into the size asked for just before
// it does or tells the greater one the cache has grown to.
static void ReadCacheBeside(void)
{
    static uint8_t bytes[4u << 20];
    bool held = true;
    do
    {
        size_t size = 0;
        size_t written = 0;
        held = mrhiDevice_GetPipelineCache(s_unbuilt.device, nullptr, 0, &size) == mrhi_success &&
               size <= sizeof(bytes) && held;
        mrhiResult exact = mrhiDevice_GetPipelineCache(s_unbuilt.device, bytes,
                                                       size <= sizeof(bytes) ? size : 0, &written);
        held = (exact == mrhi_success ? written == size
                                      : exact == mrhi_errorCapacity && written > size) &&
               held;
        held = mrhiDevice_GetPipelineCache(s_unbuilt.device, bytes, sizeof(bytes), &written) ==
                   mrhi_success &&
               written >= size && held;
    } while (atomic_load(&s_unbuilt.ended) < 2);
    CHECK(held, "the pipeline cache written while pipelines are built");
}

// Builds the pipelines noted, on two threads beside each other and beside
// this one where there are threads.
static void BuildNoted(void)
{
    static const uint32_t from[2] = {0, 1};
#ifdef _WIN32
    HANDLE threads[2];
    for (int i = 0; i < 2; ++i)
    {
        threads[i] = CreateThread(nullptr, 0, BuildThread, (void*)&from[i], 0, nullptr);
        CHECK(threads[i] != nullptr, "a thread");
        atomic_fetch_add(&s_unbuilt.ended, threads[i] == nullptr ? 1 : 0);
    }
    ReadCacheBeside();
    for (int i = 0; i < 2; ++i)
    {
        if (threads[i] != nullptr)
        {
            WaitForSingleObject(threads[i], INFINITE);
            CloseHandle(threads[i]);
        }
    }
#elif defined(MRHI_TEST_WEB)
    BuildHalf(from[0]);
    BuildHalf(from[1]);
    ReadCacheBeside();
#else
    pthread_t threads[2];
    bool started[2];
    for (int i = 0; i < 2; ++i)
    {
        started[i] = pthread_create(&threads[i], nullptr, BuildThread, (void*)&from[i]) == 0;
        CHECK(started[i], "a thread");
        atomic_fetch_add(&s_unbuilt.ended, started[i] ? 0 : 1);
    }
    ReadCacheBeside();
    for (int i = 0; i < 2; ++i)
    {
        if (started[i])
        {
            pthread_join(threads[i], nullptr);
        }
    }
#endif
    CHECK(s_unbuilt.held[0] && s_unbuilt.held[1], "every pipeline built");
    memset(&s_unbuilt, 0, sizeof(s_unbuilt));
}

// Takes the device's pipeline answers: ready ones, and stale ones for
// pipelines destroyed before their answer.
static void AwaitPipelines(mrhiDevice* device, uint32_t ready, uint32_t stale)
{
    mrhiDeviceNotification record;
    uint32_t counts[2] = {0};
    if (s_unbuilt.computeCount + s_unbuilt.graphicsCount > 0)
    {
        CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_empty, "none answered unbuilt");
        BuildNoted();
    }
    // The answers expected, waited for on the web; then any more.
    while (counts[0] + counts[1] < ready + stale && NextDevice(device, &record) == mrhi_success)
    {
        CHECK(record.kind == mrhi_devicePipelineReady &&
                  (record.outcome == mrhi_success || record.outcome == mrhi_errorStale),
              "a pipeline answered");
        ++counts[record.outcome == mrhi_success ? 0 : 1];
    }
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.kind == mrhi_devicePipelineReady &&
                  (record.outcome == mrhi_success || record.outcome == mrhi_errorStale),
              "a pipeline answered");
        ++counts[record.outcome == mrhi_success ? 0 : 1];
    }
    CHECK(counts[0] == ready && counts[1] == stale, "every pipeline answered once");
}

static mrhiGraphicsPipelineDef GraphicsDef(mrhiShaderId shader)
{
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = shader;
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    return def;
}

// A shader from the conformance container, a specialized compute
// pipeline, graphics pipelines of two shapes, and one destroyed before
// its answer, which the core answers stale; then the device's pipeline
// cache.
static void CheckPipelines(mrhiDevice* device)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_conformanceContainer;
    shaderDef.byteCount = sizeof(s_conformanceContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef compute = mrhiDefaultComputePipelineDef();
    compute.shader = shader;
    compute.entry = "cs";
    compute.entryLength = 2;
    const mrhiConstantValue scale = {.id = 0, .value = 3.0};
    compute.constants = &scale;
    compute.constantCount = 1;
    mrhiComputePipelineId computeId = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &compute, &computeId, &request) == mrhi_success,
          "a compute pipeline");
    mrhiGraphicsPipelineDef blended = GraphicsDef(shader);
    blended.colorTargets[0].blend = true;
    blended.colorTargets[0].color = (mrhiBlendComponent){
        .srcFactor = mrhi_blendSrcAlpha,
        .dstFactor = mrhi_blendOneMinusSrcAlpha,
        .operation = mrhi_blendAdd,
    };
    blended.depthStencilFormat = mrhi_formatDepth32Float;
    blended.depthWrite = true;
    blended.depthCompare = mrhi_compareLess;
    blended.cullMode = mrhi_cullBack;
    mrhiGraphicsPipelineId graphics[3];
    CHECK(mrhiCreateGraphicsPipeline(device, &blended, &graphics[0], &request) == mrhi_success,
          "a blended pipeline with depth");
    mrhiGraphicsPipelineDef stenciled = GraphicsDef(shader);
    stenciled.topology = mrhi_topologyTriangleStrip;
    stenciled.stripIndexFormat = mrhi_indexUint32;
    stenciled.sampleCount = 4;
    stenciled.alphaToCoverage = true;
    stenciled.depthStencilFormat = mrhi_formatDepthStencil;
    stenciled.depthCompare = mrhi_compareGreaterEqual;
    stenciled.stencilFront.compare = mrhi_compareEqual;
    stenciled.stencilFront.passOp = mrhi_stencilIncrementWrap;
    stenciled.depthBias = 2;
    stenciled.depthBiasSlopeScale = 1.5f;
    CHECK(mrhiCreateGraphicsPipeline(device, &stenciled, &graphics[1], &request) == mrhi_success,
          "a stenciled multisampled strip");
    CHECK(mrhiCreateGraphicsPipeline(device, &blended, &graphics[2], &request) == mrhi_success,
          "one more");
    CHECK(mrhiDestroyGraphicsPipeline(device, graphics[2]) == mrhi_success,
          "destroyed while pending");
    AwaitPipelines(device, 3, 1);
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "the shader destroyed");
    CHECK(mrhiDestroyComputePipeline(device, computeId) == mrhi_success, "outlived its shader");
    CHECK(mrhiDevice_GetPipelineCache(device, s_cache, sizeof(s_cache), &s_cacheBytes) ==
              mrhi_success,
          "the cache exported");
}

// What the drawing checks use: the conformance shader's pipelines, a
// uniform color, a white texel, a sampler, an 8 by 8 target and a
// storage buffer. The placed pipelines draw vertices from a buffer in
// the root block's color with depth and stencil: one writes both, the
// other tests them and blends with the blend constant.
typedef struct Scene
{
    mrhiDevice* device;
    mrhiGraphicsPipelineId draw;
    mrhiGraphicsPipelineId culled;
    // The triangle's, with a second target of no format.
    mrhiGraphicsPipelineId padded;
    mrhiComputePipelineId compute;
    mrhiGraphicsPipelineId placed;
    mrhiGraphicsPipelineId tested;
    mrhiComputePipelineId adding;
    mrhiBufferId uniform;
    mrhiTextureId white;
    mrhiSamplerId sampler;
    mrhiTextureId target;
    mrhiBufferId data;
    // The same objects imported into the open frame.
    mrhiResourceId u;
    mrhiResourceId w;
    mrhiResourceId t;
    mrhiResourceId d;
} Scene;

static const float kColor[4] = {1.0f, 0.2f, 0.6f, 1.0f};

static mrhiTextureId MakeImage(mrhiDevice* device, uint32_t size, mrhiTextureUsage usage)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = size;
    def.height = size;
    def.usage = usage;
    LABEL(def, "image");
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success, "a texture");
    return texture;
}

// Where the heap check's objects sit in its heaps: the sampler it reads,
// and another it must not. The texture sits where the second descriptor
// a frame binds lands if a driver's rings overlap its heaps. A storage
// texture sits beside it, unread, so that its view is checked as it is
// written.
enum
{
    HEAP_TEXTURE = 1,
    HEAP_STORAGE = 3,
    HEAP_SAMPLER = 2,
    HEAP_OTHER_SAMPLER = 0,
    HEAP_BUFFER = 7,
};

// Makes a heap of the heap check with its entries: the texture's view,
// the storage texture's, the buffer and two samplers, the one read
// clamping and filtering linearly on minification, or repeating and
// taking the nearest texel.
static mrhiHeapId MakeHeap(mrhiDevice* device, mrhiTextureId texture, mrhiTextureId image,
                           mrhiBufferId buffer, bool clamping)
{
    // The storage view made first, so that it is not the last.
    mrhiViewDef storageDef = mrhiDefaultViewDef();
    storageDef.texture = image;
    mrhiViewId storageView = {0};
    CHECK(mrhiCreateView(device, &storageDef, &storageView) == mrhi_success, "a storage view");
    mrhiViewDef viewDef = mrhiDefaultViewDef();
    viewDef.texture = texture;
    mrhiViewId view = {0};
    mrhiSamplerDef repeatDef = mrhiDefaultSamplerDef();
    repeatDef.addressU = mrhi_addressRepeat;
    mrhiSamplerId repeat = {0};
    mrhiSamplerDef clampDef = mrhiDefaultSamplerDef();
    clampDef.minFilter = mrhi_filterLinear;
    mrhiSamplerId clamp = {0};
    mrhiHeapDef heapDef = mrhiDefaultHeapDef();
    heapDef.entries = 16;
    heapDef.samplers = 4;
    LABEL(heapDef, "heap");
    mrhiHeapId heap = {0};
    CHECK(mrhiCreateView(device, &viewDef, &view) == mrhi_success &&
              mrhiCreateSampler(device, &repeatDef, &repeat) == mrhi_success &&
              mrhiCreateSampler(device, &clampDef, &clamp) == mrhi_success &&
              mrhiCreateHeap(device, &heapDef, &heap) == mrhi_success,
          "a view, two samplers and a heap");
    const mrhiHeapEntry sampled = {.kind = mrhi_heapSampledTexture, .view = view};
    const mrhiHeapEntry written = {.kind = mrhi_heapStorageTexture, .view = storageView};
    const mrhiHeapEntry storage = {
        .kind = mrhi_heapStorageBuffer,
        .buffer = buffer,
        .size = MRHI_WHOLE_SIZE,
        .writable = true,
    };
    CHECK(mrhiHeap_SetEntry(device, heap, HEAP_TEXTURE, &sampled) == mrhi_success &&
              mrhiHeap_SetEntry(device, heap, HEAP_STORAGE, &written) == mrhi_success &&
              mrhiHeap_SetEntry(device, heap, HEAP_BUFFER, &storage) == mrhi_success &&
              mrhiHeap_SetSampler(device, heap, HEAP_SAMPLER, clamping ? clamp : repeat) ==
                  mrhi_success &&
              mrhiHeap_SetSampler(device, heap, HEAP_OTHER_SAMPLER, clamping ? repeat : clamp) ==
                  mrhi_success,
          "the entries");
    return heap;
}

// What the frames of CheckHeaps read with: the pipeline, its heaps, the
// buffer each heap holds, the uniform buffer of its table and the sealed
// texture.
typedef struct HeapRig
{
    mrhiComputePipelineId pipeline;
    mrhiHeapId heaps[2];
    mrhiBufferId buffers[2];
    mrhiBufferId uniform;
    mrhiTextureId texture;
} HeapRig;

// Adds a pass that names a heap and writes its buffer.
static mrhiPassId HeapPass(mrhiDevice* device, const HeapRig* rig, int heap, mrhiResourceId buffer,
                           mrhiResourceId uniform)
{
    const mrhiAccess accesses[2] = {Whole(buffer, mrhi_accessStorageWrite),
                                    Whole(uniform, mrhi_accessUniform)};
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = accesses;
    def.accessCount = 2;
    def.heap = rig->heaps[heap];
    def.neverCull = true;
    LABEL(def, "bindless");
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass naming a heap");
    return pass;
}

// Records a pass's dispatches through its heap.
static void DispatchHeap(mrhiDevice* device, const HeapRig* rig, mrhiPassId pass,
                         mrhiResourceId uniform, uint32_t dispatches)
{
    const uint32_t indices[4] = {HEAP_TEXTURE, HEAP_SAMPLER, HEAP_BUFFER, 0};
    const mrhiBinding table = {.slot = 0, .resource = uniform, .size = MRHI_WHOLE_SIZE};
    bool recorded =
        mrhiPass_Begin(device, pass) == mrhi_success &&
        mrhiPass_SetComputePipeline(device, pass, rig->pipeline) == mrhi_success &&
        mrhiPass_SetBindings(device, pass, 0, &table, 1) == mrhi_success &&
        mrhiPass_SetRootBlock(device, pass, 0, indices, sizeof(indices)) == mrhi_success;
    for (uint32_t i = 0; i < dispatches; ++i)
    {
        recorded = mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success && recorded;
    }
    CHECK(recorded && mrhiPass_End(device, pass) == mrhi_success, "dispatched through a heap");
}

// Three frames, each submitted while the one before runs, that hand the
// sealed texture on: the first writes it after a long pass, from a buffer
// that pass wrote, and seals it; the second samples it through a heap,
// undeclared, in a short pass and then in a long one; the third unseals and
// overwrites it. The second samples what the first wrote, at once and up to
// its last dispatch.
static void CheckHeapFrames(mrhiDevice* device, const HeapRig* rig)
{
    static const uint8_t kFirst[8] = {40, 50, 60, 255, 70, 80, 90, 255};
    static const uint8_t kLater[8] = {1, 2, 3, 255, 4, 5, 6, 255};
    mrhiRequestId tokens[3];
    mrhiRequestId written[2] = {{0}, {0}};
    for (int f = 0; f < 3; ++f)
    {
        const mrhiFrameDef frame = mrhiDefaultFrameDef();
        mrhiResourceId t = {0};
        mrhiResourceId u = {0};
        mrhiResourceId b[2] = {{0}, {0}};
        CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                  mrhiImportTexture(device, rig->texture, &t) == mrhi_success &&
                  mrhiImportBuffer(device, rig->uniform, &u) == mrhi_success &&
                  mrhiImportBuffer(device, rig->buffers[0], &b[0]) == mrhi_success &&
                  mrhiImportBuffer(device, rig->buffers[1], &b[1]) == mrhi_success,
              "a frame of the heaps");
        const mrhiAccess fill = Whole(b[0], mrhi_accessCopyDestination);
        const mrhiAccess move[2] = {Whole(b[0], mrhi_accessCopySource),
                                    Whole(t, mrhi_accessCopyDestination)};
        const mrhiAccess read = Whole(b[1], mrhi_accessCopySource);
        mrhiPassId passes[3] = {{0}, {0}, {0}};
        mrhiPassId early[2] = {{0}, {0}};
        if (f != 1)
        {
            passes[0] = CopyPass(device, &fill, 1);
            passes[1] = f == 0 ? HeapPass(device, rig, 0, b[0], u) : passes[1];
            CHECK(mrhiResource_Unseal(device, t) == mrhi_success, "unsealed");
            passes[2] = CopyPass(device, move, 2);
            CHECK(mrhiResource_Seal(device, t) == mrhi_success, "sealed again");
        }
        else
        {
            early[0] = HeapPass(device, rig, 1, b[1], u);
            early[1] = CopyPass(device, &read, 1);
            passes[1] = HeapPass(device, rig, 1, b[1], u);
            passes[2] = CopyPass(device, &read, 1);
        }
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        // The texels lie past the words the shader writes.
        const mrhiBufferCopy from = {
            .resource = b[0],
            .offset = 128,
        };
        const mrhiExtent3d row = {2, 1, 1};
        if (passes[0].index1 != 0)
        {
            CHECK(mrhiPass_Begin(device, passes[0]) == mrhi_success &&
                      mrhiPass_WriteBuffer(device, passes[0], b[0], 128, f == 0 ? kFirst : kLater,
                                           sizeof(kFirst)) == mrhi_success &&
                      mrhiPass_End(device, passes[0]) == mrhi_success,
                  "the texels uploaded");
        }
        if (f == 1)
        {
            DispatchHeap(device, rig, early[0], u, 1);
            CHECK(mrhiPass_Begin(device, early[1]) == mrhi_success &&
                      mrhiPass_ReadBuffer(device, early[1], b[1], 0, 4, &written[0]) ==
                          mrhi_success &&
                      mrhiPass_End(device, early[1]) == mrhi_success,
                  "read at once");
        }
        if (passes[1].index1 != 0)
        {
            DispatchHeap(device, rig, passes[1], u, BUSY_DISPATCHES);
        }
        bool recorded = mrhiPass_Begin(device, passes[2]) == mrhi_success;
        for (uint32_t y = 0; f != 1 && y < 2; ++y)
        {
            const mrhiTextureCopy to = {.resource = t, .y = y};
            recorded =
                mrhiPass_CopyBufferToTexture(device, passes[2], &from, &to, &row) == mrhi_success &&
                recorded;
        }
        recorded = recorded && (f != 1 || mrhiPass_ReadBuffer(device, passes[2], b[1], 0, 4,
                                                              &written[1]) == mrhi_success);
        CHECK(recorded && mrhiPass_End(device, passes[2]) == mrhi_success, "copied");
        tokens[f] = Submit(device);
        // Room for the next frame, with the one just submitted still running.
        CHECK(f == 0 || WaitFor(device, tokens[f - 1]) == mrhi_success, "the one before finished");
    }
    SettleTwo(device, &tokens[1]);
    // The second heap's sampler clamps, to the row's last texel.
    CHECK(Taken(device, written[0], kFirst + 4, 4), "what the frame before sealed, through a heap");
    CHECK(Taken(device, written[1], kFirst + 4, 4), "and until the frame after unsealed it");
}

// Texels uploaded to a texture sealed in the same frame, then sampled
// past its right edge by a compute pipeline in each of two passes, each
// through its own heap, which holds a repeating or a clamping sampler
// at the index read, and each writing the texel to a buffer from its
// heap, then a word from a uniform buffer bound in a table, then a texel
// minified, the nearest or a linear blend as its sampler filters: the
// sealed texture undeclared, the buffers declared. Two heaps tell a
// driver's regions apart. Needs heterogeneous heaps, which
// MAUL_RHI_REQUIRE_BINDLESS requires of every native adapter.
static void CheckHeaps(mrhiInstance* instance, mrhiAdapterId adapter, bool native)
{
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "features");
    if (!features.bindlessHeterogeneous)
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_BINDLESS");
        CHECK(!native || required == nullptr || required[0] == '\0', "bindless heaps, required");
        return;
    }
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.bindlessSampling = true;
    def.features.bindlessHeterogeneous = true;
    def.limits.heapSize = 16;
    def.limits.samplerHeapSize = 4;
    LABEL(def, "heaps");
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "a device");
    mrhiInstanceNotification record;
    CHECK(NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success,
          "ready");
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_bindlessContainer;
    shaderDef.byteCount = sizeof(s_bindlessContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the bindless shader");
    mrhiComputePipelineDef computeDef = mrhiDefaultComputePipelineDef();
    computeDef.shader = shader;
    computeDef.entry = "cs";
    computeDef.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    CHECK(mrhiCreateComputePipeline(device, &computeDef, &pipeline, &request) == mrhi_success,
          "a pipeline reading the heap");
    AwaitPipelines(device, 1, 0);
    mrhiTextureId texture = MakeImage(device, 2, mrhi_textureSampled | mrhi_textureCopyDestination);
    mrhiTextureId storage = MakeImage(device, 2, mrhi_textureStorage);
    mrhiBufferId buffers[2] = {MakeBuffer(device, 256), MakeBuffer(device, 256)};
    mrhiBufferDef uniformDef = mrhiDefaultBufferDef();
    uniformDef.size = 16;
    uniformDef.usage = mrhi_bufferUniform | mrhi_bufferCopyDestination;
    mrhiBufferId uniform = {0};
    CHECK(mrhiCreateBuffer(device, &uniformDef, &uniform) == mrhi_success, "a uniform buffer");
    // The repeating heap first, so the clamping one is not the first
    // region.
    mrhiHeapId heaps[2] = {MakeHeap(device, texture, storage, buffers[0], false),
                           MakeHeap(device, texture, storage, buffers[1], true)};
    // Each row the texel a repeating sampler reads, then the one the
    // clamping sampler reads.
    static const uint8_t pixels[16] = {10, 20, 30, 255, 255, 51, 153, 255,
                                       10, 20, 30, 255, 255, 51, 153, 255};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &t) == mrhi_success,
          "an upload frame");
    mrhiAccess upload = Whole(t, mrhi_accessCopyDestination);
    mrhiPassId copy = CopyPass(device, &upload, 1);
    const mrhiTextureCopy texels = {.resource = t};
    const mrhiTexelLayout layout = {.bytesPerRow = 8, .rowsPerImage = 2};
    const mrhiExtent3d extent = {2, 2, 1};
    CHECK(mrhiResource_Seal(device, t) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_WriteTexture(device, copy, &texels, pixels, sizeof(pixels), &layout,
                                    &extent) == mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success,
          "uploaded and sealed");
    Finish(device, 0);
    mrhiResourceId b[2] = {{0}, {0}};
    mrhiResourceId u = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, buffers[0], &b[0]) == mrhi_success &&
              mrhiImportBuffer(device, buffers[1], &b[1]) == mrhi_success &&
              mrhiImportBuffer(device, uniform, &u) == mrhi_success,
          "a frame reading the heaps");
    mrhiAccess fill = Whole(u, mrhi_accessCopyDestination);
    mrhiPassId fillPass = CopyPass(device, &fill, 1);
    mrhiPassId dispatches[2] = {{0}, {0}};
    for (int i = 0; i < 2; ++i)
    {
        mrhiPassDef passDef = mrhiDefaultPassDef();
        mrhiAccess accesses[2] = {Whole(b[i], mrhi_accessStorageWrite),
                                  Whole(u, mrhi_accessUniform)};
        passDef.accesses = accesses;
        passDef.accessCount = 2;
        passDef.heap = heaps[i];
        LABEL(passDef, "bindless");
        CHECK(mrhiAddPass(device, &passDef, &dispatches[i]) == mrhi_success,
              "a pass naming a heap");
    }
    mrhiAccess reads[2] = {Whole(b[0], mrhi_accessCopySource), Whole(b[1], mrhi_accessCopySource)};
    mrhiPassId readPass = CopyPass(device, reads, 2);
    static const uint32_t kWord[4] = {0x5A1234A5u, 0, 0, 0};
    const uint32_t indices[4] = {HEAP_TEXTURE, HEAP_SAMPLER, HEAP_BUFFER, 0};
    const mrhiBinding table = {.slot = 0, .resource = u, .size = MRHI_WHOLE_SIZE};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, fillPass) == mrhi_success &&
              mrhiPass_WriteBuffer(device, fillPass, u, 0, kWord, sizeof(kWord)) == mrhi_success &&
              mrhiPass_End(device, fillPass) == mrhi_success,
          "the uniform buffer filled");
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiPass_Begin(device, dispatches[i]) == mrhi_success &&
                  mrhiPass_SetComputePipeline(device, dispatches[i], pipeline) == mrhi_success &&
                  mrhiPass_SetBindings(device, dispatches[i], 0, &table, 1) == mrhi_success &&
                  mrhiPass_SetRootBlock(device, dispatches[i], 0, indices, sizeof(indices)) ==
                      mrhi_success &&
                  mrhiPass_Dispatch(device, dispatches[i], 1, 1, 1) == mrhi_success &&
                  mrhiPass_End(device, dispatches[i]) == mrhi_success,
              "dispatched through a heap");
    }
    mrhiRequestId written[2] = {{0}, {0}};
    CHECK(mrhiPass_Begin(device, readPass) == mrhi_success &&
              mrhiPass_ReadBuffer(device, readPass, b[0], 0, 12, &written[0]) == mrhi_success &&
              mrhiPass_ReadBuffer(device, readPass, b[1], 0, 12, &written[1]) == mrhi_success &&
              mrhiPass_End(device, readPass) == mrhi_success,
          "read");
    Finish(device, 2);
    // Minified, the nearest texel, and three quarters of the first with
    // a quarter of the second.
    static const uint8_t kMinified[2][4] = {{10, 20, 30, 255}, {71, 28, 61, 255}};
    uint8_t taken[2][12];
    for (int i = 0; i < 2; ++i)
    {
        size_t size = 0;
        CHECK(mrhiRequest_TakeReadback(device, written[i], taken[i], sizeof(taken[i]), &size) ==
                      mrhi_success &&
                  size == sizeof(taken[i]),
              "the words");
    }
    CHECK(!s_runs || (memcmp(taken[0], pixels, 4) == 0 && memcmp(taken[0] + 4, kWord, 4) == 0),
          "the repeated texel, through a heap");
    CHECK(!s_runs || (memcmp(taken[1], pixels + 4, 4) == 0 && memcmp(taken[1] + 4, kWord, 4) == 0),
          "the clamped texel, through the other");
    CHECK(!s_runs || (IsNear(taken[0] + 8, kMinified[0]) && IsNear(taken[1] + 8, kMinified[1])),
          "minified, the nearest texel, then a linear blend");
    CheckHeapFrames(device, &(HeapRig){.pipeline = pipeline,
                                       .heaps = {heaps[0], heaps[1]},
                                       .buffers = {buffers[0], buffers[1]},
                                       .uniform = uniform,
                                       .texture = texture});
    CHECK(mrhiDestroyHeap(device, heaps[0]) == mrhi_success &&
              mrhiDestroyHeap(device, heaps[1]) == mrhi_success,
          "the heaps destroyed");
    mrhiDestroyDevice(device);
}

// The placed pipelines: vertices of four floats each, depth and stencil
// written, with blend factors that would blank the target but blending
// off, and a constant depth bias that brings what is drawn at the far
// plane in front of it (to 0.75 in a float format, 0.875 in a 24-bit
// one), then tested, without a bias.
static void MakePlaced(Scene* scene, mrhiShaderId shader)
{
    static const mrhiVertexBufferLayout buffer = {.stride = 16};
    static const mrhiVertexAttribute position = {.format = mrhi_vertexFloat32x4};
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexEntry = "vp";
    def.fragmentEntry = "fr";
    def.vertexBuffers = &buffer;
    def.vertexBufferCount = 1;
    def.vertexAttributes = &position;
    def.vertexAttributeCount = 1;
    def.depthStencilFormat = mrhi_formatDepthStencil;
    def.depthWrite = true;
    def.depthCompare = mrhi_compareLess;
    def.stencilFront =
        (mrhiStencilFace){.compare = mrhi_compareAlways, .passOp = mrhi_stencilReplace};
    def.stencilBack = def.stencilFront;
    def.colorTargets[0].color = (mrhiBlendComponent){
        .srcFactor = mrhi_blendZero,
        .dstFactor = mrhi_blendZero,
        .operation = mrhi_blendAdd,
    };
    def.depthBias = -(1 << 21);
    LABEL(def, "placed");
    mrhiRequestId request = {0};
    CHECK(MakeGraphics(scene->device, &def, &scene->placed, &request) == mrhi_success,
          "a pipeline writing depth and stencil");
    def.depthWrite = false;
    def.depthBias = 0;
    // A failed stencil test clears the stencil, which CheckRenderState
    // reads back.
    def.stencilFront = (mrhiStencilFace){.compare = mrhi_compareEqual, .failOp = mrhi_stencilZero};
    def.stencilBack = def.stencilFront;
    def.colorTargets[0].blend = true;
    def.colorTargets[0].color = (mrhiBlendComponent){
        .srcFactor = mrhi_blendConstant,
        .dstFactor = mrhi_blendZero,
        .operation = mrhi_blendAdd,
    };
    LABEL(def, "tested");
    CHECK(MakeGraphics(scene->device, &def, &scene->tested, &request) == mrhi_success,
          "a pipeline testing depth and stencil");
}

static void MakeScene(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_conformanceContainer;
    shaderDef.byteCount = sizeof(s_conformanceContainer);
    LABEL(shaderDef, "conformance");
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiRequestId request = {0};
    mrhiGraphicsPipelineDef draw = GraphicsDef(shader);
    LABEL(draw, "triangle");
    CHECK(MakeGraphics(device, &draw, &scene->draw, &request) == mrhi_success, "a pipeline");
    draw.cullMode = mrhi_cullBack;
    draw.frontFace = mrhi_frontClockwise;
    CHECK(MakeGraphics(device, &draw, &scene->culled, &request) == mrhi_success,
          "a culling pipeline");
    mrhiGraphicsPipelineDef padded = GraphicsDef(shader);
    padded.colorTargetCount = 2;
    LABEL(padded, "padded");
    CHECK(MakeGraphics(device, &padded, &scene->padded, &request) == mrhi_success,
          "a pipeline with a target of no format");
    mrhiComputePipelineDef compute = mrhiDefaultComputePipelineDef();
    compute.shader = shader;
    compute.entry = "cs";
    compute.entryLength = 2;
    LABEL(compute, "scale");
    // A fraction for the unsigned scale, which every driver truncates to 3.
    const mrhiConstantValue scale = {.id = 0, .value = 3.75};
    compute.constants = &scale;
    compute.constantCount = 1;
    CHECK(MakeCompute(device, &compute, &scene->compute, &request) == mrhi_success,
          "a compute pipeline");
    compute.entry = "ca";
    compute.constantCount = 0;
    CHECK(MakeCompute(device, &compute, &scene->adding, &request) == mrhi_success,
          "an adding pipeline");
    MakePlaced(scene, shader);
    AwaitPipelines(device, 7, 0);
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "the shader destroyed");
    mrhiBufferDef uniform = mrhiDefaultBufferDef();
    uniform.size = 16;
    uniform.usage = mrhi_bufferUniform | mrhi_bufferCopyDestination;
    LABEL(uniform, "scene color");
    CHECK(mrhiCreateBuffer(device, &uniform, &scene->uniform) == mrhi_success, "a uniform");
    scene->white = MakeImage(device, 1, mrhi_textureSampled | mrhi_textureCopyDestination);
    scene->target = MakeImage(device, 8, mrhi_textureRenderTarget | mrhi_textureCopySource);
    mrhiSamplerDef sampler = mrhiDefaultSamplerDef();
    sampler.magFilter = mrhi_filterLinear;
    LABEL(sampler, "linear");
    CHECK(mrhiCreateSampler(device, &sampler, &scene->sampler) == mrhi_success, "a sampler");
    scene->data = MakeBuffer(device, 32);
}

// Begins a frame with the scene's objects imported.
static void BeginScene(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, scene->uniform, &scene->u) == mrhi_success &&
              mrhiImportTexture(device, scene->white, &scene->w) == mrhi_success &&
              mrhiImportTexture(device, scene->target, &scene->t) == mrhi_success &&
              mrhiImportBuffer(device, scene->data, &scene->d) == mrhi_success,
          "a frame of the scene");
}

// A pass drawing the target, cleared to black, with the scene's
// accesses: table 0 holds the uniform and the storage buffer.
static mrhiPassDef DrawDef(const Scene* scene, const mrhiAccess* accesses)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    def.colorTargetCount = 1;
    def.accesses = accesses;
    def.accessCount = 3;
    return def;
}

static mrhiPassId DrawPass(const Scene* scene, const mrhiAccess* accesses)
{
    mrhiPassDef def = DrawDef(scene, accesses);
    LABEL(def, "draw");
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(scene->device, &def, &pass) == mrhi_success, "a drawing pass");
    return pass;
}

// Binds both of the container's tables, which every pass using one of
// its pipelines sets.
static void BindScene(const Scene* scene, mrhiPassId pass)
{
    const mrhiBinding table0[2] = {
        {.slot = 0, .resource = scene->u, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = scene->d, .size = MRHI_WHOLE_SIZE},
    };
    CHECK(mrhiPass_SetBindings(scene->device, pass, 0, table0, 2) == mrhi_success, "table 0");
    const mrhiBinding table1[2] = {
        {.slot = 0,
         .resource = scene->w,
         .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING}},
        {.slot = 1, .sampler = scene->sampler},
    };
    CHECK(mrhiPass_SetBindings(scene->device, pass, 1, table1, 2) == mrhi_success, "table 1");
}

// Reads the target back: its pixels, 4 bytes each, rows of 8.
static mrhiRequestId ReadTarget(const Scene* scene, mrhiPassId pass)
{
    const mrhiTextureCopy source = {.resource = scene->t};
    const mrhiExtent3d extent = {8, 8, 1};
    mrhiRequestId request = {0};
    CHECK(mrhiPass_ReadTexture(scene->device, pass, &source, &extent, &request) == mrhi_success,
          "a target read");
    return request;
}

// Whether a pixel is a color, within one step.
static bool IsNear(const uint8_t* pixel, const uint8_t* expected)
{
    for (int i = 0; i < 4; ++i)
    {
        int difference = pixel[i] - expected[i];
        if (difference < -1 || difference > 1)
        {
            return false;
        }
    }
    return true;
}

static bool IsColor(const uint8_t* pixel)
{
    static const uint8_t kExpected[4] = {255, 51, 153, 255};
    return IsNear(pixel, kExpected);
}

static bool IsBlack(const uint8_t* pixel)
{
    return pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255;
}

// How a frame of CheckDrawFrame draws.
typedef enum DrawMode
{
    DRAW_DIRECT,
    DRAW_INDIRECT,
    // Two counted multi-draws over two records, the second record
    // covering the whole target: one with a count of 7 clamped to a
    // maxCount of 1, one with a count of 1 under a maxCount of 2, so that
    // only the first record draws.
    DRAW_COUNTED,
    // The same from indices 2, 3 and 4, a record of indexed arguments;
    // the counted second record takes a base vertex of -2, so that it too
    // would cover the whole target.
    DRAW_INDEXED_INDIRECT,
    DRAW_INDEXED_COUNTED,
    // A multi-draw without a count of maxCount 2 over three records: the
    // first draws no instances, the second the half, the third, past the
    // most, the whole target; so the half is drawn only if the second
    // record is, and the rest only if the third is too. Feature or not.
    DRAW_MULTI,
    DRAW_INDEXED_MULTI,
} DrawMode;

// One frame uploads the scene, draws the upper left half of the target
// (vertices 2 to 4, the triangle y > x with +Y up), directly, from
// indirect arguments, or by multi-draws with a count or without, of
// vertices or of indices, scales the storage buffer in a compute pass and reads both
// back. The vertex entry reads its vertex index, which includes the
// first vertex or the base vertex either way.
static void CheckDrawFrame(Scene* scene, DrawMode mode)
{
    mrhiDevice* device = scene->device;
    bool indirect = mode != DRAW_DIRECT;
    bool indexed =
        mode == DRAW_INDEXED_INDIRECT || mode == DRAW_INDEXED_COUNTED || mode == DRAW_INDEXED_MULTI;
    BeginScene(scene);
    mrhiBufferDef argumentsDef = mrhiDefaultBufferDef();
    const size_t argumentBytes = mode == DRAW_COUNTED            ? 40
                                 : mode == DRAW_INDEXED_INDIRECT ? 20
                                 : mode == DRAW_INDEXED_COUNTED  ? 48
                                 : mode == DRAW_MULTI            ? 48
                                 : mode == DRAW_INDEXED_MULTI    ? 60
                                                                 : 16;
    argumentsDef.size = argumentBytes;
    mrhiResourceId a = {0};
    CHECK(!indirect || mrhiDeclareBuffer(device, &argumentsDef, &a) == mrhi_success,
          "an arguments buffer");
    mrhiBufferDef indicesDef = mrhiDefaultBufferDef();
    indicesDef.size = 8;
    mrhiResourceId x = {0};
    CHECK(!indexed || mrhiDeclareBuffer(device, &indicesDef, &x) == mrhi_success,
          "an index buffer");
    mrhiAccess uploads[5] = {
        Whole(scene->u, mrhi_accessCopyDestination), Whole(scene->w, mrhi_accessCopyDestination),
        Whole(scene->d, mrhi_accessCopyDestination), Whole(a, mrhi_accessCopyDestination),
        Whole(x, mrhi_accessCopyDestination)};
    uint32_t extra = (indirect ? 1u : 0u) + (indexed ? 1u : 0u);
    mrhiPassId upload = CopyPass(device, uploads, 3 + extra);
    mrhiAccess draws[5] = {Whole(scene->u, mrhi_accessUniform),
                           Whole(scene->d, mrhi_accessStorageReadWrite),
                           Whole(scene->w, mrhi_accessSampled), Whole(a, mrhi_accessIndirect),
                           Whole(x, mrhi_accessIndex)};
    mrhiPassDef drawDef = DrawDef(scene, draws);
    drawDef.accessCount = 3 + extra;
    LABEL(drawDef, "draw");
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_success, "a drawing pass");
    mrhiPassId compute = CopyPass(device, draws, 3);
    mrhiAccess reads[2] = {Whole(scene->t, mrhi_accessCopySource),
                           Whole(scene->d, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint8_t white[4] = {255, 255, 255, 255};
    uint32_t values[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    // Three vertices from vertex 2, one instance from instance 0; then
    // the whole target, and the two counts. Indexed, three indices from
    // index 0 at base vertex 0, then at base vertex -2.
    const uint32_t vertexArguments[10] = {3, 1, 2, 0, 3, 1, 0, 0, 7, 1};
    const uint32_t indexArguments[12] = {3, 1, 0, 0, 0, 3, 1, 0, (uint32_t)-2, 0, 7, 1};
    // Without a count: no instances, then the half, then the whole target.
    const uint32_t vertexRecords[12] = {3, 0, 2, 0, 3, 1, 2, 0, 3, 1, 0, 0};
    const uint32_t indexRecords[15] = {3, 0, 0, 0, 0, 3, 1, 0, 0, 0, 3, 1, 0, (uint32_t)-2, 0};
    bool multi = mode == DRAW_MULTI || mode == DRAW_INDEXED_MULTI;
    const uint32_t* arguments = multi     ? (indexed ? indexRecords : vertexRecords)
                                : indexed ? indexArguments
                                          : vertexArguments;
    const uint16_t indices[4] = {2, 3, 4, 0};
    const mrhiTextureCopy texel = {.resource = scene->w};
    const mrhiTexelLayout layout = {.bytesPerRow = 4, .rowsPerImage = 1};
    const mrhiExtent3d one = {1, 1, 1};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, scene->u, 0, kColor, sizeof(kColor)) ==
                  mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &texel, white, 4, &layout, &one) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, scene->d, 0, values, sizeof(values)) ==
                  mrhi_success &&
              (!indirect || mrhiPass_WriteBuffer(device, upload, a, 0, arguments, argumentBytes) ==
                                mrhi_success) &&
              (!indexed || mrhiPass_WriteBuffer(device, upload, x, 0, indices, sizeof(indices)) ==
                               mrhi_success) &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
    const float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, scene->draw) == mrhi_success &&
              mrhiPass_SetRootBlock(device, draw, 0, tint, sizeof(tint)) == mrhi_success,
          "a pipeline set");
    BindScene(scene, draw);
    mrhiFeatures features = {0};
    CHECK(mrhiDevice_GetFeatures(device, &features) == mrhi_success, "the device's features");
    CHECK(mode != DRAW_INDIRECT || features.multiDrawIndirectCount ||
              mrhiPass_DrawIndirectCount(device, draw, a, 0, a, 0, 1) == mrhi_errorUnsupported,
          "no counted multi-draw without its feature");
    CHECK(mrhiPass_PushDebugGroup(device, draw, "half", 4) == mrhi_success &&
              mrhiPass_InsertDebugMarker(device, draw, "upper left", 10) == mrhi_success,
          "a debug group");
    bool drawn = false;
    switch (mode)
    {
    case DRAW_DIRECT:
        drawn = mrhiPass_Draw(device, draw, 3, 1, 2, 0) == mrhi_success;
        break;
    case DRAW_INDIRECT:
        drawn = mrhiPass_DrawIndirect(device, draw, a, 0) == mrhi_success;
        break;
    case DRAW_COUNTED:
        drawn = mrhiPass_DrawIndirectCount(device, draw, a, 0, a, 32, 1) == mrhi_success &&
                mrhiPass_DrawIndirectCount(device, draw, a, 0, a, 36, 2) == mrhi_success;
        break;
    case DRAW_INDEXED_INDIRECT:
        drawn = mrhiPass_SetIndexBuffer(device, draw, x, mrhi_indexUint16, 0, MRHI_WHOLE_SIZE) ==
                    mrhi_success &&
                mrhiPass_DrawIndexedIndirect(device, draw, a, 0) == mrhi_success;
        break;
    case DRAW_INDEXED_COUNTED:
        drawn = mrhiPass_SetIndexBuffer(device, draw, x, mrhi_indexUint16, 0, MRHI_WHOLE_SIZE) ==
                    mrhi_success &&
                mrhiPass_DrawIndexedIndirectCount(device, draw, a, 0, a, 40, 1) == mrhi_success &&
                mrhiPass_DrawIndexedIndirectCount(device, draw, a, 0, a, 44, 2) == mrhi_success;
        break;
    case DRAW_MULTI:
        drawn = mrhiPass_DrawIndirectCount(device, draw, a, 0, (mrhiResourceId){0}, 0, 2) ==
                mrhi_success;
        break;
    case DRAW_INDEXED_MULTI:
        drawn = mrhiPass_SetIndexBuffer(device, draw, x, mrhi_indexUint16, 0, MRHI_WHOLE_SIZE) ==
                    mrhi_success &&
                mrhiPass_DrawIndexedIndirectCount(device, draw, a, 0, (mrhiResourceId){0}, 0, 2) ==
                    mrhi_success;
        break;
    }
    CHECK(drawn && mrhiPass_PopDebugGroup(device, draw) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success,
          "drawn");
    CHECK(mrhiPass_Begin(device, compute) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, compute, scene->compute) == mrhi_success,
          "a compute pipeline set");
    BindScene(scene, compute);
    CHECK(mrhiPass_PushDebugGroup(device, compute, "scale", 5) == mrhi_success &&
              mrhiPass_Dispatch(device, compute, 1, 1, 1) == mrhi_success &&
              mrhiPass_PopDebugGroup(device, compute) == mrhi_success &&
              mrhiPass_End(device, compute) == mrhi_success,
          "dispatched");
    mrhiRequestId pixels = {0};
    mrhiRequestId scaled = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success, "reading");
    pixels = ReadTarget(scene, read);
    CHECK(mrhiPass_ReadBuffer(device, read, scene->d, 0, sizeof(values), &scaled) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 2);
    uint8_t image[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &size) == mrhi_success &&
              size == sizeof(image),
          "the pixels");
    // Pixel (1, 0) lies above y = x with +Y up, and (6, 7) below it.
    CHECK(!s_runs || (IsColor(&image[4]) && IsBlack(&image[(7 * 8 + 6) * 4])),
          "the triangle drawn with +Y up");
    for (int i = 0; i < 8; ++i)
    {
        values[i] *= 3;
    }
    CHECK(Taken(device, scaled, (const uint8_t*)values, sizeof(values)), "scaled by 3");
}

// The frame memory one declared 4 by 64 texture of 4 slices or layers
// and 4 mips takes, copied to in a pass never culled.
static uint64_t SlicedBytes(mrhiDevice* device, mrhiTextureKind kind)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.kind = kind;
    def.format = mrhi_formatRgba8Unorm;
    def.width = 4;
    def.height = 64;
    def.depthOrLayers = 4;
    def.mipLevels = 4;
    mrhiResourceId texture = {0};
    CHECK(mrhiDeclareTexture(device, &def, &texture) == mrhi_success, "a texture");
    mrhiAccess write = {.resource = texture,
                        .kind = mrhi_accessCopyDestination,
                        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING}};
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.passClass = mrhi_passTransfer;
    pass.accesses = &write;
    pass.accessCount = 1;
    pass.neverCull = true;
    mrhiPassId id = {0};
    mrhiFrameUsage usage = {0};
    CHECK(mrhiAddPass(device, &pass, &id) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiDevice_GetFrameUsage(device, &usage) == mrhi_success &&
              mrhiDevice_DropFrame(device) == mrhi_success,
          "measured");
    return usage.frameMemoryBytes;
}

// A volume's mips halve its depth too, an array's keep their layers,
// and an edge that halves below one texel stays one: at 4 mips the
// volume holds 1,176 texels (1,024, 128, 16 and 8) and the array 1,376
// (1,024, 256, 64 and 32), 4 bytes each, which every driver's memory
// holds at least. WebGPU's
// measure is the texels themselves, so there they are exact; native
// drivers pad as their GPUs lay textures out (Metal pads volumes).
static void CheckSlicedMemory(mrhiDevice* device, bool webGpu)
{
    uint64_t volume = SlicedBytes(device, mrhi_texture3d);
    uint64_t array = SlicedBytes(device, mrhi_texture2dArray);
    // The test driver doubles any mipped texture's texels.
    CHECK(!s_runs || (volume >= 4704 && array >= 5504), "a texture's texels at least");
    CHECK(!webGpu || (volume == 4704 && array == 5504),
          "a volume's and an array's texels exactly, on WebGPU");
}

// The binding kinds the scene leaves out (the storage container): four
// values read from a read-only storage buffer, each doubled plus one
// into a storage buffer and stored as red into a row of a write-only
// rgba8 storage texture. With readBack the values are also copied back
// from the read-only buffer, read in a second state after the first.
static void CheckStorageBindings(mrhiDevice* device, bool readBack)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_storageContainer;
    shaderDef.byteCount = sizeof(s_storageContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the storage shader");
    mrhiComputePipelineDef pipelineDef = mrhiDefaultComputePipelineDef();
    pipelineDef.shader = shader;
    pipelineDef.entry = "cs";
    pipelineDef.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &pipelineDef, &pipeline, &request) == mrhi_success,
          "its pipeline");
    AwaitPipelines(device, 1, 0);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 4;
    textureDef.height = 1;
    mrhiResourceId inputs = {0};
    mrhiResourceId outputs = {0};
    mrhiResourceId image = {0};
    CHECK(mrhiDeclareBuffer(device, &bufferDef, &inputs) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &outputs) == mrhi_success &&
              mrhiDeclareTexture(device, &textureDef, &image) == mrhi_success,
          "the buffers and the texture");
    mrhiAccess upload = Whole(inputs, mrhi_accessCopyDestination);
    mrhiPassId copy = CopyPass(device, &upload, 1);
    mrhiAccess uses[3] = {Whole(inputs, mrhi_accessStorageRead),
                          Whole(outputs, mrhi_accessStorageWrite),
                          Whole(image, mrhi_accessStorageWrite)};
    mrhiPassId dispatch = CopyPass(device, uses, 3);
    mrhiAccess reads[3] = {Whole(outputs, mrhi_accessCopySource),
                           Whole(image, mrhi_accessCopySource),
                           Whole(inputs, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, readBack ? 3 : 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t values[4] = {0, 51, 102, 255};
    const mrhiBinding bindings[3] = {
        {.slot = 0, .resource = inputs, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = outputs, .size = MRHI_WHOLE_SIZE},
        {.slot = 2, .resource = image, .range = {.mipCount = 1, .layerCount = 1}},
    };
    mrhiRequestId results[3] = {0};
    CHECK(mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_WriteBuffer(device, copy, inputs, 0, values, sizeof(values)) ==
                  mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success &&
              mrhiPass_Begin(device, dispatch) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 0, bindings, 3) == mrhi_success &&
              mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, dispatch) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, outputs, 0, sizeof(values), &results[0]) ==
                  mrhi_success &&
              mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = image},
                                   &(mrhiExtent3d){4, 1, 1}, &results[1]) == mrhi_success &&
              (!readBack || mrhiPass_ReadBuffer(device, read, inputs, 0, sizeof(values),
                                                &results[2]) == mrhi_success) &&
              mrhiPass_End(device, read) == mrhi_success,
          "uploaded, dispatched and read");
    Finish(device, readBack ? 3 : 2);
    const uint32_t doubled[4] = {1, 103, 205, 511};
    const uint8_t red[16] = {0, 0, 0, 255, 51, 0, 0, 255, 102, 0, 0, 255, 255, 0, 0, 255};
    CHECK(Taken(device, results[0], (const uint8_t*)doubled, sizeof(doubled)),
          "each value read from the read-only buffer, doubled plus one");
    CHECK(Taken(device, results[1], red, sizeof(red)), "each value stored as red in the texture");
    CHECK(!readBack || Taken(device, results[2], (const uint8_t*)values, sizeof(values)),
          "the values copied back after the shader read them");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// A pipeline of a container's compute entry "cs", with its shader.
static mrhiComputePipelineId MakeTables(mrhiDevice* device, const uint8_t* container, size_t bytes,
                                        mrhiShaderId* shaderOut)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = container;
    shaderDef.byteCount = bytes;
    CHECK(mrhiCreateShader(device, &shaderDef, shaderOut) == mrhi_success, "the shader");
    mrhiComputePipelineDef pipelineDef = mrhiDefaultComputePipelineDef();
    pipelineDef.shader = *shaderOut;
    pipelineDef.entry = "cs";
    pipelineDef.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &pipelineDef, &pipeline, &request) == mrhi_success,
          "its pipeline");
    AwaitPipelines(device, 1, 0);
    return pipeline;
}

// The split_tables container's pipeline, which writes the word its first
// table reads, plus one, to its third's.
static mrhiComputePipelineId MakeSplitTables(mrhiDevice* device, mrhiShaderId* shaderOut)
{
    return MakeTables(device, s_split_tablesContainer, sizeof(s_split_tablesContainer), shaderOut);
}

// The dispatches of a frame of CheckSamplerTables, each with a table of
// SAMPLERS samplers: far more in all than the 2,048 samplers Direct3D 12
// lets a list see.
#define SAMPLED  2500u
#define SAMPLERS 4u

static mrhiSamplerId MakeAddressing(mrhiDevice* device, bool clamps, float lodMax)
{
    mrhiSamplerDef def = mrhiDefaultSamplerDef();
    def.addressU = clamps ? mrhi_addressClampToEdge : mrhi_addressRepeat;
    def.lodMax = lodMax;
    mrhiSamplerId sampler = {0};
    CHECK(mrhiCreateSampler(device, &def, &sampler) == mrhi_success, "a sampler");
    return sampler;
}

// The buffer by which a frame resolves two timestamps at its start, and the
// pass that does.
typedef struct Stamps
{
    mrhiResourceId buffer;
    mrhiPassId resolve;
} Stamps;

static Stamps DeclareStamps(mrhiDevice* device)
{
    Stamps stamps = {0};
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 2 * sizeof(uint64_t);
    CHECK(mrhiDeclareBuffer(device, &def, &stamps.buffer) == mrhi_success, "for timestamps");
    const mrhiAccess resolved = Whole(stamps.buffer, mrhi_accessQueryResolve);
    stamps.resolve = CopyPass(device, &resolved, 1);
    return stamps;
}

static void ResolveStamps(mrhiDevice* device, const Stamps* stamps, mrhiQuerySetId times)
{
    CHECK(mrhiPass_Begin(device, stamps->resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, stamps->resolve, times, 0, 2, stamps->buffer, 0) ==
                  mrhi_success &&
              mrhiPass_End(device, stamps->resolve) == mrhi_success,
          "resolved before they are written");
}

// A frame of table dispatches submitted: its token, and the requests of what
// each of its dispatches saw and of the timestamps it resolved.
typedef struct SampledFrame
{
    mrhiRequestId token;
    mrhiRequestId seen;
    mrhiRequestId stamps;
} SampledFrame;

// What a frame of tables does before it: nothing with neither. A busy one has
// the device at work for a while. With a set of two timestamps, its first
// pass resolves both and its second writes them.
typedef struct SampledBefore
{
    bool busy;
    mrhiQuerySetId times;
} SampledBefore;

// The bytes a busy frame clears, again and again.
#define BUSY_BYTES  ((uint64_t)16 << 20)
#define BUSY_CLEARS 16

// The buffer a busy frame clears.
static mrhiResourceId DeclareBusy(mrhiDevice* device)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = BUSY_BYTES;
    mrhiResourceId cleared = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &cleared) == mrhi_success, "to clear");
    return cleared;
}

// Submits a frame of count dispatches of the samplers container, the table
// of each by its picks among the samplers. The status of the submission,
// which closes the frame whatever it is.
static mrhiResult SubmitSampled(mrhiDevice* device, mrhiComputePipelineId pipeline,
                                const mrhiSamplerId* samplers, const uint8_t picks[][SAMPLERS],
                                uint32_t count, const SampledBefore* before, SampledFrame* frameOut)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = count * sizeof(uint32_t);
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 2;
    textureDef.height = 1;
    mrhiResourceId output = {0};
    mrhiResourceId texture = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &output) == mrhi_success &&
              mrhiDeclareTexture(device, &textureDef, &texture) == mrhi_success,
          "a frame of tables");
    const mrhiQuerySetId times = before->times;
    const bool timed = times.index1 != 0;
    Stamps stamps = timed ? DeclareStamps(device) : (Stamps){0};
    const mrhiResourceId cleared = before->busy ? DeclareBusy(device) : (mrhiResourceId){0};
    const mrhiAccess filled[2] = {Whole(texture, mrhi_accessCopyDestination),
                                  Whole(cleared, mrhi_accessCopyDestination)};
    mrhiPassDef fillDef = mrhiDefaultPassDef();
    fillDef.accesses = filled;
    fillDef.accessCount = before->busy ? 2 : 1;
    fillDef.neverCull = true;
    fillDef.timestampQuerySet = times;
    fillDef.timestampBegin = timed ? 0 : MRHI_NO_QUERY;
    fillDef.timestampEnd = timed ? 1 : MRHI_NO_QUERY;
    mrhiPassId fill = {0};
    CHECK(mrhiAddPass(device, &fillDef, &fill) == mrhi_success, "a pass that fills");
    const mrhiAccess uses[2] = {Whole(output, mrhi_accessStorageWrite),
                                Whole(texture, mrhi_accessSampled)};
    mrhiPassId dispatch = CopyPass(device, uses, 2);
    // Both live to the end, so that the output takes memory of its own.
    mrhiAccess copied[3] = {Whole(output, mrhi_accessCopySource)};
    uint32_t copies = 1;
    if (timed)
    {
        copied[copies++] = Whole(stamps.buffer, mrhi_accessCopySource);
    }
    if (before->busy)
    {
        copied[copies++] = Whole(cleared, mrhi_accessCopySource);
    }
    mrhiPassId read = CopyPass(device, copied, copies);
    static const uint8_t texels[8] = {0, 0, 0, 255, 255, 0, 0, 255};
    const mrhiBinding resources[2] = {
        {.slot = 0, .resource = output, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = texture, .range = {.mipCount = 1, .layerCount = 1}},
    };
    bool dispatched = mrhiDevice_CompileFrame(device) == mrhi_success;
    if (timed)
    {
        ResolveStamps(device, &stamps, times);
    }
    dispatched = dispatched && mrhiPass_Begin(device, fill) == mrhi_success;
    for (uint32_t i = 0; before->busy && i < BUSY_CLEARS && dispatched; ++i)
    {
        dispatched =
            mrhiPass_ClearBuffer(device, fill, cleared, 0, MRHI_WHOLE_SIZE) == mrhi_success;
    }
    dispatched = dispatched &&
                 mrhiPass_WriteTexture(device, fill, &(mrhiTextureCopy){.resource = texture},
                                       texels, sizeof(texels), &(mrhiTexelLayout){.bytesPerRow = 8},
                                       &(mrhiExtent3d){2, 1, 1}) == mrhi_success &&
                 mrhiPass_End(device, fill) == mrhi_success &&
                 mrhiPass_Begin(device, dispatch) == mrhi_success &&
                 mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success &&
                 mrhiPass_SetBindings(device, dispatch, 0, resources, 2) == mrhi_success;
    for (uint32_t i = 0; i < count && dispatched; ++i)
    {
        mrhiBinding table[SAMPLERS];
        for (uint32_t s = 0; s < SAMPLERS; ++s)
        {
            table[s] = (mrhiBinding){.slot = s, .sampler = samplers[picks[i][s]]};
        }
        dispatched = mrhiPass_SetBindings(device, dispatch, 1, table, SAMPLERS) == mrhi_success &&
                     mrhiPass_SetRootBlock(device, dispatch, 0, &i, sizeof(i)) == mrhi_success &&
                     mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success;
    }
    CHECK(dispatched && mrhiPass_End(device, dispatch) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, output, 0, bufferDef.size, &frameOut->seen) ==
                  mrhi_success &&
              (!timed || mrhiPass_ReadBuffer(device, read, stamps.buffer, 0, 2 * sizeof(uint64_t),
                                             &frameOut->stamps) == mrhi_success) &&
              mrhiPass_End(device, read) == mrhi_success,
          "a table of samplers for each dispatch");
    return mrhiDevice_SubmitFrame(device, &frameOut->token);
}

// How many dispatches of a finished frame saw other texels than their
// samplers give, a bit for each that clamps.
static uint32_t CountWrong(mrhiDevice* device, const SampledFrame* frame, uint32_t clamping,
                           const uint8_t picks[][SAMPLERS], uint32_t count)
{
    static uint32_t seen[SAMPLED];
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, frame->seen, seen, sizeof(seen), &taken) ==
                  mrhi_success &&
              taken == count * sizeof(uint32_t),
          "what each saw");
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < count && s_runs; ++i)
    {
        uint32_t wanted = 0;
        for (uint32_t s = 0; s < SAMPLERS; ++s)
        {
            wanted |= (clamping >> picks[i][s] & 1) << s;
        }
        wrong += seen[i] != wanted ? 1 : 0;
    }
    return wrong;
}

// Submits such a frame, waits for it and counts what went wrong.
static mrhiResult Sample(mrhiDevice* device, mrhiComputePipelineId pipeline,
                         const mrhiSamplerId* samplers, uint32_t clamping,
                         const uint8_t picks[][SAMPLERS], uint32_t count, uint32_t* wrongOut)
{
    SampledFrame frame = {0};
    const SampledBefore nothing = {0};
    mrhiResult status = SubmitSampled(device, pipeline, samplers, picks, count, &nothing, &frame);
    *wrongOut = 0;
    if (status == mrhi_success)
    {
        Settle(device, frame.token, 1);
        *wrongOut = CountWrong(device, &frame, clamping, picks, count);
    }
    return status;
}

// A frame that goes back and forth between a few tables of samplers far
// more often than Direct3D 12 has places for samplers, each table read
// through its own; with samplers made alike among them; and again after
// some were destroyed and others made, which a driver may keep where those
// were.
static void CheckSamplerTables(mrhiDevice* device)
{
    static uint8_t picks[SAMPLED][SAMPLERS];
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline =
        MakeTables(device, s_samplersContainer, sizeof(s_samplersContainer), &shader);
    // Four that repeat and four that clamp, each four alike: as handles they
    // make a table of its own for each dispatch, as samplers sixteen.
    mrhiSamplerId samplers[8];
    for (uint32_t i = 0; i < 8; ++i)
    {
        samplers[i] = MakeAddressing(device, i % 2 == 1, 32.0f);
    }
    for (uint32_t i = 0; i < SAMPLED; ++i)
    {
        for (uint32_t s = 0; s < SAMPLERS; ++s)
        {
            picks[i][s] = (uint8_t)((i * 7 >> s & 1) + 2 * (i / 16 >> (2 * s) & 3));
        }
    }
    uint32_t wrong = 0;
    CHECK(Sample(device, pipeline, samplers, 0xAA, (const uint8_t (*)[SAMPLERS])picks, SAMPLED,
                 &wrong) == mrhi_success,
          "more tables than there are places, few of them different");
    CHECK(wrong == 0, "each read through its own samplers");
    CHECK(mrhiDestroySampler(device, samplers[0]) == mrhi_success &&
              mrhiDestroySampler(device, samplers[1]) == mrhi_success,
          "one of each destroyed");
    samplers[1] = MakeAddressing(device, true, 32.0f);
    samplers[0] = MakeAddressing(device, false, 32.0f);
    CHECK(Sample(device, pipeline, samplers, 0xAA, (const uint8_t (*)[SAMPLERS])picks, 256,
                 &wrong) == mrhi_success &&
              wrong == 0,
          "and through new ones in their places");
    for (uint32_t i = 0; i < 8; ++i)
    {
        CHECK(mrhiDestroySampler(device, samplers[i]) == mrhi_success, "destroyed");
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// A frame of more different tables of samplers than Direct3D 12 has places
// for: every driver reads each through its own samplers, or refuses the
// frame for its descriptors, says so, and runs the next one.
static void CheckSamplerTablesFull(mrhiDevice* device)
{
    enum
    {
        // Of eight samplers there are 4,096 tables.
        KINDS = 8,
        TABLES = 600,
    };
    static uint8_t picks[TABLES][SAMPLERS];
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline =
        MakeTables(device, s_samplersContainer, sizeof(s_samplersContainer), &shader);
    mrhiSamplerId samplers[KINDS];
    for (uint32_t i = 0; i < KINDS; ++i)
    {
        samplers[i] = MakeAddressing(device, i % 2 == 1, (float)(1 + i));
    }
    for (uint32_t i = 0; i < TABLES; ++i)
    {
        for (uint32_t s = 0; s < SAMPLERS; ++s)
        {
            picks[i][s] = (uint8_t)(i >> (3 * s) & (KINDS - 1));
        }
    }
    mrhiDiagnostic record;
    while (mrhiDevice_TakeDiagnostic(device, &record) == mrhi_success)
    {
    }
    uint32_t wrong = 0;
    mrhiResult status = Sample(device, pipeline, samplers, 0xAA, (const uint8_t (*)[SAMPLERS])picks,
                               TABLES, &wrong);
    if (status != mrhi_success)
    {
        CHECK(status == mrhi_errorCapacity &&
                  mrhiDevice_TakeDiagnostic(device, &record) == mrhi_success &&
                  record.code == mrhi_diagnosticSubmitDescriptors,
              "refused for its descriptors, by name");
    }
    CHECK(wrong == 0, "or each read through its own samplers");
    CHECK(Sample(device, pipeline, samplers, 0xAA, (const uint8_t (*)[SAMPLERS])picks, 256,
                 &wrong) == mrhi_success &&
              wrong == 0,
          "the next frame runs");
    for (uint32_t i = 0; i < KINDS; ++i)
    {
        CHECK(mrhiDestroySampler(device, samplers[i]) == mrhi_success, "destroyed");
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Frames submitted while the one before still runs, each with tables of
// samplers no frame before it had, together more than Direct3D 12 has places
// for: a driver that keeps tables from frame to frame gives none of a
// running frame's places to the next.
static void CheckSamplerTablesTurn(mrhiDevice* device)
{
    enum
    {
        KINDS = 8,
        ROUNDS = 4,
        TABLES = 350,
    };
    static uint8_t picks[2][TABLES][SAMPLERS];
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline =
        MakeTables(device, s_samplersContainer, sizeof(s_samplersContainer), &shader);
    mrhiSamplerId samplers[KINDS];
    for (uint32_t i = 0; i < KINDS; ++i)
    {
        samplers[i] = MakeAddressing(device, i % 2 == 1, (float)(1 + i));
    }
    uint32_t next = 0;
    for (uint32_t round = 0; round < ROUNDS; ++round)
    {
        SampledFrame frames[2] = {0};
        for (uint32_t f = 0; f < 2; ++f)
        {
            for (uint32_t i = 0; i < TABLES; ++i, ++next)
            {
                for (uint32_t s = 0; s < SAMPLERS; ++s)
                {
                    picks[f][i][s] = (uint8_t)(next >> (3 * s) & (KINDS - 1));
                }
            }
            const SampledBefore before = {.busy = f == 0};
            CHECK(SubmitSampled(device, pipeline, samplers, (const uint8_t (*)[SAMPLERS])picks[f],
                                TABLES, &before, &frames[f]) == mrhi_success,
                  "a frame of new tables");
            // A wait that runs out of time, whose end must not pass for that of
            // another.
            mrhiResult waited = mrhiRequest_WaitFrame(device, frames[f].token, 1);
            CHECK(waited == mrhi_success || waited == mrhi_timeout, "waited in vain, or not");
        }
        SettleTwo(device, (const mrhiRequestId[2]){frames[0].token, frames[1].token});
        for (uint32_t f = 0; f < 2; ++f)
        {
            CHECK(CountWrong(device, &frames[f], 0xAA, (const uint8_t (*)[SAMPLERS])picks[f],
                             TABLES) == 0,
                  "each read through its own samplers");
        }
    }
    for (uint32_t i = 0; i < KINDS; ++i)
    {
        CHECK(mrhiDestroySampler(device, samplers[i]) == mrhi_success, "destroyed");
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Whether the timestamps a finished frame resolved before it wrote them read
// zeros, as the contract has it.
static void CheckStampsUnwritten(mrhiDevice* device, const SampledFrame* frame)
{
    uint64_t stamps[2] = {1, 1};
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, frame->stamps, stamps, sizeof(stamps), &taken) ==
                  mrhi_success &&
              taken == sizeof(stamps),
          "the timestamps read");
    CHECK(!s_runs || (stamps[0] == 0 && stamps[1] == 0), "zeros for queries not written yet");
}

// Queries resolved before the frame writes them: zeros, whatever an earlier
// frame wrote, after a frame that wrote them and was then refused, as
// Direct3D 12 refuses one of more tables of samplers than it has places for,
// and in a frame a driver records again, as there one whose tables find
// those of the frames before it in the way.
static void CheckQueriesDropped(mrhiDevice* device)
{
    enum
    {
        KINDS = 8,
        MANY = 600,
        SOME = 350,
        FEW = 16,
    };
    static uint8_t picks[2 * MANY][SAMPLERS];
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline =
        MakeTables(device, s_samplersContainer, sizeof(s_samplersContainer), &shader);
    mrhiQuerySetId times = MakeQuerySet(device, mrhi_queryTimestamp, 2);
    mrhiSamplerId samplers[KINDS];
    for (uint32_t i = 0; i < KINDS; ++i)
    {
        samplers[i] = MakeAddressing(device, i % 2 == 1, (float)(1 + i));
    }
    for (uint32_t i = 0; i < 2 * MANY; ++i)
    {
        for (uint32_t s = 0; s < SAMPLERS; ++s)
        {
            picks[i][s] = (uint8_t)(i >> (3 * s) & (KINDS - 1));
        }
    }
    // The tables of each frame, and the first of them.
    const uint32_t counts[6] = {FEW, FEW, MANY, FEW, SOME, SOME};
    const uint32_t firsts[6] = {0, 0, 0, 0, 0, SOME};
    const SampledBefore before = {.times = times};
    for (int f = 0; f < 6; ++f)
    {
        SampledFrame frame = {0};
        mrhiResult status = SubmitSampled(device, pipeline, samplers,
                                          (const uint8_t (*)[SAMPLERS])picks + firsts[f], counts[f],
                                          &before, &frame);
        CHECK(status == mrhi_success || (counts[f] == MANY && status == mrhi_errorCapacity),
              "a small frame runs");
        if (status == mrhi_success)
        {
            Settle(device, frame.token, 2);
            CheckStampsUnwritten(device, &frame);
            CHECK(CountWrong(device, &frame, 0xAA, (const uint8_t (*)[SAMPLERS])picks + firsts[f],
                             counts[f]) == 0,
                  "each read through its own samplers");
        }
    }
    for (uint32_t i = 0; i < KINDS; ++i)
    {
        CHECK(mrhiDestroySampler(device, samplers[i]) == mrhi_success, "destroyed");
    }
    CHECK(mrhiDestroyQuerySet(device, times) == mrhi_success &&
              mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// The ranges of a buffer that CheckManyTables binds, more in both of its
// buffers together than a driver is likely to keep views of.
#define RANGES 2200u
#define RANGE  256u

// Dispatches from a range of one buffer to a range of another, setting
// both tables.
static bool DispatchRange(mrhiDevice* device, mrhiPassId pass, mrhiResourceId from, uint32_t read,
                          mrhiResourceId to, uint32_t written)
{
    const mrhiBinding input = {.resource = from, .offset = (uint64_t)read * RANGE, .size = 4};
    const mrhiBinding output = {.resource = to, .offset = (uint64_t)written * RANGE, .size = 4};
    return mrhiPass_SetBindings(device, pass, 0, &input, 1) == mrhi_success &&
           mrhiPass_SetBindings(device, pass, 2, &output, 1) == mrhi_success &&
           mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success;
}

// Tables of thousands of ranges in one pass, each reading and writing its
// own; a table set again right after itself and after another; and a buffer
// made, read and destroyed in each of a few frames, which a driver keeping
// views must not take for the one before it, though it may lie where that
// one did.
static void CheckManyTables(mrhiDevice* device)
{
    static uint32_t words[RANGES * RANGE / 4];
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline = MakeSplitTables(device, &shader);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = sizeof(words);
    mrhiResourceId input = {0};
    mrhiResourceId output = {0};
    mrhiResourceId again = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &input) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &output) == mrhi_success,
          "the buffers");
    def.size = UINT64_C(4) * RANGE;
    CHECK(mrhiDeclareBuffer(device, &def, &again) == mrhi_success, "a third");
    const mrhiAccess filled = Whole(input, mrhi_accessCopyDestination);
    mrhiPassId fill = CopyPass(device, &filled, 1);
    const mrhiAccess uses[3] = {Whole(input, mrhi_accessStorageRead),
                                Whole(output, mrhi_accessStorageWrite),
                                Whole(again, mrhi_accessStorageWrite)};
    mrhiPassId dispatch = CopyPass(device, uses, 3);
    const mrhiAccess reads[2] = {Whole(output, mrhi_accessCopySource),
                                 Whole(again, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < RANGES; ++i)
    {
        words[i * (RANGE / 4)] = i * 3 + 7;
    }
    CHECK(mrhiPass_Begin(device, fill) == mrhi_success &&
              mrhiPass_WriteBuffer(device, fill, input, 0, words, sizeof(words)) == mrhi_success &&
              mrhiPass_End(device, fill) == mrhi_success &&
              mrhiPass_Begin(device, dispatch) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success,
          "the input filled");
    bool dispatched = true;
    for (uint32_t i = 0; i < RANGES; ++i)
    {
        // Seven shares no factor with the count, so each range is written once.
        dispatched =
            dispatched && DispatchRange(device, dispatch, input, i, output, i * 7 % RANGES);
    }
    static const uint32_t order[4] = {5, 5, 9, 5};
    for (uint32_t i = 0; i < 4; ++i)
    {
        dispatched = dispatched && DispatchRange(device, dispatch, input, order[i], again, i);
    }
    mrhiRequestId results[2] = {{0}};
    CHECK(dispatched && mrhiPass_End(device, dispatch) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, output, 0, sizeof(words), &results[0]) ==
                  mrhi_success &&
              mrhiPass_ReadBuffer(device, read, again, 0, UINT64_C(4) * RANGE, &results[1]) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "a table of each range");
    Finish(device, 2);
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, results[0], words, sizeof(words), &taken) ==
                  mrhi_success &&
              taken == sizeof(words),
          "the ranges read back");
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < RANGES; ++i)
    {
        wrong += words[i * 7 % RANGES * (RANGE / 4)] != i * 3 + 8 ? 1 : 0;
    }
    CHECK(!s_runs || wrong == 0, "each range read and written by its own table");
    CHECK(mrhiRequest_TakeReadback(device, results[1], words, sizeof(words), &taken) ==
                  mrhi_success &&
              taken == (size_t)4 * RANGE,
          "the others read back");
    for (uint32_t i = 0; i < 4; ++i)
    {
        CHECK(!s_runs || words[i * (RANGE / 4)] == order[i] * 3 + 8, "a table set again");
    }
    for (uint32_t f = 0; f < 8; ++f)
    {
        mrhiBufferId made = MakeBuffer(device, 256);
        CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                  mrhiImportBuffer(device, made, &input) == mrhi_success,
              "a frame with a new buffer");
        def.size = 256;
        CHECK(mrhiDeclareBuffer(device, &def, &output) == mrhi_success, "its output");
        const mrhiAccess write = Whole(input, mrhi_accessCopyDestination);
        fill = CopyPass(device, &write, 1);
        const mrhiAccess both[2] = {Whole(input, mrhi_accessStorageRead),
                                    Whole(output, mrhi_accessStorageWrite)};
        dispatch = CopyPass(device, both, 2);
        const mrhiAccess copied = Whole(output, mrhi_accessCopySource);
        read = CopyPass(device, &copied, 1);
        const uint32_t value = 100 + f;
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
                  mrhiPass_Begin(device, fill) == mrhi_success &&
                  mrhiPass_WriteBuffer(device, fill, input, 0, &value, 4) == mrhi_success &&
                  mrhiPass_End(device, fill) == mrhi_success &&
                  mrhiPass_Begin(device, dispatch) == mrhi_success &&
                  mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success &&
                  DispatchRange(device, dispatch, input, 0, output, 0) &&
                  mrhiPass_End(device, dispatch) == mrhi_success &&
                  mrhiPass_Begin(device, read) == mrhi_success &&
                  mrhiPass_ReadBuffer(device, read, output, 0, 4, &results[0]) == mrhi_success &&
                  mrhiPass_End(device, read) == mrhi_success,
              "read by a table");
        Finish(device, 1);
        uint32_t got = 0;
        CHECK(mrhiRequest_TakeReadback(device, results[0], &got, sizeof(got), &taken) ==
                      mrhi_success &&
                  (!s_runs || got == value + 1),
              "the new buffer's own word");
        CHECK(mrhiDestroyBuffer(device, made) == mrhi_success, "destroyed");
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "the pipeline and shader ended");
}

// Indirect dispatches past workgroupsPerDimension, as WebGPU's
// dispatchWorkgroupsIndirect: the split_tables container's entry, which
// writes its input plus one, dispatched over one count past the limit
// in x, then in z, writes nothing, and over one workgroup then writes.
// The counts are read on the GPU, so the core cannot refuse them, and
// the native APIs leave such a dispatch undefined.
static void CheckDispatchPastLimit(mrhiDevice* device)
{
    mrhiLimits limits;
    CHECK(mrhiDevice_GetLimits(device, &limits) == mrhi_success, "the device's limits");
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline = MakeSplitTables(device, &shader);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiBufferDef argumentsDef = mrhiDefaultBufferDef();
    argumentsDef.size = 36;
    mrhiResourceId input = {0};
    mrhiResourceId skipped = {0};
    mrhiResourceId written = {0};
    mrhiResourceId arguments = {0};
    CHECK(mrhiDeclareBuffer(device, &bufferDef, &input) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &skipped) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &written) == mrhi_success &&
              mrhiDeclareBuffer(device, &argumentsDef, &arguments) == mrhi_success,
          "the buffers");
    // A declared buffer holds nothing defined until written, so the one
    // the skipped dispatches would write starts cleared.
    const mrhiAccess uploads[3] = {Whole(input, mrhi_accessCopyDestination),
                                   Whole(arguments, mrhi_accessCopyDestination),
                                   Whole(skipped, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, uploads, 3);
    const mrhiAccess uses[4] = {
        Whole(input, mrhi_accessStorageRead), Whole(skipped, mrhi_accessStorageReadWrite),
        Whole(written, mrhi_accessStorageWrite), Whole(arguments, mrhi_accessIndirect)};
    mrhiPassId dispatch = CopyPass(device, uses, 4);
    const mrhiAccess reads[2] = {Whole(skipped, mrhi_accessCopySource),
                                 Whole(written, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t value[4] = {41, 0, 0, 0};
    const uint32_t past = limits.workgroupsPerDimension + 1;
    const uint32_t counts[9] = {past, 1, 1, 1, 1, past, 1, 1, 1};
    const mrhiBinding inputBinding = {.slot = 0, .resource = input, .size = MRHI_WHOLE_SIZE};
    mrhiBinding outputBinding = {.slot = 0, .resource = skipped, .size = MRHI_WHOLE_SIZE};
    mrhiRequestId results[2] = {{0}};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, input, 0, value, sizeof(value)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, arguments, 0, counts, sizeof(counts)) ==
                  mrhi_success &&
              mrhiPass_ClearBuffer(device, upload, skipped, 0, 16) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "the input and counts uploaded, the skipped output cleared");
    CHECK(mrhiPass_Begin(device, dispatch) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 0, &inputBinding, 1) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 2, &outputBinding, 1) == mrhi_success &&
              mrhiPass_DispatchIndirect(device, dispatch, arguments, 0) == mrhi_success &&
              mrhiPass_DispatchIndirect(device, dispatch, arguments, 12) == mrhi_success,
          "dispatched past the limit in x and in z");
    // The tables the shader lacks, one between its two and one past them,
    // set empty: nothing comes of it.
    outputBinding.resource = written;
    CHECK(mrhiPass_SetBindings(device, dispatch, 2, &outputBinding, 1) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 1, nullptr, 0) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 3, nullptr, 0) == mrhi_success &&
              mrhiPass_DispatchIndirect(device, dispatch, arguments, 24) == mrhi_success &&
              mrhiPass_End(device, dispatch) == mrhi_success,
          "dispatched within it");
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, skipped, 0, 4, &results[0]) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, written, 0, 4, &results[1]) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "both outputs read");
    Finish(device, 2);
    uint32_t got[2] = {0};
    size_t taken = 0;
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiRequest_TakeReadback(device, results[i], &got[i], sizeof(got[i]), &taken) ==
                      mrhi_success &&
                  taken == sizeof(got[i]),
              "a word read back");
    }
    CHECK(!s_runs || got[0] == 0, "nothing written past the limit");
    CHECK(!s_runs || got[1] == 42, "the dispatch within it written");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "the pipeline and shader ended");
}

// A compute container's entry "cs" run in one workgroup of four over
// four values in a read-only storage buffer: the words it writes to a
// storage buffer, read back, are those wanted.
static void CheckCompute(mrhiDevice* device, const uint8_t* container, size_t bytes,
                         const uint32_t values[4], const uint32_t* wanted, uint32_t words)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = container;
    shaderDef.byteCount = bytes;
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the shader");
    mrhiComputePipelineDef pipelineDef = mrhiDefaultComputePipelineDef();
    pipelineDef.shader = shader;
    pipelineDef.entry = "cs";
    pipelineDef.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &pipelineDef, &pipeline, &request) == mrhi_success,
          "its pipeline");
    AwaitPipelines(device, 1, 0);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef inputDef = mrhiDefaultBufferDef();
    const size_t inputBytes = 4 * sizeof(uint32_t);
    inputDef.size = inputBytes;
    mrhiBufferDef outputDef = mrhiDefaultBufferDef();
    outputDef.size = words * sizeof(uint32_t);
    mrhiResourceId inputs = {0};
    mrhiResourceId outputs = {0};
    CHECK(mrhiDeclareBuffer(device, &inputDef, &inputs) == mrhi_success &&
              mrhiDeclareBuffer(device, &outputDef, &outputs) == mrhi_success,
          "the buffers");
    mrhiAccess upload = Whole(inputs, mrhi_accessCopyDestination);
    mrhiPassId copy = CopyPass(device, &upload, 1);
    mrhiAccess uses[2] = {Whole(inputs, mrhi_accessStorageRead),
                          Whole(outputs, mrhi_accessStorageWrite)};
    mrhiPassId dispatch = CopyPass(device, uses, 2);
    mrhiAccess back = Whole(outputs, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &back, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const mrhiBinding bindings[2] = {
        {.slot = 0, .resource = inputs, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = outputs, .size = MRHI_WHOLE_SIZE},
    };
    mrhiRequestId result = {0};
    CHECK(mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_WriteBuffer(device, copy, inputs, 0, values, inputBytes) == mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success &&
              mrhiPass_Begin(device, dispatch) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 0, bindings, 2) == mrhi_success &&
              mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, dispatch) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, outputs, 0, outputDef.size, &result) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "uploaded, dispatched and read");
    Finish(device, 1);
    uint32_t got[8] = {0};
    size_t taken = 0;
    bool whole =
        mrhiRequest_TakeReadback(device, result, got, sizeof(got), &taken) == mrhi_success &&
        taken == outputDef.size;
    bool same = !s_runs || (whole && memcmp(got, wanted, taken) == 0);
    for (uint32_t i = 0; whole && !same && i < words; ++i)
    {
        printf("word %u: %u, wanted %u\n", i, got[i], wanted[i]);
    }
    CHECK(whole && same, "the words wanted");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// 16-bit floats in two-byte buffer elements: the pairs (1.5, 2),
// (0.25, 4), (-3, 0.5) and (100, 2), each multiplied plus 0.5, give 3.5,
// 1.5, -1 and 200.5, every value exact in 16 bits.
static void CheckShaderF16(mrhiDevice* device)
{
    const uint32_t values[4] = {0x40003E00u, 0x44003400u, 0x3800C200u, 0x40005640u};
    const uint32_t wanted[2] = {0x3E004300u, 0x5A44BC00u};
    CheckCompute(device, s_f16Container, sizeof(s_f16Container), values, wanted, 2);
}

// A subgroup add over a workgroup of four, which one subgroup holds.
static void CheckSubgroups(mrhiDevice* device)
{
    const uint32_t values[4] = {1, 2, 3, 4};
    const uint32_t wanted[4] = {10, 10, 10, 10};
    CheckCompute(device, s_subgroupsContainer, sizeof(s_subgroupsContainer), values, wanted, 4);
}

// Squares in 64 bits, past 2^32, as their low and high words.
static void CheckShaderInt64(mrhiDevice* device)
{
    const uint32_t values[4] = {3, 65536, 0x80000000u, 0xFFFFFFFFu};
    const uint32_t wanted[8] = {9, 0, 0, 1, 0, 0x40000000u, 1, 0xFFFFFFFEu};
    CheckCompute(device, s_int64Container, sizeof(s_int64Container), values, wanted, 8);
}

// A pipeline of the constants container, whose entry writes the bits of
// a constant of each type, made with the values given.
static mrhiComputePipelineId ConstantsPipeline(mrhiDevice* device, mrhiShaderId shader,
                                               const mrhiConstantValue* values, uint32_t count)
{
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    def.constants = values;
    def.constantCount = count;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(MakeCompute(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline of constants");
    return pipeline;
}

// Specialization constants of every type reach the shader as WebGPU
// converts them: a bool given 2.0 is true, an int32 given -1.5 is -1, a
// float32 given 1.5 is 1.5, and a uint32 left out keeps its default of 9;
// a pipeline given none keeps every default (false, 7, 0.5, 9).
static void CheckConstants(mrhiDevice* device)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_constantsContainer;
    shaderDef.byteCount = sizeof(s_constantsContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the constants shader");
    const mrhiConstantValue values[3] = {
        {.id = 0, .value = 2.0}, {.id = 1, .value = -1.5}, {.id = 2, .value = 1.5}};
    mrhiComputePipelineId pipelines[2] = {ConstantsPipeline(device, shader, values, 3),
                                          ConstantsPipeline(device, shader, nullptr, 0)};
    AwaitPipelines(device, 2, 0);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiResourceId outputs[2] = {{0}};
    CHECK(mrhiDeclareBuffer(device, &bufferDef, &outputs[0]) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &outputs[1]) == mrhi_success,
          "the outputs");
    mrhiAccess writes[2] = {Whole(outputs[0], mrhi_accessStorageWrite),
                            Whole(outputs[1], mrhi_accessStorageWrite)};
    mrhiPassId dispatch = CopyPass(device, writes, 2);
    mrhiAccess reads[2] = {Whole(outputs[0], mrhi_accessCopySource),
                           Whole(outputs[1], mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiRequestId results[2] = {{0}};
    bool recorded = mrhiPass_Begin(device, dispatch) == mrhi_success;
    for (int i = 0; i < 2; ++i)
    {
        const mrhiBinding binding = {.slot = 0, .resource = outputs[i], .size = MRHI_WHOLE_SIZE};
        recorded = recorded &&
                   mrhiPass_SetComputePipeline(device, dispatch, pipelines[i]) == mrhi_success &&
                   mrhiPass_SetBindings(device, dispatch, 0, &binding, 1) == mrhi_success &&
                   mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success;
    }
    recorded = recorded && mrhiPass_End(device, dispatch) == mrhi_success &&
               mrhiPass_Begin(device, read) == mrhi_success &&
               mrhiPass_ReadBuffer(device, read, outputs[0], 0, 16, &results[0]) == mrhi_success &&
               mrhiPass_ReadBuffer(device, read, outputs[1], 0, 16, &results[1]) == mrhi_success &&
               mrhiPass_End(device, read) == mrhi_success;
    CHECK(recorded, "dispatched and read");
    Finish(device, 2);
    // 1.5 is 0x3FC00000 as a float32, and 0.5 0x3F000000.
    const uint32_t wanted[2][4] = {{1, 0xFFFFFFFFu, 0x3FC00000u, 9}, {0, 7, 0x3F000000u, 9}};
    const char* const what[2] = {"the values given, converted", "the defaults"};
    for (int i = 0; i < 2; ++i)
    {
        uint32_t got[4] = {0};
        size_t taken = 0;
        bool whole = mrhiRequest_TakeReadback(device, results[i], got, sizeof(got), &taken) ==
                         mrhi_success &&
                     taken == sizeof(got);
        bool same = !s_runs || (whole && memcmp(got, wanted[i], sizeof(got)) == 0);
        for (uint32_t w = 0; whole && !same && w < 4; ++w)
        {
            printf("word %u: %#x, wanted %#x\n", w, got[w], wanted[i][w]);
        }
        CHECK(whole && same, what[i]);
    }
    CHECK(mrhiDestroyComputePipeline(device, pipelines[0]) == mrhi_success &&
              mrhiDestroyComputePipeline(device, pipelines[1]) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// A texel of 188 sampled through the texture's sRGB twin decodes to
// about 0.503, where the texture's own format would give 0.737: the
// triangle drawn with it is the scene's color at half strength. The twin
// is the last view format, after the texture's own and unused entries.
static void CheckSampledTwin(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 1;
    def.height = 1;
    def.viewFormats[0] = mrhi_formatRgba8Unorm;
    def.viewFormats[MRHI_VIEW_FORMATS - 1] = mrhi_formatRgba8UnormSrgb;
    mrhiResourceId gray = {0};
    CHECK(mrhiDeclareTexture(device, &def, &gray) == mrhi_success, "a texture with a twin");
    mrhiAccess uploads[2] = {Whole(gray, mrhi_accessCopyDestination),
                             Whole(scene->u, mrhi_accessCopyDestination)};
    mrhiPassId copy = CopyPass(device, uploads, 2);
    mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                           Whole(scene->d, mrhi_accessStorageReadWrite),
                           Whole(gray, mrhi_accessSampled)};
    mrhiPassId draw = DrawPass(scene, draws);
    mrhiAccess reads = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint8_t texel[4] = {188, 188, 188, 255};
    const mrhiTexelLayout layout = {.bytesPerRow = 4, .rowsPerImage = 1};
    CHECK(mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_WriteBuffer(device, copy, scene->u, 0, kColor, sizeof(kColor)) ==
                  mrhi_success &&
              mrhiPass_WriteTexture(device, copy, &(mrhiTextureCopy){.resource = gray}, texel, 4,
                                    &layout, &(mrhiExtent3d){1, 1, 1}) == mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success,
          "the color and the gray texel uploaded");
    const float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, scene->draw) == mrhi_success &&
              mrhiPass_SetRootBlock(device, draw, 0, tint, sizeof(tint)) == mrhi_success,
          "a pipeline set");
    const mrhiBinding buffers[2] = {
        {.slot = 0, .resource = scene->u, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = scene->d, .size = MRHI_WHOLE_SIZE},
    };
    CHECK(mrhiPass_SetBindings(device, draw, 0, buffers, 2) == mrhi_success, "table 0");
    const mrhiBinding twin[2] = {
        {.slot = 0,
         .resource = gray,
         .viewFormat = mrhi_formatRgba8UnormSrgb,
         .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING}},
        {.slot = 1, .sampler = scene->sampler},
    };
    CHECK(mrhiPass_SetBindings(device, draw, 1, twin, 2) == mrhi_success, "the twin bound");
    CHECK(mrhiPass_Draw(device, draw, 3, 1, 2, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "drawn");
    mrhiRequestId pixels = ReadTarget(scene, read);
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t image[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &size) == mrhi_success,
          "the pixels");
    // The scene's color, 1, 0.2, 0.6 and 1, times the decoded texel.
    static const uint8_t kHalf[4] = {128, 26, 77, 255};
    bool decoded = true;
    for (int i = 0; i < 4; ++i)
    {
        int difference = image[4 + i] - kHalf[i];
        decoded = decoded && difference >= -2 && difference <= 2;
    }
    CHECK(!s_runs || decoded, "a texture sampled through its sRGB twin decodes");
}

// A target cleared to a color whose channels all differ reads back as
// that color, channel by channel; so does a depth slice of a volume
// drawn to.
static void CheckClear(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {0.2f, 0.4f, 0.6f, 0.8f},
    };
    def.colorTargetCount = 1;
    mrhiPassId clear = {0};
    CHECK(mrhiAddPass(device, &def, &clear) == mrhi_success, "a clearing pass");
    mrhiTextureDef volumeDef = mrhiDefaultTextureDef();
    volumeDef.kind = mrhi_texture3d;
    volumeDef.format = mrhi_formatRgba8Unorm;
    volumeDef.width = 4;
    volumeDef.height = 4;
    volumeDef.depthOrLayers = 3;
    mrhiResourceId volume = {0};
    CHECK(mrhiDeclareTexture(device, &volumeDef, &volume) == mrhi_success, "a volume");
    def.colorTargets[0].resource = volume;
    def.colorTargets[0].layer = 2;
    def.colorTargets[0].clear = (mrhiColor){0.8f, 0.6f, 0.4f, 0.2f};
    mrhiPassId slice = {0};
    CHECK(mrhiAddPass(device, &def, &slice) == mrhi_success, "a pass clearing a depth slice");
    mrhiAccess reads[2] = {Whole(scene->t, mrhi_accessCopySource),
                           Whole(volume, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, clear) == mrhi_success &&
              mrhiPass_End(device, clear) == mrhi_success &&
              mrhiPass_Begin(device, slice) == mrhi_success &&
              mrhiPass_End(device, slice) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "cleared");
    mrhiRequestId pixels = ReadTarget(scene, read);
    const mrhiTextureCopy sliceAt = {.resource = volume, .z = 2};
    mrhiRequestId slicePixels = {0};
    CHECK(mrhiPass_ReadTexture(device, read, &sliceAt, &(mrhiExtent3d){4, 4, 1}, &slicePixels) ==
              mrhi_success,
          "the slice read");
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, 2);
    uint8_t image[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &size) == mrhi_success &&
              size == sizeof(image),
          "the pixels");
    static const uint8_t kCleared[4] = {51, 102, 153, 204};
    CHECK(!s_runs || (IsNear(&image[0], kCleared) && IsNear(&image[(7 * 8 + 7) * 4], kCleared)),
          "the clear color, channel by channel");
    uint8_t texels[64];
    CHECK(mrhiRequest_TakeReadback(device, slicePixels, texels, sizeof(texels), &size) ==
                  mrhi_success &&
              size == sizeof(texels),
          "the slice's texels");
    static const uint8_t kSlice[4] = {204, 153, 102, 51};
    CHECK(!s_runs || (IsNear(&texels[0], kSlice) && IsNear(&texels[60], kSlice)),
          "a volume's depth slice cleared");
}

// Integer targets cleared and read back: an unsigned one to 4000000000,
// past a signed 32-bit integer, and a signed one to -123456, both exact
// in a float.
static void CheckIntegerClear(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatR32Uint;
    def.width = 4;
    def.height = 4;
    mrhiResourceId u = {0};
    mrhiResourceId s = {0};
    CHECK(mrhiDeclareTexture(device, &def, &u) == mrhi_success, "an unsigned target");
    def.format = mrhi_formatR32Sint;
    CHECK(mrhiDeclareTexture(device, &def, &s) == mrhi_success, "a signed target");
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.colorTargets[0] = (mrhiColorTarget){
        .resource = u,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {4000000000.0f, 0.0f, 0.0f, 0.0f},
    };
    pass.colorTargets[1] = (mrhiColorTarget){
        .resource = s,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {-123456.0f, 0.0f, 0.0f, 0.0f},
    };
    pass.colorTargetCount = 2;
    mrhiPassId clear = {0};
    CHECK(mrhiAddPass(device, &pass, &clear) == mrhi_success, "a pass clearing both");
    mrhiAccess reads[2] = {Whole(u, mrhi_accessCopySource), Whole(s, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    const mrhiExtent3d extent = {4, 4, 1};
    mrhiRequestId requests[2] = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, clear) == mrhi_success &&
              mrhiPass_End(device, clear) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = u}, &extent,
                                   &requests[0]) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = s}, &extent,
                                   &requests[1]) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "cleared and read");
    Finish(device, 2);
    uint32_t unsignedTexels[16];
    int32_t signedTexels[16];
    for (int i = 0; i < 16; ++i)
    {
        unsignedTexels[i] = 4000000000u;
        signedTexels[i] = -123456;
    }
    bool unsignedRead =
        Taken(device, requests[0], (const uint8_t*)unsignedTexels, sizeof(unsignedTexels));
    bool signedRead =
        Taken(device, requests[1], (const uint8_t*)signedTexels, sizeof(signedTexels));
    CHECK(unsignedRead && signedRead, "each integer cleared exactly");
}

// An rgba8 texture of the samples, declared viewable as its sRGB twin.
static mrhiResourceId DeclareTwin(mrhiDevice* device, uint32_t samples)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 4;
    def.height = 4;
    def.sampleCount = samples;
    def.viewFormats[0] = mrhi_formatRgba8UnormSrgb;
    mrhiResourceId resource = {0};
    CHECK(mrhiDeclareTexture(device, &def, &resource) == mrhi_success, "a texture with a twin");
    return resource;
}

// Targets rendered as their sRGB twin store the clear color encoded: a
// texture cleared in the twin, and four samples cleared and resolved in
// it.
static void CheckViewFormat(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiResourceId single = DeclareTwin(device, 1);
    mrhiResourceId resolved = DeclareTwin(device, 1);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = single,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {0.2f, 0.4f, 0.6f, 0.8f},
        .viewFormat = mrhi_formatRgba8UnormSrgb,
    };
    def.colorTargetCount = 1;
    mrhiPassId clear = {0};
    CHECK(mrhiAddPass(device, &def, &clear) == mrhi_success, "a pass clearing the twin");
    def.colorTargets[0].resource = DeclareTwin(device, 4);
    def.colorTargets[0].store = mrhi_storeDiscard;
    def.colorTargets[0].resolve = resolved;
    mrhiPassId resolve = {0};
    CHECK(mrhiAddPass(device, &def, &resolve) == mrhi_success, "a pass resolving in the twin");
    mrhiAccess reads[2] = {Whole(single, mrhi_accessCopySource),
                           Whole(resolved, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, clear) == mrhi_success &&
              mrhiPass_End(device, clear) == mrhi_success &&
              mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "cleared in the twin");
    const mrhiExtent3d extent = {4, 4, 1};
    mrhiRequestId requests[2] = {0};
    CHECK(mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = single}, &extent,
                               &requests[0]) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = resolved}, &extent,
                                   &requests[1]) == mrhi_success,
          "both read");
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, 2);
    // 0.2, 0.4 and 0.6 sRGB-encoded; alpha stays linear.
    static const uint8_t kEncoded[4] = {124, 170, 203, 204};
    for (int i = 0; i < 2; ++i)
    {
        uint8_t texels[64];
        size_t size = 0;
        CHECK(mrhiRequest_TakeReadback(device, requests[i], texels, sizeof(texels), &size) ==
                      mrhi_success &&
                  size == sizeof(texels),
              "the texels");
        CHECK(!s_runs || (IsNear(&texels[0], kEncoded) && IsNear(&texels[60], kEncoded)),
              i == 0 ? "the clear color encoded" : "the resolved clear color encoded");
    }
}

// A counter-clockwise triangle with clockwise front faces and back
// faces culled draws nothing.
static void CheckCulling(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                           Whole(scene->d, mrhi_accessStorageReadWrite),
                           Whole(scene->w, mrhi_accessSampled)};
    mrhiPassId draw = DrawPass(scene, draws);
    mrhiAccess reads = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, scene->culled) == mrhi_success &&
              mrhiPass_SetRootBlock(device, draw, 0, tint, sizeof(tint)) == mrhi_success,
          "a pipeline set");
    BindScene(scene, draw);
    CHECK(mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "drawn");
    mrhiRequestId pixels = ReadTarget(scene, read);
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t image[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &size) == mrhi_success,
          "the pixels");
    bool black = true;
    for (int i = 0; i < 64; ++i)
    {
        black = black && IsBlack(&image[i * 4]);
    }
    CHECK(!s_runs || black, "a counter-clockwise triangle culled as a back face");
}

static mrhiQuerySetId MakeQuerySet(mrhiDevice* device, mrhiQueryKind kind, uint32_t count)
{
    mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
    LABEL(def, "queries");
    def.kind = kind;
    def.count = count;
    mrhiQuerySetId set = {0};
    CHECK(mrhiCreateQuerySet(device, &def, &set) == mrhi_success, "a query set");
    return set;
}

// A pass's root block starts zeroed, and keeps bytes written before a
// pipeline is set: the adding pipeline adds nothing to the data in a
// pass that writes no root block, then 5 in one that writes it before
// setting the pipeline, then nothing again in a pass after it, which
// starts zeroed rather than with the last pass's block.
static void CheckRootBlock(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiAccess upload = Whole(scene->d, mrhi_accessCopyDestination);
    mrhiPassId write = CopyPass(device, &upload, 1);
    mrhiAccess uses[3] = {Whole(scene->u, mrhi_accessUniform),
                          Whole(scene->d, mrhi_accessStorageReadWrite),
                          Whole(scene->w, mrhi_accessSampled)};
    mrhiPassId zeroed = CopyPass(device, uses, 3);
    mrhiPassId early = CopyPass(device, uses, 3);
    mrhiPassId after = CopyPass(device, uses, 3);
    mrhiAccess reads = Whole(scene->d, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    uint32_t values[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const float five[4] = {5.0f, 0.0f, 0.0f, 0.0f};
    CHECK(mrhiPass_Begin(device, write) == mrhi_success &&
              mrhiPass_WriteBuffer(device, write, scene->d, 0, values, sizeof(values)) ==
                  mrhi_success &&
              mrhiPass_End(device, write) == mrhi_success &&
              mrhiPass_Begin(device, zeroed) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, zeroed, scene->adding) == mrhi_success,
          "a pass without a root block");
    BindScene(scene, zeroed);
    CHECK(mrhiPass_Dispatch(device, zeroed, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, zeroed) == mrhi_success &&
              mrhiPass_Begin(device, early) == mrhi_success &&
              mrhiPass_SetRootBlock(device, early, 0, five, sizeof(five)) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, early, scene->adding) == mrhi_success,
          "a root block written before the pipeline");
    BindScene(scene, early);
    mrhiRequestId added = {0};
    CHECK(mrhiPass_Dispatch(device, early, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, early) == mrhi_success &&
              mrhiPass_Begin(device, after) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, after, scene->adding) == mrhi_success,
          "a pass after one that wrote its root block");
    BindScene(scene, after);
    CHECK(mrhiPass_Dispatch(device, after, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, after) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, scene->d, 0, sizeof(values), &added) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "dispatched and read");
    Finish(device, 1);
    for (int i = 0; i < 8; ++i)
    {
        values[i] += 5;
    }
    CHECK(Taken(device, added, (const uint8_t*)values, sizeof(values)),
          "zeros added first, then the 5 written before the pipeline, then zeros");
}

// Draws a triangle from firstVertex with a pipeline of the scene, its
// root block and tables set.
static void DrawWith(const Scene* scene, mrhiPassId pass, mrhiGraphicsPipelineId pipeline,
                     uint32_t firstVertex)
{
    const float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK(mrhiPass_SetGraphicsPipeline(scene->device, pass, pipeline) == mrhi_success &&
              mrhiPass_SetRootBlock(scene->device, pass, 0, tint, sizeof(tint)) == mrhi_success,
          "a pipeline set");
    BindScene(scene, pass);
    CHECK(mrhiPass_Draw(scene->device, pass, 3, 1, firstVertex, 0) == mrhi_success, "drawn");
}

// Null color targets: a pass clearing only its second location, and the
// triangle drawn into targets [t, null] by a pipeline of one target, then
// into [t] by one of [rgba8, none]. A null location at the end counts
// for nothing, as in WebGPU's layouts.
static void CheckNullTargets(Scene* scene)
{
    mrhiDevice* device = scene->device;
    for (int padded = 0; padded < 2; ++padded)
    {
        BeginScene(scene);
        mrhiTextureDef secondDef = mrhiDefaultTextureDef();
        secondDef.format = mrhi_formatRgba8Unorm;
        secondDef.width = 4;
        secondDef.height = 4;
        mrhiResourceId second = {0};
        CHECK(mrhiDeclareTexture(device, &secondDef, &second) == mrhi_success, "a second target");
        mrhiPassDef clearDef = mrhiDefaultPassDef();
        clearDef.colorTargets[1] = (mrhiColorTarget){
            .resource = second,
            .load = mrhi_loadClear,
            .store = mrhi_storeKeep,
            .clear = {0.2f, 0.4f, 0.6f, 0.8f},
        };
        clearDef.colorTargetCount = 2;
        mrhiPassId clear = {0};
        CHECK(mrhiAddPass(device, &clearDef, &clear) == mrhi_success, "a pass with a hole first");
        mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                               Whole(scene->d, mrhi_accessStorageReadWrite),
                               Whole(scene->w, mrhi_accessSampled)};
        mrhiPassDef drawDef = DrawDef(scene, draws);
        drawDef.colorTargetCount = padded ? 1 : 2;
        mrhiPassId draw = {0};
        CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_success, "a drawing pass");
        mrhiAccess reads[2] = {Whole(scene->t, mrhi_accessCopySource),
                               Whole(second, mrhi_accessCopySource)};
        mrhiPassId read = CopyPass(device, reads, 2);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
                  mrhiPass_Begin(device, clear) == mrhi_success &&
                  mrhiPass_End(device, clear) == mrhi_success &&
                  mrhiPass_Begin(device, draw) == mrhi_success,
              "cleared");
        DrawWith(scene, draw, padded ? scene->padded : scene->draw, 2);
        CHECK(mrhiPass_End(device, draw) == mrhi_success &&
                  mrhiPass_Begin(device, read) == mrhi_success,
              "drawn");
        mrhiRequestId pixels = ReadTarget(scene, read);
        mrhiRequestId texels = {0};
        CHECK(mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = second},
                                   &(mrhiExtent3d){4, 4, 1}, &texels) == mrhi_success &&
                  mrhiPass_End(device, read) == mrhi_success,
              "read");
        Finish(device, 2);
        uint8_t image[256];
        uint8_t cleared[64];
        size_t size = 0;
        CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &size) ==
                      mrhi_success &&
                  size == sizeof(image) &&
                  mrhiRequest_TakeReadback(device, texels, cleared, sizeof(cleared), &size) ==
                      mrhi_success &&
                  size == sizeof(cleared),
              "the pixels");
        CHECK(!s_runs || (IsColor(&image[4]) && IsBlack(&image[(7 * 8 + 6) * 4])),
              padded ? "drawn into [t] by [rgba8, none]" : "drawn into [t, null]");
        static const uint8_t kCleared[4] = {51, 102, 153, 204};
        CHECK(!s_runs || (IsNear(&cleared[0], kCleared) && IsNear(&cleared[60], kCleared)),
              "the second location cleared");
    }
}

// A frame that writes none of a set's queries resolves them all to 0,
// whatever an earlier frame wrote: into a buffer it writes first, and into one
// it only resolves to and reads.
static void CheckUnwritten(Scene* scene, mrhiQuerySetId occlusion, mrhiBufferId results)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiResourceId r = {0};
    CHECK(mrhiImportBuffer(device, results, &r) == mrhi_success, "imported");
    mrhiAccess fill = Whole(r, mrhi_accessCopyDestination);
    mrhiPassId filled = CopyPass(device, &fill, 1);
    mrhiBufferDef onlyDef = mrhiDefaultBufferDef();
    onlyDef.size = 24;
    mrhiResourceId only = {0};
    CHECK(mrhiDeclareBuffer(device, &onlyDef, &only) == mrhi_success, "one only resolved to");
    const mrhiAccess resolves[2] = {Whole(r, mrhi_accessQueryResolve),
                                    Whole(only, mrhi_accessQueryResolve)};
    mrhiPassId resolve = CopyPass(device, resolves, 2);
    const mrhiAccess reads[2] = {Whole(r, mrhi_accessCopySource),
                                 Whole(only, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    uint8_t ones[24];
    memset(ones, 0xFF, sizeof(ones));
    mrhiRequestId requests[2] = {{0}};
    CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, r, 0, ones, sizeof(ones)) == mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success &&
              mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, occlusion, 0, 3, r, 0) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, occlusion, 0, 3, only, 0) == mrhi_success &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, r, 0, sizeof(ones), &requests[0]) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, only, 0, sizeof(ones), &requests[1]) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "resolved");
    Finish(device, 2);
    const uint8_t zeros[24] = {0};
    CHECK(Taken(device, requests[0], zeros, sizeof(zeros)) &&
              Taken(device, requests[1], zeros, sizeof(zeros)),
          "every query 0");
}

// Occlusion queries around a draw that covers pixels and one culled
// (the counter-clockwise triangle, with clockwise front faces),
// a third query left unwritten, and the pass's timestamps when the
// device has them; resolved over bytes set to 0xFF, so that the query
// left unwritten shows it resolves to 0.
static void CheckQueries(Scene* scene, bool timestamps)
{
    mrhiDevice* device = scene->device;
    mrhiQuerySetId occlusion = MakeQuerySet(device, mrhi_queryOcclusion, 3);
    mrhiQuerySetId times = {0};
    if (timestamps)
    {
        times = MakeQuerySet(device, mrhi_queryTimestamp, 2);
    }
    mrhiBufferDef resultsDef = mrhiDefaultBufferDef();
    resultsDef.size = 512;
    resultsDef.usage = mrhi_bufferQueryResolve | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId results = {0};
    CHECK(mrhiCreateBuffer(device, &resultsDef, &results) == mrhi_success, "a results buffer");
    BeginScene(scene);
    mrhiResourceId r = {0};
    CHECK(mrhiImportBuffer(device, results, &r) == mrhi_success, "imported");
    mrhiAccess fill = Whole(r, mrhi_accessCopyDestination);
    mrhiPassId filled = CopyPass(device, &fill, 1);
    mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                           Whole(scene->d, mrhi_accessStorageReadWrite),
                           Whole(scene->w, mrhi_accessSampled)};
    mrhiPassDef def = DrawDef(scene, draws);
    def.occlusionQuerySet = occlusion;
    if (timestamps)
    {
        def.timestampQuerySet = times;
        def.timestampBegin = 0;
        def.timestampEnd = 1;
    }
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &def, &draw) == mrhi_success, "a pass with queries");
    mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
    mrhiPassId resolve = CopyPass(device, &resolves, 1);
    mrhiAccess reads = Whole(r, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    uint8_t ones[512];
    memset(ones, 0xFF, sizeof(ones));
    CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, r, 0, ones, sizeof(ones)) == mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success,
          "filled");
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_BeginOcclusionQuery(device, draw, 0) == mrhi_success,
          "query 0 begun");
    DrawWith(scene, draw, scene->draw, 2);
    CHECK(mrhiPass_EndOcclusionQuery(device, draw) == mrhi_success &&
              mrhiPass_BeginOcclusionQuery(device, draw, 1) == mrhi_success,
          "query 1 begun");
    DrawWith(scene, draw, scene->culled, 0);
    CHECK(mrhiPass_EndOcclusionQuery(device, draw) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success,
          "queried");
    CHECK(mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, occlusion, 0, 3, r, 0) == mrhi_success &&
              (!timestamps ||
               mrhiPass_ResolveQueries(device, resolve, times, 0, 2, r, 256) == mrhi_success) &&
              mrhiPass_End(device, resolve) == mrhi_success,
          "resolved");
    mrhiRequestId request = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, r, 0, sizeof(ones), &request) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 1);
    uint64_t values[64];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, values, sizeof(values), &size) ==
                  mrhi_success &&
              size == sizeof(values),
          "the values");
    CHECK(!s_runs || (values[0] != 0 && values[1] == 0 && values[2] == 0),
          "samples passed only for the drawn triangle, and 0 for the query left unwritten");
    CHECK(!s_runs || !timestamps || (values[32] != 0 && values[33] >= values[32]),
          "the pass ends after it starts");
    CheckUnwritten(scene, occlusion, results);
    CHECK(mrhiDestroyQuerySet(device, occlusion) == mrhi_success &&
              (!timestamps || mrhiDestroyQuerySet(device, times) == mrhi_success) &&
              mrhiDestroyBuffer(device, results) == mrhi_success,
          "destroyed");
}

static mrhiResourceId Declared(mrhiDevice* device, uint64_t size)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success, "a declared buffer");
    return buffer;
}

// One frame that fills a buffer with ones, writes two queries of a set around
// a pass that draws, resolves them over the ones and reads them in the next
// pass. Behind them the set's third query, which nothing writes, is resolved
// over one that was. Whether the read gave two values and then 0.
static bool ResolvesBeforeRead(Scene* scene, mrhiQuerySetId set, bool timestamps)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    const mrhiResourceId r = Declared(device, 512);
    mrhiAccess fill = Whole(r, mrhi_accessCopyDestination);
    mrhiPassId filled = CopyPass(device, &fill, 1);
    mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                           Whole(scene->d, mrhi_accessStorageReadWrite),
                           Whole(scene->w, mrhi_accessSampled)};
    mrhiPassDef def = DrawDef(scene, draws);
    if (timestamps)
    {
        def.timestampQuerySet = set;
        def.timestampBegin = 0;
        def.timestampEnd = 1;
    }
    else
    {
        def.occlusionQuerySet = set;
    }
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &def, &draw) == mrhi_success, "a pass with queries");
    mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
    mrhiPassId resolve = CopyPass(device, &resolves, 1);
    mrhiAccess reads = Whole(r, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    uint64_t values[33];
    memset(values, 0xFF, sizeof(values));
    CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, r, 0, values, sizeof(values)) == mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success,
          "filled");
    for (uint32_t query = 0; query < 2; ++query)
    {
        CHECK(timestamps || mrhiPass_BeginOcclusionQuery(device, draw, query) == mrhi_success,
              "a query begun");
        DrawWith(scene, draw, scene->draw, 2);
        CHECK(timestamps || mrhiPass_EndOcclusionQuery(device, draw) == mrhi_success,
              "a query ended");
    }
    mrhiRequestId request = {0};
    CHECK(mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, set, 0, 1, r, 256) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, set, 2, 1, r, 256) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, set, 0, 2, r, 0) == mrhi_success &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, r, 0, sizeof(values), &request) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "resolved and read");
    Finish(device, 1);
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, values, sizeof(values), &size) ==
                  mrhi_success &&
              size == sizeof(values),
          "the values");
    return !s_runs || (values[0] != 0 && values[0] != UINT64_MAX && values[1] != 0 &&
                       values[1] != UINT64_MAX && values[32] == 0);
}

// A pass that reads what the pass before it resolved gets the queries'
// values. A driver may resolve in a shader, which a copy can overtake where
// the barrier between them names only copies.
static void CheckResolveRead(Scene* scene, bool timestamps)
{
    for (int kind = 0; kind < (timestamps ? 2 : 1); ++kind)
    {
        mrhiQuerySetId set =
            MakeQuerySet(scene->device, kind == 0 ? mrhi_queryOcclusion : mrhi_queryTimestamp, 3);
        uint32_t early = 0;
        for (uint32_t frame = 0; frame < 16; ++frame)
        {
            early += ResolvesBeforeRead(scene, set, kind == 1) ? 0 : 1;
        }
        CHECK(early == 0, kind == 0 ? "occlusion queries resolved before they are read"
                                    : "timestamps resolved before they are read");
        CHECK(mrhiDestroyQuerySet(scene->device, set) == mrhi_success, "destroyed");
    }
}

// The placed checks' vertices: a spare, a quad at depth 0.5 drawn
// indexed from vertex 1, and triangles over the target at the far plane
// and at 0.4.
static const float kPlaced[11][4] = {
    {0.0f, 0.0f, 0.0f, 1.0f},  {-1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, -1.0f, 0.5f, 1.0f},
    {-1.0f, 1.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 0.5f, 1.0f},   {-1.0f, -1.0f, 1.0f, 1.0f},
    {3.0f, -1.0f, 1.0f, 1.0f}, {-1.0f, 3.0f, 1.0f, 1.0f},  {-1.0f, -1.0f, 0.4f, 1.0f},
    {3.0f, -1.0f, 0.4f, 1.0f}, {-1.0f, 3.0f, 0.4f, 1.0f},
};

// A pass drawing the target and a declared depth and stencil texture,
// loading both or clearing them, with the scene's accesses and a vertex
// buffer and one other.
static mrhiPassId PlacedPass(const Scene* scene, mrhiResourceId depth, bool load,
                             mrhiAccess vertices, mrhiAccess other)
{
    const mrhiAccess accesses[5] = {Whole(scene->u, mrhi_accessUniform),
                                    Whole(scene->d, mrhi_accessStorageReadWrite),
                                    Whole(scene->w, mrhi_accessSampled), vertices, other};
    mrhiPassDef def = mrhiDefaultPassDef();
    mrhiLoadOp op = load ? mrhi_loadKeep : mrhi_loadClear;
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = op,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    def.colorTargetCount = 1;
    def.depthTarget = (mrhiDepthTarget){
        .resource = depth,
        .depthLoad = op,
        .clearDepth = 1.0f,
        .stencilLoad = op,
    };
    def.accesses = accesses;
    def.accessCount = 5;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(scene->device, &def, &pass) == mrhi_success, "a placed pass");
    return pass;
}

// The first placed pass: red where the indexed quad covers the left half
// through the viewport, stencil 1 there; then green over the lower right
// quarter through the scissor, which starts off both edges, at the far
// plane but biased in front of it, farther than red, so only that
// quarter passes the depth test and takes stencil 2.
static void DrawPlaced(const Scene* scene, mrhiPassId pass, mrhiResourceId vertices,
                       mrhiResourceId indices)
{
    mrhiDevice* device = scene->device;
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    const float green[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    const mrhiViewport left = {0.0f, 0.0f, 4.0f, 8.0f, 0.0f, 1.0f};
    const mrhiViewport whole = {0.0f, 0.0f, 8.0f, 8.0f, 0.0f, 1.0f};
    const mrhiScissorRect lowerRight = {4, 4, 4, 4};
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, pass, scene->placed) == mrhi_success,
          "a placed pipeline");
    BindScene(scene, pass);
    CHECK(mrhiPass_SetVertexBuffer(device, pass, 0, vertices, 0, sizeof(kPlaced)) == mrhi_success &&
              mrhiPass_SetIndexBuffer(device, pass, indices, mrhi_indexUint16, 0, 12) ==
                  mrhi_success &&
              mrhiPass_SetViewport(device, pass, &left) == mrhi_success &&
              mrhiPass_SetStencilReference(device, pass, 1) == mrhi_success &&
              mrhiPass_SetRootBlock(device, pass, 0, red, sizeof(red)) == mrhi_success &&
              mrhiPass_DrawIndexed(device, pass, 6, 1, 0, 1, 0) == mrhi_success &&
              mrhiPass_SetViewport(device, pass, &whole) == mrhi_success &&
              mrhiPass_SetScissor(device, pass, &lowerRight) == mrhi_success &&
              mrhiPass_SetStencilReference(device, pass, 2) == mrhi_success &&
              mrhiPass_SetRootBlock(device, pass, 0, green, sizeof(green)) == mrhi_success &&
              mrhiPass_Draw(device, pass, 3, 1, 5, 0) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "placed");
}

// The triangle past the far plane: depth 1.5, covering the target.
static const float kFar[3][4] = {
    {-1.0f, -1.0f, 1.5f, 1.0f},
    {3.0f, -1.0f, 1.5f, 1.0f},
    {-1.0f, 3.0f, 1.5f, 1.0f},
};

// One frame: the far triangle drawn red with a pipeline over the target
// cleared to black and a depth target cleared to 0.5, its pixels and
// depths read back.
static void DrawFar(Scene* scene, mrhiGraphicsPipelineId pipeline, uint8_t pixels[256],
                    float depths[64])
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiResourceId v = Declared(device, sizeof(kFar));
    mrhiTextureDef depthDef = mrhiDefaultTextureDef();
    depthDef.format = mrhi_formatDepth32Float;
    depthDef.width = 8;
    depthDef.height = 8;
    mrhiResourceId z = {0};
    CHECK(mrhiDeclareTexture(device, &depthDef, &z) == mrhi_success, "a depth target");
    mrhiAccess write = Whole(v, mrhi_accessCopyDestination);
    mrhiPassId upload = CopyPass(device, &write, 1);
    const mrhiAccess accesses[4] = {
        Whole(scene->u, mrhi_accessUniform), Whole(scene->d, mrhi_accessStorageReadWrite),
        Whole(scene->w, mrhi_accessSampled), Whole(v, mrhi_accessVertex)};
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    def.colorTargetCount = 1;
    def.depthTarget =
        (mrhiDepthTarget){.resource = z, .depthLoad = mrhi_loadClear, .clearDepth = 0.5f};
    def.accesses = accesses;
    def.accessCount = 4;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &def, &draw) == mrhi_success, "a pass");
    mrhiAccess read[2] = {Whole(scene->t, mrhi_accessCopySource), Whole(z, mrhi_accessCopySource)};
    mrhiPassId reading = CopyPass(device, read, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, v, 0, kFar, sizeof(kFar)) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success,
          "a far pipeline");
    BindScene(scene, draw);
    CHECK(mrhiPass_SetVertexBuffer(device, draw, 0, v, 0, sizeof(kFar)) == mrhi_success &&
              mrhiPass_SetRootBlock(device, draw, 0, red, sizeof(red)) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "drawn");
    mrhiRequestId color = ReadTarget(scene, reading);
    mrhiRequestId depth = {0};
    CHECK(mrhiPass_ReadTexture(device, reading,
                               &(mrhiTextureCopy){.resource = z, .aspect = mrhi_aspectDepthOnly},
                               &(mrhiExtent3d){8, 8, 1}, &depth) == mrhi_success &&
              mrhiPass_End(device, reading) == mrhi_success,
          "read");
    Finish(device, 2);
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, color, pixels, 256, &size) == mrhi_success &&
              size == 256,
          "the pixels");
    CHECK(mrhiRequest_TakeReadback(device, depth, depths, 64 * sizeof(float), &size) ==
                  mrhi_success &&
              size == 64 * sizeof(float),
          "the depths");
}

// Whether every pixel is a color at a depth; the first that is not is
// printed.
static bool IsFar(const uint8_t pixels[256], const float depths[64], const uint8_t color[4],
                  float depth)
{
    for (int at = 0; at < 64 && s_runs; ++at)
    {
        if (!IsNear(pixels + at * 4, color) || depths[at] != depth)
        {
            printf("pixel %d: %u %u %u %u at depth %.9g\n", at, pixels[at * 4], pixels[at * 4 + 1],
                   pixels[at * 4 + 2], pixels[at * 4 + 3], (double)depths[at]);
            return false;
        }
    }
    return true;
}

// Depth clamped instead of clipped (unclippedDepth): the far triangle
// covers the target red at depth 1, where clipped it draws nothing and
// the depth stays 0.5.
static void CheckUnclippedDepth(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_conformanceContainer;
    shaderDef.byteCount = sizeof(s_conformanceContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    static const mrhiVertexBufferLayout buffer = {.stride = 16};
    static const mrhiVertexAttribute position = {.format = mrhi_vertexFloat32x4};
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexEntry = "vp";
    def.fragmentEntry = "fr";
    def.vertexBuffers = &buffer;
    def.vertexBufferCount = 1;
    def.vertexAttributes = &position;
    def.vertexAttributeCount = 1;
    def.depthStencilFormat = mrhi_formatDepth32Float;
    def.depthWrite = true;
    def.depthCompare = mrhi_compareAlways;
    mrhiGraphicsPipelineId clipped = {0};
    mrhiGraphicsPipelineId clamped = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &clipped, &request) == mrhi_success,
          "a clipping pipeline");
    def.unclippedDepth = true;
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &clamped, &request) == mrhi_success,
          "a clamping pipeline");
    AwaitPipelines(device, 2, 0);
    static const uint8_t kBlack[4] = {0, 0, 0, 255};
    static const uint8_t kRed[4] = {255, 0, 0, 255};
    uint8_t pixels[256];
    float depths[64];
    DrawFar(scene, clipped, pixels, depths);
    CHECK(IsFar(pixels, depths, kBlack, 0.5f), "clipped past the far plane, nothing drawn");
    DrawFar(scene, clamped, pixels, depths);
    CHECK(IsFar(pixels, depths, kRed, 1.0f), "clamped, the target covered at depth 1");
    CHECK(mrhiDestroyGraphicsPipeline(device, clipped) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, clamped) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// A first instance other than zero in an indirect draw
// (indirectFirstInstance): instance 2's color of four, red among green,
// covers the target, where a first instance taken as zero would draw it
// green.
static void CheckIndirectFirstInstance(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_instancedContainer;
    shaderDef.byteCount = sizeof(s_instancedContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the instanced shader");
    static const mrhiVertexBufferLayout buffers[2] = {
        {.stride = 16}, {.stride = 16, .stepMode = mrhi_stepInstance}};
    static const mrhiVertexAttribute attributes[2] = {
        {.buffer = 0, .location = 0, .format = mrhi_vertexFloat32x4},
        {.buffer = 1, .location = 1, .format = mrhi_vertexFloat32x4},
    };
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexBuffers = buffers;
    def.vertexBufferCount = 2;
    def.vertexAttributes = attributes;
    def.vertexAttributeCount = 2;
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request) == mrhi_success,
          "an instanced pipeline");
    AwaitPipelines(device, 1, 0);
    static const float kCover[3][4] = {
        {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}};
    static const float kColors[4][4] = {{0.0f, 1.0f, 0.0f, 1.0f},
                                        {0.0f, 1.0f, 0.0f, 1.0f},
                                        {1.0f, 0.0f, 0.0f, 1.0f},
                                        {0.0f, 1.0f, 0.0f, 1.0f}};
    // Three vertices of one instance, from vertex 0 and instance 2.
    static const uint32_t kArguments[4] = {3, 1, 0, 2};
    BeginScene(scene);
    mrhiResourceId v = Declared(device, sizeof(kCover));
    mrhiResourceId c = Declared(device, sizeof(kColors));
    mrhiResourceId a = Declared(device, sizeof(kArguments));
    mrhiAccess writes[3] = {Whole(v, mrhi_accessCopyDestination),
                            Whole(c, mrhi_accessCopyDestination),
                            Whole(a, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, writes, 3);
    const mrhiAccess accesses[3] = {Whole(v, mrhi_accessVertex), Whole(c, mrhi_accessVertex),
                                    Whole(a, mrhi_accessIndirect)};
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    passDef.colorTargetCount = 1;
    passDef.accesses = accesses;
    passDef.accessCount = 3;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &passDef, &draw) == mrhi_success, "a pass");
    mrhiAccess read = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, v, 0, kCover, sizeof(kCover)) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, c, 0, kColors, sizeof(kColors)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, a, 0, kArguments, sizeof(kArguments)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 0, v, 0, sizeof(kCover)) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 1, c, 0, sizeof(kColors)) == mrhi_success &&
              mrhiPass_DrawIndirect(device, draw, a, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "drawn");
    mrhiRequestId color = ReadTarget(scene, reading);
    CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, color, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    static const uint8_t kRed[4] = {255, 0, 0, 255};
    bool red = true;
    for (int at = 0; at < 64 && s_runs; ++at)
    {
        red = red && IsNear(pixels + at * 4, kRed);
    }
    CHECK(red, "instance 2's color over the target");
    CHECK(mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Vertex buffers beside the vertex stage's own: a pipeline that reads one
// vertex buffer and asks a storage buffer's length, and one that reads
// six, over buffers set once, before the length is asked and after. Metal
// has one range of indices for them all, where the lengths lie at that of
// the sixth.
static void CheckVertexSlots(Scene* scene)
{
    enum
    {
        SLOTS = 6,
    };
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_sizedContainer;
    shaderDef.byteCount = sizeof(s_sizedContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the shader of lengths");
    mrhiVertexBufferLayout buffers[SLOTS] = {{0}};
    mrhiVertexAttribute attributes[SLOTS] = {{0}};
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        buffers[i] = (mrhiVertexBufferLayout){.stride = 4, .stepMode = mrhi_stepInstance};
        attributes[i] =
            (mrhiVertexAttribute){.buffer = i, .location = i, .format = mrhi_vertexFloat32};
    }
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexBuffers = buffers;
    def.vertexAttributes = attributes;
    mrhiGraphicsPipelineId sized = {0};
    mrhiGraphicsPipelineId six = {0};
    mrhiRequestId request = {0};
    def.vertexBufferCount = 1;
    def.vertexAttributeCount = 1;
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &sized, &request) == mrhi_success,
          "a pipeline of one vertex buffer and a length");
    def.vertexEntry = "six";
    def.vertexEntryLength = 3;
    def.vertexBufferCount = SLOTS;
    def.vertexAttributeCount = SLOTS;
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &six, &request) == mrhi_success,
          "a pipeline of six vertex buffers");
    AwaitPipelines(device, 2, 0);
    // What each vertex buffer holds, and the last once more. The first is
    // the words of the storage buffer.
    static const float kNumbers[SLOTS + 1] = {5.0f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 6.0f};
    BeginScene(scene);
    mrhiResourceId words = Declared(device, 20);
    // A buffer for each, bound whole, and the words last.
    mrhiResourceId v[SLOTS + 1] = {{0}};
    mrhiAccess writes[SLOTS + 2];
    mrhiAccess accesses[SLOTS + 2];
    for (uint32_t i = 0; i <= SLOTS; ++i)
    {
        v[i] = Declared(device, sizeof(kNumbers[i]));
        writes[i] = Whole(v[i], mrhi_accessCopyDestination);
        accesses[i] = Whole(v[i], mrhi_accessVertex);
    }
    writes[SLOTS + 1] = Whole(words, mrhi_accessCopyDestination);
    accesses[SLOTS + 1] = Whole(words, mrhi_accessStorageRead);
    mrhiPassId upload = CopyPass(device, writes, SLOTS + 2);
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.colorTargets[0] = (mrhiColorTarget){.resource = scene->t, .load = mrhi_loadClear};
    passDef.colorTargetCount = 1;
    passDef.accesses = accesses;
    passDef.accessCount = SLOTS + 2;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &passDef, &draw) == mrhi_success, "a pass");
    const mrhiAccess read = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    static const uint32_t kWords[5] = {0};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success, "an upload");
    for (uint32_t i = 0; i <= SLOTS; ++i)
    {
        CHECK(mrhiPass_WriteBuffer(device, upload, v[i], 0, &kNumbers[i], sizeof(kNumbers[i])) ==
                  mrhi_success,
              "a number");
    }
    CHECK(mrhiPass_WriteBuffer(device, upload, words, 0, kWords, sizeof(kWords)) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success,
          "uploaded");
    const mrhiBinding binding = {.resource = words, .size = MRHI_WHOLE_SIZE};
    CHECK(mrhiPass_SetGraphicsPipeline(device, draw, sized) == mrhi_success &&
              mrhiPass_SetBindings(device, draw, 0, &binding, 1) == mrhi_success,
          "the length's pipeline and buffer");
    for (uint32_t i = 0; i < SLOTS; ++i)
    {
        CHECK(mrhiPass_SetVertexBuffer(device, draw, i, v[i], 0, MRHI_WHOLE_SIZE) == mrhi_success,
              "six vertex buffers");
    }
    // The length, the six buffers, the length again, and once more after
    // the sixth buffer alone was set.
    for (uint32_t quarter = 0; quarter < 4; ++quarter)
    {
        const mrhiScissorRect rect = {quarter % 2 * 4, quarter / 2 * 4, 4, 4};
        // The last draw keeps the pipeline, so that only the buffer changes.
        CHECK(quarter == 3 || mrhiPass_SetGraphicsPipeline(
                                  device, draw, quarter == 1 ? six : sized) == mrhi_success,
              "its pipeline");
        CHECK(quarter != 3 || mrhiPass_SetVertexBuffer(device, draw, SLOTS - 1, v[SLOTS], 0,
                                                       MRHI_WHOLE_SIZE) == mrhi_success,
              "the sixth again");
        CHECK(mrhiPass_SetScissor(device, draw, &rect) == mrhi_success &&
                  mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success,
              "a quarter drawn");
    }
    CHECK(mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "drawn");
    mrhiRequestId color = ReadTarget(scene, reading);
    CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, color, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    static const uint8_t kGreen[4] = {0, 255, 0, 255};
    static const char* const kQuarters[4] = {
        "the length beside vertex buffers it does not read", "the six after the length was asked",
        "the length after the six", "the length after the sixth was set alone"};
    for (uint32_t quarter = 0; quarter < 4; ++quarter)
    {
        CHECK(!s_runs || IsNear(pixels + (quarter / 2 * 32 + quarter % 2 * 4) * 4, kGreen),
              kQuarters[quarter]);
    }
    CHECK(mrhiDestroyGraphicsPipeline(device, sized) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, six) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Whether white covers the scene's target but for what a fragment entry of
// the discards container discards: the left four columns, or the top four
// rows, which stay as the clear left them.
MRHI_NODISCARD static bool IsDiscarded(const uint8_t* pixels, bool columns)
{
    static const uint8_t kBlack[4] = {0, 0, 0, 255};
    static const uint8_t kWhite[4] = {255, 255, 255, 255};
    bool right = true;
    for (int at = 0; at < 64; ++at)
    {
        int place = columns ? at % 8 : at / 8;
        right = right && IsNear(pixels + at * 4, place < 4 ? kBlack : kWhite);
    }
    return right;
}

// Fragments a shader discards write nothing: ones that go on as helpers,
// and ones that end.
static void CheckDiscard(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_discardsContainer;
    shaderDef.byteCount = sizeof(s_discardsContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the discards shader");
    static const char* const kEntries[2] = {"demoted", "ended"};
    mrhiGraphicsPipelineId pipelines[2] = {0};
    for (int i = 0; i < 2; ++i)
    {
        mrhiGraphicsPipelineDef def = GraphicsDef(shader);
        def.fragmentEntry = kEntries[i];
        def.fragmentEntryLength = strlen(kEntries[i]);
        mrhiRequestId request = {0};
        CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipelines[i], &request) == mrhi_success,
              kEntries[i]);
    }
    AwaitPipelines(device, 2, 0);
    for (int i = 0; i < 2; ++i)
    {
        BeginScene(scene);
        mrhiPassDef passDef = mrhiDefaultPassDef();
        passDef.colorTargets[0] = (mrhiColorTarget){
            .resource = scene->t,
            .load = mrhi_loadClear,
            .clear = {0.0f, 0.0f, 0.0f, 1.0f},
        };
        passDef.colorTargetCount = 1;
        mrhiPassId draw = {0};
        CHECK(mrhiAddPass(device, &passDef, &draw) == mrhi_success, "a pass");
        mrhiAccess read = Whole(scene->t, mrhi_accessCopySource);
        mrhiPassId reading = CopyPass(device, &read, 1);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
                  mrhiPass_SetGraphicsPipeline(device, draw, pipelines[i]) == mrhi_success &&
                  mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
                  mrhiPass_End(device, draw) == mrhi_success &&
                  mrhiPass_Begin(device, reading) == mrhi_success,
              "drawn");
        mrhiRequestId color = ReadTarget(scene, reading);
        CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
        Finish(device, 1);
        uint8_t pixels[256];
        size_t size = 0;
        CHECK(mrhiRequest_TakeReadback(device, color, pixels, sizeof(pixels), &size) ==
                      mrhi_success &&
                  size == sizeof(pixels),
              "the pixels");
        CHECK(!s_runs || IsDiscarded(pixels, i == 0), "white but for the discarded fragments");
    }
    CHECK(mrhiDestroyGraphicsPipeline(device, pipelines[0]) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, pipelines[1]) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

#define RUN_PIXELS 64

// The records and the vertices of CheckIndirectRuns: a record for each
// pixel of the target, whose first vertex is that of a triangle over the
// pixel's center.
typedef struct Runs
{
    uint32_t records[RUN_PIXELS][4];
    float vertices[RUN_PIXELS * 3][4];
    float color[4];
} Runs;

static void FillRuns(Runs* runs)
{
    static const float kCorners[3][2] = {{-0.1f, -0.1f}, {0.1f, -0.1f}, {0.0f, 0.1f}};
    *runs = (Runs){.color = {0.0f, 1.0f, 0.0f, 1.0f}};
    for (uint32_t cell = 0; cell < RUN_PIXELS; ++cell)
    {
        runs->records[cell][0] = 3;
        runs->records[cell][1] = 1;
        runs->records[cell][2] = cell * 3;
        float x = ((float)(cell % 8) + 0.5f) / 4.0f - 1.0f;
        float y = 1.0f - ((float)(cell / 8) + 0.5f) / 4.0f;
        for (uint32_t i = 0; i < 3; ++i)
        {
            float* vertex = runs->vertices[cell * 3 + i];
            vertex[0] = x + kCorners[i][0];
            vertex[1] = y + kCorners[i][1];
            vertex[2] = 0.5f;
            vertex[3] = 1.0f;
        }
    }
}

// Whether a pixel is one CheckIndirectRuns draws: the first 20, every
// second to the 40th, and the last eight.
MRHI_NODISCARD static bool IsInRun(uint32_t cell)
{
    return cell < 20 || (cell < 40 && cell % 2 == 0) || cell >= 56;
}

// Single indirect draws one after another, which a driver may make in one
// call: from records that follow one another, from every second one, from
// the last backwards, and with a state set between.
static void CheckIndirectRuns(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_instancedContainer;
    shaderDef.byteCount = sizeof(s_instancedContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the instanced shader");
    static const mrhiVertexBufferLayout buffers[2] = {
        {.stride = 16}, {.stride = 16, .stepMode = mrhi_stepInstance}};
    static const mrhiVertexAttribute attributes[2] = {
        {.buffer = 0, .location = 0, .format = mrhi_vertexFloat32x4},
        {.buffer = 1, .location = 1, .format = mrhi_vertexFloat32x4},
    };
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexBuffers = buffers;
    def.vertexBufferCount = 2;
    def.vertexAttributes = attributes;
    def.vertexAttributeCount = 2;
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline that reads no number");
    AwaitPipelines(device, 1, 0);
    Runs runs;
    FillRuns(&runs);
    BeginScene(scene);
    mrhiResourceId v = Declared(device, sizeof(runs.vertices));
    mrhiResourceId c = Declared(device, sizeof(runs.color));
    mrhiResourceId a = Declared(device, sizeof(runs.records));
    const mrhiAccess writes[3] = {Whole(v, mrhi_accessCopyDestination),
                                  Whole(c, mrhi_accessCopyDestination),
                                  Whole(a, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, writes, 3);
    const mrhiAccess accesses[3] = {Whole(v, mrhi_accessVertex), Whole(c, mrhi_accessVertex),
                                    Whole(a, mrhi_accessIndirect)};
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    passDef.colorTargetCount = 1;
    passDef.accesses = accesses;
    passDef.accessCount = 3;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &passDef, &draw) == mrhi_success, "a pass");
    mrhiAccess read = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, v, 0, runs.vertices, sizeof(runs.vertices)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, c, 0, runs.color, sizeof(runs.color)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, a, 0, runs.records, sizeof(runs.records)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 0, v, 0, sizeof(runs.vertices)) ==
                  mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 1, c, 0, sizeof(runs.color)) == mrhi_success,
          "a drawing pass begun");
    const uint64_t record = sizeof(runs.records[0]);
    bool drawn = true;
    for (uint32_t cell = 0; cell < 40; ++cell)
    {
        // A state set in the middle of the first run.
        const mrhiViewport viewport = {.width = 8, .height = 8, .maxDepth = 1.0f};
        drawn = drawn &&
                (cell != 10 || mrhiPass_SetViewport(device, draw, &viewport) == mrhi_success) &&
                (!IsInRun(cell) ||
                 mrhiPass_DrawIndirect(device, draw, a, cell * record) == mrhi_success);
    }
    for (uint32_t cell = RUN_PIXELS; cell > 56; --cell)
    {
        drawn =
            drawn && mrhiPass_DrawIndirect(device, draw, a, (cell - 1) * record) == mrhi_success;
    }
    CHECK(drawn && mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "drawn");
    mrhiRequestId color = ReadTarget(scene, reading);
    CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, color, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    static const uint8_t kGreen[4] = {0, 255, 0, 255};
    static const uint8_t kBlack[4] = {0, 0, 0, 255};
    bool right = true;
    for (uint32_t cell = 0; cell < RUN_PIXELS && s_runs; ++cell)
    {
        right = right && IsNear(pixels + (size_t)cell * 4, IsInRun(cell) ? kGreen : kBlack);
    }
    CHECK(right, "each draw from its own record");
    CHECK(mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Vertex buffers across pipelines and sets: a pipeline of another stride
// reads the buffers set before it by its own, a buffer set alone leaves
// the other in place, and one set again as it stands changes nothing. A
// range may end with its last element's attributes, short of the stride,
// within its buffer and at the buffer's end.
// Each of four draws takes a quarter of the target, in a color of its own.
static void CheckVertexSets(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_instancedContainer;
    shaderDef.byteCount = sizeof(s_instancedContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the instanced shader");
    static const mrhiVertexBufferLayout buffers[2][2] = {
        {{.stride = 16}, {.stride = 16, .stepMode = mrhi_stepInstance}},
        {{.stride = 16}, {.stride = 32, .stepMode = mrhi_stepInstance}}};
    static const mrhiVertexAttribute attributes[2] = {
        {.buffer = 0, .location = 0, .format = mrhi_vertexFloat32x4},
        {.buffer = 1, .location = 1, .format = mrhi_vertexFloat32x4},
    };
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexBufferCount = 2;
    def.vertexAttributes = attributes;
    def.vertexAttributeCount = 2;
    mrhiGraphicsPipelineId pipelines[2] = {{0}};
    for (int p = 0; p < 2; ++p)
    {
        def.vertexBuffers = buffers[p];
        mrhiRequestId request = {0};
        CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipelines[p], &request) == mrhi_success,
              "a pipeline of each stride");
    }
    AwaitPipelines(device, 2, 0);
    static const float kCover[3][4] = {
        {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}};
    static const float kColors[5][4] = {{1.0f, 1.0f, 1.0f, 1.0f},
                                        {1.0f, 0.0f, 0.0f, 1.0f},
                                        {0.0f, 1.0f, 0.0f, 1.0f},
                                        {0.0f, 0.0f, 0.0f, 1.0f},
                                        {0.0f, 0.0f, 1.0f, 1.0f}};
    BeginScene(scene);
    mrhiResourceId v = Declared(device, sizeof(kCover));
    mrhiResourceId c = Declared(device, sizeof(kColors));
    mrhiAccess writes[2] = {Whole(v, mrhi_accessCopyDestination),
                            Whole(c, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, writes, 2);
    const mrhiAccess accesses[2] = {Whole(v, mrhi_accessVertex), Whole(c, mrhi_accessVertex)};
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    passDef.colorTargetCount = 1;
    passDef.accesses = accesses;
    passDef.accessCount = 2;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &passDef, &draw) == mrhi_success, "a pass");
    mrhiAccess read = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, v, 0, kCover, sizeof(kCover)) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, c, 0, kColors, sizeof(kColors)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
    static const mrhiScissorRect kQuarters[4] = {
        {0, 0, 4, 4}, {4, 0, 4, 4}, {0, 4, 4, 4}, {4, 4, 4, 4}};
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipelines[0]) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 0, v, 0, sizeof(kCover)) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 1, c, 0, 48) == mrhi_success &&
              mrhiPass_SetScissor(device, draw, &kQuarters[0]) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 1) == mrhi_success,
          "instance 1 at a stride of 16, red");
    CHECK(mrhiPass_SetGraphicsPipeline(device, draw, pipelines[1]) == mrhi_success &&
              mrhiPass_SetScissor(device, draw, &kQuarters[1]) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 1) == mrhi_success,
          "instance 1 at a stride of 32, green");
    CHECK(mrhiPass_SetVertexBuffer(device, draw, 1, c, 64, 16) == mrhi_success &&
              mrhiPass_SetScissor(device, draw, &kQuarters[2]) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success,
          "the colors alone from the fifth, blue");
    CHECK(mrhiPass_SetVertexBuffer(device, draw, 1, c, 0, sizeof(kColors)) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 0, v, 0, sizeof(kCover)) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipelines[0]) == mrhi_success &&
              mrhiPass_SetVertexBuffer(device, draw, 1, c, 0, sizeof(kColors)) == mrhi_success &&
              mrhiPass_SetScissor(device, draw, &kQuarters[3]) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success,
          "the first again, set twice, white");
    CHECK(mrhiPass_Begin(device, reading) == mrhi_success, "begun");
    mrhiRequestId color = ReadTarget(scene, reading);
    CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, color, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    static const uint8_t kWanted[4][4] = {
        {255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}};
    bool same = true;
    for (int at = 0; at < 64 && s_runs; ++at)
    {
        same = same && IsNear(pixels + at * 4, kWanted[at / 32 * 2 + at % 8 / 4]);
    }
    CHECK(same, "each quarter in its draw's color");
    CHECK(mrhiDestroyGraphicsPipeline(device, pipelines[0]) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, pipelines[1]) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// The words a container's compute entry "cs" writes at most.
#define MOST_WORDS 8

// Dispatches one workgroup of the entry "cs" of a container, and checks the
// words it writes to its one buffer against those wanted.
static void CheckWords(mrhiDevice* device, const uint8_t* container, size_t containerBytes,
                       const uint32_t* wanted, uint32_t count, const char* what)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = container;
    shaderDef.byteCount = containerBytes;
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader of words");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline of words");
    AwaitPipelines(device, 1, 0);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    size_t bytes = count * sizeof(uint32_t);
    mrhiResourceId output = Declared(device, bytes);
    const mrhiAccess write = Whole(output, mrhi_accessStorageWrite);
    mrhiPassId dispatch = CopyPass(device, &write, 1);
    const mrhiAccess source = Whole(output, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &source, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const mrhiBinding binding = {.slot = 0, .resource = output, .size = MRHI_WHOLE_SIZE};
    mrhiRequestId result = {0};
    CHECK(mrhiPass_Begin(device, dispatch) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, dispatch, pipeline) == mrhi_success &&
              mrhiPass_SetBindings(device, dispatch, 0, &binding, 1) == mrhi_success &&
              mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, dispatch) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, output, 0, bytes, &result) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "dispatched and read");
    Finish(device, 1);
    uint32_t got[MOST_WORDS] = {0};
    size_t taken = 0;
    CHECK(count <= MOST_WORDS &&
              mrhiRequest_TakeReadback(device, result, got, sizeof(got), &taken) == mrhi_success &&
              taken == bytes,
          "read back");
    for (uint32_t i = 0; s_runs && i < count; ++i)
    {
        if (got[i] != wanted[i])
        {
            printf("word %u: %#x, wanted %#x\n", i, got[i], wanted[i]);
        }
        CHECK(got[i] == wanted[i], what);
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// A shader's own functions run where the driver's language has others of
// their names: with 0.25 and the like, each of the container's gives a
// value its namesake in HLSL or Metal does not.
static void CheckNames(mrhiDevice* device)
{
    // The bits of 0.25 * 12, of 0.25 - 1 * 2 and of 0.25 - 2 * 3, then
    // 9 - 2, 7 * 10, the bits of 0.25 and four times 0.25 * 20.
    static const uint32_t kWanted[7] = {0x40400000u, 0xBFE00000u, 0xC0B80000u, 7,
                                        70,          0x3E800000u, 20};
    CheckWords(device, s_namesContainer, sizeof(s_namesContainer), kWanted, 7,
               "the shader's own function");
}

// A value read from a private or a workgroup variable stays what it was
// when a function the shader calls changes the variable: each word is a
// hundred times the value from before the call, and the 1 the call gives.
static void CheckLateLoads(mrhiDevice* device)
{
    // The private variable is 3 at first, the workgroup's 4 and 5, and each
    // word's call adds 5 to all three.
    static const uint32_t kWanted[8] = {301, 901, 1501, 1801, 2301, 2901, 3301, 4001};
    CheckWords(device, s_late_loadsContainer, sizeof(s_late_loadsContainer), kWanted, 8,
               "a value from before the call");
}

// The depths two parts of a texture are cleared to, and what they make of
// a color of 8 bits.
static const float s_depths[2] = {0.6f, 0.2f};
static const uint8_t s_depthReds[2] = {153, 51};

// Adds the passes that clear the two mips or the two layers of a depth
// texture.
static void ClearParts(mrhiDevice* device, mrhiResourceId depth, bool layers, bool stencil)
{
    for (uint32_t part = 0; part < 2; ++part)
    {
        mrhiPassDef clear = mrhiDefaultPassDef();
        clear.depthTarget = (mrhiDepthTarget){
            .resource = depth,
            .mip = layers ? 0 : part,
            .layer = layers ? part : 0,
            .depthLoad = mrhi_loadClear,
            .clearDepth = s_depths[part],
            .stencilLoad = stencil ? mrhi_loadClear : mrhi_loadKeep,
        };
        mrhiPassId pass = {0};
        CHECK(mrhiAddPass(device, &clear, &pass) == mrhi_success, "a part cleared");
    }
}

// The parts of a depth texture from the first given on, its mips or layers.
static mrhiTextureRange PartsOf(bool layers, uint32_t first, uint32_t count)
{
    return (mrhiTextureRange){
        .aspect = mrhi_aspectDepthOnly,
        .baseMip = layers ? 0 : first,
        .mipCount = layers ? 1 : count,
        .baseLayer = layers ? first : 0,
        .layerCount = layers ? count : 1,
    };
}

// A pipeline that draws a depth shader into a color target, beside a depth
// target of a format or none.
static mrhiGraphicsPipelineId MakeDepthReader(mrhiDevice* device, mrhiShaderId shader,
                                              mrhiFormat format)
{
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.depthStencilFormat = format;
    def.depthCompare = mrhi_compareAlways;
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline that reads depth");
    AwaitPipelines(device, 1, 0);
    return pipeline;
}

// A pipeline of the free container's: "early", which writes depth alone, or
// "late", which draws where the depth is equal.
static mrhiGraphicsPipelineId MakeFreeDraw(mrhiDevice* device, mrhiShaderId shader, bool late)
{
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.vertexEntry = late ? "late" : "early";
    def.vertexEntryLength = late ? 4 : 5;
    def.fragmentEntry = late ? "fs" : nullptr;
    def.fragmentEntryLength = late ? 2 : 0;
    def.colorTargetCount = late ? 1 : 0;
    def.depthStencilFormat = mrhi_formatDepth32Float;
    def.depthWrite = !late;
    def.depthCompare = late ? mrhi_compareEqual : mrhi_compareAlways;
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline of free math");
    AwaitPipelines(device, 1, 0);
    return pipeline;
}

// Two entries of a container whose float math is free compute one position,
// marked invariant, the second beside a value made of the same terms: a pass
// draws the first's depth over the whole target, and another draws the second
// where the depth is equal, which is everywhere.
static void CheckInvariantPosition(mrhiDevice* device)
{
    enum
    {
        SIZE = 64,
        VERTICES = 16 * 16 * 6,
    };
    // A turn by some 30 degrees and twice the size, then the depth's slopes.
    static const float kRoot[8] = {0.8660254f, 0.5f,    2.0f,    0.013f,
                                   0.0519f,    0.0713f, 0.0207f, 0.5003f};
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_freeContainer;
    shaderDef.byteCount = sizeof(s_freeContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the shader");
    const mrhiGraphicsPipelineId pipelines[2] = {MakeFreeDraw(device, shader, false),
                                                 MakeFreeDraw(device, shader, true)};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.width = SIZE;
    def.height = SIZE;
    def.format = mrhi_formatDepth32Float;
    mrhiResourceId depth = {0};
    mrhiResourceId color = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareTexture(device, &def, &depth) == mrhi_success,
          "a frame and its depth");
    def.format = mrhi_formatRgba8Unorm;
    CHECK(mrhiDeclareTexture(device, &def, &color) == mrhi_success, "a target");
    mrhiPassId passes[2] = {{0}};
    for (uint32_t i = 0; i < 2; ++i)
    {
        mrhiPassDef draw = mrhiDefaultPassDef();
        draw.depthTarget = (mrhiDepthTarget){.resource = depth,
                                             .depthLoad = i == 0 ? mrhi_loadClear : mrhi_loadKeep};
        draw.colorTargets[0] = (mrhiColorTarget){.resource = color, .load = mrhi_loadClear};
        draw.colorTargetCount = i;
        CHECK(mrhiAddPass(device, &draw, &passes[i]) == mrhi_success, "a pass that draws");
    }
    const mrhiAccess copied = Whole(color, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &copied, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < 2; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                  mrhiPass_SetGraphicsPipeline(device, passes[i], pipelines[i]) == mrhi_success &&
                  mrhiPass_SetRootBlock(device, passes[i], 0, kRoot, sizeof(kRoot)) ==
                      mrhi_success &&
                  mrhiPass_Draw(device, passes[i], VERTICES, 1, 0, 0) == mrhi_success &&
                  mrhiPass_End(device, passes[i]) == mrhi_success,
              "drawn");
    }
    mrhiRequestId pixels = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = color},
                                   &(mrhiExtent3d){SIZE, SIZE, 1}, &pixels) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read back");
    Finish(device, 1);
    static uint8_t image[SIZE * SIZE * 4];
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &taken) == mrhi_success &&
              taken == sizeof(image),
          "the target");
    uint32_t apart = 0;
    for (uint32_t p = 0; p < SIZE * SIZE; ++p)
    {
        const uint8_t kGreen[4] = {0, 255, 0, 255};
        apart += memcmp(&image[p * 4], kGreen, 4) == 0 ? 0 : 1;
    }
    CHECK(!s_runs || apart == 0, "both entries land every pixel on the same depth");
    CHECK(mrhiDestroyGraphicsPipeline(device, pipelines[0]) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, pipelines[1]) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// What a kernel of a container finds of the values it is given: a NaN, an
// infinity, 1, 1e8, 0 and 0.5.
typedef struct FloatsFound
{
    uint32_t given[6];
    uint32_t nans;
    uint32_t infinities;
    uint32_t sum;
    uint32_t made;
    uint32_t spare[2];
} FloatsFound;

static FloatsFound LookAtFloats(mrhiDevice* device, const uint8_t* bytes, size_t count)
{
    mrhiShaderId shader = {0};
    const mrhiComputePipelineId pipeline = MakeTables(device, bytes, count, &shader);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = sizeof(FloatsFound);
    mrhiResourceId values = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &values) == mrhi_success,
          "a frame and its values");
    const mrhiAccess uses[3] = {Whole(values, mrhi_accessCopyDestination),
                                Whole(values, mrhi_accessStorageReadWrite),
                                Whole(values, mrhi_accessCopySource)};
    mrhiPassId passes[3] = {{0}};
    for (int i = 0; i < 3; ++i)
    {
        passes[i] = CopyPass(device, &uses[i], 1);
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    static const FloatsFound kGiven = {
        .given = {0x7FC00000u, 0x7F800000u, 0x3F800000u, 0x4CBEBC20u, 0u, 0x3F000000u}};
    const mrhiBinding binding = {.resource = values, .size = MRHI_WHOLE_SIZE};
    mrhiRequestId request = {0};
    CHECK(mrhiPass_Begin(device, passes[0]) == mrhi_success &&
              mrhiPass_WriteBuffer(device, passes[0], values, 0, &kGiven, sizeof(kGiven)) ==
                  mrhi_success &&
              mrhiPass_End(device, passes[0]) == mrhi_success &&
              mrhiPass_Begin(device, passes[1]) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, passes[1], pipeline) == mrhi_success &&
              mrhiPass_SetBindings(device, passes[1], 0, &binding, 1) == mrhi_success &&
              mrhiPass_Dispatch(device, passes[1], 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, passes[1]) == mrhi_success &&
              mrhiPass_Begin(device, passes[2]) == mrhi_success &&
              mrhiPass_ReadBuffer(device, passes[2], values, 0, sizeof(kGiven), &request) ==
                  mrhi_success &&
              mrhiPass_End(device, passes[2]) == mrhi_success,
          "looked at");
    Finish(device, 1);
    FloatsFound found = {0};
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, &found, sizeof(found), &taken) ==
                  mrhi_success &&
              taken == sizeof(found),
          "what it found");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
    return found;
}

// A container whose float math is free: its invariant positions agree. A kernel
// of it finds the NaN and the infinity it is given and those it makes, where
// their terms are marked precise, on Metal and Direct3D 12, and on Metal a NaN
// it makes without the mark; Vulkan and WebGPU promise neither value. The same
// kernel in exact math needs no mark on either, and keeps the order of a sum.
static void CheckFreeMath(mrhiDevice* device, mrhiDriverKind driver)
{
    const bool kept = driver == mrhi_driverMetal || driver == mrhi_driverD3d12;
    CheckInvariantPosition(device);
    FloatsFound found =
        LookAtFloats(device, s_free_kernelContainer, sizeof(s_free_kernelContainer));
    CHECK(!s_runs || !kept || (found.nans == 0x101 && found.infinities == 0x202),
          "the NaN and the infinity given to free math");
    CHECK(!s_runs || !kept || (found.made & 63) == 63, "those that free math makes");
    CHECK(!s_runs || driver != mrhi_driverMetal || (found.made & 64) != 0,
          "the NaN that free math makes without the mark");
    // (1 + 1e8) - 1e8: 0 as written, 1 regrouped.
    CHECK(!s_runs || found.sum == 0 || found.sum == 0x3F800000u, "a sum in either order");
    found = LookAtFloats(device, s_exact_kernelContainer, sizeof(s_exact_kernelContainer));
    CHECK(!s_runs || !kept || (found.nans == 0x10101 && found.infinities == 0x202),
          "the NaN and the infinity given to exact math");
    CHECK(!s_runs || !kept || found.made == 127, "those that exact math makes");
    CHECK(!s_runs || !kept || found.sum == 0, "a sum in the order it is written");
}

// Three passes in a row that sample the second mip or layer of a depth
// texture: one with no depth target, which leaves a stencil plane as it
// was; one that tests the first part without writing it; and one that does
// so and samples both parts through one access and the second through
// another too. All that a pass samples of its depth target's texture is
// read as the target is, and no pass writes the target at its end, which
// the next would have to wait for. Each read finds the depth its part was
// cleared to.
static void CheckDepthReads(mrhiDevice* device, mrhiFormat format, bool layers)
{
    enum
    {
        SIZE = 8,
        PASSES = 3,
    };
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_depth_readContainer;
    shaderDef.byteCount = sizeof(s_depth_readContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the shader");
    const mrhiGraphicsPipelineId pipelines[2] = {MakeDepthReader(device, shader, mrhi_formatNone),
                                                 MakeDepthReader(device, shader, format)};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.width = SIZE;
    def.height = SIZE;
    def.format = format;
    def.mipLevels = layers ? 1 : 2;
    def.kind = layers ? mrhi_texture2dArray : mrhi_texture2d;
    def.depthOrLayers = layers ? 2 : 1;
    mrhiResourceId depth = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareTexture(device, &def, &depth) == mrhi_success,
          "a frame and its depth");
    ClearParts(device, depth, layers, format == mrhi_formatDepthStencil);
    def = mrhiDefaultTextureDef();
    def.width = SIZE;
    def.height = SIZE;
    def.format = mrhi_formatRgba8Unorm;
    const mrhiAccess samples[2] = {
        {.resource = depth, .kind = mrhi_accessSampled, .range = PartsOf(layers, 1, 1)},
        {.resource = depth, .kind = mrhi_accessSampled, .range = PartsOf(layers, 0, 2)},
    };
    mrhiResourceId colors[PASSES] = {{0}};
    mrhiPassId passes[PASSES] = {{0}};
    mrhiAccess copies[PASSES];
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        CHECK(mrhiDeclareTexture(device, &def, &colors[i]) == mrhi_success, "a target");
        copies[i] = Whole(colors[i], mrhi_accessCopySource);
        mrhiPassDef draw = mrhiDefaultPassDef();
        draw.colorTargets[0] = (mrhiColorTarget){.resource = colors[i], .load = mrhi_loadClear};
        draw.colorTargetCount = 1;
        draw.accesses = samples;
        draw.accessCount = i == 2 ? 2 : 1;
        if (i > 0)
        {
            draw.depthTarget = (mrhiDepthTarget){.resource = depth, .readOnly = true};
        }
        CHECK(mrhiAddPass(device, &draw, &passes[i]) == mrhi_success, "depth sampled");
    }
    mrhiPassId read = CopyPass(device, copies, PASSES);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        bool drawn = mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                     mrhiPass_SetGraphicsPipeline(device, passes[i], pipelines[i == 0 ? 0 : 1]) ==
                         mrhi_success;
        // The right half shows the second part, the left half too but where
        // the pass samples the first.
        for (uint32_t half = 0; half < 2; ++half)
        {
            const mrhiBinding view = {.resource = depth,
                                      .range = PartsOf(layers, i == 2 && half == 0 ? 0 : 1, 1)};
            const mrhiScissorRect rect = {.x = half * SIZE / 2, .width = SIZE / 2, .height = SIZE};
            drawn = drawn && mrhiPass_SetScissor(device, passes[i], &rect) == mrhi_success &&
                    mrhiPass_SetBindings(device, passes[i], 0, &view, 1) == mrhi_success &&
                    mrhiPass_Draw(device, passes[i], 3, 1, 0, 0) == mrhi_success;
        }
        CHECK(drawn && mrhiPass_End(device, passes[i]) == mrhi_success, "both halves drawn");
    }
    mrhiRequestId results[PASSES] = {{0}};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success, "read back");
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        CHECK(mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = colors[i]},
                                   &(mrhiExtent3d){SIZE, SIZE, 1}, &results[i]) == mrhi_success,
              "a target");
    }
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, PASSES);
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        uint8_t expected[SIZE * SIZE * 4];
        for (uint32_t p = 0; p < SIZE * SIZE; ++p)
        {
            bool first = i == 2 && p % SIZE < SIZE / 2;
            const uint8_t pixel[4] = {s_depthReds[first ? 0 : 1], 0, 0, 255};
            memcpy(&expected[p * 4], pixel, sizeof(pixel));
        }
        CHECK(Taken(device, results[i], expected, sizeof(expected)), "the depth each part holds");
    }
    CHECK(mrhiDestroyGraphicsPipeline(device, pipelines[0]) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, pipelines[1]) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Reads both layers of a depth texture through a heap, whose entries are
// written once, for whatever pass reads them: beside the first layer as a
// read-only depth target, and in a pass with none. Needs heaps of sampled
// textures, which MAUL_RHI_REQUIRE_BINDLESS requires of every native
// adapter.
static void CheckHeapDepth(mrhiInstance* instance, mrhiAdapterId adapter, bool native,
                           mrhiFormat format)
{
    enum
    {
        SIZE = 4,
        PASSES = 2,
    };
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "features");
    if (!features.bindlessSampling)
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_BINDLESS");
        CHECK(!native || required == nullptr || required[0] == '\0', "bindless heaps, required");
        return;
    }
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    deviceDef.features.bindlessSampling = true;
    deviceDef.limits.heapSize = 16;
    deviceDef.limits.samplerHeapSize = 4;
    LABEL(deviceDef, "heap depth");
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &request) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success,
          "a device");
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_depth_heapContainer;
    shaderDef.byteCount = sizeof(s_depth_heapContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the shader");
    const mrhiGraphicsPipelineId pipelines[PASSES] = {
        MakeDepthReader(device, shader, format), MakeDepthReader(device, shader, mrhi_formatNone)};
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.width = SIZE;
    def.height = SIZE;
    def.format = format;
    def.kind = mrhi_texture2dArray;
    def.depthOrLayers = 2;
    def.usage = mrhi_textureRenderTarget | mrhi_textureSampled;
    mrhiTextureId texture = {0};
    mrhiHeapDef heapDef = mrhiDefaultHeapDef();
    heapDef.entries = 16;
    heapDef.samplers = 4;
    mrhiHeapId heap = {0};
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success &&
              mrhiCreateHeap(device, &heapDef, &heap) == mrhi_success,
          "a depth texture and a heap");
    // The layers' places in the heap, by index.
    const uint32_t places[4] = {5, 2, 0, 0};
    for (uint32_t layer = 0; layer < 2; ++layer)
    {
        mrhiViewDef viewDef = mrhiDefaultViewDef();
        viewDef.texture = texture;
        viewDef.kind = mrhi_texture2d;
        viewDef.aspect = mrhi_aspectDepthOnly;
        viewDef.baseLayer = layer;
        viewDef.layerCount = 1;
        mrhiViewId view = {0};
        CHECK(mrhiCreateView(device, &viewDef, &view) == mrhi_success, "a layer's view");
        const mrhiHeapEntry entry = {.kind = mrhi_heapSampledTexture, .view = view};
        CHECK(mrhiHeap_SetEntry(device, heap, places[layer], &entry) == mrhi_success, "its entry");
    }
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId depth = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &depth) == mrhi_success,
          "a frame and its depth");
    ClearParts(device, depth, true, format == mrhi_formatDepthStencil);
    def = mrhiDefaultTextureDef();
    def.width = SIZE;
    def.height = SIZE;
    def.format = mrhi_formatRgba8Unorm;
    const mrhiAccess sampled = {
        .resource = depth, .kind = mrhi_accessSampled, .range = PartsOf(true, 0, 2)};
    mrhiResourceId colors[PASSES] = {{0}};
    mrhiPassId passes[PASSES] = {{0}};
    mrhiAccess copies[PASSES];
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        CHECK(mrhiDeclareTexture(device, &def, &colors[i]) == mrhi_success, "a target");
        copies[i] = Whole(colors[i], mrhi_accessCopySource);
        mrhiPassDef draw = mrhiDefaultPassDef();
        draw.colorTargets[0] = (mrhiColorTarget){.resource = colors[i], .load = mrhi_loadClear};
        draw.colorTargetCount = 1;
        draw.accesses = &sampled;
        draw.accessCount = 1;
        draw.heap = heap;
        if (i == 0)
        {
            draw.depthTarget = (mrhiDepthTarget){.resource = depth, .readOnly = true};
        }
        CHECK(mrhiAddPass(device, &draw, &passes[i]) == mrhi_success, "depth through the heap");
    }
    mrhiPassId read = CopyPass(device, copies, PASSES);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                  mrhiPass_SetGraphicsPipeline(device, passes[i], pipelines[i]) == mrhi_success &&
                  mrhiPass_SetRootBlock(device, passes[i], 0, places, sizeof(places)) ==
                      mrhi_success &&
                  mrhiPass_Draw(device, passes[i], 3, 1, 0, 0) == mrhi_success &&
                  mrhiPass_End(device, passes[i]) == mrhi_success,
              "drawn");
    }
    mrhiRequestId results[PASSES] = {{0}};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success, "read back");
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        CHECK(mrhiPass_ReadTexture(device, read, &(mrhiTextureCopy){.resource = colors[i]},
                                   &(mrhiExtent3d){SIZE, SIZE, 1}, &results[i]) == mrhi_success,
              "a target");
    }
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, PASSES);
    uint8_t expected[SIZE * SIZE * 4];
    for (uint32_t p = 0; p < SIZE * SIZE; ++p)
    {
        const uint8_t pixel[4] = {s_depthReds[0], s_depthReds[1], 0, 255};
        memcpy(&expected[p * 4], pixel, sizeof(pixel));
    }
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        CHECK(Taken(device, results[i], expected, sizeof(expected)), "the depth each layer holds");
    }
    mrhiDestroyDevice(device);
}

// The relay's lanes and steps, the words of a lane, and the workgroups that
// write them.
#define RELAY_LANES  4
#define RELAY_STEPS  12
#define RELAY_WORDS  4096
#define RELAY_GROUPS (RELAY_WORDS / 64)

// Dispatches of one pass that hand words on: each lane has a range of two
// buffers, and each step reads a lane's words from one and writes them plus
// one to the other, or every third step adds one in place, where no change
// of a buffer's state orders it. So a step's dispatches may overlap one
// another, all reading one buffer more, but none may start before the
// lane's last step has ended. The pipeline is set only where another is
// needed, so between two steps from one buffer to the other the table alone
// tells that both are used otherwise. Every other dispatch takes its counts
// from a buffer.
static void CheckRelay(mrhiDevice* device)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_relayContainer;
    shaderDef.byteCount = sizeof(s_relayContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId pipelines[2] = {{0}};
    mrhiRequestId request = {0};
    CHECK(MakeCompute(device, &def, &pipelines[0], &request) == mrhi_success, "a pipeline");
    def.entry = "in_place";
    def.entryLength = 8;
    CHECK(MakeCompute(device, &def, &pipelines[1], &request) == mrhi_success, "one in place");
    AwaitPipelines(device, 2, 0);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    const uint64_t laneBytes = RELAY_WORDS * sizeof(uint32_t);
    const uint64_t bytes = RELAY_LANES * laneBytes;
    mrhiResourceId words[2] = {Declared(device, bytes), Declared(device, bytes)};
    mrhiResourceId steps = Declared(device, 16);
    mrhiResourceId counts = Declared(device, 12);
    const mrhiAccess uploads[4] = {
        Whole(words[0], mrhi_accessCopyDestination), Whole(words[1], mrhi_accessCopyDestination),
        Whole(steps, mrhi_accessCopyDestination), Whole(counts, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, uploads, 4);
    const mrhiAccess uses[4] = {
        Whole(words[0], mrhi_accessStorageReadWrite), Whole(words[1], mrhi_accessStorageReadWrite),
        Whole(steps, mrhi_accessStorageRead), Whole(counts, mrhi_accessIndirect)};
    mrhiPassId relay = CopyPass(device, uses, 4);
    mrhiResourceId last = words[(RELAY_STEPS - RELAY_STEPS / 3) % 2];
    const mrhiAccess source = Whole(last, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &source, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t work[4] = {400, 0, 0, 0};
    const uint32_t groups[3] = {RELAY_GROUPS, 1, 1};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_ClearBuffer(device, upload, words[0], 0, bytes) == mrhi_success &&
              mrhiPass_ClearBuffer(device, upload, words[1], 0, bytes) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, steps, 0, work, sizeof(work)) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, counts, 0, groups, sizeof(groups)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "both buffers cleared, the counts written");
    bool dispatched = mrhiPass_Begin(device, relay) == mrhi_success;
    for (uint32_t i = 0; i < RELAY_STEPS * RELAY_LANES; ++i)
    {
        uint32_t step = i / RELAY_LANES;
        // The lanes in another order each step.
        uint64_t at = (i * 3 + step) % RELAY_LANES * laneBytes;
        // Which buffer the steps before left the words in, and which this
        // one writes.
        uint32_t held = (step - step / 3) % 2;
        uint32_t written = step % 3 == 2 ? held : 1 - held;
        bool changes = i % RELAY_LANES == 0 && step % 3 != 1;
        const mrhiBinding bindings[3] = {
            {.slot = 0, .resource = words[1 - written], .offset = at, .size = laneBytes},
            {.slot = 1, .resource = words[written], .offset = at, .size = laneBytes},
            {.slot = 2, .resource = steps, .size = MRHI_WHOLE_SIZE},
        };
        dispatched =
            dispatched &&
            (!changes || mrhiPass_SetComputePipeline(
                             device, relay, pipelines[step % 3 == 2 ? 1 : 0]) == mrhi_success) &&
            mrhiPass_SetBindings(device, relay, 0, bindings, 3) == mrhi_success &&
            (i % 2 == 0 ? mrhiPass_Dispatch(device, relay, RELAY_GROUPS, 1, 1)
                        : mrhiPass_DispatchIndirect(device, relay, counts, 0)) == mrhi_success;
    }
    CHECK(dispatched && mrhiPass_End(device, relay) == mrhi_success, "handed on");
    mrhiRequestId result = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, last, 0, bytes, &result) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 1);
    static uint32_t s_got[RELAY_LANES * RELAY_WORDS];
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, result, s_got, sizeof(s_got), &taken) == mrhi_success &&
              taken == sizeof(s_got),
          "read back");
    uint32_t wrong = 0;
    for (uint32_t i = 0; s_runs && i < RELAY_LANES * RELAY_WORDS; ++i)
    {
        wrong += s_got[i] != RELAY_STEPS ? 1 : 0;
    }
    if (wrong != 0)
    {
        printf("%u of %u words read before they were written\n", wrong, RELAY_LANES * RELAY_WORDS);
    }
    CHECK(wrong == 0, "every step after the one it reads");
    CHECK(mrhiDestroyComputePipeline(device, pipelines[0]) == mrhi_success &&
              mrhiDestroyComputePipeline(device, pipelines[1]) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// The cells of the culled draw: 4 by 4 of 2 by 2 pixels, and which of
// them the compute pass keeps, a bit each.
#define CELLS 16
#define KEPT  0x9d2bu

// What a frame of CheckCulledDraw works on.
typedef struct Culled
{
    mrhiResourceId alive;
    mrhiResourceId listed;
    mrhiResourceId arguments;
    mrhiResourceId places;
    mrhiResourceId indices;
    mrhiResourceId colors;
    mrhiResourceId blues;
} Culled;

static mrhiResourceId DeclaredCells(mrhiDevice* device, mrhiFormat format)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = format;
    def.width = 4;
    def.height = 4;
    mrhiResourceId texture = {0};
    CHECK(mrhiDeclareTexture(device, &def, &texture) == mrhi_success, "a declared texture");
    return texture;
}

// Uploads the cells: each one's mark, place, color and blue, the draw's
// indices, and its arguments with no instances.
static void UploadCells(mrhiDevice* device, const Culled* culled, mrhiPassId upload)
{
    uint32_t alive[CELLS];
    uint32_t places[CELLS][2];
    uint8_t colors[CELLS][4];
    uint32_t blues[CELLS];
    for (uint32_t i = 0; i < CELLS; ++i)
    {
        alive[i] = KEPT >> i & 1;
        places[i][0] = i % 4;
        places[i][1] = i / 4;
        colors[i][0] = (uint8_t)(15 + 16 * i);
        colors[i][1] = (uint8_t)(255 - 16 * i);
        colors[i][2] = 0;
        colors[i][3] = 255;
        blues[i] = 100 + i;
    }
    static const uint16_t kIndices[6] = {0, 1, 2, 2, 1, 3};
    static const uint32_t kArguments[5] = {6, 0, 0, 0, 0};
    const mrhiTexelLayout layout = {.bytesPerRow = 16, .rowsPerImage = 4};
    const mrhiExtent3d extent = {4, 4, 1};
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, culled->alive, 0, alive, sizeof(alive)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, culled->places, 0, places, sizeof(places)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, culled->indices, 0, kIndices,
                                   sizeof(kIndices)) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, culled->arguments, 0, kArguments,
                                   sizeof(kArguments)) == mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &(mrhiTextureCopy){.resource = culled->colors},
                                    colors, sizeof(colors), &layout, &extent) == mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &(mrhiTextureCopy){.resource = culled->blues},
                                    blues, sizeof(blues), &layout, &extent) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
}

// Dispatches the culling, then draws what it kept.
static void RecordCulledDraw(const Scene* scene, const Culled* culled, mrhiPassId cull,
                             mrhiPassId draw, mrhiComputePipelineId compute,
                             mrhiGraphicsPipelineId graphics)
{
    mrhiDevice* device = scene->device;
    const mrhiBinding culling[3] = {
        {.slot = 0, .resource = culled->alive, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = culled->listed, .size = MRHI_WHOLE_SIZE},
        {.slot = 2, .resource = culled->arguments, .size = MRHI_WHOLE_SIZE},
    };
    CHECK(mrhiPass_Begin(device, cull) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, cull, compute) == mrhi_success &&
              mrhiPass_SetBindings(device, cull, 0, culling, 3) == mrhi_success &&
              mrhiPass_Dispatch(device, cull, CELLS / 4, 1, 1) == mrhi_success &&
              mrhiPass_End(device, cull) == mrhi_success,
          "culled");
    const mrhiBinding drawing[5] = {
        {.slot = 0, .resource = culled->listed, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = culled->places, .size = MRHI_WHOLE_SIZE},
        {.slot = 2, .resource = culled->colors, .range = {.mipCount = 1, .layerCount = 1}},
        {.slot = 3, .sampler = scene->sampler},
        {.slot = 4, .resource = culled->blues, .range = {.mipCount = 1, .layerCount = 1}},
    };
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, graphics) == mrhi_success &&
              mrhiPass_SetBindings(device, draw, 0, drawing, 5) == mrhi_success &&
              mrhiPass_SetIndexBuffer(device, draw, culled->indices, mrhi_indexUint16, 0,
                                      MRHI_WHOLE_SIZE) == mrhi_success &&
              mrhiPass_DrawIndexedIndirect(device, draw, culled->arguments, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success,
          "drawn");
}

// Whether each pixel shows its cell's color where the cell was kept, and
// the clear color where it was not.
static bool AreCellsDrawn(const uint8_t* pixels)
{
    static const uint8_t kClear[4] = {0, 0, 0, 255};
    for (uint32_t at = 0; at < 64; ++at)
    {
        uint32_t cell = at / 16 * 4 + at % 8 / 2;
        const uint8_t kept[4] = {(uint8_t)(15 + 16 * cell), (uint8_t)(255 - 16 * cell),
                                 (uint8_t)(100 + cell), 255};
        if (!IsNear(pixels + (size_t)at * 4, (KEPT >> cell & 1) != 0 ? kept : kClear))
        {
            return false;
        }
    }
    return true;
}

// A draw a compute pass culls, as a program draws grass or trees: the
// pass lists the cells it keeps in a storage buffer and counts them in
// the instances of an indirect draw's arguments. The draw's vertex stage
// reads the list and the cells' places from storage buffers, samples
// their colors from a texture and reads their blue from a storage
// texture, all of which WebGPU lets a vertex stage do by default.
static void CheckCulledDraw(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_cullingContainer;
    shaderDef.byteCount = sizeof(s_cullingContainer);
    mrhiShaderId culling = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &culling) == mrhi_success, "the culling shader");
    shaderDef.bytes = s_culledContainer;
    shaderDef.byteCount = sizeof(s_culledContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the culled shader");
    mrhiComputePipelineDef computeDef = mrhiDefaultComputePipelineDef();
    computeDef.shader = culling;
    computeDef.entry = "cs";
    computeDef.entryLength = 2;
    mrhiGraphicsPipelineDef graphicsDef = GraphicsDef(shader);
    mrhiComputePipelineId compute = {0};
    mrhiGraphicsPipelineId graphics = {0};
    mrhiRequestId requests[2] = {0};
    CHECK(mrhiCreateComputePipeline(device, &computeDef, &compute, &requests[0]) == mrhi_success &&
              mrhiCreateGraphicsPipeline(device, &graphicsDef, &graphics, &requests[1]) ==
                  mrhi_success,
          "a culling and a drawing pipeline");
    AwaitPipelines(device, 2, 0);
    BeginScene(scene);
    const Culled culled = {
        .alive = Declared(device, CELLS * 4),
        .listed = Declared(device, CELLS * 4),
        .arguments = Declared(device, 20),
        .places = Declared(device, CELLS * 8),
        .indices = Declared(device, 12),
        .colors = DeclaredCells(device, mrhi_formatRgba8Unorm),
        .blues = DeclaredCells(device, mrhi_formatR32Uint),
    };
    const mrhiAccess uploads[6] = {Whole(culled.alive, mrhi_accessCopyDestination),
                                   Whole(culled.arguments, mrhi_accessCopyDestination),
                                   Whole(culled.places, mrhi_accessCopyDestination),
                                   Whole(culled.indices, mrhi_accessCopyDestination),
                                   Whole(culled.colors, mrhi_accessCopyDestination),
                                   Whole(culled.blues, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, uploads, 6);
    const mrhiAccess culls[3] = {Whole(culled.alive, mrhi_accessStorageRead),
                                 Whole(culled.listed, mrhi_accessStorageWrite),
                                 Whole(culled.arguments, mrhi_accessStorageReadWrite)};
    mrhiPassId cull = CopyPass(device, culls, 3);
    const mrhiAccess draws[6] = {
        Whole(culled.listed, mrhi_accessStorageRead), Whole(culled.places, mrhi_accessStorageRead),
        Whole(culled.colors, mrhi_accessSampled),     Whole(culled.blues, mrhi_accessStorageRead),
        Whole(culled.arguments, mrhi_accessIndirect), Whole(culled.indices, mrhi_accessIndex)};
    mrhiPassDef drawDef = DrawDef(scene, draws);
    drawDef.accessCount = 6;
    LABEL(drawDef, "culled draw");
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_success, "a drawing pass");
    const mrhiAccess reads[2] = {Whole(scene->t, mrhi_accessCopySource),
                                 Whole(culled.arguments, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    UploadCells(device, &culled, upload);
    RecordCulledDraw(scene, &culled, cull, draw, compute, graphics);
    CHECK(mrhiPass_Begin(device, read) == mrhi_success, "a reading pass");
    mrhiRequestId target = ReadTarget(scene, read);
    mrhiRequestId counted = {0};
    CHECK(mrhiPass_ReadBuffer(device, read, culled.arguments, 0, 20, &counted) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 2);
    // The nine bits of KEPT.
    static const uint32_t kCounted[5] = {6, 9, 0, 0, 0};
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, target, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    CHECK(Taken(device, counted, (const uint8_t*)kCounted, sizeof(kCounted)),
          "the kept cells counted in the arguments");
    CHECK(!s_runs || AreCellsDrawn(pixels), "each kept cell drawn with its colors");
    CHECK(mrhiDestroyGraphicsPipeline(device, graphics) == mrhi_success &&
              mrhiDestroyComputePipeline(device, compute) == mrhi_success &&
              mrhiDestroyShader(device, culling) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// The records CheckNumberedDraws draws from: one for each bit of KEPT,
// and one of no instances.
#define NUMBERED 10

// Draws the cells of KEPT, each by a draw of its own whose first instance
// is the cell's number and whose base vertex makes up for indices that
// start at 2: four from a record each, two by a multi-draw with a record
// of no instances between them, one directly, and two from a record each
// after a pipeline that reads neither number has drawn from one.
static void RecordNumberedDraws(mrhiDevice* device, mrhiPassId draw,
                                mrhiGraphicsPipelineId numbered, mrhiGraphicsPipelineId plain,
                                mrhiResourceId arguments)
{
    const uint64_t record = 5 * sizeof(uint32_t);
    bool drawn = true;
    for (uint32_t i = 0; i < 4; ++i)
    {
        drawn = drawn &&
                mrhiPass_DrawIndexedIndirect(device, draw, arguments, i * record) == mrhi_success;
    }
    drawn = drawn &&
            mrhiPass_DrawIndexedIndirectCount(device, draw, arguments, 4 * record,
                                              (mrhiResourceId){0}, 0, 3) == mrhi_success &&
            mrhiPass_DrawIndexed(device, draw, 6, 1, 0, -2, 11) == mrhi_success &&
            mrhiPass_SetGraphicsPipeline(device, draw, plain) == mrhi_success &&
            mrhiPass_DrawIndexedIndirect(device, draw, arguments, 0) == mrhi_success &&
            mrhiPass_SetGraphicsPipeline(device, draw, numbered) == mrhi_success;
    for (uint32_t i = 8; i < NUMBERED; ++i)
    {
        drawn = drawn &&
                mrhiPass_DrawIndexedIndirect(device, draw, arguments, i * record) == mrhi_success;
    }
    CHECK(drawn && mrhiPass_End(device, draw) == mrhi_success, "drawn");
}

// The single draws of a pass of many, more than one workgroup of a
// driver's kernel takes, and the records in their buffer.
#define SINGLES       160
#define SINGLE_PLACES 320

// The record of each of many single draws: scattered, as draws sorted by
// their material read them.
static uint32_t PlaceOf(uint32_t draw)
{
    return draw * 37 % SINGLES * 2;
}

// Fills the records of many single draws: one draw in 17 draws a cell of
// KEPT, the others no instances, and each record no draw reads would draw
// a cell that is not kept.
static void FillSingles(uint32_t records[SINGLE_PLACES][5])
{
    uint32_t kept[CELLS];
    uint32_t others[CELLS];
    uint32_t keptCount = 0;
    uint32_t otherCount = 0;
    for (uint32_t cell = 0; cell < CELLS; ++cell)
    {
        if ((KEPT >> cell & 1) != 0)
        {
            kept[keptCount++] = cell;
        }
        else
        {
            others[otherCount++] = cell;
        }
    }
    for (uint32_t i = 0; i < SINGLES; ++i)
    {
        uint32_t place = PlaceOf(i);
        bool draws = i % 17 == 16 && i / 17 < keptCount;
        const uint32_t read[5] = {6, draws ? 1 : 0, 0, (uint32_t)-2, draws ? kept[i / 17] : 0};
        const uint32_t unread[5] = {6, 1, 0, (uint32_t)-2, others[i % otherCount]};
        memcpy(records[place], read, sizeof(read));
        memcpy(records[place + 1], unread, sizeof(unread));
    }
}

// Many indirect draws of one pass, each with a base vertex and a first
// instance of its own that its vertex stage reads, among draws of other
// kinds, or so many single ones: each finds its own numbers.
static void CheckNumberedDraws(Scene* scene, bool many)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_culledContainer;
    shaderDef.byteCount = sizeof(s_culledContainer);
    mrhiShaderId shaders[2] = {{0}};
    CHECK(mrhiCreateShader(device, &shaderDef, &shaders[0]) == mrhi_success, "a shader");
    shaderDef.bytes = s_noopContainer;
    shaderDef.byteCount = sizeof(s_noopContainer);
    CHECK(mrhiCreateShader(device, &shaderDef, &shaders[1]) == mrhi_success, "a plain shader");
    mrhiGraphicsPipelineId pipelines[2] = {{0}};
    for (int i = 0; i < 2; ++i)
    {
        mrhiGraphicsPipelineDef def = GraphicsDef(shaders[i]);
        mrhiRequestId request = {0};
        CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipelines[i], &request) == mrhi_success,
              "a pipeline");
    }
    AwaitPipelines(device, 2, 0);
    static const uint32_t kArguments[NUMBERED][5] = {
        {6, 1, 0, (uint32_t)-2, 0},  {6, 1, 0, (uint32_t)-2, 1},
        {6, 1, 0, (uint32_t)-2, 3},  {6, 1, 0, (uint32_t)-2, 5},
        {6, 1, 0, (uint32_t)-2, 8},  {6, 0, 0, (uint32_t)-2, 9},
        {6, 1, 0, (uint32_t)-2, 10}, {6, 0, 0, 0, 0},
        {6, 1, 0, (uint32_t)-2, 12}, {6, 1, 0, (uint32_t)-2, 15}};
    static uint32_t singles[SINGLE_PLACES][5];
    FillSingles(singles);
    const void* records = many ? (const void*)singles : (const void*)kArguments;
    size_t recordBytes = many ? sizeof(singles) : sizeof(kArguments);
    static const uint16_t kIndices[6] = {2, 3, 4, 4, 3, 5};
    uint32_t cells[CELLS];
    for (uint32_t i = 0; i < CELLS; ++i)
    {
        cells[i] = i;
    }
    BeginScene(scene);
    const Culled culled = {
        .alive = Declared(device, CELLS * 4),
        .listed = Declared(device, CELLS * 4),
        .arguments = Declared(device, 20),
        .places = Declared(device, CELLS * 8),
        .indices = Declared(device, 12),
        .colors = DeclaredCells(device, mrhi_formatRgba8Unorm),
        .blues = DeclaredCells(device, mrhi_formatR32Uint),
    };
    mrhiResourceId arguments = Declared(device, recordBytes);
    mrhiResourceId indices = Declared(device, sizeof(kIndices));
    const mrhiAccess uploads[6] = {Whole(culled.alive, mrhi_accessCopyDestination),
                                   Whole(culled.arguments, mrhi_accessCopyDestination),
                                   Whole(culled.places, mrhi_accessCopyDestination),
                                   Whole(culled.indices, mrhi_accessCopyDestination),
                                   Whole(culled.colors, mrhi_accessCopyDestination),
                                   Whole(culled.blues, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, uploads, 6);
    const mrhiAccess writes[3] = {Whole(culled.listed, mrhi_accessCopyDestination),
                                  Whole(arguments, mrhi_accessCopyDestination),
                                  Whole(indices, mrhi_accessCopyDestination)};
    mrhiPassId write = CopyPass(device, writes, 3);
    const mrhiAccess draws[6] = {
        Whole(culled.listed, mrhi_accessStorageRead), Whole(culled.places, mrhi_accessStorageRead),
        Whole(culled.colors, mrhi_accessSampled),     Whole(culled.blues, mrhi_accessStorageRead),
        Whole(arguments, mrhi_accessIndirect),        Whole(indices, mrhi_accessIndex)};
    mrhiPassDef drawDef = DrawDef(scene, draws);
    drawDef.accessCount = 6;
    LABEL(drawDef, "numbered draws");
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_success, "a drawing pass");
    const mrhiAccess reads = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    UploadCells(device, &culled, upload);
    CHECK(mrhiPass_Begin(device, write) == mrhi_success &&
              mrhiPass_WriteBuffer(device, write, culled.listed, 0, cells, sizeof(cells)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, write, arguments, 0, records, recordBytes) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, write, indices, 0, kIndices, sizeof(kIndices)) ==
                  mrhi_success &&
              mrhiPass_End(device, write) == mrhi_success,
          "the arguments written");
    const mrhiBinding drawing[5] = {
        {.slot = 0, .resource = culled.listed, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = culled.places, .size = MRHI_WHOLE_SIZE},
        {.slot = 2, .resource = culled.colors, .range = {.mipCount = 1, .layerCount = 1}},
        {.slot = 3, .sampler = scene->sampler},
        {.slot = 4, .resource = culled.blues, .range = {.mipCount = 1, .layerCount = 1}},
    };
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipelines[0]) == mrhi_success &&
              mrhiPass_SetBindings(device, draw, 0, drawing, 5) == mrhi_success &&
              mrhiPass_SetIndexBuffer(device, draw, indices, mrhi_indexUint16, 0,
                                      MRHI_WHOLE_SIZE) == mrhi_success,
          "a drawing pass begun");
    if (many)
    {
        bool drawn = true;
        for (uint32_t i = 0; i < SINGLES; ++i)
        {
            drawn = drawn &&
                    mrhiPass_DrawIndexedIndirect(device, draw, arguments,
                                                 PlaceOf(i) * sizeof(singles[0])) == mrhi_success;
        }
        CHECK(drawn && mrhiPass_End(device, draw) == mrhi_success, "drawn");
    }
    else
    {
        RecordNumberedDraws(device, draw, pipelines[0], pipelines[1], arguments);
    }
    CHECK(mrhiPass_Begin(device, read) == mrhi_success, "a reading pass");
    mrhiRequestId target = ReadTarget(scene, read);
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, target, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    CHECK(!s_runs || AreCellsDrawn(pixels), "each draw's own base vertex and first instance");
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiDestroyGraphicsPipeline(device, pipelines[i]) == mrhi_success &&
                  mrhiDestroyShader(device, shaders[i]) == mrhi_success,
              "destroyed");
    }
}

// How a pass of CheckKeptTables sets another pipeline between the setting
// of a pipeline's tables and its dispatch.
typedef enum Between
{
    // One that reads table 1, where the first reads 0 and 2: set only, or
    // with its table and a dispatch, whose table lies between those two.
    BETWEEN_SET,
    BETWEEN_LOWER,
    // One that reads tables 0 and 2 and lacks the first's, 1: the same two.
    BETWEEN_GAP,
    BETWEEN_AROUND,
    // One of another shader of the first's own container, which the last
    // dispatch then goes by, with the tables set for the first.
    BETWEEN_TWIN,
    BETWEENS,
} Between;

// A pipeline's tables stay set while pipelines of other tables are set, as
// in WebGPU: in each pass a pipeline has its tables set, another follows,
// and the first dispatches with none of its tables set again. A word of a
// range of its own shows each dispatch.
static void CheckKeptTables(mrhiDevice* device)
{
    mrhiShaderId shaders[3] = {{0}};
    const mrhiComputePipelineId split = MakeSplitTables(device, &shaders[0]);
    const mrhiComputePipelineId twin = MakeSplitTables(device, &shaders[1]);
    const mrhiComputePipelineId lone =
        MakeTables(device, s_lone_tableContainer, sizeof(s_lone_tableContainer), &shaders[2]);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId input = Declared(device, RANGE);
    mrhiResourceId output = Declared(device, 2 * BETWEENS * RANGE);
    const mrhiAccess fills[2] = {Whole(input, mrhi_accessCopyDestination),
                                 Whole(output, mrhi_accessCopyDestination)};
    mrhiPassId fill = CopyPass(device, fills, 2);
    const mrhiAccess uses[2] = {Whole(input, mrhi_accessStorageRead),
                                Whole(output, mrhi_accessStorageReadWrite)};
    mrhiPassId passes[BETWEENS];
    for (uint32_t b = 0; b < BETWEENS; ++b)
    {
        passes[b] = CopyPass(device, uses, 2);
    }
    const mrhiAccess reads = Whole(output, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t value = 41;
    CHECK(mrhiPass_Begin(device, fill) == mrhi_success &&
              mrhiPass_WriteBuffer(device, fill, input, 0, &value, sizeof(value)) == mrhi_success &&
              mrhiPass_ClearBuffer(device, fill, output, 0, MRHI_WHOLE_SIZE) == mrhi_success &&
              mrhiPass_End(device, fill) == mrhi_success,
          "the input written, the output cleared");
    const mrhiBinding from = {.resource = input, .size = 4};
    for (uint32_t b = 0; b < BETWEENS; ++b)
    {
        mrhiPassId pass = passes[b];
        bool gap = b == BETWEEN_GAP || b == BETWEEN_AROUND;
        // Where the first pipeline writes, and the one between.
        const mrhiBinding first = {
            .resource = output, .offset = UINT64_C(2) * b * RANGE, .size = 4};
        const mrhiBinding other = {
            .resource = output, .offset = (UINT64_C(2) * b + 1) * RANGE, .size = 4};
        mrhiComputePipelineId between = b == BETWEEN_TWIN ? twin : gap ? split : lone;
        CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
                  mrhiPass_SetComputePipeline(device, pass, gap ? lone : split) == mrhi_success &&
                  (gap ? mrhiPass_SetBindings(device, pass, 1, &first, 1) == mrhi_success
                       : mrhiPass_SetBindings(device, pass, 0, &from, 1) == mrhi_success &&
                             mrhiPass_SetBindings(device, pass, 2, &first, 1) == mrhi_success) &&
                  mrhiPass_SetComputePipeline(device, pass, between) == mrhi_success,
              "a pipeline's tables, then another pipeline");
        CHECK(b != BETWEEN_LOWER ||
                  (mrhiPass_SetBindings(device, pass, 1, &other, 1) == mrhi_success &&
                   mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success),
              "its table between the first's");
        CHECK(b != BETWEEN_AROUND ||
                  (mrhiPass_SetBindings(device, pass, 0, &from, 1) == mrhi_success &&
                   mrhiPass_SetBindings(device, pass, 2, &other, 1) == mrhi_success &&
                   mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success),
              "its tables around the first's");
        CHECK((b == BETWEEN_TWIN ||
               mrhiPass_SetComputePipeline(device, pass, gap ? lone : split) == mrhi_success) &&
                  mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success &&
                  mrhiPass_End(device, pass) == mrhi_success,
              "a dispatch by the first's tables");
    }
    mrhiRequestId request = {0};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, output, 0, UINT64_C(2) * BETWEENS * RANGE,
                                  &request) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 1);
    static uint32_t words[2 * BETWEENS * RANGE / 4];
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, words, sizeof(words), &taken) == mrhi_success &&
              taken == sizeof(words),
          "the words");
    static const uint32_t wanted[2 * BETWEENS] = {42, 0, 42, 1, 1, 0, 1, 42, 42, 0};
    for (uint32_t i = 0; s_runs && i < 2 * BETWEENS; ++i)
    {
        if (words[i * (RANGE / 4)] != wanted[i])
        {
            printf("word %u is %u, not %u\n", i, words[i * (RANGE / 4)], wanted[i]);
            CHECK(false, "each dispatch by its own tables");
        }
    }
    CHECK(mrhiDestroyComputePipeline(device, split) == mrhi_success &&
              mrhiDestroyComputePipeline(device, twin) == mrhi_success &&
              mrhiDestroyComputePipeline(device, lone) == mrhi_success,
          "the pipelines destroyed");
    for (uint32_t i = 0; i < 3; ++i)
    {
        CHECK(mrhiDestroyShader(device, shaders[i]) == mrhi_success, "a shader destroyed");
    }
}

// The same for a draw: the scene's triangle, with another container's
// pipeline set after its tables, and its own again.
static void CheckKeptScene(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_culledContainer;
    shaderDef.byteCount = sizeof(s_culledContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "another shader");
    mrhiGraphicsPipelineDef pipelineDef = GraphicsDef(shader);
    mrhiGraphicsPipelineId other = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &pipelineDef, &other, &request) == mrhi_success,
          "its pipeline");
    AwaitPipelines(device, 1, 0);
    BeginScene(scene);
    const mrhiAccess uploads[2] = {Whole(scene->u, mrhi_accessCopyDestination),
                                   Whole(scene->w, mrhi_accessCopyDestination)};
    mrhiPassId copy = CopyPass(device, uploads, 2);
    const mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                                 Whole(scene->d, mrhi_accessStorageReadWrite),
                                 Whole(scene->w, mrhi_accessSampled)};
    mrhiPassId draw = DrawPass(scene, draws);
    const mrhiAccess reads = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    const uint8_t white[4] = {255, 255, 255, 255};
    const mrhiTexelLayout layout = {.bytesPerRow = 4, .rowsPerImage = 1};
    CHECK(mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_WriteBuffer(device, copy, scene->u, 0, kColor, sizeof(kColor)) ==
                  mrhi_success &&
              mrhiPass_WriteTexture(device, copy, &(mrhiTextureCopy){.resource = scene->w}, white,
                                    4, &layout, &(mrhiExtent3d){1, 1, 1}) == mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, scene->draw) == mrhi_success &&
              mrhiPass_SetRootBlock(device, draw, 0, tint, sizeof(tint)) == mrhi_success,
          "the scene's pipeline");
    BindScene(scene, draw);
    CHECK(mrhiPass_SetGraphicsPipeline(device, draw, other) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, scene->draw) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 2, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "drawn by the tables set before");
    request = ReadTarget(scene, read);
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t image[256];
    size_t taken = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, image, sizeof(image), &taken) == mrhi_success &&
              taken == sizeof(image),
          "the pixels");
    CHECK(!s_runs || (IsColor(&image[4]) && IsBlack(&image[(7 * 8 + 6) * 4])), "the triangle");
    CHECK(mrhiDestroyGraphicsPipeline(device, other) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Dual-source blending (dualSourceBlending): over white, the first
// source (0.25, 0.5, 0.75) plus white weighed by the second (0.5, 0.25,
// 0.25) gives (0.75, 0.75, 1) over the target.
static void CheckDualSourceBlending(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_dualContainer;
    shaderDef.byteCount = sizeof(s_dualContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "the dual shader");
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.colorTargets[0].blend = true;
    def.colorTargets[0].color = (mrhiBlendComponent){mrhi_blendOne, mrhi_blendSrc1, mrhi_blendAdd};
    def.colorTargets[0].alpha = (mrhiBlendComponent){mrhi_blendOne, mrhi_blendZero, mrhi_blendAdd};
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline blending two sources");
    AwaitPipelines(device, 1, 0);
    BeginScene(scene);
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.colorTargets[0] = (mrhiColorTarget){
        .resource = scene->t,
        .load = mrhi_loadClear,
        .clear = {1.0f, 1.0f, 1.0f, 1.0f},
    };
    passDef.colorTargetCount = 1;
    mrhiPassId draw = {0};
    CHECK(mrhiAddPass(device, &passDef, &draw) == mrhi_success, "a pass");
    mrhiAccess read = Whole(scene->t, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "drawn");
    mrhiRequestId color = ReadTarget(scene, reading);
    CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
    Finish(device, 1);
    uint8_t pixels[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, color, pixels, sizeof(pixels), &size) == mrhi_success &&
              size == sizeof(pixels),
          "the pixels");
    static const uint8_t kBlended[4] = {191, 191, 255, 255};
    bool blended = true;
    for (int at = 0; at < 64 && s_runs; ++at)
    {
        if (blended && !IsNear(pixels + at * 4, kBlended))
        {
            printf("pixel %d: %u %u %u %u\n", at, pixels[at * 4], pixels[at * 4 + 1],
                   pixels[at * 4 + 2], pixels[at * 4 + 3]);
            blended = false;
        }
    }
    CHECK(blended, "the first source plus white weighed by the second");
    CHECK(mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "destroyed");
}

// Render state on the target: a first pass writes depth and stencil,
// kept for a second that loads them and draws, from indirect arguments
// past a draw of nothing, blue scaled by the blend constant only where
// both tests pass, which is the lower right: the left half stays red,
// the upper right black. The stencil test fails everywhere else and
// clears the stencil there: 0 but for 2 in the lower right.
static void CheckRenderState(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    const uint16_t quad[6] = {0, 1, 2, 2, 1, 3};
    const uint32_t arguments[8] = {0, 0, 0, 0, 3, 1, 8, 0};
    mrhiResourceId v = Declared(device, sizeof(kPlaced));
    mrhiResourceId i = Declared(device, sizeof(quad));
    mrhiResourceId a = Declared(device, sizeof(arguments));
    mrhiTextureDef depthDef = mrhiDefaultTextureDef();
    depthDef.format = mrhi_formatDepthStencil;
    depthDef.width = 8;
    depthDef.height = 8;
    mrhiResourceId z = {0};
    CHECK(mrhiDeclareTexture(device, &depthDef, &z) == mrhi_success, "a depth target");
    mrhiAccess writes[3] = {Whole(v, mrhi_accessCopyDestination),
                            Whole(i, mrhi_accessCopyDestination),
                            Whole(a, mrhi_accessCopyDestination)};
    mrhiPassId upload = CopyPass(device, writes, 3);
    mrhiPassId placed =
        PlacedPass(scene, z, false, Whole(v, mrhi_accessVertex), Whole(i, mrhi_accessIndex));
    mrhiPassId tested =
        PlacedPass(scene, z, true, Whole(v, mrhi_accessVertex), Whole(a, mrhi_accessIndirect));
    mrhiAccess read[2] = {Whole(scene->t, mrhi_accessCopySource), Whole(z, mrhi_accessCopySource)};
    mrhiPassId reading = CopyPass(device, read, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    CHECK(mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, v, 0, kPlaced, sizeof(kPlaced)) ==
                  mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, i, 0, quad, sizeof(quad)) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, a, 0, arguments, sizeof(arguments)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
    DrawPlaced(scene, placed, v, i);
    const float blue[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    const mrhiColor constant = {1.0f, 1.0f, 0.6f, 1.0f};
    CHECK(mrhiPass_Begin(device, tested) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, tested, scene->tested) == mrhi_success,
          "a tested pipeline");
    BindScene(scene, tested);
    CHECK(mrhiPass_SetVertexBuffer(device, tested, 0, v, 0, sizeof(kPlaced)) == mrhi_success &&
              mrhiPass_SetStencilReference(device, tested, 2) == mrhi_success &&
              mrhiPass_SetBlendConstant(device, tested, &constant) == mrhi_success &&
              mrhiPass_SetRootBlock(device, tested, 0, blue, sizeof(blue)) == mrhi_success &&
              mrhiPass_DrawIndirect(device, tested, a, 16) == mrhi_success &&
              mrhiPass_End(device, tested) == mrhi_success,
          "tested");
    CHECK(mrhiPass_Begin(device, reading) == mrhi_success, "reading");
    mrhiRequestId pixels = ReadTarget(scene, reading);
    mrhiRequestId stencil = {0};
    CHECK(mrhiPass_ReadTexture(device, reading,
                               &(mrhiTextureCopy){.resource = z, .aspect = mrhi_aspectStencilOnly},
                               &(mrhiExtent3d){8, 8, 1}, &stencil) == mrhi_success,
          "the stencil read");
    CHECK(mrhiPass_End(device, reading) == mrhi_success, "read");
    Finish(device, 2);
    uint8_t image[256];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, pixels, image, sizeof(image), &size) == mrhi_success &&
              size == sizeof(image),
          "the pixels");
    uint8_t stencils[64];
    CHECK(mrhiRequest_TakeReadback(device, stencil, stencils, sizeof(stencils), &size) ==
                  mrhi_success &&
              size == sizeof(stencils),
          "the stencil values");
    bool cleared = true;
    for (int at = 0; at < 64 && s_runs; ++at)
    {
        cleared = cleared && stencils[at] == (at % 8 >= 4 && at / 8 >= 4 ? 2 : 0);
    }
    CHECK(cleared, "the stencil cleared where its test failed, 2 where it passed");
    static const uint8_t kRed[4] = {255, 0, 0, 255};
    static const uint8_t kBlue[4] = {0, 0, 153, 255};
    bool right = true;
    for (int y = 0; y < 8 && s_runs; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            const uint8_t* pixel = &image[(y * 8 + x) * 4];
            right = right && (x < 4 ? IsNear(pixel, kRed)
                                    : (y >= 4 ? IsNear(pixel, kBlue) : IsBlack(pixel)));
        }
    }
    CHECK(right, "red left, blended blue lower right, black upper right");
}

// A compute pass that leaves its GPU compute pass for an upload between
// two dispatches adding the root block's 5, and must set its pipeline,
// tables and root block again after; its timestamps, when the device
// has them, span both.
static void CheckComputeSplit(Scene* scene, bool timestamps)
{
    mrhiDevice* device = scene->device;
    mrhiQuerySetId times = {0};
    if (timestamps)
    {
        times = MakeQuerySet(device, mrhi_queryTimestamp, 2);
    }
    BeginScene(scene);
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId e = {0};
    mrhiResourceId r = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &e) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &r) == mrhi_success,
          "declared buffers");
    mrhiAccess fill = Whole(scene->d, mrhi_accessCopyDestination);
    mrhiPassId filled = CopyPass(device, &fill, 1);
    mrhiAccess uses[4] = {
        Whole(scene->u, mrhi_accessUniform), Whole(scene->d, mrhi_accessStorageReadWrite),
        Whole(scene->w, mrhi_accessSampled), Whole(e, mrhi_accessCopyDestination)};
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.accesses = uses;
    passDef.accessCount = 4;
    if (timestamps)
    {
        passDef.timestampQuerySet = times;
        passDef.timestampBegin = 0;
        passDef.timestampEnd = 1;
    }
    LABEL(passDef, "split");
    mrhiPassId split = {0};
    CHECK(mrhiAddPass(device, &passDef, &split) == mrhi_success, "a compute pass");
    mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
    mrhiPassId resolve = CopyPass(device, &resolves, 1);
    mrhiAccess reads[3] = {Whole(scene->d, mrhi_accessCopySource), Whole(e, mrhi_accessCopySource),
                           Whole(r, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 3);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t values[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint32_t marks[4] = {9, 8, 7, 6};
    const float five[4] = {5.0f, 0.0f, 0.0f, 0.0f};
    CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, scene->d, 0, values, sizeof(values)) ==
                  mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success &&
              mrhiPass_Begin(device, split) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, split, scene->adding) == mrhi_success &&
              mrhiPass_SetRootBlock(device, split, 0, five, sizeof(five)) == mrhi_success,
          "an adding pipeline set");
    BindScene(scene, split);
    CHECK(mrhiPass_Dispatch(device, split, 1, 1, 1) == mrhi_success &&
              mrhiPass_WriteBuffer(device, split, e, 0, marks, sizeof(marks)) == mrhi_success &&
              mrhiPass_Dispatch(device, split, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, split) == mrhi_success,
          "dispatched around an upload");
    mrhiRequestId sums = {0};
    mrhiRequestId marked = {0};
    mrhiRequestId stamps = {0};
    CHECK(mrhiPass_Begin(device, resolve) == mrhi_success &&
              (!timestamps ||
               mrhiPass_ResolveQueries(device, resolve, times, 0, 2, r, 0) == mrhi_success) &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, scene->d, 0, sizeof(values), &sums) ==
                  mrhi_success &&
              mrhiPass_ReadBuffer(device, read, e, 0, sizeof(marks), &marked) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, r, 0, 16, &stamps) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 3);
    const uint32_t expected[8] = {11, 12, 13, 14, 15, 16, 17, 18};
    CHECK(Taken(device, sums, (const uint8_t*)expected, sizeof(expected)),
          "both dispatches added the root block");
    CHECK(Taken(device, marked, (const uint8_t*)marks, sizeof(marks)), "the upload between");
    uint64_t ticks[2] = {0};
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, stamps, ticks, sizeof(ticks), &size) == mrhi_success &&
              (!s_runs || !timestamps || (ticks[0] != 0 && ticks[1] >= ticks[0])),
          "the pass's timestamps");
    CHECK(!timestamps || mrhiDestroyQuerySet(device, times) == mrhi_success, "destroyed");
}

// A pass of a class with the given accesses.
static mrhiPassId ClassPass(mrhiDevice* device, mrhiPassClass passClass, const mrhiAccess* accesses,
                            uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a classed pass");
    return pass;
}

// Dispatches the adding pipeline once in a pass, adding a value to each
// word of the scene's storage buffer.
static bool AddIn(const Scene* scene, mrhiPassId pass, float value)
{
    const float block[4] = {value, 0.0f, 0.0f, 0.0f};
    bool set = mrhiPass_Begin(scene->device, pass) == mrhi_success &&
               mrhiPass_SetComputePipeline(scene->device, pass, scene->adding) == mrhi_success &&
               mrhiPass_SetRootBlock(scene->device, pass, 0, block, sizeof(block)) == mrhi_success;
    BindScene(scene, pass);
    return set && mrhiPass_Dispatch(scene->device, pass, 1, 1, 1) == mrhi_success &&
           mrhiPass_End(scene->device, pass) == mrhi_success;
}

// One buffer passed between the three pass classes: a transfer upload,
// an async compute and a graphics dispatch adding 5 and 7, a transfer
// read, an async compute dispatch adding 1 after that read, and a last
// read. Every handoff, the write after a read included, must be ordered
// across classes. A transfer upload of another buffer between the two
// additions follows no pass, so the read after them follows the graphics
// pass with its class's work already begun.
static void CheckPassClasses(Scene* scene)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiAccess fill = Whole(scene->d, mrhi_accessCopyDestination);
    mrhiPassId filled = ClassPass(device, mrhi_passTransfer, &fill, 1);
    const mrhiAccess uses[3] = {Whole(scene->u, mrhi_accessUniform),
                                Whole(scene->d, mrhi_accessStorageReadWrite),
                                Whole(scene->w, mrhi_accessSampled)};
    mrhiPassId five = ClassPass(device, mrhi_passAsyncCompute, uses, 3);
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 16;
    mrhiResourceId e = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &e) == mrhi_success, "a declared buffer");
    mrhiAccess mark = Whole(e, mrhi_accessCopyDestination);
    mrhiPassId marked = ClassPass(device, mrhi_passTransfer, &mark, 1);
    mrhiPassId seven = ClassPass(device, mrhi_passGraphics, uses, 3);
    mrhiAccess back = Whole(scene->d, mrhi_accessCopySource);
    mrhiPassId first = ClassPass(device, mrhi_passTransfer, &back, 1);
    mrhiPassId one = ClassPass(device, mrhi_passAsyncCompute, uses, 3);
    const mrhiAccess reads[2] = {back, Whole(e, mrhi_accessCopySource)};
    mrhiPassId last = ClassPass(device, mrhi_passTransfer, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t values[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    mrhiRequestId added = {0};
    mrhiRequestId again = {0};
    mrhiRequestId marks = {0};
    const uint32_t words[4] = {9, 8, 7, 6};
    CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, scene->d, 0, values, sizeof(values)) ==
                  mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success,
          "uploaded");
    CHECK(AddIn(scene, five, 5.0f) && mrhiPass_Begin(device, marked) == mrhi_success &&
              mrhiPass_WriteBuffer(device, marked, e, 0, words, sizeof(words)) == mrhi_success &&
              mrhiPass_End(device, marked) == mrhi_success && AddIn(scene, seven, 7.0f),
          "added 5, marked and added 7");
    CHECK(mrhiPass_Begin(device, first) == mrhi_success &&
              mrhiPass_ReadBuffer(device, first, scene->d, 0, sizeof(values), &added) ==
                  mrhi_success &&
              mrhiPass_End(device, first) == mrhi_success,
          "read");
    CHECK(AddIn(scene, one, 1.0f), "added 1");
    CHECK(mrhiPass_Begin(device, last) == mrhi_success &&
              mrhiPass_ReadBuffer(device, last, scene->d, 0, sizeof(values), &again) ==
                  mrhi_success &&
              mrhiPass_ReadBuffer(device, last, e, 0, sizeof(words), &marks) == mrhi_success &&
              mrhiPass_End(device, last) == mrhi_success,
          "read again");
    Finish(device, 3);
    const uint32_t twelve[8] = {13, 14, 15, 16, 17, 18, 19, 20};
    const uint32_t thirteen[8] = {14, 15, 16, 17, 18, 19, 20, 21};
    CHECK(Taken(device, added, (const uint8_t*)twelve, sizeof(twelve)),
          "the first read after both additions");
    CHECK(Taken(device, again, (const uint8_t*)thirteen, sizeof(thirteen)),
          "the last read after the third");
    CHECK(Taken(device, marks, (const uint8_t*)words, sizeof(words)), "the other upload");
}

// Adds one to each word of the scene's storage buffer many times in a pass.
static void AddMany(const Scene* scene, mrhiPassId pass, uint32_t times)
{
    const float one[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    mrhiDevice* device = scene->device;
    bool added = mrhiPass_Begin(device, pass) == mrhi_success &&
                 mrhiPass_SetComputePipeline(device, pass, scene->adding) == mrhi_success &&
                 mrhiPass_SetRootBlock(device, pass, 0, one, sizeof(one)) == mrhi_success;
    BindScene(scene, pass);
    for (uint32_t i = 0; i < times; ++i)
    {
        added = mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success && added;
    }
    CHECK(added && mrhiPass_End(device, pass) == mrhi_success, "added many times");
}

// Two frames, the second submitted while the first runs, that upload to the
// same buffer in a transfer pass, add to it many times in a pass of a class,
// timed by the same two queries where the device writes timestamps, and read
// it back in a transfer pass: each reads what its own upload and additions
// make, and its own times.
static void CheckFramePair(Scene* scene, mrhiQuerySetId times, const mrhiPassClass* classes)
{
    mrhiDevice* device = scene->device;
    bool timed = times.index1 != 0;
    mrhiRequestId tokens[2];
    mrhiRequestId sums[2] = {{0}, {0}};
    mrhiRequestId stamps[2] = {{0}, {0}};
    for (uint32_t f = 0; f < 2; ++f)
    {
        BeginScene(scene);
        mrhiBufferDef def = mrhiDefaultBufferDef();
        def.size = 256;
        mrhiResourceId r = {0};
        CHECK(mrhiDeclareBuffer(device, &def, &r) == mrhi_success, "a declared buffer");
        mrhiAccess fill = Whole(scene->d, mrhi_accessCopyDestination);
        mrhiPassId filled = ClassPass(device, mrhi_passTransfer, &fill, 1);
        const mrhiAccess uses[3] = {Whole(scene->u, mrhi_accessUniform),
                                    Whole(scene->d, mrhi_accessStorageReadWrite),
                                    Whole(scene->w, mrhi_accessSampled)};
        mrhiPassDef addingDef = mrhiDefaultPassDef();
        addingDef.passClass = classes[f];
        addingDef.accesses = uses;
        addingDef.accessCount = 3;
        addingDef.timestampQuerySet = times;
        addingDef.timestampBegin = timed ? 0 : MRHI_NO_QUERY;
        addingDef.timestampEnd = timed ? 1 : MRHI_NO_QUERY;
        LABEL(addingDef, "adding");
        mrhiPassId adding = {0};
        CHECK(mrhiAddPass(device, &addingDef, &adding) == mrhi_success, "an adding pass");
        mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
        mrhiPassId resolve = CopyPass(device, &resolves, 1);
        const mrhiAccess reads[2] = {Whole(scene->d, mrhi_accessCopySource),
                                     Whole(r, mrhi_accessCopySource)};
        mrhiPassId read = ClassPass(device, mrhi_passTransfer, reads, 2);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        const uint32_t values[4] = {1000 * (f + 1), 2, 3, 4};
        CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
                  mrhiPass_WriteBuffer(device, filled, scene->d, 0, values, sizeof(values)) ==
                      mrhi_success &&
                  mrhiPass_End(device, filled) == mrhi_success,
              "uploaded");
        AddMany(scene, adding, BUSY_DISPATCHES);
        CHECK(mrhiPass_Begin(device, resolve) == mrhi_success &&
                  (!timed ||
                   mrhiPass_ResolveQueries(device, resolve, times, 0, 2, r, 0) == mrhi_success) &&
                  mrhiPass_End(device, resolve) == mrhi_success &&
                  mrhiPass_Begin(device, read) == mrhi_success &&
                  mrhiPass_ReadBuffer(device, read, scene->d, 0, sizeof(values), &sums[f]) ==
                      mrhi_success &&
                  mrhiPass_ReadBuffer(device, read, r, 0, 16, &stamps[f]) == mrhi_success &&
                  mrhiPass_End(device, read) == mrhi_success,
              "added, resolved and read");
        tokens[f] = Submit(device);
    }
    SettleTwo(device, tokens);
    uint64_t ticks[2][2] = {{0}, {0}};
    for (uint32_t f = 0; f < 2; ++f)
    {
        const uint32_t expected[4] = {1000 * (f + 1) + BUSY_DISPATCHES, 2 + BUSY_DISPATCHES,
                                      3 + BUSY_DISPATCHES, 4 + BUSY_DISPATCHES};
        CHECK(Taken(device, sums[f], (const uint8_t*)expected, sizeof(expected)),
              "each frame's own sums");
        size_t size = 0;
        CHECK(mrhiRequest_TakeReadback(device, stamps[f], ticks[f], sizeof(ticks[f]), &size) ==
                  mrhi_success,
              "each frame's times");
    }
    CHECK(!s_runs || !timed ||
              (ticks[0][0] != 0 && ticks[0][1] >= ticks[0][0] && ticks[1][0] > ticks[0][0] &&
               ticks[1][1] >= ticks[1][0]),
          "the second frame's times after the first's");
}

// What a long pass works on: a pipeline that adds one to each word after as
// many steps as a buffer says, the words, which frames hand on, the words in
// the open frame, and how often they were uploaded.
typedef struct Long
{
    mrhiDevice* device;
    mrhiComputePipelineId pipeline;
    mrhiBufferId words;
    mrhiResourceId w;
    uint32_t uploads;
} Long;

static Long MakeLong(mrhiDevice* device)
{
    Long work = {.device = device, .words = MakeBuffer(device, 256)};
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_relayContainer;
    shaderDef.byteCount = sizeof(s_relayContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "in_place";
    def.entryLength = 8;
    mrhiRequestId request = {0};
    CHECK(MakeCompute(device, &def, &work.pipeline, &request) == mrhi_success, "a pipeline");
    AwaitPipelines(device, 1, 0);
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "the shader destroyed");
    return work;
}

static void BeginLong(Long* work)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(work->device, &frame) == mrhi_success &&
              mrhiImportBuffer(work->device, work->words, &work->w) == mrhi_success,
          "a frame of the words");
}

// Submits a frame that uploads four words and adds to them in a long pass of
// a class: what they are then. Each upload's words are its own, so that one
// read too early is not taken for the sums of the try before.
static mrhiRequestId SubmitLong(Long* work, mrhiPassClass passClass, uint32_t* sumsOut)
{
    mrhiDevice* device = work->device;
    uint32_t values[4];
    ++work->uploads;
    for (uint32_t i = 0; i < 4; ++i)
    {
        values[i] = work->uploads * 100 + i;
        sumsOut[i] = values[i] + LONG_DISPATCHES;
    }
    BeginLong(work);
    mrhiResourceId steps = Declared(device, 16);
    const mrhiAccess fills[2] = {Whole(work->w, mrhi_accessCopyDestination),
                                 Whole(steps, mrhi_accessCopyDestination)};
    mrhiPassId filled = ClassPass(device, mrhi_passTransfer, fills, 2);
    const mrhiAccess uses[2] = {Whole(work->w, mrhi_accessStorageReadWrite),
                                Whole(steps, mrhi_accessStorageRead)};
    mrhiPassId adding = ClassPass(device, passClass, uses, 2);
    const uint32_t most[4] = {s_software ? LONG_STEPS_SOFTWARE : LONG_STEPS, 0, 0, 0};
    const mrhiBinding table[3] = {
        {.slot = 0, .resource = steps, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = work->w, .size = MRHI_WHOLE_SIZE},
        {.slot = 2, .resource = steps, .size = MRHI_WHOLE_SIZE},
    };
    bool added =
        mrhiDevice_CompileFrame(device) == mrhi_success &&
        mrhiPass_Begin(device, filled) == mrhi_success &&
        mrhiPass_WriteBuffer(device, filled, work->w, 0, values, 16) == mrhi_success &&
        mrhiPass_WriteBuffer(device, filled, steps, 0, most, sizeof(most)) == mrhi_success &&
        mrhiPass_End(device, filled) == mrhi_success &&
        mrhiPass_Begin(device, adding) == mrhi_success &&
        mrhiPass_SetComputePipeline(device, adding, work->pipeline) == mrhi_success &&
        mrhiPass_SetBindings(device, adding, 0, table, 3) == mrhi_success;
    for (uint32_t i = 0; i < LONG_DISPATCHES; ++i)
    {
        added = added && mrhiPass_Dispatch(device, adding, 1, 1, 1) == mrhi_success;
    }
    CHECK(added && mrhiPass_End(device, adding) == mrhi_success, "uploaded and added");
    return Submit(device);
}

// Two frames, the second submitted while the first runs: the first uploads
// and adds in a long pass of a class, and the second alone reads what that
// made.
static void CheckFrameRead(Long* work, mrhiPassClass passClass)
{
    mrhiDevice* device = work->device;
    uint32_t expected[4];
    mrhiRequestId tokens[2] = {SubmitLong(work, passClass, expected)};
    BeginLong(work);
    const mrhiAccess back = Whole(work->w, mrhi_accessCopySource);
    mrhiPassId read = ClassPass(device, mrhi_passTransfer, &back, 1);
    mrhiRequestId sums = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, work->w, 0, sizeof(expected), &sums) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read in the next frame");
    tokens[1] = Submit(device);
    SettleTwo(device, tokens);
    CHECK(Taken(device, sums, (const uint8_t*)expected, sizeof(expected)),
          "the sums of the frame before");
}

// A picture that reads what the last one made, as one reads its history: a
// long pass of one class adds, and in the next frame a pass of another copies
// the sums before anything else of its frame, which uses nothing more of the
// frame before.
static void CheckFrameHistory(Long* work, mrhiPassClass made, mrhiPassClass reads)
{
    mrhiDevice* device = work->device;
    uint32_t expected[4];
    mrhiRequestId tokens[2] = {SubmitLong(work, made, expected)};
    BeginLong(work);
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = sizeof(expected);
    mrhiResourceId kept = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &kept) == mrhi_success, "a declared buffer");
    const mrhiAccess copies[2] = {Whole(work->w, mrhi_accessCopySource),
                                  Whole(kept, mrhi_accessCopyDestination)};
    mrhiPassId copy = ClassPass(device, reads, copies, 2);
    const mrhiAccess back = Whole(kept, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &back, 1);
    mrhiRequestId sums = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_CopyBuffer(device, copy, work->w, 0, kept, 0, sizeof(expected)) ==
                  mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, kept, 0, sizeof(expected), &sums) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "copied and read");
    tokens[1] = Submit(device);
    SettleTwo(device, tokens);
    CHECK(Taken(device, sums, (const uint8_t*)expected, sizeof(expected)),
          "the whole of what the frame before made");
}

// Two frames, the second submitted while the first runs, that count into
// the same occlusion query and share nothing else: the first draws pixels
// after a long pass, the second nothing. Each reads its own count.
static void CheckFrameOcclusion(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiQuerySetId set = MakeQuerySet(device, mrhi_queryOcclusion, 1);
    mrhiRequestId tokens[2];
    mrhiRequestId counts[2] = {{0}, {0}};
    for (uint32_t f = 0; f < 2; ++f)
    {
        BeginScene(scene);
        mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
        bufferDef.size = 256;
        mrhiTextureDef targetDef = mrhiDefaultTextureDef();
        targetDef.format = mrhi_formatRgba8Unorm;
        targetDef.width = 8;
        targetDef.height = 8;
        mrhiResourceId r = {0};
        mrhiResourceId target = {0};
        CHECK(mrhiDeclareBuffer(device, &bufferDef, &r) == mrhi_success &&
                  mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success,
              "a buffer and a target");
        const mrhiAccess uses[3] = {Whole(scene->u, mrhi_accessUniform),
                                    Whole(scene->d, mrhi_accessStorageReadWrite),
                                    Whole(scene->w, mrhi_accessSampled)};
        mrhiPassId adding =
            f == 0 ? ClassPass(device, mrhi_passGraphics, uses, 3) : (mrhiPassId){0};
        mrhiPassDef def = DrawDef(scene, uses);
        def.accessCount = f == 0 ? 3 : 0;
        def.colorTargets[0].resource = target;
        def.occlusionQuerySet = set;
        def.neverCull = true;
        mrhiPassId counting = {0};
        CHECK(mrhiAddPass(device, &def, &counting) == mrhi_success, "a counting pass");
        const mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
        mrhiPassId resolve = CopyPass(device, &resolves, 1);
        const mrhiAccess back = Whole(r, mrhi_accessCopySource);
        mrhiPassId read = CopyPass(device, &back, 1);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        if (f == 0)
        {
            AddMany(scene, adding, BUSY_DISPATCHES);
        }
        CHECK(mrhiPass_Begin(device, counting) == mrhi_success &&
                  mrhiPass_BeginOcclusionQuery(device, counting, 0) == mrhi_success,
              "a query begun");
        if (f == 0)
        {
            DrawWith(scene, counting, scene->draw, 2);
        }
        CHECK(mrhiPass_EndOcclusionQuery(device, counting) == mrhi_success &&
                  mrhiPass_End(device, counting) == mrhi_success &&
                  mrhiPass_Begin(device, resolve) == mrhi_success &&
                  mrhiPass_ResolveQueries(device, resolve, set, 0, 1, r, 0) == mrhi_success &&
                  mrhiPass_End(device, resolve) == mrhi_success &&
                  mrhiPass_Begin(device, read) == mrhi_success &&
                  mrhiPass_ReadBuffer(device, read, r, 0, 8, &counts[f]) == mrhi_success &&
                  mrhiPass_End(device, read) == mrhi_success,
              "counted, resolved and read");
        tokens[f] = Submit(device);
    }
    SettleTwo(device, tokens);
    uint64_t values[2] = {0};
    for (uint32_t f = 0; f < 2; ++f)
    {
        size_t size = 0;
        CHECK(mrhiRequest_TakeReadback(device, counts[f], &values[f], 8, &size) == mrhi_success,
              "a count");
    }
    CHECK(!s_runs || (values[0] != 0 && values[1] == 0), "each frame's own count");
    CHECK(mrhiDestroyQuerySet(device, set) == mrhi_success, "destroyed");
}

// Pairs of frames in a row, each of the pair in every order of the classes
// that dispatch, so that work crosses the frames on one queue and between
// two.
static void CheckFrames(Scene* scene, bool timestamps)
{
    mrhiQuerySetId times = {0};
    if (timestamps)
    {
        times = MakeQuerySet(scene->device, mrhi_queryTimestamp, 2);
    }
    static const mrhiPassClass classes[4][2] = {
        {mrhi_passGraphics, mrhi_passGraphics},
        {mrhi_passGraphics, mrhi_passAsyncCompute},
        {mrhi_passAsyncCompute, mrhi_passGraphics},
        {mrhi_passAsyncCompute, mrhi_passAsyncCompute},
    };
    for (int i = 0; i < 4; ++i)
    {
        CheckFramePair(scene, times, classes[i]);
    }
    Long work = MakeLong(scene->device);
    CheckFrameRead(&work, mrhi_passGraphics);
    for (int i = 0; i < 4; ++i)
    {
        CheckFrameOcclusion(scene);
    }
    // Between two queues a missing wait shows in nearly every try, not in all.
    for (int i = 0; i < 4; ++i)
    {
        CheckFrameRead(&work, mrhi_passAsyncCompute);
    }
    for (int i = 0; i < 4; ++i)
    {
        CheckFrameHistory(&work, mrhi_passGraphics, mrhi_passAsyncCompute);
        CheckFrameHistory(&work, mrhi_passAsyncCompute, mrhi_passGraphics);
    }
    CHECK(mrhiDestroyComputePipeline(scene->device, work.pipeline) == mrhi_success &&
              mrhiDestroyBuffer(scene->device, work.words) == mrhi_success &&
              (!timestamps || mrhiDestroyQuerySet(scene->device, times) == mrhi_success),
          "destroyed");
}

// Timestamps of a pass of each class besides graphics: an async compute
// pass's around a dispatch and a transfer pass's around an upload, each
// pass ending no earlier than it starts.
static void CheckPassTimestamps(Scene* scene)
{
    mrhiDevice* device = scene->device;
    mrhiQuerySetId times = MakeQuerySet(device, mrhi_queryTimestamp, 4);
    BeginScene(scene);
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId e = {0};
    mrhiResourceId r = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &e) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &r) == mrhi_success,
          "declared buffers");
    mrhiAccess uses[3] = {Whole(scene->u, mrhi_accessUniform),
                          Whole(scene->d, mrhi_accessStorageReadWrite),
                          Whole(scene->w, mrhi_accessSampled)};
    mrhiPassDef computeDef = mrhiDefaultPassDef();
    computeDef.passClass = mrhi_passAsyncCompute;
    computeDef.accesses = uses;
    computeDef.accessCount = 3;
    computeDef.neverCull = true;
    computeDef.timestampQuerySet = times;
    computeDef.timestampBegin = 0;
    computeDef.timestampEnd = 1;
    LABEL(computeDef, "timed compute");
    mrhiPassId compute = {0};
    CHECK(mrhiAddPass(device, &computeDef, &compute) == mrhi_success, "a timed compute pass");
    mrhiAccess upload = Whole(e, mrhi_accessCopyDestination);
    mrhiPassDef transferDef = mrhiDefaultPassDef();
    transferDef.passClass = mrhi_passTransfer;
    transferDef.accesses = &upload;
    transferDef.accessCount = 1;
    transferDef.timestampQuerySet = times;
    transferDef.timestampBegin = 2;
    transferDef.timestampEnd = 3;
    LABEL(transferDef, "timed transfer");
    mrhiPassId transfer = {0};
    CHECK(mrhiAddPass(device, &transferDef, &transfer) == mrhi_success, "a timed transfer pass");
    mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
    mrhiPassId resolve = CopyPass(device, &resolves, 1);
    mrhiAccess reads[2] = {Whole(e, mrhi_accessCopySource), Whole(r, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    const uint32_t marks[4] = {9, 8, 7, 6};
    const float five[4] = {5.0f, 0.0f, 0.0f, 0.0f};
    CHECK(mrhiPass_Begin(device, compute) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, compute, scene->adding) == mrhi_success &&
              mrhiPass_SetRootBlock(device, compute, 0, five, sizeof(five)) == mrhi_success,
          "an adding pipeline set");
    BindScene(scene, compute);
    CHECK(mrhiPass_Dispatch(device, compute, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, compute) == mrhi_success &&
              mrhiPass_Begin(device, transfer) == mrhi_success &&
              mrhiPass_WriteBuffer(device, transfer, e, 0, marks, sizeof(marks)) == mrhi_success &&
              mrhiPass_End(device, transfer) == mrhi_success,
          "dispatched and uploaded");
    mrhiRequestId marked = {0};
    mrhiRequestId stamps = {0};
    CHECK(mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, times, 0, 4, r, 0) == mrhi_success &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, e, 0, sizeof(marks), &marked) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, r, 0, 32, &stamps) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 2);
    CHECK(Taken(device, marked, (const uint8_t*)marks, sizeof(marks)), "the upload");
    uint64_t ticks[4] = {0};
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, stamps, ticks, sizeof(ticks), &size) == mrhi_success &&
              size == sizeof(ticks),
          "the timestamps");
    CHECK(!s_runs || (ticks[0] != 0 && ticks[1] >= ticks[0]), "the compute pass's timestamps");
    CHECK(!s_runs || (ticks[2] != 0 && ticks[3] >= ticks[2]), "the transfer pass's timestamps");
    CHECK(mrhiDestroyQuerySet(device, times) == mrhi_success, "destroyed");
}

// A multiview pass: one draw into two layers of a target, red in view 0
// and green in view 1; on a device without multiview, the shader
// reading the view index and a pass of two views refused.
static void CheckMultiview(mrhiDevice* device)
{
    mrhiFeatures features = {0};
    mrhiLimits limits;
    CHECK(mrhiDevice_GetFeatures(device, &features) == mrhi_success &&
              mrhiDevice_GetLimits(device, &limits) == mrhi_success,
          "the device's features and limits");
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_multiviewContainer;
    shaderDef.byteCount = sizeof(s_multiviewContainer);
    LABEL(shaderDef, "multiview");
    mrhiShaderId shader = {0};
    mrhiResult made = mrhiCreateShader(device, &shaderDef, &shader);
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.kind = mrhi_texture2dArray;
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 8;
    textureDef.height = 8;
    textureDef.depthOrLayers = 2;
    textureDef.usage = mrhi_textureRenderTarget | mrhi_textureCopySource;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, &textureDef, &texture) == mrhi_success, "two layers");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &t) == mrhi_success,
          "a frame with them");
    mrhiPassDef drawDef = mrhiDefaultPassDef();
    drawDef.colorTargets[0] = (mrhiColorTarget){
        .resource = t,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {0.0f, 0.0f, 1.0f, 1.0f},
    };
    drawDef.colorTargetCount = 1;
    drawDef.viewCount = 2;
    mrhiPassId draw = {0};
    // Vulkan's multiview has six views at least; every driver's two.
    CHECK(!features.multiview || limits.multiviewViews >= 2, "multiview with two views");
    if (!features.multiview || limits.multiviewViews < 2)
    {
        CHECK(features.multiview || made == mrhi_errorUnsupported,
              "no view index without multiview");
        CHECK(!features.multiview || made != mrhi_success ||
                  mrhiDestroyShader(device, shader) == mrhi_success,
              "the shader destroyed");
        CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_errorUnsupported,
              "no two views without multiview");
        CHECK(mrhiDevice_DropFrame(device) == mrhi_success &&
                  mrhiDestroyTexture(device, texture) == mrhi_success,
              "dropped");
        return;
    }
    CHECK(made == mrhi_success, "a shader reading the view index");
    mrhiGraphicsPipelineDef pipelineDef = GraphicsDef(shader);
    pipelineDef.viewCount = 2;
    LABEL(pipelineDef, "two views");
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &pipelineDef, &pipeline, &request) == mrhi_success,
          "a pipeline of two views");
    AwaitPipelines(device, 1, 0);
    LABEL(drawDef, "two views");
    CHECK(mrhiAddPass(device, &drawDef, &draw) == mrhi_success, "a pass of two views");
    mrhiAccess read = Whole(t, mrhi_accessCopySource);
    mrhiPassId reading = CopyPass(device, &read, 1);
    const mrhiTextureCopy source = {.resource = t};
    const mrhiExtent3d extent = {8, 8, 2};
    mrhiRequestId pixels = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success &&
              mrhiPass_ReadTexture(device, reading, &source, &extent, &pixels) == mrhi_success &&
              mrhiPass_End(device, reading) == mrhi_success,
          "drawn in two views and read");
    Finish(device, 1);
    uint8_t expected[2 * 8 * 8 * 4];
    static const uint8_t kRed[4] = {255, 0, 0, 255};
    static const uint8_t kGreen[4] = {0, 255, 0, 255};
    for (size_t i = 0; i < sizeof(expected); i += 4)
    {
        memcpy(&expected[i], i < sizeof(expected) / 2 ? kRed : kGreen, 4);
    }
    CHECK(Taken(device, pixels, expected, sizeof(expected)), "red in view 0, green in view 1");
    CHECK(mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success &&
              mrhiDestroyTexture(device, texture) == mrhi_success,
          "destroyed");
}

// Pipeline statistics: a query around a triangle drawn, one around
// two dispatches of 8 invocations, and a third left unwritten,
// resolved over bytes set to 0xFF. The triangle's input assembly
// counts are exact; the stages after it ran at least once; the
// stages Maul RHI lacks and those outside each query count 0.
static void CheckStatistics(Scene* scene)
{
    enum
    {
        COUNTERS = 11,
    };
    mrhiDevice* device = scene->device;
    mrhiQuerySetId set = MakeQuerySet(device, mrhi_queryPipelineStatistics, 3);
    mrhiBufferDef resultsDef = mrhiDefaultBufferDef();
    resultsDef.size = 512;
    resultsDef.usage = mrhi_bufferQueryResolve | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId results = {0};
    CHECK(mrhiCreateBuffer(device, &resultsDef, &results) == mrhi_success, "a results buffer");
    BeginScene(scene);
    mrhiResourceId r = {0};
    CHECK(mrhiImportBuffer(device, results, &r) == mrhi_success, "imported");
    mrhiAccess fill = Whole(r, mrhi_accessCopyDestination);
    mrhiPassId filled = CopyPass(device, &fill, 1);
    mrhiAccess uses[3] = {Whole(scene->u, mrhi_accessUniform),
                          Whole(scene->d, mrhi_accessStorageReadWrite),
                          Whole(scene->w, mrhi_accessSampled)};
    mrhiPassId draw = DrawPass(scene, uses);
    mrhiPassId dispatch = CopyPass(device, uses, 3);
    mrhiAccess resolves = Whole(r, mrhi_accessQueryResolve);
    mrhiPassId resolve = CopyPass(device, &resolves, 1);
    mrhiAccess reads = Whole(r, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    uint8_t ones[3 * COUNTERS * sizeof(uint64_t)];
    memset(ones, 0xFF, sizeof(ones));
    CHECK(mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, r, 0, ones, sizeof(ones)) == mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success,
          "filled");
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_BeginStatisticsQuery(device, draw, set, 0) == mrhi_success,
          "query 0 begun");
    DrawWith(scene, draw, scene->draw, 2);
    CHECK(mrhiPass_EndStatisticsQuery(device, draw) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success,
          "drawn");
    const float five[4] = {5.0f, 0.0f, 0.0f, 0.0f};
    CHECK(mrhiPass_Begin(device, dispatch) == mrhi_success &&
              mrhiPass_BeginStatisticsQuery(device, dispatch, set, 1) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, dispatch, scene->adding) == mrhi_success &&
              mrhiPass_SetRootBlock(device, dispatch, 0, five, sizeof(five)) == mrhi_success,
          "query 1 begun");
    BindScene(scene, dispatch);
    CHECK(mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success &&
              mrhiPass_Dispatch(device, dispatch, 1, 1, 1) == mrhi_success &&
              mrhiPass_EndStatisticsQuery(device, dispatch) == mrhi_success &&
              mrhiPass_End(device, dispatch) == mrhi_success,
          "dispatched");
    mrhiRequestId request = {0};
    CHECK(mrhiPass_Begin(device, resolve) == mrhi_success &&
              mrhiPass_ResolveQueries(device, resolve, set, 0, 3, r, 0) == mrhi_success &&
              mrhiPass_End(device, resolve) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, r, 0, sizeof(ones), &request) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "resolved");
    Finish(device, 1);
    uint64_t values[3][COUNTERS];
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, request, values, sizeof(values), &size) ==
                  mrhi_success &&
              size == sizeof(values),
          "the counters");
    const uint64_t* drawn = values[0];
    CHECK(!s_runs || (drawn[0] == 3 && drawn[1] == 1), "three vertices, one triangle");
    CHECK(!s_runs || (drawn[2] > 0 && drawn[5] > 0 && drawn[6] > 0 && drawn[7] > 0),
          "vertex, clipping and fragment work");
    CHECK(!s_runs ||
              (drawn[3] == 0 && drawn[4] == 0 && drawn[8] == 0 && drawn[9] == 0 && drawn[10] == 0),
          "no geometry, tessellation or compute work");
    bool dispatched = true;
    bool unwritten = true;
    for (int i = 0; i < COUNTERS - 1; ++i)
    {
        dispatched = dispatched && values[1][i] == 0;
    }
    for (int i = 0; i < COUNTERS; ++i)
    {
        unwritten = unwritten && values[2][i] == 0;
    }
    CHECK(!s_runs || (dispatched && values[1][10] == 16), "16 compute invocations, nothing else");
    CHECK(!s_runs || unwritten, "eleven zeros for the query left unwritten");
    CHECK(mrhiDestroyQuerySet(device, set) == mrhi_success &&
              mrhiDestroyBuffer(device, results) == mrhi_success,
          "destroyed");
}

// Pipelines the program builds, on two threads beside this one, draw
// and compute as those their creation builds: the scene's, whose shader is
// destroyed after, and the constants'. One whose shader went before its
// build is built all the same, one destroyed unbuilt answers stale, and
// one built is built once.
static void CheckBuilt(mrhiDevice* device)
{
    s_builds = true;
    Scene scene = {.device = device};
    MakeScene(&scene);
    CheckDrawFrame(&scene, DRAW_DIRECT);
    CheckCulling(&scene);
    CheckRenderState(&scene);
    CheckConstants(device);
    s_builds = false;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_conformanceContainer;
    shaderDef.byteCount = sizeof(s_conformanceContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiGraphicsPipelineDef def = GraphicsDef(shader);
    def.build = mrhi_buildByProgram;
    mrhiGraphicsPipelineId pipelines[2] = {{0}};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &def, &pipelines[0], &request) == mrhi_success &&
              mrhiCreateGraphicsPipeline(device, &def, &pipelines[1], &request) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success &&
              mrhiDestroyGraphicsPipeline(device, pipelines[1]) == mrhi_success,
          "two to build, their shader and one of them destroyed");
    CHECK(mrhiGraphicsPipeline_Build(device, pipelines[1]) == mrhi_errorStale &&
              mrhiGraphicsPipeline_Build(device, pipelines[0]) == mrhi_success &&
              mrhiGraphicsPipeline_Build(device, pipelines[0]) == mrhi_errorState,
          "the other built, once");
    AwaitPipelines(device, 1, 1);
    CHECK(mrhiDestroyGraphicsPipeline(device, pipelines[0]) == mrhi_success, "destroyed");
}

static void CheckDrawing(mrhiDevice* device, bool timestamps)
{
    Scene scene = {.device = device};
    MakeScene(&scene);
    mrhiFeatures features = {0};
    CHECK(mrhiDevice_GetFeatures(device, &features) == mrhi_success, "its features");
    RUN("binding.draws", {
        CheckDrawFrame(&scene, DRAW_DIRECT);
        CheckNullTargets(&scene);
        CheckSampledTwin(&scene);
        CheckDrawFrame(&scene, DRAW_INDIRECT);
        CheckDrawFrame(&scene, DRAW_INDEXED_INDIRECT);
        CheckDrawFrame(&scene, DRAW_MULTI);
        CheckDrawFrame(&scene, DRAW_INDEXED_MULTI);
        if (features.multiDrawIndirectCount)
        {
            CheckDrawFrame(&scene, DRAW_COUNTED);
            CheckDrawFrame(&scene, DRAW_INDEXED_COUNTED);
        }
    });
    if (!features.multiDrawIndirectCount)
    {
        Skip("binding.draws", "in part, without multiDrawIndirectCount");
    }
    RUN("binding.vertex_slots", CheckVertexSlots(&scene));
    RUN("binding.vertex_sets", CheckVertexSets(&scene));
    RUN("binding.discard", CheckDiscard(&scene));
    RUN("binding.indirect_runs", CheckIndirectRuns(&scene));
    RUN("transfers.clear", {
        CheckClear(&scene);
        CheckIntegerClear(device);
        CheckViewFormat(&scene);
    });
    RUN("binding.culling", CheckCulling(&scene));
    RUN("binding.culled_draw", CheckCulledDraw(&scene));
    RUN("api.queries", CheckQueries(&scene, timestamps));
    RUN("api.resolve_read", CheckResolveRead(&scene, timestamps));
    if (timestamps)
    {
        RUN("api.pass_timestamps", CheckPassTimestamps(&scene));
    }
    else
    {
        Skip("api.pass_timestamps", "without timestampQuery");
    }
    RUN("binding.render_state", CheckRenderState(&scene));
    RUN("binding.root_block", CheckRootBlock(&scene));
    if (features.unclippedDepth)
    {
        RUN("capabilities.unclipped_depth", CheckUnclippedDepth(&scene));
    }
    else
    {
        Skip("capabilities.unclipped_depth", "without unclippedDepth");
    }
    if (features.indirectFirstInstance)
    {
        RUN("capabilities.indirect_first_instance", {
            CheckIndirectFirstInstance(&scene);
            CheckNumberedDraws(&scene, false);
            CheckNumberedDraws(&scene, true);
        });
    }
    else
    {
        Skip("capabilities.indirect_first_instance", "without indirectFirstInstance");
    }
    if (features.dualSourceBlending)
    {
        RUN("capabilities.dual_source_blending", CheckDualSourceBlending(&scene));
    }
    else
    {
        Skip("capabilities.dual_source_blending", "without dualSourceBlending");
    }
    RUN("binding.compute_split", {
        CheckComputeSplit(&scene, timestamps);
        CheckStorageBindings(device, false);
    });
    RUN("binding.constants", CheckConstants(device));
    RUN("binding.names", CheckNames(device));
    RUN("binding.late_loads", CheckLateLoads(device));
    RUN("binding.kept_tables", {
        CheckKeptTables(device);
        CheckKeptScene(&scene);
    });
    RUN("binding.sampler_tables", CheckSamplerTables(device));
    RUN("binding.sampler_tables_full", CheckSamplerTablesFull(device));
    RUN("binding.sampler_tables_turn", CheckSamplerTablesTurn(device));
    if (features.timestampQuery)
    {
        RUN("api.queries_dropped", CheckQueriesDropped(device));
    }
    else
    {
        Skip("api.queries_dropped", "without timestampQuery");
    }
    RUN("hazards.pass_classes", CheckPassClasses(&scene));
    RUN("hazards.frames", CheckFrames(&scene, timestamps));
    if (features.pipelineStatisticsQuery)
    {
        RUN("api.statistics", CheckStatistics(&scene));
    }
    else
    {
        Skip("api.statistics", "without pipelineStatisticsQuery");
    }
    RUN("api.built_pipelines", CheckBuilt(device));
    // After the cases above: once thousands of ranges were written apart,
    // Vulkan's synchronization validation took ten times as long over the
    // many dispatches of hazards.frames, most of the suite's time.
    RUN("binding.many_tables", CheckManyTables(device));
}

// One of two passes recorded at once (threads.recording): its device
// and pass, the buffer it uploads its value to, the steps it has
// recorded, and whether every call held. A thread records it, so it
// counts no failure itself.
typedef struct Recorder
{
    mrhiDevice* device;
    mrhiPassId pass;
    mrhiResourceId buffer;
    uint32_t value;
    int step;
    bool held;
} Recorder;

// Records a pass's next step: its begin, an upload of 64 words of its
// value, its end.
static void RecordStep(Recorder* recorder)
{
    uint32_t words[64];
    for (size_t i = 0; i < 64; ++i)
    {
        words[i] = recorder->value;
    }
    switch (recorder->step++)
    {
    case 0:
        recorder->held = mrhiPass_Begin(recorder->device, recorder->pass) == mrhi_success;
        break;
    case 1:
        recorder->held = recorder->held &&
                         mrhiPass_WriteBuffer(recorder->device, recorder->pass, recorder->buffer, 0,
                                              words, sizeof(words)) == mrhi_success;
        break;
    default:
        recorder->held =
            recorder->held && mrhiPass_End(recorder->device, recorder->pass) == mrhi_success;
        break;
    }
}

#ifdef MRHI_TEST_WEB
// No threads in the web builds: the passes record interleaved, call by
// call.
static void RecordBoth(Recorder* first, Recorder* second)
{
    for (int i = 0; i < 3; ++i)
    {
        RecordStep(first);
        RecordStep(second);
    }
}
#elif defined(_WIN32)
static DWORD WINAPI RecordAll(void* recorder)
{
    for (int i = 0; i < 3; ++i)
    {
        RecordStep(recorder);
    }
    return 0;
}

// The second pass on a thread of its own while this one records the
// first.
static void RecordBoth(Recorder* first, Recorder* second)
{
    HANDLE thread = CreateThread(nullptr, 0, RecordAll, second, 0, nullptr);
    CHECK(thread != nullptr, "a thread");
    RecordAll(first);
    if (thread != nullptr)
    {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
}
#else
static void* RecordAll(void* recorder)
{
    for (int i = 0; i < 3; ++i)
    {
        RecordStep(recorder);
    }
    return nullptr;
}

// The second pass on a thread of its own while this one records the
// first.
static void RecordBoth(Recorder* first, Recorder* second)
{
    pthread_t thread;
    bool started = pthread_create(&thread, nullptr, RecordAll, second) == 0;
    CHECK(started, "a thread");
    RecordAll(first);
    if (started)
    {
        pthread_join(thread, nullptr);
    }
}
#endif

// Two passes of one frame recorded at once, each uploading its own value
// to its own buffer, then both read back: passes of a frame may record on
// different threads.
static void CheckThreads(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    Recorder recorders[2] = {
        {.device = device, .buffer = Declared(device, 256), .value = 0x11111111u},
        {.device = device, .buffer = Declared(device, 256), .value = 0x22222222u},
    };
    for (int i = 0; i < 2; ++i)
    {
        mrhiAccess fill = Whole(recorders[i].buffer, mrhi_accessCopyDestination);
        recorders[i].pass = CopyPass(device, &fill, 1);
    }
    mrhiAccess reads[2] = {Whole(recorders[0].buffer, mrhi_accessCopySource),
                           Whole(recorders[1].buffer, mrhi_accessCopySource)};
    mrhiPassId read = CopyPass(device, reads, 2);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    RecordBoth(&recorders[0], &recorders[1]);
    CHECK(recorders[0].held && recorders[1].held, "both recorded");
    mrhiRequestId requests[2] = {{0}, {0}};
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, recorders[0].buffer, 0, 256, &requests[0]) ==
                  mrhi_success &&
              mrhiPass_ReadBuffer(device, read, recorders[1].buffer, 0, 256, &requests[1]) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "read");
    Finish(device, 2);
    for (int i = 0; i < 2; ++i)
    {
        uint32_t expected[64];
        for (size_t j = 0; j < 64; ++j)
        {
            expected[j] = recorders[i].value;
        }
        CHECK(Taken(device, requests[i], (const uint8_t*)expected, sizeof(expected)),
              "each pass's own upload");
    }
}

// What a texel of a filled transient holds.
typedef enum Filled
{
    // Floats of 16 or 32 bits, or the three of rg11b10Ufloat, NaN each.
    FILLED_HALVES,
    FILLED_FLOATS,
    FILLED_PACKED,
    // Every bit set.
    FILLED_ONES,
    // The bytes of magenta.
    FILLED_MAGENTA,
    FILLED_MAGENTA10,
    // A depth of 0.8.
    FILLED_DEPTH,
    // A stencil of 205.
    FILLED_STENCIL,
} Filled;

// A texture of the filled transients case: what it is, its def, how the
// one pass that uses it before it is read does, and what the parts it
// leaves out hold.
typedef struct FilledTexture
{
    const char* what;
    mrhiFormat format;
    mrhiTextureKind kind;
    uint32_t depthOrLayers;
    uint32_t mips;
    // The use of its first mip and layer: FILLED_BY_TARGET, which clears it,
    // or an access that writes nothing.
    mrhiAccessKind use;
    uint32_t bytes;
    Filled filled;
} FilledTexture;

#define FILLED_SIZE 8u

// The use of a pass that renders to the part, as no access reads what
// nobody wrote.
#define FILLED_BY_TARGET mrhi_accessSampled

static bool IsNanHalf(const uint8_t* bytes)
{
    uint32_t bits = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8;
    return (bits & 0x7C00u) == 0x7C00u && (bits & 0x3FFu) != 0;
}

// Whether texels hold a filling.
static bool HoldsFill(const uint8_t* bytes, size_t size, Filled filled)
{
    bool holds = true;
    for (size_t i = 0; i < size && holds; ++i)
    {
        uint32_t word = 0;
        float value = 0.0f;
        if (i % 4 == 0 && i + 4 <= size)
        {
            memcpy(&word, bytes + i, sizeof(word));
            memcpy(&value, bytes + i, sizeof(value));
        }
        switch (filled)
        {
        case FILLED_HALVES:
            holds = i % 2 != 0 || IsNanHalf(bytes + i);
            break;
        case FILLED_FLOATS:
            holds = i % 4 != 0 || value != value;
            break;
        case FILLED_PACKED:
            // 6, 6 and 5 bits of mantissa, each under 5 of exponent.
            holds = i % 4 != 0 ||
                    ((word >> 6 & 31) == 31 && (word & 63) != 0 && (word >> 17 & 31) == 31 &&
                     (word >> 11 & 63) != 0 && (word >> 27 & 31) == 31 && (word >> 22 & 31) != 0);
            break;
        case FILLED_ONES:
            holds = bytes[i] == 0xFF;
            break;
        case FILLED_MAGENTA:
            // Its red and blue swap places in a bgra format, to no effect.
            holds = bytes[i] == (i % 4 == 1 ? 0 : 0xFF);
            break;
        case FILLED_MAGENTA10:
            holds = i % 4 != 0 || word == 0xFFF003FFu;
            break;
        case FILLED_DEPTH:
            holds = i % 4 != 0 || (value > 0.7999f && value < 0.8001f);
            break;
        case FILLED_STENCIL:
            holds = bytes[i] == 205;
            break;
        }
    }
    return holds;
}

static uint32_t BlockOf(const FilledTexture* f)
{
    return f->format == mrhi_formatBc1RgbaUnorm ? 4 : 1;
}

// Its layers, or a volume's depth slices at a mip.
static uint32_t SlicesOf(const FilledTexture* f, uint32_t mip)
{
    return f->kind == mrhi_texture3d ? f->depthOrLayers >> mip : f->depthOrLayers;
}

// Declares the texture, uses its first mip and layer, and reads every part
// of it back in one frame: whether the parts the use left out are filled,
// and what it cleared holds zeros.
static bool ReadsFilled(mrhiDevice* device, const FilledTexture* f)
{
    enum
    {
        MIPS = 2,
    };
    bool depth = f->filled == FILLED_DEPTH;
    bool stencil = f->filled == FILLED_STENCIL;
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = f->format;
    def.kind = f->kind;
    def.width = FILLED_SIZE;
    def.height = FILLED_SIZE;
    def.depthOrLayers = f->depthOrLayers;
    def.mipLevels = f->mips;
    LABEL(def, "filled transient");
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareTexture(device, &def, &t) == mrhi_success,
          f->what);
    mrhiPassDef use = mrhiDefaultPassDef();
    const mrhiAccess part = {
        .resource = t,
        .kind = f->use,
        .range = {.mipCount = 1, .layerCount = 1},
    };
    use.neverCull = true;
    if (f->use != FILLED_BY_TARGET)
    {
        use.accesses = &part;
        use.accessCount = 1;
    }
    else if (depth || stencil)
    {
        use.depthTarget = (mrhiDepthTarget){
            .resource = t,
            .depthLoad = mrhi_loadClear,
            .stencilLoad = stencil ? mrhi_loadClear : mrhi_loadKeep,
        };
    }
    else
    {
        use.colorTargets[0] = (mrhiColorTarget){.resource = t, .load = mrhi_loadClear};
        use.colorTargetCount = 1;
    }
    mrhiPassId first = {0};
    CHECK(mrhiAddPass(device, &use, &first) == mrhi_success, "a pass using a part of it");
    mrhiAccess whole = Whole(t, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &whole, 1);
    mrhiResourcePlan plan = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiResource_GetPlan(device, t, &plan) == mrhi_success &&
              plan.fill == mrhi_transientFillLoud,
          f->what);
    CHECK(mrhiPass_Begin(device, first) == mrhi_success &&
              mrhiPass_End(device, first) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success,
          "recorded");
    mrhiRequestId requests[MIPS] = {0};
    for (uint32_t mip = 0; mip < f->mips; ++mip)
    {
        uint32_t size = FILLED_SIZE >> mip;
        // A depth format is read in all its layers at once.
        const mrhiExtent3d extent = {size, size, SlicesOf(f, mip)};
        const mrhiTextureCopy source = {
            .resource = t,
            .mip = mip,
            .aspect = depth     ? mrhi_aspectDepthOnly
                      : stencil ? mrhi_aspectStencilOnly
                                : mrhi_aspectAll,
        };
        CHECK(mrhiPass_ReadTexture(device, read, &source, &extent, &requests[mip]) == mrhi_success,
              f->what);
    }
    CHECK(mrhiPass_End(device, read) == mrhi_success, "read");
    Finish(device, f->mips);
    static const uint8_t zeros[1024];
    bool reads = true;
    for (uint32_t mip = 0; mip < f->mips; ++mip)
    {
        uint8_t bytes[2048];
        size_t taken = 0;
        uint32_t across = (FILLED_SIZE >> mip) / BlockOf(f);
        size_t slice = (size_t)across * across * f->bytes;
        reads = mrhiRequest_TakeReadback(device, requests[mip], bytes, sizeof(bytes), &taken) ==
                    mrhi_success &&
                taken == slice * SlicesOf(f, mip) && reads;
        for (size_t at = 0; at < taken && reads && s_runs; at += slice)
        {
            // The first part is the pass's: cleared by a target.
            bool own = mip == 0 && at == 0 && f->use == FILLED_BY_TARGET;
            reads =
                own ? memcmp(bytes, zeros, slice) == 0 : HoldsFill(bytes + at, slice, f->filled);
        }
    }
    return reads;
}

// Two buffers of a frame in the same memory, one after the other, each
// written in its first bytes alone: the rest of each reads as set bits,
// though the first was filled and written where the second is.
static void CheckFilledBuffers(mrhiDevice* device)
{
    enum
    {
        BYTES = 1000,
        WRITTEN = 16,
    };
    static uint8_t pattern[WRITTEN];
    static uint8_t expected[BYTES];
    memset(pattern, 0x5A, sizeof(pattern));
    memset(expected, 0xFF, sizeof(expected));
    memcpy(expected, pattern, sizeof(pattern));
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiPassId passes[4] = {0};
    mrhiResourceId buffers[2] = {0};
    for (int i = 0; i < 2; ++i)
    {
        buffers[i] = Declared(device, BYTES);
        mrhiAccess write = Whole(buffers[i], mrhi_accessCopyDestination);
        mrhiAccess read = Whole(buffers[i], mrhi_accessCopySource);
        passes[2 * i] = CopyPass(device, &write, 1);
        passes[2 * i + 1] = CopyPass(device, &read, 1);
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiResourcePlan plans[2] = {0};
    CHECK(mrhiResource_GetPlan(device, buffers[0], &plans[0]) == mrhi_success &&
              mrhiResource_GetPlan(device, buffers[1], &plans[1]) == mrhi_success &&
              plans[0].fill == mrhi_transientFillLoud && plans[1].fill == mrhi_transientFillLoud &&
              plans[0].memoryOffset == plans[1].memoryOffset,
          "both filled, in the same memory");
    mrhiRequestId requests[2] = {0};
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[2 * i]) == mrhi_success &&
                  mrhiPass_WriteBuffer(device, passes[2 * i], buffers[i], 0, pattern, WRITTEN) ==
                      mrhi_success &&
                  mrhiPass_End(device, passes[2 * i]) == mrhi_success &&
                  mrhiPass_Begin(device, passes[2 * i + 1]) == mrhi_success &&
                  mrhiPass_ReadBuffer(device, passes[2 * i + 1], buffers[i], 0, BYTES,
                                      &requests[i]) == mrhi_success &&
                  mrhiPass_End(device, passes[2 * i + 1]) == mrhi_success,
              "written in part and read");
    }
    Finish(device, 2);
    CHECK(Taken(device, requests[0], expected, BYTES) &&
              Taken(device, requests[1], expected, BYTES),
          "set bits where nobody wrote");
}

// A buffer whose bytes may be indirect arguments holds zeros.
static void CheckFilledArguments(mrhiDevice* device)
{
    static const uint8_t zeros[64];
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId buffer = Declared(device, sizeof(zeros));
    mrhiPassId passes[3] = {0};
    mrhiAccess access = Whole(buffer, mrhi_accessCopyDestination);
    passes[0] = CopyPass(device, &access, 1);
    access = Whole(buffer, mrhi_accessIndirect);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.accesses = &access;
    def.accessCount = 1;
    CHECK(mrhiAddPass(device, &def, &passes[1]) == mrhi_success, "a pass that may dispatch");
    access = Whole(buffer, mrhi_accessCopySource);
    passes[2] = CopyPass(device, &access, 1);
    mrhiResourcePlan plan = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiResource_GetPlan(device, buffer, &plan) == mrhi_success &&
              plan.fill == mrhi_transientFillZeros,
          "filled with zeros");
    mrhiRequestId request = {0};
    for (int i = 0; i < 3; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                  (i != 2 || mrhiPass_ReadBuffer(device, passes[i], buffer, 0, sizeof(zeros),
                                                 &request) == mrhi_success) &&
                  mrhiPass_End(device, passes[i]) == mrhi_success,
              "recorded");
    }
    Finish(device, 1);
    CHECK(Taken(device, request, zeros, sizeof(zeros)), "zeros where nobody wrote");
}

// A target of four samples, which no copy writes: filled before the pass
// that drops what it renders, and loaded by the next, whose resolve ends
// the frame with success.
static void CheckFilledSamples(mrhiDevice* device, mrhiFormat format)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = format;
    def.width = FILLED_SIZE;
    def.height = FILLED_SIZE;
    mrhiResourceId resolved = {0};
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareTexture(device, &def, &resolved) == mrhi_success,
          "a frame");
    def.sampleCount = 4;
    CHECK(mrhiDeclareTexture(device, &def, &t) == mrhi_success, "four samples");
    mrhiPassId passes[2] = {0};
    for (int i = 0; i < 2; ++i)
    {
        mrhiPassDef pass = mrhiDefaultPassDef();
        pass.colorTargets[0] = (mrhiColorTarget){
            .resource = t,
            .load = i == 0 ? mrhi_loadClear : mrhi_loadKeep,
            .store = mrhi_storeDiscard,
            .resolve = i == 0 ? (mrhiResourceId){0} : resolved,
        };
        pass.colorTargetCount = 1;
        pass.neverCull = true;
        CHECK(mrhiAddPass(device, &pass, &passes[i]) == mrhi_success, "a pass");
    }
    mrhiResourcePlan plan = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiResource_GetPlan(device, t, &plan) == mrhi_success &&
              plan.fill == mrhi_transientFillLoud,
          "filled");
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                  mrhiPass_End(device, passes[i]) == mrhi_success,
              "recorded");
    }
    Finish(device, 0);
}

// Whether the adapter is the Android emulator's SwiftShader, which clears
// only the first slice of a volume that can also be a target. SwiftShader
// has mended it since ("Fix vkCmdClearColorImage of 3D images"), so its
// newer copies on other systems are tested.
static bool ClearsOneSlice(mrhiInstance* instance, mrhiAdapterId adapter)
{
#ifdef __ANDROID__
    static const char kName[] = "SwiftShader";
    mrhiAdapterInfo info;
    return mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success &&
           info.nameLength >= sizeof(kName) - 1 && memcmp(info.name, kName, sizeof(kName) - 1) == 0;
#else
    (void)instance;
    (void)adapter;
    return false;
#endif
}

// On a device that fills transients, every part of one that no pass wrote
// reads as the contract says, in the first frame and the next, which keeps
// its memory: textures of every format that is read back, whichever way a
// driver fills them, and buffers.
static void CheckFilledTransients(mrhiInstance* instance, mrhiAdapterId adapter,
                                  const mrhiFeatures* features)
{
    static const FilledTexture textures[] = {
        {"rgba8Unorm", mrhi_formatRgba8Unorm, mrhi_texture2dArray, 2, 2, mrhi_accessCopyDestination,
         4, FILLED_MAGENTA},
        {"an rgba8Unorm target", mrhi_formatRgba8Unorm, mrhi_texture2dArray, 2, 2, FILLED_BY_TARGET,
         4, FILLED_MAGENTA},
        {"rgba8UnormSrgb", mrhi_formatRgba8UnormSrgb, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 4,
         FILLED_MAGENTA},
        {"bgra8Unorm", mrhi_formatBgra8Unorm, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 4,
         FILLED_MAGENTA},
        {"an rgba8Unorm storage texture", mrhi_formatRgba8Unorm, mrhi_texture2d, 1, 1,
         mrhi_accessStorageWrite, 4, FILLED_MAGENTA},
        {"an rgba8Unorm volume", mrhi_formatRgba8Unorm, mrhi_texture3d, 4, 2,
         mrhi_accessCopyDestination, 4, FILLED_MAGENTA},
        {"r8Unorm", mrhi_formatR8Unorm, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 1, FILLED_ONES},
        {"rgb10a2Unorm", mrhi_formatRgb10a2Unorm, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 4,
         FILLED_MAGENTA10},
        {"r16Float", mrhi_formatR16Float, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 2, FILLED_HALVES},
        {"rgba16Float", mrhi_formatRgba16Float, mrhi_texture2dArray, 2, 2,
         mrhi_accessCopyDestination, 8, FILLED_HALVES},
        {"an rgba16Float target", mrhi_formatRgba16Float, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 8,
         FILLED_HALVES},
        {"an rgba16Float storage texture", mrhi_formatRgba16Float, mrhi_texture2dArray, 2, 2,
         mrhi_accessStorageWrite, 8, FILLED_HALVES},
        {"an rgba16Float volume", mrhi_formatRgba16Float, mrhi_texture3d, 4, 2,
         mrhi_accessStorageWrite, 8, FILLED_HALVES},
        {"r32Float", mrhi_formatR32Float, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 4, FILLED_FLOATS},
        {"rgba32Float", mrhi_formatRgba32Float, mrhi_texture2d, 1, 2, mrhi_accessCopyDestination,
         16, FILLED_FLOATS},
        {"rg11b10Ufloat", mrhi_formatRg11b10Ufloat, mrhi_texture2d, 1, 2,
         mrhi_accessCopyDestination, 4, FILLED_PACKED},
        {"r32Uint", mrhi_formatR32Uint, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 4, FILLED_ONES},
        {"an r32Uint storage texture", mrhi_formatR32Uint, mrhi_texture2d, 1, 1,
         mrhi_accessStorageWrite, 4, FILLED_ONES},
        {"r32Sint", mrhi_formatR32Sint, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 4, FILLED_ONES},
        {"depth32Float", mrhi_formatDepth32Float, mrhi_texture2dArray, 2, 2, FILLED_BY_TARGET, 4,
         FILLED_DEPTH},
        {"a stencil", mrhi_formatDepthStencil, mrhi_texture2d, 1, 2, FILLED_BY_TARGET, 1,
         FILLED_STENCIL},
        {"BC1 blocks", mrhi_formatBc1RgbaUnorm, mrhi_texture2d, 1, 2, mrhi_accessCopyDestination, 8,
         FILLED_ONES},
    };
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features = *features;
    def.fillTransients = true;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success,
          "a device that fills transients");
    bool oneSlice = ClearsOneSlice(instance, adapter);
    for (int frame = 0; frame < 2; ++frame)
    {
        for (size_t i = 0; i < sizeof(textures) / sizeof(textures[0]); ++i)
        {
            const FilledTexture* f = &textures[i];
            if (f->kind == mrhi_texture3d && f->filled == FILLED_MAGENTA && oneSlice)
            {
                printf("case transfers.filled_transients: without %s, which this SwiftShader "
                       "clears in its first slice alone\n",
                       f->what);
                continue;
            }
            if (f->format != mrhi_formatBc1RgbaUnorm || features->textureCompressionBc)
            {
                CHECK(ReadsFilled(device, f), f->what);
            }
        }
        CheckFilledBuffers(device);
        CheckFilledArguments(device);
        CheckFilledSamples(device, mrhi_formatRgba8Unorm);
        CheckFilledSamples(device, mrhi_formatRgba16Float);
    }
    mrhiDestroyDevice(device);
}

// A device lost through mrhiDevice_SimulateLoss with a frame and its
// readback running: the notice, then both answered lost, the report,
// calls answering lost, a clean destroy, and a new device on the
// same adapter.
static void CheckLoss(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success,
          "a device");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId buffer = Declared(device, 256);
    mrhiAccess fill = Whole(buffer, mrhi_accessCopyDestination);
    mrhiPassId filled = CopyPass(device, &fill, 1);
    mrhiAccess reads = Whole(buffer, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    const uint32_t words[4] = {1, 2, 3, 4};
    mrhiRequestId readback = {0};
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, filled) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filled, buffer, 0, words, sizeof(words)) ==
                  mrhi_success &&
              mrhiPass_End(device, filled) == mrhi_success &&
              mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadBuffer(device, read, buffer, 0, sizeof(words), &readback) ==
                  mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "a frame running");
    CHECK(mrhiDevice_SimulateLoss(device) == mrhi_success &&
              mrhiDevice_GetState(device) == mrhi_deviceLost,
          "lost at once");
    mrhiDeviceNotification notice;
    CHECK(mrhiDevice_TakeNotification(device, &notice) == mrhi_success &&
              notice.kind == mrhi_deviceLostNotice,
          "the notice first");
    CHECK(mrhiDevice_TakeNotification(device, &notice) == mrhi_success &&
              notice.kind == mrhi_deviceFrameDone && notice.request.index1 == token.index1 &&
              notice.outcome == mrhi_errorDeviceLost,
          "the frame answered lost");
    CHECK(mrhiDevice_TakeNotification(device, &notice) == mrhi_success &&
              notice.kind == mrhi_deviceReadbackReady && notice.request.index1 == readback.index1 &&
              notice.outcome == mrhi_errorDeviceLost,
          "its readback answered lost");
    mrhiDeviceLossReport report;
    CHECK(mrhiDevice_GetLossReport(device, &report) == mrhi_success &&
              report.reason == mrhi_lossSimulated && report.lastSubmitted.index1 == token.index1,
          "the report");
    CHECK(mrhiDevice_SimulateLoss(device) == mrhi_errorDeviceLost &&
              mrhiDevice_BeginFrame(device, &frame) == mrhi_errorDeviceLost,
          "lost from then on");
    mrhiDestroyDevice(device);
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success &&
              mrhiDevice_GetState(device) == mrhi_deviceReady,
          "a new device on the adapter");
    mrhiDestroyDevice(device);
}

// Opens a device on the adapter, makes a compute pipeline on it and
// exports its pipeline cache into s_cache.
static void ExportCache(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    bool ready = mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
                 NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success;
    CHECK(ready, "a device to export from");
    if (!ready)
    {
        return;
    }
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_conformanceContainer;
    shaderDef.byteCount = sizeof(s_conformanceContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader to cache");
    mrhiComputePipelineDef compute = mrhiDefaultComputePipelineDef();
    compute.shader = shader;
    compute.entry = "cs";
    compute.entryLength = 2;
    const mrhiConstantValue scale = {.id = 0, .value = 3.0};
    compute.constants = &scale;
    compute.constantCount = 1;
    mrhiComputePipelineId pipeline = {0};
    CHECK(mrhiCreateComputePipeline(device, &compute, &pipeline, &request) == mrhi_success,
          "a compute pipeline to cache");
    AwaitPipelines(device, 1, 0);
    CHECK(mrhiDevice_GetPipelineCache(device, s_cache, sizeof(s_cache), &s_cacheBytes) ==
              mrhi_success,
          "the cache exported");
    mrhiDestroyDevice(device);
}

// A device made with the cache the one before it exported takes it.
static void CheckCacheImport(mrhiInstance* instance, mrhiAdapterId adapter)
{
    ExportCache(instance, adapter);
    if (s_cacheBytes > sizeof(s_cache))
    {
        // Not exported, which has failed already: its size is what it needs.
        return;
    }
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.pipelineCache = s_cache;
    def.pipelineCacheBytes = s_cacheBytes;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "a device");
    mrhiInstanceNotification record;
    CHECK(NextInstance(instance, &record) == mrhi_success, "ready");
    CHECK(mrhiDevice_GetPipelineCacheOutcome(device) == mrhi_success, "its own cache taken");
    mrhiDestroyDevice(device);
}

// Opens a device on an adapter with the features asked for, which it
// answers ready at the next poll with them granted.
// A device opened with features: granted as asked, with a timestamp
// period where it has timestamps.
static void CheckOpened(mrhiDevice* device, const mrhiFeatures* asked)
{
    mrhiFeatures granted;
    CHECK(mrhiDevice_GetFeatures(device, &granted) == mrhi_success &&
              memcmp(&granted, asked, sizeof(granted)) == 0,
          "granted as asked");
    double period = 0.0;
    mrhiResult status = mrhiDevice_GetTimestampPeriod(device, &period);
    CHECK(asked->timestampQuery ? status == mrhi_success && period > 0.0
                                : status == mrhi_errorUnsupported,
          "a timestamp period with timestamps");
}

// On an adapter without timestampQuery, a device asking for it is
// refused as unsupported.
static void CheckTimestampsRefused(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.timestampQuery = true;
    mrhiDevice* refused = nullptr;
    mrhiRequestId opening;
    CHECK(mrhiCreateDevice(instance, &def, &refused, &opening) == mrhi_errorUnsupported &&
              refused == nullptr,
          "timestamps refused where the adapter has none");
}

// A device of the adapter that shares textures.
static mrhiDevice* SharingDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.sharedTextures = true;
    LABEL(def, "conformance");
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success,
          "a device sharing textures");
    return device;
}

// Whether a shared texture is the device's to use.
static bool SharedReady(mrhiDevice* device, mrhiTextureId texture)
{
    bool ready = false;
    CHECK(mrhiTexture_IsSharedReady(device, texture, &ready) == mrhi_success, "asked");
    return ready;
}

// One turn on a shared texture of 16 by 16 texels: a frame that uploads
// texels to it, reads it back, or neither, and hands it over; finished.
static void SharedTurn(mrhiDevice* device, mrhiTextureId texture, const uint8_t* upload,
                       const uint8_t* expected)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &t) == mrhi_success,
          "imported in its turn");
    mrhiAccess access =
        Whole(t, upload != nullptr ? mrhi_accessCopyDestination : mrhi_accessCopySource);
    mrhiPassId pass =
        upload != nullptr || expected != nullptr ? CopyPass(device, &access, 1) : (mrhiPassId){0};
    CHECK(mrhiResource_HandOver(device, t) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "handed over");
    const mrhiTextureCopy texels = {.resource = t};
    const mrhiTexelLayout layout = {.bytesPerRow = 64, .rowsPerImage = 16};
    const mrhiExtent3d extent = {16, 16, 1};
    mrhiRequestId read = {0};
    if (upload != nullptr)
    {
        CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
                  mrhiPass_WriteTexture(device, pass, &texels, upload, 1024, &layout, &extent) ==
                      mrhi_success &&
                  mrhiPass_End(device, pass) == mrhi_success,
              "uploaded");
    }
    if (expected != nullptr)
    {
        CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
                  mrhiPass_ReadTexture(device, pass, &texels, &extent, &read) == mrhi_success &&
                  mrhiPass_End(device, pass) == mrhi_success,
              "read");
    }
    Finish(device, expected != nullptr ? 1 : 0);
    CHECK(expected == nullptr || Taken(device, read, expected, 1024), "the other device's texels");
}

// Closes the program's handles of a description once it is imported:
// NT handles on Windows, Vulkan's file descriptors elsewhere, and Metal's
// mach ports' send rights on Apple systems. The test driver's are no
// platform's.
static void CloseShared(const mrhiSharedTexture* shared)
{
#ifdef _WIN32
    if (shared->driver != mrhi_driverTest)
    {
        CloseHandle((HANDLE)(uintptr_t)shared->memory);
        CloseHandle((HANDLE)(uintptr_t)shared->timeline);
    }
#elif !defined(MRHI_TEST_WEB)
    if (shared->driver == mrhi_driverVulkan)
    {
        (void)close((int)shared->memory);
        (void)close((int)shared->timeline);
    }
#ifdef __APPLE__
    if (shared->driver == mrhi_driverMetal)
    {
        (void)mach_port_deallocate(mach_task_self(), (mach_port_t)shared->memory);
        (void)mach_port_deallocate(mach_task_self(), (mach_port_t)shared->timeline);
    }
#endif
#else
    (void)shared;
#endif
}

// A turn whose frame samples a shared texture of 16 by 16 texels in a
// draw, then copies it for a readback, and hands it over. The plan puts
// no barrier before the draw, as the texture rests in the state it
// samples in, so a driver whose API rests it otherwise moves it at that
// first use.
static void SampledTurn(Scene* scene, mrhiTextureId texture, const uint8_t* expected)
{
    mrhiDevice* device = scene->device;
    BeginScene(scene);
    mrhiResourceId s = {0};
    CHECK(mrhiImportTexture(device, texture, &s) == mrhi_success, "imported in its turn");
    mrhiAccess upload = Whole(scene->u, mrhi_accessCopyDestination);
    mrhiPassId copy = CopyPass(device, &upload, 1);
    mrhiAccess draws[3] = {Whole(scene->u, mrhi_accessUniform),
                           Whole(scene->d, mrhi_accessStorageReadWrite),
                           Whole(s, mrhi_accessSampled)};
    mrhiPassId draw = DrawPass(scene, draws);
    mrhiAccess reads = Whole(s, mrhi_accessCopySource);
    mrhiPassId read = CopyPass(device, &reads, 1);
    CHECK(mrhiResource_HandOver(device, s) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "handed over");
    CHECK(mrhiPass_Begin(device, copy) == mrhi_success &&
              mrhiPass_WriteBuffer(device, copy, scene->u, 0, kColor, sizeof(kColor)) ==
                  mrhi_success &&
              mrhiPass_End(device, copy) == mrhi_success,
          "the color uploaded");
    const float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK(mrhiPass_Begin(device, draw) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, draw, scene->draw) == mrhi_success &&
              mrhiPass_SetRootBlock(device, draw, 0, tint, sizeof(tint)) == mrhi_success,
          "a pipeline set");
    const mrhiBinding buffers[2] = {
        {.slot = 0, .resource = scene->u, .size = MRHI_WHOLE_SIZE},
        {.slot = 1, .resource = scene->d, .size = MRHI_WHOLE_SIZE},
    };
    const mrhiBinding sampled[2] = {
        {.slot = 0,
         .resource = s,
         .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING}},
        {.slot = 1, .sampler = scene->sampler},
    };
    const mrhiTextureCopy texels = {.resource = s};
    const mrhiExtent3d extent = {16, 16, 1};
    mrhiRequestId request = {0};
    CHECK(mrhiPass_SetBindings(device, draw, 0, buffers, 2) == mrhi_success &&
              mrhiPass_SetBindings(device, draw, 1, sampled, 2) == mrhi_success &&
              mrhiPass_Draw(device, draw, 3, 1, 2, 0) == mrhi_success &&
              mrhiPass_End(device, draw) == mrhi_success,
          "the shared texture sampled");
    CHECK(mrhiPass_Begin(device, read) == mrhi_success &&
              mrhiPass_ReadTexture(device, read, &texels, &extent, &request) == mrhi_success &&
              mrhiPass_End(device, read) == mrhi_success,
          "then copied");
    Finish(device, 1);
    CHECK(Taken(device, request, expected, 1024), "the maker's texels, after a draw sampled them");
}

// A texture shared by two devices of the adapter, standing for two
// processes: each side's turn begins once the frame that handed it over
// has finished; the opener reads what the maker wrote, hands a turn back
// without a pass, and samples the maker's next texels in a draw before
// it reads them.
static void CheckSharedTextures(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDevice* maker = SharingDevice(instance, adapter);
    mrhiDevice* opener = SharingDevice(instance, adapter);
    Scene scene = {.device = opener};
    MakeScene(&scene);
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 16;
    def.height = 16;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination | mrhi_textureShared;
    mrhiTextureId made = {0};
    mrhiSharedTexture shared = {0};
    CHECK(mrhiCreateTexture(maker, &def, &made) == mrhi_success && SharedReady(maker, made) &&
              mrhiTexture_ExportShared(maker, made, &shared) == mrhi_success,
          "made and exported in the maker's first turn");
    mrhiSharedTextureDef open = mrhiDefaultSharedTextureDef();
    open.shared = shared;
    // The driver refuses another adapter's description and memory other
    // than described, and keeps none of the program's handles, which then
    // open the texture.
    mrhiSharedTextureDef other = open;
    other.shared.adapter[0] ^= 1u;
    mrhiTextureId opened = {0};
    CHECK(mrhiImportSharedTexture(opener, &other, &opened) == mrhi_errorUnsupported,
          "another adapter's refused");
    other = open;
    other.shared.bytes += 1;
    CHECK(mrhiImportSharedTexture(opener, &other, &opened) == mrhi_errorPlatform,
          "memory other than described refused");
    CHECK(mrhiImportSharedTexture(opener, &open, &opened) == mrhi_success &&
              !SharedReady(opener, opened),
          "opened, the maker's turn");
    CloseShared(&shared);
    static uint8_t texels[3][1024];
    for (size_t i = 0; i < 1024; ++i)
    {
        texels[0][i] = (uint8_t)i;
        texels[1][i] = (uint8_t)(255 - i);
        texels[2][i] = (uint8_t)(i * 7);
    }
    SharedTurn(maker, made, texels[0], nullptr);
    CHECK(SharedReady(opener, opened) && !SharedReady(maker, made),
          "the opener's once the maker's frame finished");
    SharedTurn(opener, opened, nullptr, texels[0]);
    CHECK(SharedReady(maker, made) && !SharedReady(opener, opened), "back to the maker");
    SharedTurn(maker, made, texels[1], nullptr);
    SharedTurn(opener, opened, nullptr, nullptr);
    CHECK(SharedReady(maker, made), "handed back without a pass");
    SharedTurn(maker, made, texels[2], nullptr);
    SampledTurn(&scene, opened, texels[2]);
    CHECK(mrhiDestroyTexture(maker, made) == mrhi_success &&
              mrhiDestroyTexture(opener, opened) == mrhi_success,
          "destroyed");
    mrhiDestroyDevice(opener);
    mrhiDestroyDevice(maker);
}

// The usages a texture of the graph may have, each with the access it is
// for and the class of pass that can make it beside graphics.
typedef struct LoneUsage
{
    mrhiTextureUsage usage;
    mrhiAccessKind access;
    mrhiPassClass passClass;
} LoneUsage;

static const LoneUsage s_loneUsages[] = {
    {mrhi_textureCopyDestination, mrhi_accessCopyDestination, mrhi_passTransfer},
    {mrhi_textureSampled, mrhi_accessSampled, mrhi_passAsyncCompute},
    {mrhi_textureStorage, mrhi_accessStorageWrite, mrhi_passAsyncCompute},
    {mrhi_textureRenderTarget, 0, mrhi_passGraphics},
    {mrhi_textureCopySource, mrhi_accessCopySource, mrhi_passTransfer},
};
#define LONE_USAGES (sizeof(s_loneUsages) / sizeof(s_loneUsages[0]))

// A pass that uses a texture one way and records nothing, so that the
// driver only moves it there: a target by its first mip and layer, any
// other access by the last alone or by all of it.
static mrhiPassId UsePass(mrhiDevice* device, mrhiResourceId texture, mrhiFormat format,
                          const LoneUsage* use, bool own, bool whole)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    mrhiAccess access = Whole(texture, use->access);
    if (!whole)
    {
        access.range.baseMip = 1;
        access.range.mipCount = 1;
        access.range.baseLayer = 1;
        access.range.layerCount = 1;
    }
    if (use->usage != mrhi_textureRenderTarget)
    {
        def.passClass = own ? use->passClass : mrhi_passGraphics;
        def.accesses = &access;
        def.accessCount = 1;
    }
    else if (format == mrhi_formatDepth32Float || format == mrhi_formatDepthStencil)
    {
        def.depthTarget = (mrhiDepthTarget){.resource = texture, .depthLoad = mrhi_loadClear};
        def.depthTarget.stencilLoad =
            format == mrhi_formatDepthStencil ? mrhi_loadClear : def.depthTarget.stencilLoad;
    }
    else
    {
        def.colorTargets[0] = (mrhiColorTarget){.resource = texture, .load = mrhi_loadClear};
        def.colorTargetCount = 1;
    }
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass that uses it");
    return pass;
}

// One frame that takes a texture, or a transient for none, through each of
// the usages, in the order listed or the other way, a part first and then
// the whole. A transient is written whole before anything reads it.
static void WalkUsages(mrhiDevice* device, mrhiTextureId made, const mrhiTextureDef* def,
                       bool turned, bool seal)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId texture = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    if (made.index1 != 0)
    {
        CHECK(mrhiImportTexture(device, made, &texture) == mrhi_success, "the texture");
        CHECK(!seal || mrhiResource_Seal(device, texture) == mrhi_success, "to end sealed");
    }
    else
    {
        mrhiTextureDef declared = *def;
        declared.usage = 0;
        CHECK(mrhiDeclareTexture(device, &declared, &texture) == mrhi_success, "a transient");
    }
    mrhiPassId passes[2 * LONE_USAGES] = {{0}};
    uint32_t count = 0;
    for (size_t i = 0; i < LONE_USAGES; ++i)
    {
        const LoneUsage* use = &s_loneUsages[turned ? LONE_USAGES - 1 - i : i];
        if ((def->usage & use->usage) != 0)
        {
            bool part = made.index1 != 0 || count > 0;
            passes[count++] = UsePass(device, texture, def->format, use, turned, !part);
            passes[count++] = UsePass(device, texture, def->format, use, turned, true);
        }
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t p = 0; p < count; ++p)
    {
        CHECK(mrhiPass_Begin(device, passes[p]) == mrhi_success &&
                  mrhiPass_End(device, passes[p]) == mrhi_success,
              "a pass that records nothing");
    }
    Finish(device, 0);
}

// Every texture is good for each set of usages it can be made with, alone
// and together: the driver moves it through all of them, back and forth,
// on the queues the passes ask for. What it does wrong, the API's own
// validation says.
static void CheckLoneUsages(mrhiDevice* device, bool seals)
{
    static const mrhiFormat formats[] = {mrhi_formatRgba8Unorm, mrhi_formatR32Uint,
                                         mrhi_formatDepth32Float, mrhi_formatDepthStencil};
    uint32_t walked = 0;
    for (size_t f = 0; f < sizeof(formats) / sizeof(formats[0]); ++f)
    {
        for (uint32_t set = 1; set < 1u << LONE_USAGES; ++set)
        {
            mrhiTextureDef def = mrhiDefaultTextureDef();
            def.format = formats[f];
            def.kind = mrhi_texture2dArray;
            def.width = 8;
            def.height = 8;
            def.depthOrLayers = 2;
            def.mipLevels = 2;
            def.usage = 0;
            for (size_t i = 0; i < LONE_USAGES; ++i)
            {
                def.usage |= (set & (1u << i)) != 0 ? s_loneUsages[i].usage : 0;
            }
            mrhiTextureId texture = {0};
            mrhiResult status = mrhiCreateTexture(device, &def, &texture);
            CHECK(status == mrhi_success || status == mrhi_errorUnsupported, "made or refused");
            if (status != mrhi_success)
            {
                continue;
            }
            WalkUsages(device, texture, &def, false, false);
            WalkUsages(device, texture, &def, true,
                       seals && (def.usage & mrhi_textureSampled) != 0);
            CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "destroyed");
            if ((def.usage & mrhi_textureCopyDestination) != 0)
            {
                WalkUsages(device, (mrhiTextureId){0}, &def, false, false);
            }
            ++walked;
        }
    }
    // The depth formats take every set without the storage usage.
    CHECK(walked >= 30, "most sets of usages made");
}

static void CheckDevice(mrhiInstance* instance, mrhiAdapterId adapter, const mrhiFeatures* asked)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.diagnostics = 8;
    def.features = *asked;
    // Multiview asked for with the adapter's views.
    mrhiLimits limits;
    CHECK(mrhiAdapter_GetLimits(instance, adapter, &limits) == mrhi_success, "limits");
    def.limits.multiviewViews = asked->multiview ? limits.multiviewViews : 1;
    LABEL(def, "conformance");
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success, "a device");
    mrhiInstanceNotification record;
    CHECK(NextInstance(instance, &record) == mrhi_success &&
              record.kind == mrhi_instanceDeviceReady && record.outcome == mrhi_success,
          "ready at the next poll");
    CHECK(mrhiDevice_GetState(device) == mrhi_deviceReady, "ready");
    RUN("api.devices", CheckOpened(device, asked));
    RUN("api.notification_wait", CheckNotificationWait(device));
    RUN("api.objects", CheckObjects(device, asked->timestampQuery));
    RUN("hazards.frame_memory", {
        CheckFrameMemory(device);
        mrhiAdapterInfo info = {0};
        CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success, "its driver");
        CheckSlicedMemory(device, info.driver == mrhi_driverWebGpu);
    });
    RUN("hazards.transient_twin", CheckTransientTwin(device));
    RUN("hazards.read_states", CheckStorageBindings(device, true));
    RUN("hazards.dispatches", CheckRelay(device));
    RUN("hazards.depth_reads", {
        CheckDepthReads(device, mrhi_formatDepth32Float, false);
        CheckDepthReads(device, mrhi_formatDepth32Float, true);
        CheckDepthReads(device, mrhi_formatDepthStencil, false);
        CheckDepthReads(device, mrhi_formatDepthStencil, true);
    });
    RUN("binding.free_math", {
        mrhiAdapterInfo info = {0};
        CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success, "its driver");
        CheckFreeMath(device, info.driver);
    });
    RUN("hazards.lone_usages", CheckLoneUsages(device, asked->bindlessSampling));
    RUN("binding.dispatch_past_limit", CheckDispatchPastLimit(device));
    RUN("api.memory", CheckMemory(device));
    RUN("api.prepare_indirect", CheckPrepareIndirect(device));
    RUN("api.pipelines", CheckPipelines(device));
    RUN("transfers.round_trip", CheckRoundTrip(device));
    RUN("transfers.order", CheckTransferOrder(device));
    RUN("transfers.zeroed_buffers", CheckZeroedBuffers(device));
    RUN("transfers.zeroed_textures", CheckZeroedTextures(device, asked));
    RUN("hazards.aliasing", CheckAliasing(device));
    RUN("capabilities.feature_formats", CheckFeatureFormats(device, asked));
    CheckDrawing(device, asked->timestampQuery);
    if (!asked->timestampQuery)
    {
        Skip("api.objects", "in part, without timestampQuery");
        Skip("api.queries", "in part, without timestampQuery");
        Skip("binding.compute_split", "in part, without timestampQuery");
    }
    RUN("capabilities.multiview", CheckMultiview(device));
    if (asked->shaderF16)
    {
        RUN("capabilities.shader_f16", CheckShaderF16(device));
    }
    else
    {
        Skip("capabilities.shader_f16", "without shaderF16");
    }
    if (asked->subgroups)
    {
        RUN("capabilities.subgroups", CheckSubgroups(device));
    }
    else
    {
        Skip("capabilities.subgroups", "without subgroups");
    }
    if (asked->shaderInt64)
    {
        RUN("capabilities.shader_int64", CheckShaderInt64(device));
    }
    else
    {
        Skip("capabilities.shader_int64", "without shaderInt64");
    }
    RUN("threads.recording", CheckThreads(device));
    mrhiDestroyDevice(device);
    if (asked->sharedTextures)
    {
        RUN("api.shared_textures", CheckSharedTextures(instance, adapter));
    }
    else
    {
        Skip("api.shared_textures", "without sharedTextures");
    }
}

// An adapter's facts: of the driver, of a known kind, with a name.
// Microsoft's WARP (PCI vendor 0x1414, device 0x8C) is software.
static void CheckInfo(mrhiInstance* instance, mrhiAdapterId adapter, mrhiDriverKind driver)
{
    mrhiAdapterInfo info;
    CHECK(mrhiAdapter_GetInfo(instance, adapter, &info) == mrhi_success, "info");
    CHECK(info.driver == driver, "the driver's adapter");
    CHECK(info.kind <= mrhi_adapterSoftware, "a kind");
    CHECK(info.vendorId != 0x1414 || info.deviceId != 0x8C || info.kind == mrhi_adapterSoftware,
          "WARP, software");
    CHECK(info.nameLength > 0 && info.nameLength <= MRHI_ADAPTER_NAME_BYTES, "a name");
}

// Where MAUL_RHI_REQUIRE_STATISTICS or MAUL_RHI_REQUIRE_TIMESTAMPS is
// set, every native adapter counts pipeline statistics or writes
// timestamps, so that the cases and parts needing them run.
static void CheckRequired(const mrhiFeatures* all)
{
    const char* statistics = getenv("MAUL_RHI_REQUIRE_STATISTICS");
    CHECK(all->pipelineStatisticsQuery || !s_runs || statistics == nullptr || statistics[0] == '\0',
          "pipeline statistics, required");
    const char* timestamps = getenv("MAUL_RHI_REQUIRE_TIMESTAMPS");
    CHECK(all->timestampQuery || !s_runs || timestamps == nullptr || timestamps[0] == '\0',
          "timestamp queries, required");
}

// Checks every adapter an instance lists, and that a second search
// lists the same ones: the count found.
static size_t CheckDriver(mrhiInstance* instance, mrhiDriverKind driver)
{
    mrhiAdapterId ids[16];
    size_t count = Search(instance, ids, 16);
    s_runs = driver != mrhi_driverTest;
    for (size_t i = 0; i < count; ++i)
    {
        if (s_runs)
        {
            PrintName(instance, ids[i]);
        }
        mrhiAdapterInfo info = {0};
        CHECK(mrhiAdapter_GetInfo(instance, ids[i], &info) == mrhi_success, "its kind");
        s_software = info.kind == mrhi_adapterSoftware;
        RUN("api.adapters", CheckInfo(instance, ids[i], driver));
        RUN("capabilities.limits", CheckLimits(instance, ids[i]));
        RUN("capabilities.formats", CheckFormats(instance, ids[i]));
        mrhiFeatures none = {0};
        CheckDevice(instance, ids[i], &none);
        mrhiFeatures all;
        CHECK(mrhiAdapter_GetFeatures(instance, ids[i], &all) == mrhi_success, "features");
        RUN("capabilities.required", CheckRequired(&all));
        if (!all.timestampQuery)
        {
            RUN("api.devices", CheckTimestampsRefused(instance, ids[i]));
        }
        s_full = true;
        CheckDevice(instance, ids[i], &all);
        s_full = false;
        RUN("api.cache_import", CheckCacheImport(instance, ids[i]));
        RUN("limits.retirement", CheckRetirement(instance, ids[i]));
        RUN("binding.heaps", CheckHeaps(instance, ids[i], driver != mrhi_driverTest));
        RUN("binding.heap_depth", {
            CheckHeapDepth(instance, ids[i], driver != mrhi_driverTest, mrhi_formatDepth32Float);
            CheckHeapDepth(instance, ids[i], driver != mrhi_driverTest, mrhi_formatDepthStencil);
        });
        RUN("transfers.filled_transients", CheckFilledTransients(instance, ids[i], &all));
        RUN("loss.simulated", CheckLoss(instance, ids[i]));
    }
    mrhiAdapterId again[16];
    RUN("api.adapters", CHECK(Search(instance, again, 16) == count &&
                                  memcmp(ids, again, count * sizeof(ids[0])) == 0,
                              "the same adapters, in the same order"));
    return count;
}

// The host's monotonic clock in nanoseconds, the clock present times are
// given in.
static uint64_t HostNs(void)
{
#if defined(__APPLE__)
    mach_timebase_info_data_t timebase;
    (void)mach_timebase_info(&timebase);
    return mach_absolute_time() * timebase.numer / timebase.denom;
#elif defined(_WIN32)
    LARGE_INTEGER count;
    LARGE_INTEGER frequency;
    (void)QueryPerformanceCounter(&count);
    (void)QueryPerformanceFrequency(&frequency);
    uint64_t ticks = (uint64_t)count.QuadPart;
    uint64_t perSecond = (uint64_t)frequency.QuadPart;
    return ticks / perSecond * UINT64_C(1000000000) +
           ticks % perSecond * UINT64_C(1000000000) / perSecond;
#else
    struct timespec now;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
#endif
}

// The frames whose present times the case asks for.
#define TIMED_FRAMES 16

// The contract's bound on an answer: a second after the driver first
// sees the frame finished. From the frame's submission, each answer is
// checked against that second plus BOUND_ROOM_NS, the time the frame
// takes to finish behind the frames in flight and for the answer to be
// polled. The case waits for answers ANSWER_WAIT_NS from the last
// submission at most, so that one later than the bound is seen and
// failed rather than given up on.
#define BOUND_NS       UINT64_C(1000000000)
#define BOUND_ROOM_NS  UINT64_C(250000000)
#define ANSWER_WAIT_NS UINT64_C(2500000000)

// What the case has asked and been answered: each timed frame's request,
// the host time just before its submission, its answers, the host time
// its answer was taken, and its time.
typedef struct Timings
{
    mrhiRequestId requests[TIMED_FRAMES];
    uint64_t submittedNs[TIMED_FRAMES];
    uint32_t answers[TIMED_FRAMES];
    uint64_t answeredNs[TIMED_FRAMES];
    mrhiPresentTime times[TIMED_FRAMES];
    uint32_t answered;
} Timings;

// Takes the device's records: frames that finished, and present times,
// each answered once and taken once.
static void TakeTimings(mrhiDevice* device, Timings* timings)
{
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "a success");
        if (record.kind != mrhi_devicePresentTimed)
        {
            CHECK(record.kind == mrhi_deviceFrameDone, "a frame done");
            continue;
        }
        uint32_t i = 0;
        while (i < TIMED_FRAMES && timings->requests[i].index1 != record.request.index1)
        {
            ++i;
        }
        CHECK(i < TIMED_FRAMES && timings->answers[i] == 0, "a request answered once");
        if (i == TIMED_FRAMES)
        {
            continue;
        }
        timings->answers[i] += 1;
        timings->answeredNs[i] = HostNs();
        timings->answered += 1;
        mrhiPresentTime again;
        CHECK(mrhiRequest_TakePresentTime(device, record.request, &timings->times[i]) ==
                      mrhi_success &&
                  timings->times[i].outcome <= mrhi_presentSkipped &&
                  mrhiRequest_TakePresentTime(device, record.request, &again) == mrhi_errorStale,
              "a time, taken once");
    }
}

// The target time PresentTimed sets on its image, 0 for none.
static uint64_t s_targetNs;

// Presents a frame that clears the surface's image, asking when it
// reaches the screen when it is a timed one, not before s_targetNs.
static void PresentTimed(mrhiDevice* device, mrhiSurfaceId surface, uint32_t frame,
                         Timings* timings)
{
    mrhiFrameDef def = mrhiDefaultFrameDef();
    mrhiResult begun = mrhiDevice_BeginFrame(device, &def);
    while (begun == mrhi_errorCapacity)
    {
        CHECK(mrhiDevice_WaitNotification(device, UINT64_C(10000000000)) == mrhi_success,
              "a frame finished");
        TakeTimings(device, timings);
        begun = mrhiDevice_BeginFrame(device, &def);
    }
    mrhiResourceId image = {0};
    mrhiResult acquired = mrhiAcquireSurfaceImage(device, surface, &image);
    CHECK(begun == mrhi_success && (acquired == mrhi_success || acquired == mrhi_suboptimal),
          "an image");
    if (frame < TIMED_FRAMES)
    {
        CHECK(mrhiResource_RequestPresentTime(device, image, &timings->requests[frame]) ==
                  mrhi_success,
              "its time requested");
    }
    CHECK(s_targetNs == 0 || mrhiResource_SetTargetTime(device, image, s_targetNs) == mrhi_success,
          "its target set");
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.colorTargets[0] = (mrhiColorTarget){
        .resource = image,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {0.0f, (float)(frame % 2), 1.0f, 1.0f},
    };
    pass.colorTargetCount = 1;
    mrhiPassId clear = {0};
    CHECK(mrhiAddPass(device, &pass, &clear) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, clear) == mrhi_success &&
              mrhiPass_End(device, clear) == mrhi_success,
          "cleared");
    if (frame < TIMED_FRAMES)
    {
        timings->submittedNs[frame] = HostNs();
    }
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "presented");
    TakeTimings(device, timings);
}

// Checks the times of a driver that runs work: a shown image comes after
// its frame was submitted, later than the image shown before it by at
// least half the refresh period the display gives, which is under a
// second. A display may report nothing (D3D12's statistics, zero on some
// runs of a windowed swapchain), and every image then is rightly
// unknown.
static void CheckShownTimes(const Timings* timings)
{
    uint64_t last = 0;
    for (uint32_t i = 0; i < TIMED_FRAMES; ++i)
    {
        const mrhiPresentTime* time = &timings->times[i];
        if (time->outcome != mrhi_presentShown)
        {
            CHECK(time->shownNs == 0 && time->refreshNs == 0, "no time for an image not shown");
            continue;
        }
        CHECK(time->shownNs >= timings->submittedNs[i], "shown after its submission");
        CHECK(time->refreshNs < UINT64_C(1000000000), "a refresh period under a second");
        CHECK(last == 0 || (time->shownNs > last && time->shownNs - last >= time->refreshNs / 2),
              "shown after the image before, a refresh on");
        last = time->shownNs;
    }
}

// A program that presents once and then stops: the time is answered
// within the second the contract bounds an answer by, with room for a
// slow host; on the test driver, whose display reports only as frames
// follow, as unknown.
static void CheckIdle(mrhiDevice* device, mrhiSurfaceId surface)
{
    static Timings timings;
    timings = (Timings){0};
    PresentTimed(device, surface, 0, &timings);
    uint64_t submitted = timings.submittedNs[0];
    bool waited = true;
    while (waited && timings.answered == 0 && HostNs() - submitted < UINT64_C(3000000000))
    {
        mrhiResult result = mrhiDevice_WaitNotification(device, UINT64_C(10000000));
        waited = result == mrhi_success || result == mrhi_timeout;
        CHECK(waited, "waited");
        TakeTimings(device, &timings);
    }
    CHECK(timings.answered == 1 && timings.answeredNs[0] - submitted < BOUND_NS + BOUND_ROOM_NS,
          "an idle present answered within the bound");
    CHECK(s_runs || timings.times[0].outcome == mrhi_presentUnknown,
          "unknown where the display never reports it");
}

// Opens a device on an adapter and configures the surface for it: the
// device, or NULL.
static mrhiDevice* OpenPresenting(mrhiInstance* instance, mrhiAdapterId adapter,
                                  mrhiSurfaceId surface, bool timed, bool targeted)
{
    mrhiSurfaceCaps caps;
    CHECK(mrhiSurface_GetCaps(instance, surface, adapter, &caps) == mrhi_success &&
              caps.presentable && caps.colorCount > 0,
          "a surface the adapter presents to");
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.presentTiming = timed;
    def.features.presentTimingTarget = targeted;
    mrhiDevice* device = nullptr;
    mrhiRequestId opening;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opening) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success && record.outcome == mrhi_success,
          "a device");
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    config.surface = surface;
    config.color = caps.colors[0];
    config.width = 64;
    config.height = 48;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "configured");
    return device;
}

// On an adapter without present_timing, on the web among them, a device
// asking for it is refused, and a device without it refuses a request
// as unsupported and knows no present time to take.
static void CheckUngranted(mrhiInstance* instance, mrhiAdapterId adapter, mrhiSurfaceId surface)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.presentTiming = true;
    mrhiDevice* refused = nullptr;
    mrhiRequestId opening;
    CHECK(mrhiCreateDevice(instance, &def, &refused, &opening) == mrhi_errorUnsupported &&
              refused == nullptr,
          "present timing refused");
    mrhiDevice* device = OpenPresenting(instance, adapter, surface, false, false);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId image = {0};
    mrhiResult acquired = mrhiAcquireSurfaceImage(device, surface, &image);
    CHECK(acquired == mrhi_errorState, "no image without a frame");
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    acquired = mrhiAcquireSurfaceImage(device, surface, &image);
    mrhiRequestId request = {7, 1};
    mrhiPresentTime time = {.outcome = 9};
    CHECK((acquired == mrhi_success || acquired == mrhi_suboptimal) &&
              mrhiResource_RequestPresentTime(device, image, &request) == mrhi_errorUnsupported &&
              request.index1 == 0,
          "a request refused as unsupported");
    CHECK(mrhiRequest_TakePresentTime(device, (mrhiRequestId){1, 1}, &time) == mrhi_errorStale &&
              time.outcome == 0,
          "no present time to take");
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success &&
              mrhiSurface_Unconfigure(device, surface) == mrhi_success,
          "dropped and unconfigured");
    mrhiDestroyDevice(device);
}

// Presents frames asking when each image reaches the screen, on a device
// granted present_timing, and more, untimed, until every answer comes,
// since a display reports late: each request is answered once, after its
// frame, within the bound, and taking its time frees it. Where the
// driver runs work, the times are checked against the host's clock. A
// present left alone is answered within the bound. Left out on an
// adapter without the feature.
static void CheckPresentTiming(mrhiInstance* instance, mrhiAdapterId adapter, mrhiSurfaceId surface)
{
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "features");
    if (!features.presentTiming)
    {
        CheckUngranted(instance, adapter, surface);
        // A device of the adapter's every feature would lack it too.
        s_full = true;
        Skip("swapchain.present_timing", "without presentTiming");
        s_full = false;
        return;
    }
    mrhiDevice* device = OpenPresenting(instance, adapter, surface, true, false);
    static Timings timings;
    timings = (Timings){0};
    uint32_t frame = 0;
    while (frame < TIMED_FRAMES ||
           (timings.answered < TIMED_FRAMES &&
            HostNs() - timings.submittedNs[TIMED_FRAMES - 1] < ANSWER_WAIT_NS))
    {
        PresentTimed(device, surface, frame, &timings);
        frame += frame < TIMED_FRAMES ? 1 : 0;
    }
    CHECK(timings.answered == TIMED_FRAMES, "every time answered");
    for (uint32_t i = 0; i < TIMED_FRAMES; ++i)
    {
        CHECK(timings.answers[i] == 0 ||
                  timings.answeredNs[i] - timings.submittedNs[i] < BOUND_NS + BOUND_ROOM_NS,
              "each time answered within the bound");
    }
    if (s_runs)
    {
        CheckShownTimes(&timings);
    }
    CheckIdle(device, surface);
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_success, "unconfigured");
    mrhiDestroyDevice(device);
}

// On an adapter without present_timing_target, on the web among them, a
// device asking for it is refused, and a device without it refuses a
// target as unsupported.
static void CheckTargetUngranted(mrhiInstance* instance, mrhiAdapterId adapter,
                                 mrhiSurfaceId surface)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.presentTimingTarget = true;
    mrhiDevice* refused = nullptr;
    mrhiRequestId opening;
    CHECK(mrhiCreateDevice(instance, &def, &refused, &opening) == mrhi_errorUnsupported &&
              refused == nullptr,
          "target times refused");
    mrhiDevice* device = OpenPresenting(instance, adapter, surface, false, false);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId image = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResult acquired = mrhiAcquireSurfaceImage(device, surface, &image);
    CHECK((acquired == mrhi_success || acquired == mrhi_suboptimal) &&
              mrhiResource_SetTargetTime(device, image, 1) == mrhi_errorUnsupported,
          "a target refused as unsupported");
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success &&
              mrhiSurface_Unconfigure(device, surface) == mrhi_success,
          "dropped and unconfigured");
    mrhiDestroyDevice(device);
}

// Presents an image with a target a little ahead, asking when it reaches
// the screen, and untimed images after it until the answer comes: it is
// answered within the bound counted from the target,
// and where shown, not before the target; on the test driver, whose
// display's own time is earlier, at the target. Left out on an adapter
// without present_timing_target, or without present_timing to tell.
static void CheckPresentTarget(mrhiInstance* instance, mrhiAdapterId adapter, mrhiSurfaceId surface)
{
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "features");
    if (!features.presentTimingTarget || !features.presentTiming)
    {
        if (!features.presentTimingTarget)
        {
            CheckTargetUngranted(instance, adapter, surface);
        }
        // A device of the adapter's every feature would lack it too.
        s_full = true;
        Skip("swapchain.present_target", !features.presentTimingTarget
                                             ? "without presentTimingTarget"
                                             : "without presentTiming to tell");
        s_full = false;
        return;
    }
    mrhiDevice* device = OpenPresenting(instance, adapter, surface, true, true);
    static Timings timings;
    timings = (Timings){0};
    uint64_t target = HostNs() + UINT64_C(50000000);
    s_targetNs = target;
    PresentTimed(device, surface, 0, &timings);
    s_targetNs = 0;
    // The program keeps presenting, untimed, as a display reports late.
    uint64_t submitted = timings.submittedNs[0];
    while (timings.answered == 0 && HostNs() - submitted < UINT64_C(3000000000))
    {
        PresentTimed(device, surface, TIMED_FRAMES, &timings);
    }
    const mrhiPresentTime* time = &timings.times[0];
    CHECK(timings.answered == 1 && HostNs() < target + UINT64_C(2500000000),
          "answered within the bound from the target");
    CHECK(time->outcome != mrhi_presentShown || time->shownNs >= target,
          "not shown before its target");
    CHECK(s_runs || (time->outcome == mrhi_presentShown && time->shownNs == target),
          "the test display shows it at its target");
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_success, "unconfigured");
    mrhiDestroyDevice(device);
}

// The case a window's checks run on each adapter that presents there
// (CheckPresenting): swapchain.present, swapchain.present_timing, or
// swapchain.present_target.
static const char* s_surfaceCase = "swapchain.present";

// The present times the test adapter's display reports: shown, at a time
// the case does not check, since the test driver runs nothing.
static const mrhiPresentTime s_testTime = {.outcome = mrhi_presentShown, .shownNs = 1};

// Present times on the test driver, through a test surface its adapter
// presents to.
static void CheckTestPresentTiming(mrhiInstance* instance)
{
    mrhiAdapterId ids[16];
    size_t count = Search(instance, ids, 16);
    mrhiSurfaceSourceTest source = {
        .chain = {.next = nullptr, .type = mrhi_structSurfaceSourceTest},
        .caps = {.colors = {{.format = mrhi_formatBgra8Unorm}}, .colorCount = 1},
        .presentingAdapters = 1,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    mrhiSurfaceId surface = {0};
    CHECK(count == 1 && mrhiCreateSurface(instance, &def, &surface) == mrhi_success,
          "a test surface");
    RUN("swapchain.present_timing", CheckPresentTiming(instance, ids[0], surface));
    RUN("swapchain.present_target", CheckPresentTarget(instance, ids[0], surface));
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the test surface destroyed");
}

// The breaches of the driver SPI the validation layer found on the
// instances the suite made; none in builds without it.
static uint64_t s_driverFaults;

static void TestTestDriver(void)
{
    mrhiTestAdapter adapter = {
        .info = {.driver = mrhi_driverTest, .name = "conformance", .nameLength = 11},
        .limits = mrhiDefaultLimits(),
        .features = {.sharedTextures = true, .presentTiming = true, .presentTimingTarget = true},
        .presentTime = &s_testTime,
        .presentTimeDelay = 3,
    };
    mrhiTestDriverDef test = {
        .chain = {.type = mrhi_structTestDriver},
        .adapters = &adapter,
        .adapterCount = 1,
    };
    mrhiInstance* instance = Create(&test.chain);
    if (instance == nullptr)
    {
        printf("skip: no test driver in this build\n");
        return;
    }
    CHECK(CheckDriver(instance, mrhi_driverTest) == 1, "the test adapter");
    CheckTestPresentTiming(instance);
    s_driverFaults += mrhiInstance_GetDriverFaultCount(instance);
    mrhiDestroyInstance(instance);
}

[[maybe_unused]] static bool IsSet(const char* name)
{
    const char* value = getenv(name);
    return value != nullptr && value[0] != '\0';
}

static mrhiResult MakeSurface(mrhiInstance* instance, const mrhiChain* source,
                              mrhiSurfaceId* surfaceOut)
{
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = source;
    return mrhiCreateSurface(instance, &def, surfaceOut);
}

// A canvas is never a native surface, nor a window of another platform.
static void CheckForeignSources(mrhiInstance* instance)
{
    const mrhiSurfaceSourceCanvas canvas = {
        .chain = {.type = mrhi_structSurfaceSourceCanvas},
        .selector = "#c",
        .selectorLength = 2,
    };
    mrhiSurfaceId surface = {0};
#ifdef MRHI_TEST_WEB
    CHECK(MakeSurface(instance, &canvas.chain, &surface) == mrhi_errorUnsupported,
          "no canvas the selector names");
#else
    CHECK(MakeSurface(instance, &canvas.chain, &surface) == mrhi_errorUnsupported,
          "no canvas natively");
#endif
#ifndef _WIN32
    int window = 0;
    const mrhiSurfaceSourceWin32 win32 = {
        .chain = {.type = mrhi_structSurfaceSourceWin32},
        .hinstance = &window,
        .hwnd = &window,
    };
    CHECK(MakeSurface(instance, &win32.chain, &surface) == mrhi_errorUnsupported,
          "no Win32 window elsewhere");
#endif
}

#if defined(MRHI_TEST_XCB) || defined(MRHI_TEST_WEB) || defined(MAUL_RHI_METAL_DRIVER) ||          \
    defined(_WIN32) || defined(MRHI_TEST_ANDROID) || defined(MRHI_TEST_EXTERNAL)
// Whether caps meet the floors and offer 8-bit sRGB in Rec. 709, each
// color listed once.
static bool MeetsFloors(const mrhiSurfaceCaps* caps)
{
    bool srgb = false;
    bool once = true;
    for (uint32_t i = 0; i < caps->colorCount && i < MRHI_SURFACE_COLORS; ++i)
    {
        const mrhiSurfaceColor* color = &caps->colors[i];
        for (uint32_t j = 0; j < i; ++j)
        {
            const mrhiSurfaceColor* other = &caps->colors[j];
            once =
                once && (other->format != color->format || other->primaries != color->primaries ||
                         other->transfer != color->transfer || other->range != color->range);
        }
        srgb =
            srgb ||
            ((color->format == mrhi_formatBgra8Unorm || color->format == mrhi_formatRgba8Unorm) &&
             color->primaries == mrhi_primariesBt709 && color->transfer == mrhi_transferSrgb &&
             color->range == mrhi_rangeStandard);
    }
    return caps->colorCount >= 1 && caps->colorCount <= MRHI_SURFACE_COLORS && srgb && once &&
           (caps->presentModes & mrhi_presentFifoBit) != 0 &&
           (caps->twinViews || caps->twinImages) && (caps->alphaModes & mrhi_alphaOpaqueBit) != 0 &&
           (caps->usages & mrhi_textureRenderTarget) != 0;
}

// The first 8-bit sRGB color in Rec. 709 caps report, and its sRGB
// twin.
static mrhiSurfaceColor Srgb8(const mrhiSurfaceCaps* caps, mrhiFormat* twinOut)
{
    mrhiSurfaceColor found = {0};
    for (uint32_t i = caps->colorCount; i > 0; --i)
    {
        const mrhiSurfaceColor* color = &caps->colors[i - 1];
        bool srgb8 =
            (color->format == mrhi_formatBgra8Unorm || color->format == mrhi_formatRgba8Unorm) &&
            color->primaries == mrhi_primariesBt709 && color->transfer == mrhi_transferSrgb &&
            color->range == mrhi_rangeStandard;
        found = srgb8 ? *color : found;
    }
    *twinOut = found.format == mrhi_formatBgra8Unorm ? mrhi_formatBgra8UnormSrgb
                                                     : mrhi_formatRgba8UnormSrgb;
    return found;
}

static mrhiResult Configure(mrhiDevice* device, mrhiSurfaceId surface, const mrhiSurfaceCaps* caps,
                            uint32_t width, uint32_t height)
{
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    config.surface = surface;
    // sRGB through the twin: as a view where the surface allows one, else
    // as the images' own format. The twin is the last view format, after
    // the color format itself, which every surface takes as a view, and
    // unused entries.
    mrhiFormat twin = mrhi_formatNone;
    config.color = Srgb8(caps, &twin);
    if (caps->twinViews)
    {
        config.viewFormats[MRHI_VIEW_FORMATS - 1] = twin;
    }
    else
    {
        config.color.format = twin;
    }
    config.viewFormats[0] = config.color.format;
    config.usage = mrhi_textureRenderTarget | (caps->usages & mrhi_textureCopySource);
    config.width = width;
    config.height = height;
    return mrhiDevice_ConfigureSurface(device, &config);
}

// Whether an acquire gave an image.
static bool IsAcquired(mrhiResult result)
{
    return result == mrhi_success || result == mrhi_suboptimal;
}

// The format RecordRed renders the image in: none for the image's own.
static mrhiFormat s_redView;

// Records a frame, opened already, that clears the surface's image to
// red and reads its first pixel back when asked: the acquire's outcome.
// A frame without an image is dropped.
static mrhiResult RecordRed(mrhiDevice* device, mrhiSurfaceId surface, bool read,
                            mrhiRequestId* requestOut)
{
    mrhiResourceId image = {0};
    mrhiResult acquired = mrhiAcquireSurfaceImage(device, surface, &image);
    if (!IsAcquired(acquired))
    {
        CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
        return acquired;
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = image,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {1.0f, 0.0f, 0.0f, 1.0f},
        .viewFormat = s_redView,
    };
    def.colorTargetCount = 1;
    mrhiPassId clear = {0};
    CHECK(mrhiAddPass(device, &def, &clear) == mrhi_success, "a clearing pass");
    mrhiAccess reads = Whole(image, mrhi_accessCopySource);
    mrhiPassId copy = read ? CopyPass(device, &reads, 1) : (mrhiPassId){0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, clear) == mrhi_success &&
              mrhiPass_End(device, clear) == mrhi_success,
          "cleared");
    if (read)
    {
        const mrhiTextureCopy source = {.resource = image};
        const mrhiExtent3d one = {1, 1, 1};
        CHECK(mrhiPass_Begin(device, copy) == mrhi_success &&
                  mrhiPass_ReadTexture(device, copy, &source, &one, requestOut) == mrhi_success &&
                  mrhiPass_End(device, copy) == mrhi_success,
              "read");
    }
    return acquired;
}

// A frame that clears the surface's image to red, reads its first pixel
// back where the image allows, and presents it: the acquire's outcome.
static mrhiResult PresentRed(mrhiDevice* device, mrhiSurfaceId surface, bool read,
                             uint8_t pixelOut[4])
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiRequestId request = {0};
    mrhiResult acquired = RecordRed(device, surface, read, &request);
    if (!IsAcquired(acquired))
    {
        return acquired;
    }
    Finish(device, read ? 1 : 0);
    size_t size = 0;
    CHECK(!read || (mrhiRequest_TakeReadback(device, request, pixelOut, 4, &size) == mrhi_success &&
                    size == 4),
          "a pixel");
    return acquired;
}

// Frames presented back to back, waiting only when the device's frames
// in flight are all running, so that acquire semaphores come round
// again while frames still run.
static void CheckFramesInFlight(mrhiDevice* device, mrhiSurfaceId surface)
{
    mrhiRequestId tokens[16];
    uint32_t submitted = 0;
    uint32_t waited = 0;
    for (int i = 0; i < 12; ++i)
    {
        mrhiFrameDef frame = mrhiDefaultFrameDef();
        mrhiResult begun = mrhiDevice_BeginFrame(device, &frame);
        while (begun == mrhi_errorCapacity && waited < submitted)
        {
            CHECK(WaitFor(device, tokens[waited++ % 16]) == mrhi_success, "a frame finished");
            begun = mrhiDevice_BeginFrame(device, &frame);
        }
        mrhiRequestId request = {0};
        CHECK(begun == mrhi_success && IsAcquired(RecordRed(device, surface, false, &request)) &&
                  mrhiDevice_SubmitFrame(device, &tokens[submitted++ % 16]) == mrhi_success,
              "a frame in flight");
    }
    while (waited < submitted)
    {
        CHECK(WaitFor(device, tokens[waited++ % 16]) == mrhi_success, "a frame finished");
    }
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "a frame done");
    }
}

// A frame that acquires an image and gives it back, and one that
// presents an image no pass wrote.
static void CheckUnwrittenImages(mrhiDevice* device, mrhiSurfaceId surface)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId image = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              IsAcquired(mrhiAcquireSurfaceImage(device, surface, &image)) &&
              mrhiDevice_DropFrame(device) == mrhi_success,
          "an image given back");
    uint8_t pixel[4];
    CHECK(IsAcquired(PresentRed(device, surface, false, pixel)), "the image taken again");
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              IsAcquired(mrhiAcquireSurfaceImage(device, surface, &image)) &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "an image no pass writes");
    Finish(device, 0);
}

// Every color the surface lists configures it, and a frame clears and
// presents on it: HDR10 and extended range as much as sRGB.
static void CheckEveryColor(mrhiDevice* device, mrhiSurfaceId surface, const mrhiSurfaceCaps* caps)
{
    for (uint32_t i = 0; i < caps->colorCount; ++i)
    {
        mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
        config.surface = surface;
        config.color = caps->colors[i];
        config.usage = mrhi_textureRenderTarget;
        config.width = 64;
        config.height = 48;
        uint8_t pixel[4];
        CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success &&
                  IsAcquired(PresentRed(device, surface, false, pixel)),
              "every color listed presents");
    }
}

// Presents to the surface from a device on an adapter that can: frames
// cleared and read back, more than the images and their semaphores; an
// image given back and taken again; one presented unwritten; a
// reconfiguration; every color listed; and, where the window fixes its
// images' size, a size it does not take, refused before the platform
// sees it so that the surface presents as it was configured, or else a
// size of the program's own.
static void CheckPresenting(mrhiInstance* instance, mrhiAdapterId adapter, mrhiSurfaceId surface,
                            const mrhiSurfaceCaps* caps, bool fixedSize)
{
    if (strcmp(s_surfaceCase, "swapchain.present_timing") == 0)
    {
        CheckPresentTiming(instance, adapter, surface);
        return;
    }
    if (strcmp(s_surfaceCase, "swapchain.present_target") == 0)
    {
        CheckPresentTarget(instance, adapter, surface);
        return;
    }
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              NextInstance(instance, &record) == mrhi_success,
          "a device");
    CHECK(Configure(device, surface, caps, 64, 48) == mrhi_success, "configured");
    bool read = (caps->usages & mrhi_textureCopySource) != 0;
    mrhiFormat twin = mrhi_formatNone;
    bool bgra = Srgb8(caps, &twin).format == mrhi_formatBgra8Unorm;
    const uint8_t red[4] = {bgra ? 0 : 255, 0, bgra ? 255 : 0, 255};
    for (int i = 0; i < 8; ++i)
    {
        uint8_t pixel[4] = {0};
        CHECK(IsAcquired(PresentRed(device, surface, read, pixel)), "presented");
        CHECK(!read || memcmp(pixel, red, 4) == 0, "red, in the format's channel order");
    }
    // Rendered through the twin, which Configure lists last, where the
    // surface takes it: red encodes to the same bytes.
    if (caps->twinViews)
    {
        s_redView = twin;
        uint8_t pixel[4] = {0};
        CHECK(IsAcquired(PresentRed(device, surface, read, pixel)) &&
                  (!read || memcmp(pixel, red, 4) == 0),
              "red through the twin");
        s_redView = mrhi_formatNone;
    }
    CheckFramesInFlight(device, surface);
    CheckUnwrittenImages(device, surface);
    uint8_t pixel[4];
    CHECK(Configure(device, surface, caps, 64, 48) == mrhi_success &&
              IsAcquired(PresentRed(device, surface, false, pixel)),
          "reconfigured");
    CheckEveryColor(device, surface, caps);
    if (fixedSize)
    {
        CHECK(Configure(device, surface, caps, 32, 32) == mrhi_errorOutOfDate,
              "a size the window does not take");
        CHECK(IsAcquired(PresentRed(device, surface, false, pixel)),
              "still presenting as it was configured");
    }
    else
    {
        CHECK(Configure(device, surface, caps, 32, 32) == mrhi_success &&
                  IsAcquired(PresentRed(device, surface, false, pixel)),
              "a size of the program's own");
    }
    CHECK(Configure(device, surface, caps, 64, 48) == mrhi_success &&
              IsAcquired(PresentRed(device, surface, false, pixel)),
          "configured again");
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_success, "unconfigured");
    mrhiDestroyDevice(device);
}

#endif

#ifdef MRHI_TEST_XCB
// A window of the X server the environment names, where there is one.
static void CheckXcbSurface(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count)
{
    // Only a missing DISPLAY is a skip. A server DISPLAY names that
    // refuses the connection is a broken run, which a retry would hide.
    const char* display = getenv("DISPLAY");
    if (display == nullptr || display[0] == '\0')
    {
        CHECK(!IsSet("MAUL_RHI_REQUIRE_SURFACE"), "an X server where required");
        printf("skip: no DISPLAY for surfaces\n");
        return;
    }
    xcb_connection_t* connection = xcb_connect(nullptr, nullptr);
    int error = xcb_connection_has_error(connection);
    if (error != 0)
    {
        printf("cannot connect to the X server (DISPLAY=%s, xcb error %d)\n", display, error);
        CHECK(false, "a connection to the X server DISPLAY names");
        xcb_disconnect(connection);
        return;
    }
    xcb_screen_t* screen = xcb_setup_roots_iterator(xcb_get_setup(connection)).data;
    xcb_window_t window = xcb_generate_id(connection);
    xcb_create_window(connection, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0, 64, 48, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, 0, nullptr);
    xcb_map_window(connection, window);
    xcb_flush(connection);
    const mrhiSurfaceSourceXcb source = {
        .chain = {.type = mrhi_structSurfaceSourceXcb},
        .connection = connection,
        .window = window,
    };
    mrhiSurfaceId surface = {0};
    CHECK(MakeSurface(instance, &source.chain, &surface) == mrhi_success, "an XCB surface");
    size_t presenting = 0;
    for (size_t i = 0; i < count; ++i)
    {
        mrhiSurfaceCaps caps;
        CHECK(mrhiSurface_GetCaps(instance, surface, ids[i], &caps) == mrhi_success, "caps");
        CHECK(!caps.presentable || MeetsFloors(&caps), "the floors where it presents");
        if (caps.presentable)
        {
            CheckPresenting(instance, ids[i], surface, &caps, true);
        }
        presenting += caps.presentable ? 1 : 0;
    }
    CHECK(presenting > 0 || !IsSet("MAUL_RHI_REQUIRE_SURFACE"), "an adapter presents there");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface destroyed");
    xcb_destroy_window(connection, window);
    xcb_disconnect(connection);
}
#endif

#ifdef MRHI_TEST_ANDROID
// The application's window, which the system sizes: a swapchain of
// another size is scaled to it, so every size configures.
static void CheckAndroidSurface(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count)
{
    const mrhiSurfaceSourceAndroid source = {
        .chain = {.type = mrhi_structSurfaceSourceAndroid},
        .window = mrhiTestAndroidWindow(),
    };
    mrhiSurfaceId surface = {0};
    CHECK(source.window != nullptr &&
              MakeSurface(instance, &source.chain, &surface) == mrhi_success,
          "a window surface");
    size_t presenting = 0;
    for (size_t i = 0; i < count; ++i)
    {
        mrhiSurfaceCaps caps;
        CHECK(mrhiSurface_GetCaps(instance, surface, ids[i], &caps) == mrhi_success &&
                  caps.presentable && MeetsFloors(&caps),
              "presentable, with the floors");
        if (caps.presentable)
        {
            CheckPresenting(instance, ids[i], surface, &caps, false);
            presenting += 1;
        }
    }
    CHECK(count == 0 || presenting > 0, "an adapter presents there");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface destroyed");
}
#endif

#ifdef _WIN32
// A Win32 window whose client area is 64 by 48, which every adapter
// presents to, through D3D12 or Vulkan.
static void CheckWin32Surface(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count)
{
    // Vulkan's swapchain takes the window's own size, D3D12's stretches
    // to it. A popup window has no smallest size, which a window with a
    // title bar has, wider than 64.
#ifdef MAUL_RHI_D3D12_DRIVER
    bool fixedSize = false;
#else
    bool fixedSize = true;
#endif
    HINSTANCE module = GetModuleHandleW(nullptr);
    const WNDCLASSW windowClass = {
        .lpfnWndProc = DefWindowProcW,
        .hInstance = module,
        .lpszClassName = L"mrhiConformance",
    };
    CHECK(RegisterClassW(&windowClass) != 0, "a window class");
    RECT rect = {0, 0, 64, 48};
    (void)AdjustWindowRect(&rect, WS_POPUP, FALSE);
    HWND window = CreateWindowExW(0, L"mrhiConformance", L"conformance", WS_POPUP, 0, 0,
                                  rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                                  module, nullptr);
    CHECK(window != nullptr, "a window");
    (void)ShowWindow(window, SW_SHOWNOACTIVATE);
    const mrhiSurfaceSourceWin32 source = {
        .chain = {.type = mrhi_structSurfaceSourceWin32},
        .hinstance = module,
        .hwnd = window,
    };
    mrhiSurfaceId surface = {0};
    CHECK(MakeSurface(instance, &source.chain, &surface) == mrhi_success, "a Win32 surface");
    size_t presenting = 0;
    for (size_t i = 0; i < count; ++i)
    {
        mrhiSurfaceCaps caps;
        CHECK(mrhiSurface_GetCaps(instance, surface, ids[i], &caps) == mrhi_success, "caps");
        CHECK(!caps.presentable || MeetsFloors(&caps), "the floors where it presents");
        if (caps.presentable)
        {
            CheckPresenting(instance, ids[i], surface, &caps, fixedSize);
        }
        presenting += caps.presentable ? 1 : 0;
    }
    CHECK(presenting > 0 || !IsSet("MAUL_RHI_REQUIRE_SURFACE"), "an adapter presents there");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface destroyed");
    (void)DestroyWindow(window);
    (void)UnregisterClassW(L"mrhiConformance", module);
}
#endif

#ifdef MRHI_TEST_WEB
// The web runner's canvas, which the adapter presents to; a drawing
// buffer the page resizes leaves the canvas out of date until it is
// configured again.
static void CheckCanvasSurface(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count)
{
    const mrhiSurfaceSourceCanvas source = {
        .chain = {.type = mrhi_structSurfaceSourceCanvas},
        .selector = "#mrhi-canvas",
        .selectorLength = 12,
    };
    mrhiSurfaceId surface = {0};
    CHECK(MakeSurface(instance, &source.chain, &surface) == mrhi_success, "a canvas surface");
    for (size_t i = 0; i < count; ++i)
    {
        mrhiSurfaceCaps caps;
        CHECK(mrhiSurface_GetCaps(instance, surface, ids[i], &caps) == mrhi_success &&
                  caps.presentable && MeetsFloors(&caps),
              "presentable, with the floors");
        CheckPresenting(instance, ids[i], surface, &caps, false);
        mrhiDeviceDef def = mrhiDefaultDeviceDef();
        def.adapter = ids[i];
        mrhiDevice* device = nullptr;
        mrhiRequestId request;
        mrhiInstanceNotification record;
        CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
                  NextInstance(instance, &record) == mrhi_success,
              "a device");
        uint8_t pixel[4];
        CHECK(Configure(device, surface, &caps, 64, 48) == mrhi_success &&
                  IsAcquired(PresentRed(device, surface, false, pixel)),
              "configured");
        ResizeCanvas(20);
        CHECK(PresentRed(device, surface, false, pixel) == mrhi_errorOutOfDate,
              "out of date once the page resizes it");
        CHECK(Configure(device, surface, &caps, 20, 48) == mrhi_success &&
                  IsAcquired(PresentRed(device, surface, false, pixel)),
              "configured at the new size");
        mrhiDestroyDevice(device);
    }
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface destroyed");
}
#endif

#ifdef MAUL_RHI_METAL_DRIVER
// A CAMetalLayer, which every adapter presents to; drawables a view
// resizes leave the layer out of date until it is configured again, and
// one without area is occluded.
static void CheckMetalSurface(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count)
{
    void* layer = mrhiTestNewMetalLayer(64, 48);
    const mrhiSurfaceSourceMetalLayer source = {
        .chain = {.type = mrhi_structSurfaceSourceMetalLayer},
        .layer = layer,
    };
    mrhiSurfaceId surface = {0};
    CHECK(layer != nullptr && MakeSurface(instance, &source.chain, &surface) == mrhi_success,
          "a layer surface");
    for (size_t i = 0; i < count; ++i)
    {
        mrhiSurfaceCaps caps;
        CHECK(mrhiSurface_GetCaps(instance, surface, ids[i], &caps) == mrhi_success &&
                  caps.presentable && MeetsFloors(&caps),
              "presentable, with the floors");
        CheckPresenting(instance, ids[i], surface, &caps, false);
        mrhiDeviceDef def = mrhiDefaultDeviceDef();
        def.adapter = ids[i];
        mrhiDevice* device = nullptr;
        mrhiRequestId request;
        mrhiInstanceNotification record;
        CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
                  NextInstance(instance, &record) == mrhi_success,
              "a device");
        uint8_t pixel[4];
        CHECK(Configure(device, surface, &caps, 64, 48) == mrhi_success &&
                  IsAcquired(PresentRed(device, surface, false, pixel)),
              "configured");
        mrhiTestResizeMetalLayer(layer, 20, 48);
        CHECK(PresentRed(device, surface, false, pixel) == mrhi_errorOutOfDate,
              "out of date once a view resizes it");
        CHECK(Configure(device, surface, &caps, 20, 48) == mrhi_success &&
                  IsAcquired(PresentRed(device, surface, false, pixel)),
              "configured at the new size");
        mrhiTestBoundMetalLayer(layer, 20, 0);
        CHECK(PresentRed(device, surface, false, pixel) == mrhi_occluded,
              "occluded while the layer has no area");
        mrhiTestBoundMetalLayer(layer, 20, 48);
        CHECK(IsAcquired(PresentRed(device, surface, false, pixel)), "shown again");
        mrhiDestroyDevice(device);
        mrhiTestResizeMetalLayer(layer, 64, 48);
    }
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface destroyed");
    mrhiTestReleaseMetalLayer(layer);
}
#endif

// Surfaces on the native driver's adapters.
#ifdef MRHI_TEST_EXTERNAL
// The window of the outside driver's harness: its surface source, or
// NULL for the build platform's window system, and whether the window
// fixes its images' size.
const mrhiChain* mrhiConformanceSurface(bool* fixedSizeOut);

// Presents to the outside driver's window from each adapter that can.
static void CheckOutsideSurface(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count,
                                const mrhiChain* source, bool fixedSize)
{
    mrhiSurfaceId surface = {0};
    CHECK(MakeSurface(instance, source, &surface) == mrhi_success, "the outside driver's surface");
    size_t presenting = 0;
    for (size_t i = 0; i < count; ++i)
    {
        mrhiSurfaceCaps caps;
        CHECK(mrhiSurface_GetCaps(instance, surface, ids[i], &caps) == mrhi_success, "caps");
        CHECK(!caps.presentable || MeetsFloors(&caps), "the floors where it presents");
        if (caps.presentable)
        {
            CheckPresenting(instance, ids[i], surface, &caps, fixedSize);
        }
        presenting += caps.presentable ? 1 : 0;
    }
    CHECK(presenting > 0, "an adapter presents there");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface destroyed");
}
#endif

// Runs the window's case, s_surfaceCase, on the platform's window.
static void CheckWindow(mrhiInstance* instance, const mrhiAdapterId* ids, size_t count)
{
    const char* name = s_surfaceCase;
#ifdef MRHI_TEST_EXTERNAL
    bool fixedSize = true;
    const mrhiChain* outside = mrhiConformanceSurface(&fixedSize);
    if (outside != nullptr)
    {
        RUN(name, CheckOutsideSurface(instance, ids, count, outside, fixedSize));
        return;
    }
#endif
#if defined(MRHI_TEST_XCB)
    RUN(name, CheckXcbSurface(instance, ids, count));
#elif defined(MRHI_TEST_ANDROID)
    RUN(name, CheckAndroidSurface(instance, ids, count));
#elif defined(MRHI_TEST_WEB)
    RUN(name, CheckCanvasSurface(instance, ids, count));
#elif defined(MAUL_RHI_METAL_DRIVER)
    RUN(name, CheckMetalSurface(instance, ids, count));
#elif defined(_WIN32)
    RUN(name, CheckWin32Surface(instance, ids, count));
#else
    (void)name;
    (void)instance;
    (void)ids;
    (void)count;
    CHECK(!IsSet("MAUL_RHI_REQUIRE_SURFACE"), "a window system where required");
#endif
}

// The surface cases: foreign sources, then each window case on a window
// of its own.
static void CheckSurfaces(mrhiInstance* instance)
{
    RUN("swapchain.foreign_sources", CheckForeignSources(instance));
    mrhiAdapterId ids[16];
    size_t count = Search(instance, ids, 16);
    static const char* const windowCases[] = {"swapchain.present", "swapchain.present_timing",
                                              "swapchain.present_target"};
    for (size_t i = 0; i < sizeof(windowCases) / sizeof(windowCases[0]); ++i)
    {
        s_surfaceCase = windowCases[i];
        CheckWindow(instance, ids, count);
    }
    s_surfaceCase = "swapchain.present";
}

#ifdef MRHI_TEST_EXTERNAL
// Made by the driver built outside the tree that the suite is linked
// with (MAUL_RHI_CONFORMANCE_DRIVER): its def, or a failure.
mrhiResult mrhiConformanceDriver(mrhiExternalDriverDef* driverOut);
#endif

// Whether MAUL_RHI_ADAPTER, if set, names one adapter of the driver's: a
// text that several hold would let a run reach a card it was to leave
// alone, so their names are printed and none is used.
static bool IsOneChosen(mrhiInstance* instance)
{
    if (!IsSet("MAUL_RHI_ADAPTER"))
    {
        return true;
    }
    mrhiAdapterId ids[16];
    size_t count = Search(instance, ids, 16);
    CHECK(count > 0, "an adapter MAUL_RHI_ADAPTER names");
    CHECK(count <= 1, "one adapter MAUL_RHI_ADAPTER names, not several");
    for (size_t i = 0; count > 1 && i < count; ++i)
    {
        PrintName(instance, ids[i]);
    }
    return count == 1;
}

static void TestNativeDriver(void)
{
#ifdef MRHI_TEST_EXTERNAL
    // An outside driver that finds no API to run on is skipped, unless
    // MAUL_RHI_REQUIRE_EXTERNAL or MAUL_RHI_ADAPTER is set and not empty.
    mrhiExternalDriverDef external;
    mrhiResult made = mrhiConformanceDriver(&external);
    if (made != mrhi_success)
    {
        CHECK(made == mrhi_errorUnsupported && !IsSet("MAUL_RHI_REQUIRE_EXTERNAL") &&
                  !IsSet("MAUL_RHI_ADAPTER"),
              "the outside driver");
        printf("skip: the outside driver has no adapter here\n");
        return;
    }
    mrhiInstance* instance = Create(&external.chain);
#else
    mrhiInstance* instance = Create(nullptr);
#endif
    CHECK(instance != nullptr, "an instance");
    if (instance == nullptr)
    {
        return;
    }
    if (!IsOneChosen(instance))
    {
        mrhiDestroyInstance(instance);
        return;
    }
    // The outside driver the suite is linked with, or else the build's
    // native driver: WebGPU on the web, Metal or D3D12 where the build
    // chose it, Vulkan elsewhere.
#ifdef MRHI_TEST_EXTERNAL
    size_t count = CheckDriver(instance, mrhi_driverExternal);
    const char* required = getenv("MAUL_RHI_REQUIRE_EXTERNAL");
#elif defined(MRHI_TEST_WEB)
    size_t count = CheckDriver(instance, mrhi_driverWebGpu);
    const char* required = getenv("MAUL_RHI_REQUIRE_WEBGPU");
#elif defined(MAUL_RHI_METAL_DRIVER)
    size_t count = CheckDriver(instance, mrhi_driverMetal);
    const char* required = getenv("MAUL_RHI_REQUIRE_METAL");
#elif defined(MAUL_RHI_D3D12_DRIVER)
    size_t count = CheckDriver(instance, mrhi_driverD3d12);
    const char* required = getenv("MAUL_RHI_REQUIRE_D3D12");
#else
    size_t count = CheckDriver(instance, mrhi_driverVulkan);
    const char* required = getenv("MAUL_RHI_REQUIRE_VULKAN");
#endif
    if (count == 0)
    {
        CHECK(required == nullptr || required[0] == '\0', "a native adapter where required");
        printf("skip: no native adapter on this host\n");
    }
    else
    {
        CheckSurfaces(instance);
    }
    s_driverFaults += mrhiInstance_GetDriverFaultCount(instance);
    mrhiDestroyInstance(instance);
}

// Prints the mustpass list of this SPI version: the cases by category. Unused where the runner
// calls main without arguments.
[[maybe_unused]] static void List(void)
{
    printf("# Maul RHI conformance cases, SPI version %d.\n"
           "# A driver is admitted on a run that passes every case listed.\n",
           MRHI_TEST_SPI_VERSION);
    for (size_t i = 0; i < sizeof(s_cases) / sizeof(s_cases[0]); ++i)
    {
        printf("%s\n", s_cases[i].name);
    }
}

// Each case's outcome, and failures outside any case (setting one up).
static void Report(void)
{
    int counted = 0;
    for (size_t i = 0; i < sizeof(s_cases) / sizeof(s_cases[0]); ++i)
    {
        const Case* run = &s_cases[i];
        int skips = s_skips[i];
        const char* outcome = run->failures > 0 ? "fail"
                              : run->runs > 0   ? "pass"
                              : skips > 0       ? "skipped"
                                                : "not run";
        if (skips > 0)
        {
            printf("case %s: %s, skipped %d times, last %s\n", run->name, outcome, skips,
                   s_skipped[i]);
        }
        else
        {
            printf("case %s: %s\n", run->name, outcome);
        }
        counted += run->failures;
    }
    if (s_failures > counted)
    {
        printf("setup: %d failures outside the cases\n", s_failures - counted);
    }
}

static int Run(void)
{
#ifdef MAUL_RHI_D3D12_DRIVER
    // Before the library opens a device, as the debug layer needs.
    mrhiTestWatchD3d12(true);
#endif
    TestTestDriver();
    TestNativeDriver();
    // The library's layer counts breaches of the SPI; the D3D12 debug
    // layer's errors are counted here; the Vulkan validation layer's
    // messages fail the test through CTest.
    RUN("validation.clean", {
        CHECK(s_driverFaults == 0, "no breach of the driver SPI");
#ifdef MAUL_RHI_D3D12_DRIVER
        CHECK(mrhiTestD3d12Errors() == 0, "no D3D12 debug layer error");
#endif
    });
    Report();
    return s_failures == 0 ? 0 : 1;
}

// On the web and on Android the runner calls main without arguments.
#if defined(MRHI_TEST_WEB) || defined(MRHI_TEST_ANDROID)
int main(void)
{
    return Run();
}
#else
int main(int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "--list") == 0)
    {
        List();
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "--case") == 0)
    {
        s_only = argv[2];
    }
    else if (argc != 1)
    {
        printf("usage: test_conformance [--list | --case <name>]\n");
        return 2;
    }
    return Run();
}
#endif
