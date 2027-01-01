// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// What a device tells it holds for its program, on a test driver device:
// one of each kind made and destroyed, what goes with another or outlives
// its slot's use, what a frame declares and the library zeroes, which is
// not the program's, and the bytes of every shape of texture.

#include "test_device_setup.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/heap.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "maul-rhi/surface.h"
#include "shaders/noop_container.h"

#include <string.h>

static mrhiDevice* Open(void)
{
    s_adapter.features.bindlessSampling = true;
    s_adapter.limits.heapSize = 1024;
    s_adapter.limits.samplerHeapSize = 16;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.features.bindlessSampling = true;
    def.limits.heapSize = 1024;
    def.limits.samplerHeapSize = 16;
    return OpenWith(def, true);
}

// What the device holds, over memory that held something else.
static mrhiDeviceObjects Held(mrhiDevice* device)
{
    mrhiDeviceObjects objects;
    memset(&objects, 0xff, sizeof(objects));
    CHECK(mrhiDevice_GetObjects(device, &objects) == mrhi_success, "the objects told");
    return objects;
}

static bool Same(mrhiDeviceObjects a, mrhiDeviceObjects b)
{
    return a.buffers == b.buffers && a.textures == b.textures && a.views == b.views &&
           a.samplers == b.samplers && a.querySets == b.querySets && a.heaps == b.heaps &&
           a.shaders == b.shaders && a.pipelines == b.pipelines && a.surfaces == b.surfaces &&
           a.bufferBytes == b.bufferBytes && a.textureBytes == b.textureBytes;
}

static mrhiBufferId MakeBuffer(mrhiDevice* device, uint64_t size)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    def.usage = mrhi_bufferStorage | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, &def, &buffer) == mrhi_success, "a buffer");
    return buffer;
}

static mrhiTextureDef TextureDef(mrhiFormat format, uint32_t width, uint32_t height)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = format;
    def.width = width;
    def.height = height;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination;
    return def;
}

static mrhiTextureId MakeTexture(mrhiDevice* device, const mrhiTextureDef* def)
{
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(device, def, &texture) == mrhi_success, "a texture");
    return texture;
}

static mrhiViewId MakeView(mrhiDevice* device, mrhiTextureId texture)
{
    mrhiViewDef def = mrhiDefaultViewDef();
    def.texture = texture;
    mrhiViewId view = {0};
    CHECK(mrhiCreateView(device, &def, &view) == mrhi_success, "a view");
    return view;
}

// Each kind made alone shows in its own count, and is gone once destroyed.
static void TestEachKind(void)
{
    mrhiDevice* device = Open();
    mrhiDeviceObjects expected = {0};
    CHECK(Same(Held(device), expected), "nothing is the program's at first");

    mrhiBufferId buffer = MakeBuffer(device, 1000);
    expected.buffers = 1;
    expected.bufferBytes = 1000;
    CHECK(Same(Held(device), expected), "a buffer, and its bytes as asked for");

    mrhiTextureDef textureDef = TextureDef(mrhi_formatRgba8Unorm, 16, 8);
    mrhiTextureId texture = MakeTexture(device, &textureDef);
    expected.textures = 1;
    expected.textureBytes = (uint64_t)16 * 8 * 4;
    CHECK(Same(Held(device), expected), "a texture, and its texels' bytes");

    mrhiViewId view = MakeView(device, texture);
    expected.views = 1;
    CHECK(Same(Held(device), expected), "a view, which adds no bytes");

    mrhiSamplerDef samplerDef = mrhiDefaultSamplerDef();
    mrhiSamplerId sampler = {0};
    CHECK(mrhiCreateSampler(device, &samplerDef, &sampler) == mrhi_success, "a sampler");
    expected.samplers = 1;
    CHECK(Same(Held(device), expected), "the sampler");

    mrhiQuerySetDef setDef = mrhiDefaultQuerySetDef();
    mrhiQuerySetId set = {0};
    CHECK(mrhiCreateQuerySet(device, &setDef, &set) == mrhi_success, "a query set");
    expected.querySets = 1;
    CHECK(Same(Held(device), expected), "the query set");

    mrhiHeapDef heapDef = mrhiDefaultHeapDef();
    mrhiHeapId heap = {0};
    CHECK(mrhiCreateHeap(device, &heapDef, &heap) == mrhi_success, "a heap");
    expected.heaps = 1;
    CHECK(Same(Held(device), expected), "the heap");

    CHECK(mrhiDestroyHeap(device, heap) == mrhi_success &&
              mrhiDestroyQuerySet(device, set) == mrhi_success &&
              mrhiDestroySampler(device, sampler) == mrhi_success &&
              mrhiDestroyView(device, view) == mrhi_success,
          "the small ones destroyed");
    expected.heaps = 0;
    expected.querySets = 0;
    expected.samplers = 0;
    expected.views = 0;
    CHECK(Same(Held(device), expected), "the buffer and the texture left");
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success &&
              mrhiDestroyBuffer(device, buffer) == mrhi_success,
          "the rest destroyed");
    CHECK(Same(Held(device), (mrhiDeviceObjects){0}), "nothing left");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
    Close(device);
}

// A view goes with its texture, and a slot used again counts what is in it
// now. Out of order, so that free slots lie between the live ones.
static void TestReused(void)
{
    mrhiDevice* device = Open();
    mrhiTextureDef small = TextureDef(mrhi_formatR8Unorm, 8, 8);
    mrhiTextureDef large = TextureDef(mrhi_formatRgba16Float, 32, 32);
    mrhiTextureId textures[3] = {MakeTexture(device, &small), MakeTexture(device, &large),
                                 MakeTexture(device, &small)};
    mrhiBufferId buffers[3] = {MakeBuffer(device, 4), MakeBuffer(device, 64),
                               MakeBuffer(device, 256)};
    (void)MakeView(device, textures[1]);
    (void)MakeView(device, textures[1]);
    (void)MakeView(device, textures[2]);
    CHECK(mrhiDestroyTexture(device, textures[1]) == mrhi_success &&
              mrhiDestroyBuffer(device, buffers[0]) == mrhi_success &&
              mrhiDestroyBuffer(device, buffers[1]) == mrhi_success,
          "some destroyed");
    mrhiDeviceObjects held = Held(device);
    CHECK(held.textures == 2 && held.textureBytes == 2 * 64 && held.views == 1,
          "the texture with both its views gone");
    CHECK(held.buffers == 1 && held.bufferBytes == 256, "the last buffer left");
    (void)MakeBuffer(device, 12);
    (void)MakeTexture(device, &small);
    held = Held(device);
    CHECK(held.textures == 3 && held.textureBytes == 3 * 64 && held.buffers == 2 &&
              held.bufferBytes == 268,
          "the slots' new objects, and not their old");
    Close(device);
}

static void TestTexelBytes(void)
{
    const struct
    {
        mrhiFormat format;
        mrhiTextureKind kind;
        uint32_t width;
        uint32_t height;
        uint32_t depthOrLayers;
        uint32_t mipLevels;
        uint32_t sampleCount;
        uint64_t bytes;
        const char* what;
    } rows[] = {
        {mrhi_formatRgba8Unorm, mrhi_texture2d, 8, 4, 1, 4, 1, (uint64_t)(32 + 8 + 2 + 1) * 4,
         "a whole chain of mips, no side under one texel"},
        {mrhi_formatR8Unorm, mrhi_texture2dArray, 4, 4, 6, 2, 1, (uint64_t)(16 + 4) * 6,
         "layers, as many at each mip"},
        {mrhi_formatR8Unorm, mrhi_texture3d, 4, 4, 4, 3, 1, 64 + 8 + 1,
         "a volume, whose depth halves too"},
        {mrhi_formatRgba8Unorm, mrhi_texture2d, 16, 16, 1, 1, 4, (uint64_t)256 * 4 * 4,
         "four samples"},
        {mrhi_formatBc1RgbaUnorm, mrhi_texture2d, 8, 8, 1, 4, 1, (uint64_t)(4 + 1 + 1 + 1) * 8,
         "blocks, whole ones at the small mips"},
        {mrhi_formatDepth32Float, mrhi_texture2d, 16, 16, 1, 1, 1, (uint64_t)256 * 4, "depth"},
        {mrhi_formatDepthStencil, mrhi_texture2d, 16, 16, 1, 1, 1, (uint64_t)256 * 5,
         "depth and stencil"},
    };
    s_adapter.features.textureCompressionBc = true;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.features.textureCompressionBc = true;
    mrhiDevice* device = OpenWith(deviceDef, true);
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
    {
        mrhiTextureDef def = TextureDef(rows[i].format, rows[i].width, rows[i].height);
        def.kind = rows[i].kind;
        def.depthOrLayers = rows[i].depthOrLayers;
        def.mipLevels = rows[i].mipLevels;
        def.sampleCount = rows[i].sampleCount;
        def.usage = rows[i].sampleCount > 1 ? mrhi_textureRenderTarget : mrhi_textureSampled;
        mrhiTextureId texture = MakeTexture(device, &def);
        CHECK(Held(device).textureBytes == rows[i].bytes, rows[i].what);
        CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "destroyed");
    }
    Close(device);
}

// A pipeline counts from its creation, answered or not, and a shader until
// it is destroyed, also where a pipeline of it lives on.
static void TestPipelines(void)
{
    mrhiDevice* device = Open();
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_noopContainer;
    shaderDef.byteCount = sizeof(s_noopContainer);
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success,
          "a pipeline");
    CHECK(Held(device).shaders == 1 && Held(device).pipelines == 1, "both, before the answer");
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "the shader destroyed");
    mrhiDeviceNotification record = {0};
    CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success,
          "the pipeline ready");
    CHECK(Held(device).shaders == 0 && Held(device).pipelines == 1, "the pipeline alone");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              Held(device).pipelines == 0,
          "and gone");
    Close(device);
}

static void TestSurface(void)
{
    mrhiDevice* device = Open();
    mrhiSurfaceSourceTest source = {
        .chain = {.next = nullptr, .type = mrhi_structSurfaceSourceTest},
        .presentingAdapters = 1,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    CHECK(mrhiCreateSurface(s_instance, &def, &config.surface) == mrhi_success, "a surface");
    CHECK(Held(device).surfaces == 0, "no device's yet");
    config.color = (mrhiSurfaceColor){.format = mrhi_formatBgra8Unorm};
    config.width = 64;
    config.height = 64;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success &&
              Held(device).surfaces == 1,
          "configured");
    config.width = 128;
    CHECK(mrhiDevice_ConfigureSurface(device, &config) == mrhi_success &&
              Held(device).surfaces == 1,
          "once, however often configured");
    CHECK(mrhiSurface_Unconfigure(device, config.surface) == mrhi_success &&
              Same(Held(device), (mrhiDeviceObjects){0}),
          "unconfigured");
    Close(device);
}

// What a frame declares is the frame's, while it is open and after.
static void TestFrame(void)
{
    mrhiDevice* device = Open();
    mrhiBufferId buffer = MakeBuffer(device, 64);
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef textureDef = TextureDef(mrhi_formatRgba8Unorm, 16, 16);
    textureDef.usage = 0;
    mrhiResourceId declared = {0};
    mrhiResourceId imported = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareTexture(device, &textureDef, &declared) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &imported) == mrhi_success,
          "a frame");
    const mrhiDeviceObjects expected = {.buffers = 1, .bufferBytes = 64};
    CHECK(Same(Held(device), expected), "the program's buffer alone, in the frame");
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "submitted");
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success &&
              Same(Held(device), (mrhiDeviceObjects){0}),
          "destroyed, whether or not the frame has ended");
    Close(device);
}

// A program asks at its end too, so a device answers in every state.
static void TestStates(void)
{
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), false);
    CHECK(Same(Held(device), (mrhiDeviceObjects){0}), "while it opens");
    mrhiInstanceNotification record = {0};
    CHECK(mrhiInstance_TakeNotification(s_instance, &record) == mrhi_success, "ready");
    mrhiBufferId buffer = MakeBuffer(device, 64);
    CHECK(mrhiDevice_SimulateLoss(device) == mrhi_success && Held(device).buffers == 1,
          "still the program's once the device is lost");
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success && Held(device).buffers == 0,
          "until it is destroyed");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
    mrhiDeviceObjects objects;
    memset(&objects, 0xff, sizeof(objects));
    CHECK(mrhiDevice_GetObjects(nullptr, &objects) == mrhi_errorInvalid &&
              Same(objects, (mrhiDeviceObjects){0}),
          "no device, and zeros");
    CHECK(mrhiDevice_GetObjects(device, nullptr) == mrhi_errorInvalid &&
              mrhiDevice_GetMisuse(device) == 1,
          "nowhere to put them");
    Close(device);
}

int main(void)
{
    ResetAdapter();
    TestEachKind();
    TestReused();
    TestTexelBytes();
    TestPipelines();
    TestSurface();
    TestFrame();
    TestStates();
    return s_failures == 0 ? 0 : 1;
}
