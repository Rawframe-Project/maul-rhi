// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Surface configuration on test driver devices: what the surface reports
// and the device takes, one device at a time, reconfiguring, and the
// ends of surfaces and devices. The test driver traps when a device goes
// before its configurations.

#include "test_device_setup.h"

#include "maul-rhi/frame.h"

#include <stdlib.h>

// A test surface on the instance, presenting on the adapters in the mask,
// in BGRA8 sRGB and RGBA16F extended linear, with copies.
static mrhiSurfaceId MakeSurface(uint32_t presenting)
{
    mrhiSurfaceSourceTest source = {
        .chain = {.next = nullptr, .type = mrhi_structSurfaceSourceTest},
        .caps =
            {
                .colors = {{.format = mrhi_formatBgra8Unorm},
                           {.format = mrhi_formatRgba16Float,
                            .transfer = mrhi_transferLinear,
                            .range = mrhi_rangeExtended}},
                .colorCount = 2,
                .usages = mrhi_textureCopySource | mrhi_textureStorage,
            },
        .presentingAdapters = presenting,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    mrhiSurfaceId surface = {0};
    CHECK(mrhiCreateSurface(s_instance, &def, &surface) == mrhi_success, "the surface");
    return surface;
}

static mrhiSurfaceConfig Config(mrhiSurfaceId surface)
{
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    config.surface = surface;
    config.color = (mrhiSurfaceColor){.format = mrhi_formatBgra8Unorm};
    config.viewFormats[0] = mrhi_formatBgra8UnormSrgb;
    config.width = 1280;
    config.height = 720;
    return config;
}

// A second ready device on s_instance's adapter.
static mrhiDevice* OpenSecond(void)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    size_t count = 0;
    CHECK(mrhiInstance_GetAdapters(s_instance, &def.adapter, 1, &count) == mrhi_success,
          "the adapter");
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(s_instance, &def, &device, &request) == mrhi_success, "a second");
    CHECK(mrhiInstance_TakeNotification(s_instance, &record) == mrhi_success, "ready");
    return device;
}

static void TestConfigure(void)
{
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig config = Config(surface);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "configured");
    config.width = 1920;
    config.height = 1080;
    config.usage |= mrhi_textureCopySource;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "reconfigured");
    config.color = (mrhiSurfaceColor){
        .format = mrhi_formatRgba16Float,
        .transfer = mrhi_transferLinear,
        .range = mrhi_rangeExtended,
    };
    config.viewFormats[0] = mrhi_formatNone;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "for HDR");
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_success, "unconfigured");
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_errorState, "not configured");
    CHECK(mrhiSurface_Unconfigure(nullptr, surface) == mrhi_errorInvalid, "no device");
    CHECK(mrhiSurface_Unconfigure(device, (mrhiSurfaceId){0, 0}) == mrhi_errorStale, "null");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
    Close(device);
}

// A config changed by one field is refused as invalid input.
static void TestInvalid(void)
{
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig good = Config(surface);
    mrhiSurfaceConfig bad[32];
    size_t count = 0;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
    {
        bad[i] = good;
    }
    bad[count++].cookie = 0;
    bad[count].viewFormats[0] = mrhi_formatNone;
    bad[count++].color.format = 200;
    bad[count++].color.primaries = 3;
    bad[count++].color.transfer = 3;
    bad[count++].color.range = 2;
    bad[count++].usage = 0;
    bad[count++].usage = 0x80;
    bad[count++].usage = mrhi_textureShared | mrhi_textureRenderTarget;
    bad[count++].usage = mrhi_textureTransient | mrhi_textureRenderTarget;
    bad[count++].viewFormats[3] = mrhi_formatRgba8Unorm;
    bad[count++].width = 0;
    bad[count++].height = 0;
    bad[count++].presentMode = mrhi_presentImmediate + 1;
    bad[count++].alphaMode = mrhi_alphaPremultiplied + 1;
    // Kinds are int32_t: a check against a kind's last value alone would
    // let a negative one through.
    static const int32_t negative[] = {-1, INT32_MIN};
    for (size_t i = 0; i < sizeof(negative) / sizeof(negative[0]); ++i)
    {
        bad[count].viewFormats[0] = mrhi_formatNone;
        bad[count++].color.format = negative[i];
        bad[count++].color.primaries = negative[i];
        bad[count++].color.transfer = negative[i];
        bad[count++].color.range = negative[i];
        bad[count++].viewFormats[1] = negative[i];
        bad[count++].presentMode = negative[i];
        bad[count++].alphaMode = negative[i];
    }
    for (size_t i = 0; i < count; ++i)
    {
        CHECK(mrhiDevice_ConfigureSurface(device, &bad[i]) == mrhi_errorInvalid, "invalid");
    }
    CHECK(mrhiDevice_ConfigureSurface(device, nullptr) == mrhi_errorInvalid, "no config");
    CHECK(mrhiDevice_ConfigureSurface(nullptr, &good) == mrhi_errorInvalid, "no device");
    CHECK(mrhiDevice_GetMisuse(device) == count + 1, "each counted");
    Close(device);
}

// A well-formed config the surface or the device cannot take.
static void TestUnsupported(void)
{
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig config = Config(surface);
    config.color.format = mrhi_formatRgba8Unorm;
    config.viewFormats[0] = mrhi_formatRgba8UnormSrgb;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "a format not reported");
    config = Config(surface);
    config.color.range = mrhi_rangeExtended;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "a range not reported");
    config = Config(surface);
    config.color.primaries = mrhi_primariesDisplayP3;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "primaries not reported");
    config = Config(surface);
    config.color.transfer = mrhi_transferLinear;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported, "linear BGRA8");
    config = Config(surface);
    config.presentMode = mrhi_presentMailbox;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported, "mailbox");
    config = Config(surface);
    config.alphaMode = mrhi_alphaPremultiplied;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported, "premultiplied");
    config = Config(surface);
    config.usage |= mrhi_textureSampled;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "a use not reported");
    config = Config(surface);
    config.usage |= mrhi_textureStorage;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "storage the surface reports but BGRA8 cannot take");
    config = Config(surface);
    config.width = 8193;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported, "too wide");
    config = Config(surface);
    config.height = 8193;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported, "too tall");
    config = Config(surface);
    config.width = 8192;
    config.height = 8192;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "the largest");
    mrhiChain critical = {.next = nullptr, .type = 0x7000u};
    config.next = &critical;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "an unknown critical extension");
    mrhiSurfaceId elsewhere = MakeSurface(2);
    config = Config(elsewhere);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "a surface the adapter does not present to");
    config = Config((mrhiSurfaceId){0, 0});
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorStale, "no surface");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "none counted");
    Close(device);
}

// A size past the device's 2D limit but within the adapter's is
// capacity, which a device asking for more would take; past the
// adapter's it is unsupported.
static void TestPastDeviceLimit(void)
{
    s_adapter.limits.textureDimension2d = 16384;
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig config = Config(surface);
    config.width = 8193;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorCapacity,
          "wider than the device's limit");
    config = Config(surface);
    config.height = 8193;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorCapacity, "taller");
    config.height = 16385;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "taller than the adapter's");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "none counted");
    Close(device);
    ResetAdapter();
}

// A test surface in BGRA8 sRGB, presenting on the first adapter, whose
// sRGB twin comes as images, as views, or both.
static mrhiSurfaceId MakeTwinSurface(bool views, bool images)
{
    mrhiSurfaceSourceTest source = {
        .chain = {.next = nullptr, .type = mrhi_structSurfaceSourceTest},
        .caps =
            {
                .colors = {{.format = mrhi_formatBgra8Unorm}},
                .colorCount = 1,
                .twinViews = views,
                .twinImages = images,
            },
        .presentingAdapters = 1,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    mrhiSurfaceId surface = {0};
    CHECK(mrhiCreateSurface(s_instance, &def, &surface) == mrhi_success, "the surface");
    return surface;
}

// sRGB as the twin view or as the images' own format, each only where
// the surface reports it.
static void TestTwins(void)
{
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiSurfaceCaps caps;
    mrhiSurfaceId images = MakeTwinSurface(false, true);
    size_t count = 0;
    mrhiAdapterId adapter;
    CHECK(mrhiInstance_GetAdapters(s_instance, &adapter, 1, &count) == mrhi_success, "the adapter");
    CHECK(mrhiSurface_GetCaps(s_instance, images, adapter, &caps) == mrhi_success &&
              caps.twinImages && !caps.twinViews,
          "images and no views reported");
    mrhiSurfaceConfig config = Config(images);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "no twin view where only images are");
    config.viewFormats[0] = mrhi_formatNone;
    config.color.format = mrhi_formatBgra8UnormSrgb;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "sRGB images");
    config.color.format = mrhi_formatRgba8UnormSrgb;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "the twin of a format not reported");
    config = Config(images);
    config.viewFormats[0] = mrhi_formatNone;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "unorm images still");
    // The color format itself is a view every surface gives.
    config.viewFormats[MRHI_VIEW_FORMATS - 1] = mrhi_formatBgra8Unorm;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success,
          "its own format listed, without twin views");
    config.color.format = mrhi_formatBgra8UnormSrgb;
    config.viewFormats[MRHI_VIEW_FORMATS - 1] = mrhi_formatBgra8UnormSrgb;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success,
          "sRGB images listing their own format");
    CHECK(mrhiSurface_Unconfigure(device, images) == mrhi_success, "unconfigured");
    mrhiSurfaceId views = MakeTwinSurface(false, false);
    CHECK(mrhiSurface_GetCaps(s_instance, views, adapter, &caps) == mrhi_success &&
              caps.twinViews && !caps.twinImages,
          "views at least");
    config = Config(views);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "a twin view");
    config.viewFormats[0] = mrhi_formatNone;
    config.color.format = mrhi_formatBgra8UnormSrgb;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported,
          "no sRGB images where only views are");
    CHECK(mrhiSurface_Unconfigure(device, views) == mrhi_success, "unconfigured");
    CHECK(mrhiDestroySurface(s_instance, images) == mrhi_success &&
              mrhiDestroySurface(s_instance, views) == mrhi_success,
          "destroyed");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "none counted");
    Close(device);
}

// One device at a time, states and the device's limit.
static void TestOwnership(void)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.budgets.surfaces = 1;
    mrhiDevice* device = OpenWith(def, false);
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig config = Config(surface);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorState,
          "a device still opening");
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(s_instance, &record) == mrhi_success, "ready");
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "configured");
    mrhiSurfaceId other = MakeSurface(1);
    mrhiSurfaceConfig otherConfig = Config(other);
    CHECK(mrhiDevice_ConfigureSurface(device, &otherConfig) == mrhi_errorCapacity,
          "the device's limit");
    mrhiDevice* second = OpenSecond();
    CHECK(mrhiDevice_ConfigureSurface(second, &config) == mrhi_errorState,
          "held by another device");
    CHECK(mrhiSurface_Unconfigure(second, surface) == mrhi_errorState, "not the second's");
    CHECK(mrhiDevice_ConfigureSurface(second, &otherConfig) == mrhi_success,
          "another surface there");
    CHECK(mrhiDestroySurface(s_instance, surface) == mrhi_success, "ended while configured");
    CHECK(mrhiDevice_ConfigureSurface(device, &otherConfig) == mrhi_errorState,
          "still the second's");
    mrhiDestroyDevice(second);
    CHECK(mrhiDevice_ConfigureSurface(device, &otherConfig) == mrhi_success,
          "free once the second device is gone");
    Close(device);
}

// A failing platform call leaves the surface unconfigured, as it has
// retired the old swapchain, and loses no slot.
static void TestFailures(void)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.budgets.surfaces = 1;
    s_adapter.objectsBeforeFailure = 1;
    mrhiDevice* device = OpenWith(def, true);
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig config = Config(surface);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "the one object");
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorPlatform,
          "reconfiguring fails");
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_errorState, "left unconfigured");
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorPlatform, "the driver fails");
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_errorState, "still unconfigured");
    Close(device);
}

// Whether the device's allocations fail.
static bool s_outOfMemory;

static void* Alloc(size_t size, size_t alignment, void* context)
{
    (void)alignment;
    (void)context;
    return s_outOfMemory ? nullptr : malloc(size);
}

static void Free(void* memory, size_t size, size_t alignment, void* context)
{
    (void)size;
    (void)alignment;
    (void)context;
    free(memory);
}

// Whether the surface is still configured on its device: a second
// device's configuration is then refused as the device's surface, before
// the caps refuse its mode.
static bool IsConfigured(mrhiDevice* second, mrhiSurfaceId surface)
{
    mrhiSurfaceConfig config = Config(surface);
    config.presentMode = mrhi_presentMailbox;
    return mrhiDevice_ConfigureSurface(second, &config) == mrhi_errorState;
}

// A reconfiguration refused before the platform keeps the surface
// configured as it was, whatever refuses it: the core's checks, or the
// driver for memory before its platform call. Once the platform call
// runs it retires the old swapchain, even when it fails for memory.
static void TestRefusalsKeep(void)
{
    s_adapter.limits.textureDimension2d = 16384;
    bool refuse = false;
    s_adapter.refuseObjects = &refuse;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.allocator = (mrhiAllocator){.alloc = Alloc, .free = Free};
    mrhiDevice* device = OpenWith(def, true);
    mrhiDevice* second = OpenSecond();
    mrhiSurfaceId surface = MakeSurface(1);
    mrhiSurfaceConfig config = Config(surface);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success &&
              IsConfigured(second, surface),
          "configured");
    config.cookie = 0;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorInvalid &&
              IsConfigured(second, surface),
          "a malformed config");
    config = Config(surface);
    config.color.format = mrhi_formatRgba8Unorm;
    config.viewFormats[0] = mrhi_formatRgba8UnormSrgb;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported &&
              IsConfigured(second, surface),
          "a format the surface does not report");
    config = Config(surface);
    config.width = 16385;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorUnsupported &&
              IsConfigured(second, surface),
          "past the adapter's size");
    config.width = 8193;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorCapacity &&
              IsConfigured(second, surface),
          "past the device's size");
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId image = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiAcquireSurfaceImage(device, surface, &image) == mrhi_success,
          "an image held");
    config = Config(surface);
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorState &&
              IsConfigured(second, surface),
          "while the frame holds an image");
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
    s_outOfMemory = true;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorCapacity &&
              IsConfigured(second, surface),
          "the driver out of memory before the platform");
    s_outOfMemory = false;
    CHECK(mrhiSurface_Unconfigure(device, surface) == mrhi_success, "and the old one works");
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success, "configured again");
    refuse = true;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_errorCapacity &&
              !IsConfigured(second, surface),
          "the platform out of memory retires it");
    refuse = false;
    CHECK(mrhiDevice_GetMisuse(device) == 1, "the malformed config counted");
    mrhiDestroyDevice(second);
    Close(device);
}

int main(void)
{
    ResetAdapter();
    TestConfigure();
    TestInvalid();
    TestUnsupported();
    TestPastDeviceLimit();
    TestTwins();
    TestOwnership();
    TestFailures();
    TestRefusalsKeep();
    return s_failures == 0 ? 0 : 1;
}
