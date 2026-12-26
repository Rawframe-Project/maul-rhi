// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A native pass on Metal (maul-rhi/metal.h): a texture uploaded by the
// library, overwritten by the program's own command buffer blitting in
// texels of its own, and read back by the library, the program's texels
// coming back; new textures filled with ones through the device's queue
// before their first frame reading as zeros in it, whichever clear Metal
// takes; indirect dispatches past the workgroup limit doing nothing, as
// in WebGPU; the device's native objects, the refusals, the usage flags
// of the textures the library makes, and a buffer budget that counts a
// destroyed buffer until the next frame retires it; and the options a
// shader's MSL is compiled with, seen through the device's method the
// suite swaps: the safe math mode with the precise math functions, or
// without fast math before macOS 15 and iOS 18, and for a container of free
// math the relaxed mode with the fast functions and invariant positions; and on macOS, shared
// surfaces no maker exports refused before Metal sees them. Skipped where there is
// no Metal adapter, unless MAUL_RHI_REQUIRE_METAL is set.

#include "dirty_textures.h"
#include "guarded_dispatch.h"
#include "test_harness.h"
#include "test_threads.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/metal.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/vulkan.h"
#include "shaders/conformance_container.h"
#include "shaders/noop_container.h"

#include <CommonCrypto/CommonDigest.h>
#include <IOSurface/IOSurfaceRef.h>
#import <Metal/Metal.h>
#include <mach/mach.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// The texture's side.
#define SIZE 16

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

// The program's command buffer, from the device's queue: a blit of green
// texels from a buffer of its own into the texture. Neither committed.
static id<MTLCommandBuffer> Record(id<MTLDevice> device, id<MTLCommandQueue> queue,
                                   id<MTLTexture> texture, id<MTLBuffer>* bufferOut)
{
    uint8_t texels[SIZE * SIZE * 4];
    for (size_t i = 0; i < sizeof(texels); i += 4)
    {
        texels[i] = 0;
        texels[i + 1] = 255;
        texels[i + 2] = 0;
        texels[i + 3] = 255;
    }
    id<MTLBuffer> buffer = [device newBufferWithBytes:texels
                                               length:sizeof(texels)
                                              options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> commands = [[queue commandBuffer] retain];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromBuffer:buffer
               sourceOffset:0
          sourceBytesPerRow:SIZE * 4
        sourceBytesPerImage:SIZE * SIZE * 4
                 sourceSize:MTLSizeMake(SIZE, SIZE, 1)
                  toTexture:texture
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    *bufferOut = buffer;
    return commands;
}

// The frame: an upload, the program's blit, a readback; the program's
// texels must come back.
static void CheckFrame(mrhiDevice* device, mrhiTextureId texture, id<MTLCommandBuffer> commands)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId resource = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportTexture(device, texture, &resource) == mrhi_success,
          "a frame with the texture");
    mrhiAccess write = Whole(resource, mrhi_accessCopyDestination);
    mrhiAccess read = Whole(resource, mrhi_accessCopySource);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.accessCount = 1;
    def.accesses = &write;
    mrhiPassId upload = {0};
    mrhiPassId native = {0};
    mrhiPassId back = {0};
    CHECK(mrhiAddPass(device, &def, &upload) == mrhi_success, "the upload");
    def.native = true;
    CHECK(mrhiAddPass(device, &def, &native) == mrhi_success, "the native pass");
    def.native = false;
    def.accesses = &read;
    CHECK(mrhiAddPass(device, &def, &back) == mrhi_success, "the readback");
    uint8_t texels[SIZE * SIZE * 4];
    memset(texels, 0x40, sizeof(texels));
    const mrhiTextureCopy whole = {.resource = resource};
    const mrhiTexelLayout layout = {.bytesPerRow = SIZE * 4, .rowsPerImage = SIZE};
    const mrhiExtent3d extent = {SIZE, SIZE, 1};
    mrhiRequestId bytes = {0};
    mrhiRequestId token = {0};
    void* buffer = (void*)commands;
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteTexture(device, upload, &whole, texels, sizeof(texels), &layout,
                                    &extent) == mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success,
          "uploaded");
    CHECK(mrhiPass_Begin(device, native) == mrhi_success &&
              mrhiPass_SetMetalCommands(device, native, nullptr) == mrhi_errorInvalid &&
              mrhiPass_SetVulkanCommands(device, native, buffer) == mrhi_errorUnsupported &&
              mrhiPass_SetMetalCommands(device, native, buffer) == mrhi_success &&
              mrhiPass_SetMetalCommands(device, native, buffer) == mrhi_errorState &&
              mrhiPass_End(device, native) == mrhi_success,
          "the native pass given its command buffer");
    CHECK(mrhiPass_Begin(device, back) == mrhi_success &&
              mrhiPass_ReadTexture(device, back, &whole, &extent, &bytes) == mrhi_success &&
              mrhiPass_End(device, back) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "read back and finished");
    CHECK(commands.status == MTLCommandBufferStatusCompleted,
          "the program's command buffer done with the frame");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    uint8_t taken[sizeof(texels)] = {0};
    size_t size = 0;
    bool copied =
        mrhiRequest_TakeReadback(device, bytes, taken, sizeof(taken), &size) == mrhi_success &&
        size == sizeof(taken);
    for (size_t i = 0; copied && i < sizeof(taken); i += 4)
    {
        copied = taken[i] == 0 && taken[i + 1] == 255 && taken[i + 2] == 0 && taken[i + 3] == 255;
    }
    CHECK(copied, "the program's texels, after the upload and before the readback");
}

// Fills every mip and layer of a new texture with ones through the
// device's queue, and waits: a depth texture by render passes clearing
// it to 1, which every one takes, any other by blits of ones bytes, a
// compressed one's rows of blocks at once.
static bool Dirty(id<MTLDevice> device, id<MTLCommandQueue> queue, id<MTLTexture> texture,
                  const mrhiTextureDef* def)
{
    bool volume = def->kind == mrhi_texture3d;
    NSUInteger bytes = (NSUInteger)def->width * def->height * def->depthOrLayers * 4;
    id<MTLBuffer> ones = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (ones == nil)
    {
        return false;
    }
    memset(ones.contents, 0xFF, bytes);
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    for (uint32_t mip = 0; mip < def->mipLevels; ++mip)
    {
        uint32_t width = def->width >> mip > 0 ? def->width >> mip : 1;
        uint32_t height = def->height >> mip > 0 ? def->height >> mip : 1;
        uint32_t depth = volume ? def->depthOrLayers >> mip : 1;
        for (uint32_t layer = 0; layer < (volume ? 1 : def->depthOrLayers); ++layer)
        {
            if (def->format == mrhi_formatDepth32Float)
            {
                MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
                pass.depthAttachment.texture = texture;
                pass.depthAttachment.level = mip;
                pass.depthAttachment.slice = layer;
                pass.depthAttachment.loadAction = MTLLoadActionClear;
                pass.depthAttachment.storeAction = MTLStoreActionStore;
                pass.depthAttachment.clearDepth = 1.0;
                [[commands renderCommandEncoderWithDescriptor:pass] endEncoding];
                continue;
            }
            uint32_t block = 1;
            uint32_t blockBytes = 4;
            DirtyBlock(def->format, &block, &blockBytes);
            uint32_t rowBytes = (width + block - 1) / block * blockBytes;
            id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
            [blit copyFromBuffer:ones
                       sourceOffset:0
                  sourceBytesPerRow:rowBytes
                sourceBytesPerImage:volume ? rowBytes * height : 0
                         sourceSize:MTLSizeMake(width, height, depth)
                          toTexture:texture
                   destinationSlice:layer
                   destinationLevel:mip
                  destinationOrigin:MTLOriginMake(0, 0, 0)];
            [blit endEncoding];
        }
    }
    [commands commit];
    [commands waitUntilCompleted];
    bool done = commands.status == MTLCommandBufferStatusCompleted;
    [ones release];
    return done;
}

// A new texture, filled with ones before its first frame, reads as
// zeros in it.
static void CheckDirty(mrhiDevice* device, id<MTLDevice> native, id<MTLCommandQueue> queue,
                       const DirtyTexture* dirty)
{
    mrhiTextureId texture = {0};
    void* made = nullptr;
    @autoreleasepool
    {
        CHECK(mrhiCreateTexture(device, &dirty->def, &texture) == mrhi_success &&
                  mrhiTexture_GetMetalTexture(device, texture, &made) == mrhi_success &&
                  Dirty(native, queue, (id<MTLTexture>)made, &dirty->def),
              dirty->what);
    }
    CHECK(ReadsZerosFirst(device, texture, &dirty->def), dirty->what);
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "ended");
}

// Each new texture, compressed ones of the formats the device has among
// them, filled with ones before its first frame, reads as zeros in it.
static void CheckDirtyTextures(mrhiDevice* device, id<MTLDevice> native, id<MTLCommandQueue> queue,
                               const mrhiFeatures* features)
{
    DirtyTexture textures[DIRTY_TEXTURES];
    DirtyTextures(textures);
    for (int i = 0; i < DIRTY_TEXTURES; ++i)
    {
        CheckDirty(device, native, queue, &textures[i]);
    }
    DirtyTexture compressed[DIRTY_COMPRESSED];
    DirtyCompressedTextures(compressed);
    for (int i = 0; i < DIRTY_COMPRESSED; ++i)
    {
        if (!DirtyGranted(&compressed[i].def, features))
        {
            printf("skip: %s, without the feature\n", compressed[i].what);
            continue;
        }
        CheckDirty(device, native, queue, &compressed[i]);
    }
}

// One texture usage and the MTLTextureUsage the shader access it allows
// needs, which Metal's texture usage validation would check at run time.
typedef struct UsageCase
{
    mrhiTextureUsage usage;
    mrhiFormat format;
    mrhiFormat viewFormat;
    MTLTextureUsage needed;
    const char* what;
} UsageCase;

// Each texture the library makes carries the usage flags its accesses
// need: the core refuses a binding or attachment without the usage its
// kind takes, so these flags cover every access a frame can make. This
// holds where Metal's own texture usage check cannot run, on the macOS 26
// runner whose check reports a mismatch on every texture (#9).
static void CheckUsages(mrhiDevice* device)
{
    static const UsageCase cases[] = {
        {mrhi_textureSampled, mrhi_formatRgba8Unorm, mrhi_formatNone, MTLTextureUsageShaderRead,
         "sampled: shader reads"},
        {mrhi_textureStorage, mrhi_formatRgba8Unorm, mrhi_formatNone,
         MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite,
         "storage: shader reads and writes"},
        {mrhi_textureRenderTarget, mrhi_formatRgba8Unorm, mrhi_formatNone,
         MTLTextureUsageRenderTarget, "a render target"},
        {mrhi_textureSampled | mrhi_textureRenderTarget, mrhi_formatRgba8Unorm, mrhi_formatNone,
         MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget, "sampled and a render target"},
        {mrhi_textureSampled, mrhi_formatRgba8Unorm, mrhi_formatRgba8UnormSrgb,
         MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView, "a view of another format"},
        {mrhi_textureRenderTarget, mrhi_formatDepthStencil, mrhi_formatNone,
         MTLTextureUsageRenderTarget | MTLTextureUsagePixelFormatView,
         "depth and stencil, viewed by aspect"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        mrhiTextureDef def = mrhiDefaultTextureDef();
        def.format = cases[i].format;
        def.width = SIZE;
        def.height = SIZE;
        def.usage = cases[i].usage;
        def.viewFormats[0] = cases[i].viewFormat;
        mrhiTextureId texture = {0};
        void* made = nullptr;
        bool created = mrhiCreateTexture(device, &def, &texture) == mrhi_success &&
                       mrhiTexture_GetMetalTexture(device, texture, &made) == mrhi_success &&
                       made != nullptr;
        MTLTextureUsage usage = created ? ((id<MTLTexture>)made).usage : 0;
        CHECK(created && (usage & cases[i].needed) == cases[i].needed, cases[i].what);
        if (created)
        {
            CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "the texture ended");
        }
    }
}

// The device's newLibraryWithSource:options:error: while the suite swaps
// it, and how many libraries it made with the options the driver must
// pass and with others.
typedef id (*NewLibraryFn)(id, SEL, NSString*, MTLCompileOptions*, NSError**);
static NewLibraryFn s_newLibrary;
static int s_preciseLibraries;
static int s_freeLibraries;
static int s_otherLibraries;

// Whether options keep the float math and its functions as the source
// writes them: the safe math mode and the precise functions where Metal
// has them, no fast math before.
static bool KeepsMath(MTLCompileOptions* options)
{
    if (!options.preserveInvariance)
    {
        return false;
    }
    if (@available(macOS 15.0, iOS 18.0, *))
    {
        return options.mathMode == MTLMathModeSafe &&
               options.mathFloatingPointFunctions == MTLMathFloatingPointFunctionsPrecise;
    }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return !options.fastMathEnabled;
#pragma clang diagnostic pop
}

// Whether options free the float math: the relaxed math mode, which keeps NaN
// and infinity, with the fast functions, and positions marked invariant kept.
static bool FreesMath(MTLCompileOptions* options)
{
    if (@available(macOS 15.0, iOS 18.0, *))
    {
        return options.mathMode == MTLMathModeRelaxed &&
               options.mathFloatingPointFunctions == MTLMathFloatingPointFunctionsFast &&
               options.preserveInvariance;
    }
    return false;
}

// Whether Metal is to refuse the source.
static bool s_refuses;

static id CountLibrary(id self, SEL selector, NSString* source, MTLCompileOptions* options,
                       NSError** error)
{
    // Pipelines on two threads may compile at once, and should not.
    @synchronized([MTLCompileOptions class])
    {
        ++*(KeepsMath(options)   ? &s_preciseLibraries
            : FreesMath(options) ? &s_freeLibraries
                                 : &s_otherLibraries);
    }
    // Long enough for another thread to come for the same entry.
    usleep(50000); // hygiene: stands for a long compile
    return s_refuses ? nil : s_newLibrary(self, selector, source, options, error);
}

static mrhiShaderId MslShader(mrhiDevice* device, const void* bytes, size_t size)
{
    mrhiShaderDef def = mrhiDefaultShaderDef();
    def.bytes = bytes;
    def.byteCount = size;
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "the MSL shader");
    return shader;
}

static mrhiResult MakeNoop(mrhiDevice* device, mrhiShaderId shader, mrhiPipelineBuild build,
                           mrhiComputePipelineId* pipelineOut)
{
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    def.build = build;
    mrhiRequestId request = {0};
    return mrhiCreateComputePipeline(device, &def, pipelineOut, &request);
}

// A thread that builds a pipeline.
typedef struct Building
{
    mrhiDevice* device;
    mrhiComputePipelineId pipeline;
    mrhiResult status;
    TestWork work;
    TestThread thread;
} Building;

static void Build(void* given)
{
    Building* building = given;
    building->status = mrhiComputePipeline_Build(building->device, building->pipeline);
}

// Builds two pipelines of one entry on two threads at once: how many are
// answered with the outcome.
static uint32_t BuildTwo(mrhiDevice* device, mrhiShaderId shader, mrhiResult outcome)
{
    Building two[2];
    for (int i = 0; i < 2; ++i)
    {
        two[i] = (Building){.device = device};
        CHECK(MakeNoop(device, shader, mrhi_buildByProgram, &two[i].pipeline) == mrhi_success,
              "a pipeline to build");
        two[i].work = (TestWork){.run = Build, .given = &two[i]};
    }
    for (int i = 0; i < 2; ++i)
    {
        (void)TestThreadStart(&two[i].thread, &two[i].work);
    }
    for (int i = 0; i < 2; ++i)
    {
        TestThreadJoin(two[i].thread);
        CHECK(two[i].status == mrhi_success, "built");
    }
    uint32_t answered = 0;
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        answered += record.kind == mrhi_devicePipelineReady && record.outcome == outcome ? 1 : 0;
    }
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiDestroyComputePipeline(device, two[i].pipeline) == mrhi_success, "destroyed");
    }
    return answered;
}

// A copy of an exact container that says its float math is free: version 5, one
// record more in its table, and that section at its end.
static uint8_t* FreeCopy(const uint8_t* bytes, size_t size, size_t* sizeOut)
{
    uint32_t count = 0;
    memcpy(&count, bytes + 48, sizeof(count));
    const size_t tableEnd = 64 + (size_t)count * 24;
    const uint64_t whole = size + 32;
    uint8_t* copy = calloc(1, whole);
    if (copy == nullptr)
    {
        abort();
    }
    memcpy(copy, bytes, tableEnd);
    memcpy(copy + tableEnd + 24, bytes + tableEnd, size - tableEnd);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint64_t offset = 0;
        memcpy(&offset, copy + 64 + (size_t)i * 24 + 8, sizeof(offset));
        offset += 24;
        memcpy(copy + 64 + (size_t)i * 24 + 8, &offset, sizeof(offset));
    }
    const uint32_t version = 5;
    const uint32_t type = 16;
    const uint32_t one = 1;
    const uint64_t place[2] = {size + 24, 8};
    ++count;
    memcpy(copy + 4, &version, sizeof(version));
    memcpy(copy + 8, &whole, sizeof(whole));
    memcpy(copy + 48, &count, sizeof(count));
    memcpy(copy + tableEnd, &type, sizeof(type));
    memcpy(copy + tableEnd + 8, place, sizeof(place));
    memcpy(copy + size + 24, &one, sizeof(one));
    CC_SHA256(copy + 48, (CC_LONG)(whole - 48), copy + 16);
    *sizeOut = whole;
    return copy;
}

// The same MSL in an exact container and in a free one, on one device: each
// is compiled for itself, with the options of its own math. Metal before the
// relaxed mode, and a GPU that is not Apple's, compile both as exact.
static void CheckBothMaths(mrhiDevice* device, id<MTLDevice> native)
{
    s_preciseLibraries = 0;
    s_freeLibraries = 0;
    s_otherLibraries = 0;
    size_t size = 0;
    uint8_t* free_ = FreeCopy(s_noopContainer, sizeof(s_noopContainer), &size);
    const mrhiShaderId shaders[2] = {MslShader(device, s_noopContainer, sizeof(s_noopContainer)),
                                     MslShader(device, free_, size)};
    for (int i = 0; i < 2; ++i)
    {
        mrhiComputePipelineId pipeline = {0};
        mrhiDeviceNotification record = {0};
        CHECK(MakeNoop(device, shaders[i], mrhi_buildAtCreation, &pipeline) == mrhi_success &&
                  mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
                  record.outcome == mrhi_success &&
                  mrhiDestroyComputePipeline(device, pipeline) == mrhi_success,
              "a pipeline of either math");
    }
    bool relaxed = false;
    if (@available(macOS 15.0, iOS 18.0, *))
    {
        relaxed = [native supportsFamily:MTLGPUFamilyApple4];
    }
    CHECK(s_preciseLibraries == (relaxed ? 1 : 2) && s_freeLibraries == (relaxed ? 1 : 0) &&
              s_otherLibraries == 0,
          "each compiled with its own options");
    CHECK(mrhiDestroyShader(device, shaders[0]) == mrhi_success &&
              mrhiDestroyShader(device, shaders[1]) == mrhi_success,
          "both ended");
    free(free_);
    s_preciseLibraries = 1;
    s_freeLibraries = 0;
}

// A shader from a container of MSL alone compiles nothing itself. The first
// pipeline of an entry has it compiled, once however many need it, on two
// threads at once too, with the options that keep its math: Metal's precise
// sqrt, not the fast one, which is a unit in the last place off on many
// normal inputs. Source that Metal refuses is told by every pipeline of the
// entry, and compiled no second time.
static void CheckCompiles(mrhiDevice* device, id<MTLDevice> native)
{
    Method method = class_getInstanceMethod(object_getClass(native),
                                            @selector(newLibraryWithSource:options:error:));
    if (method == nullptr)
    {
        CHECK(false, "the device's library method");
        return;
    }
    s_newLibrary = (NewLibraryFn)method_setImplementation(method, (IMP)CountLibrary);
    mrhiShaderId shader = MslShader(device, s_noopContainer, sizeof(s_noopContainer));
    CHECK(s_preciseLibraries + s_otherLibraries == 0, "the shader compiles nothing");
    CHECK(BuildTwo(device, shader, mrhi_success) == 2, "both pipelines ready");
    mrhiComputePipelineId pipeline = {0};
    mrhiDeviceNotification record = {0};
    CHECK(MakeNoop(device, shader, mrhi_buildAtCreation, &pipeline) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a third");
    CHECK(s_preciseLibraries == 1 && s_otherLibraries == 0,
          "one compile, in the safe math mode with the precise functions");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "ended");
    CheckBothMaths(device, native);
    s_refuses = true;
    shader = MslShader(device, s_noopContainer, sizeof(s_noopContainer));
    CHECK(BuildTwo(device, shader, mrhi_errorPlatform) == 2, "both pipelines tell the refusal");
    CHECK(MakeNoop(device, shader, mrhi_buildAtCreation, &pipeline) == mrhi_errorPlatform &&
              pipeline.index1 == 0,
          "and so does a creation");
    CHECK(s_preciseLibraries == 2, "after one compile");
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "the shader ended");
    shader = MslShader(device, s_conformanceContainer, sizeof(s_conformanceContainer));
    mrhiGraphicsPipelineDef drawn = mrhiDefaultGraphicsPipelineDef();
    drawn.shader = shader;
    drawn.vertexEntry = "vs";
    drawn.vertexEntryLength = 2;
    drawn.fragmentEntry = "fs";
    drawn.fragmentEntryLength = 2;
    drawn.colorTargetCount = 1;
    drawn.colorTargets[0].format = mrhi_formatRgba8Unorm;
    mrhiGraphicsPipelineId drawing = {0};
    mrhiRequestId request = {0};
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiCreateGraphicsPipeline(device, &drawn, &drawing, &request) == mrhi_errorPlatform,
              "a graphics pipeline tells it too");
    }
    CHECK(s_preciseLibraries == 4, "after one compile of each entry it has");
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "and its shader ended");
    method_setImplementation(method, (IMP)s_newLibrary);
}

// The bytes the library holds of the program's allocator.
static size_t s_held;

static void* Allocate(size_t size, size_t alignment, void* context)
{
    (void)context;
    void* memory = nullptr;
    size_t least = alignment < sizeof(void*) ? sizeof(void*) : alignment;
    if (posix_memalign(&memory, least, size) != 0)
    {
        return nullptr;
    }
    s_held += size;
    return memory;
}

static void Release(void* memory, size_t size, size_t alignment, void* context)
{
    (void)alignment;
    (void)context;
    s_held -= size;
    free(memory);
}

// A container's section by its type, as shader-container-format.md lays its
// table out: where it starts, with its size.
static size_t SectionOf(const uint8_t* bytes, uint32_t type, size_t* sizeOut)
{
    uint32_t count = 0;
    memcpy(&count, bytes + 48, sizeof(count));
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint8_t* record = bytes + 64 + (size_t)i * 24;
        uint32_t found = 0;
        uint64_t range[2];
        memcpy(&found, record, sizeof(found));
        memcpy(range, record + 8, sizeof(range));
        if (found == type)
        {
            *sizeOut = (size_t)range[1];
            return (size_t)range[0];
        }
    }
    *sizeOut = 0;
    return 0;
}

// A container whose entries all name one range of its MSL, as a hostile one
// may by the thousand. The shader holds the MSL once, of the program's
// allocator. The entry the range is of makes its pipeline, and another finds
// no function of its name there.
static void CheckSharedRange(mrhiDevice* device)
{
    alignas(8) static uint8_t bytes[sizeof(s_conformanceContainer)];
    memcpy(bytes, s_conformanceContainer, sizeof(bytes));
    size_t entryBytes = 0;
    size_t mapBytes = 0;
    size_t mslBytes = 0;
    (void)SectionOf(bytes, 3, &entryBytes);
    uint8_t* map = bytes + SectionOf(bytes, 11, &mapBytes);
    const uint8_t* msl = bytes + SectionOf(bytes, 12, &mslBytes);
    CHECK(entryBytes > 0 && mapBytes > 0 && mslBytes > 0, "entries, a Metal map and MSL");
    static const char wanted[] = "kernel void ca(";
    const uint32_t entries = (uint32_t)(entryBytes / 48);
    uint32_t range[2] = {0};
    for (uint32_t i = 0; i < entries; ++i)
    {
        uint32_t one[2];
        memcpy(one, map + 8 + (size_t)i * 16, sizeof(one));
        if (memmem(msl + one[0], one[1], wanted, sizeof(wanted) - 1) != nullptr)
        {
            memcpy(range, one, sizeof(range));
        }
    }
    CHECK(range[1] != 0, "the adding entry's source");
    for (uint32_t i = 0; i < entries; ++i)
    {
        memcpy(map + 8 + (size_t)i * 16, range, sizeof(range));
    }
    CC_SHA256(bytes + 48, (CC_LONG)(sizeof(bytes) - 48), bytes + 16);
    size_t before = s_held;
    mrhiShaderId shader = MslShader(device, bytes, sizeof(bytes));
    size_t taken = s_held - before;
    CHECK(taken >= mslBytes && taken < 2 * mslBytes, "the MSL held once");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "ca";
    def.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    mrhiDeviceNotification record = {0};
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiDestroyComputePipeline(device, pipeline) == mrhi_success,
          "the range's own entry");
    const mrhiConstantValue scale = {.id = 0, .value = 3.0};
    def.entry = "cs";
    def.constants = &scale;
    def.constantCount = 1;
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_errorPlatform,
          "another entry on it");
    size_t held = s_held;
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success && held - s_held >= mslBytes,
          "given back with the shader");
}

#if TARGET_OS_OSX
// Opens an exported description with its memory port swapped for a new
// surface of the given pixel format, rows and planes: the status.
static mrhiResult OpenSurface(mrhiDevice* device, const mrhiSharedTexture* exported, uint32_t pixel,
                              size_t row, bool planar)
{
    NSMutableDictionary* properties = [NSMutableDictionary dictionaryWithDictionary:@{
        (id)kIOSurfaceWidth : @(SIZE),
        (id)kIOSurfaceHeight : @(SIZE),
        (id)kIOSurfaceBytesPerElement : @(4),
        (id)kIOSurfaceBytesPerRow : @(row),
        (id)kIOSurfacePixelFormat : @(pixel),
    }];
    if (planar)
    {
        NSMutableArray* planes = [NSMutableArray array];
        for (size_t i = 0; i < 2; ++i)
        {
            [planes addObject:@{
                (id)kIOSurfacePlaneWidth : @(SIZE),
                (id)kIOSurfacePlaneHeight : @(SIZE),
                (id)kIOSurfacePlaneBytesPerElement : @(4),
                (id)kIOSurfacePlaneBytesPerRow : @(row),
                (id)kIOSurfacePlaneOffset : @(i * row * SIZE),
                (id)kIOSurfacePlaneSize : @(row * SIZE),
            }];
        }
        properties[(id)kIOSurfacePlaneInfo] = planes;
        properties[(id)kIOSurfaceAllocSize] = @(2 * row * SIZE);
    }
    IOSurfaceRef surface = IOSurfaceCreate((CFDictionaryRef)properties);
    CHECK(surface != nullptr, "a surface made by hand");
    if (surface == nullptr)
    {
        return mrhi_errorPlatform;
    }
    mach_port_t port = IOSurfaceCreateMachPort(surface);
    mrhiSharedTextureDef def = mrhiDefaultSharedTextureDef();
    def.shared = *exported;
    def.shared.memory = port;
    def.shared.bytes = IOSurfaceGetAllocSize(surface);
    def.shared.id = exported->id + 1;
    mrhiTextureId opened = {0};
    mrhiResult status = mrhiImportSharedTexture(device, &def, &opened);
    if (status == mrhi_success)
    {
        CHECK(mrhiDestroyTexture(device, opened) == mrhi_success, "the opened texture ended");
    }
    (void)mach_port_deallocate(mach_task_self(), port);
    CFRelease(surface);
    return status;
}

// Surfaces no Metal maker shares, behind a description that is right in
// every other field: rows not aligned as Metal needs, on which Metal
// aborts the process, two planes, and another pixel format, are memory
// other than described. A surface of the maker's own properties opens.
static void CheckSharedSurfaces(mrhiDevice* device)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = SIZE;
    def.height = SIZE;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination | mrhi_textureShared;
    mrhiTextureId texture = {0};
    mrhiSharedTexture exported = {0};
    bool ready = false;
    CHECK(mrhiCreateTexture(device, &def, &texture) == mrhi_success &&
              mrhiTexture_IsSharedReady(device, texture, &ready) == mrhi_success && ready &&
              mrhiTexture_ExportShared(device, texture, &exported) == mrhi_success,
          "a shared texture exported");
    const uint32_t rgba = 0x52474241u;
    const uint32_t bgra = 0x42475241u;
    const size_t row = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, SIZE * 4);
    @autoreleasepool
    {
        CHECK(OpenSurface(device, &exported, rgba, SIZE * 4 + 4, false) == mrhi_errorPlatform,
              "rows Metal cannot use refused");
        CHECK(OpenSurface(device, &exported, rgba, row, true) == mrhi_errorPlatform,
              "two planes refused");
        CHECK(OpenSurface(device, &exported, bgra, row, false) == mrhi_errorPlatform,
              "another pixel format refused");
        CHECK(OpenSurface(device, &exported, rgba, row, false) == mrhi_success,
              "the maker's own properties opened");
    }
    (void)mach_port_deallocate(mach_task_self(), (mach_port_t)exported.memory);
    (void)mach_port_deallocate(mach_task_self(), (mach_port_t)exported.timeline);
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "the exported texture ended");
}
#endif

// What the command buffers of two frames are made to look like: those of the
// first, noted as they are committed, fail with one error and the others
// with another, or none for one that completes; first each looks to run for
// some more questions, for good with FOREVER.
#define FOREVER UINT32_MAX
static struct
{
    bool noting;
    bool running;
    id first[8];
    uint32_t firstCount;
    NSError* errors[2];
    uint32_t questions;
    void (*commit)(id, SEL);
} s_loss;

static uint32_t FrameOf(id commands)
{
    for (uint32_t i = 0; i < s_loss.firstCount; ++i)
    {
        if (s_loss.first[i] == commands)
        {
            return 0;
        }
    }
    return 1;
}

static void NotedCommit(id self, SEL command)
{
    if (s_loss.noting && s_loss.firstCount < sizeof(s_loss.first) / sizeof(s_loss.first[0]))
    {
        s_loss.first[s_loss.firstCount++] = self;
    }
    s_loss.commit(self, command);
}

static MTLCommandBufferStatus MadeStatus(id self, SEL command)
{
    (void)command;
    uint32_t frame = FrameOf(self);
    if (s_loss.running || (frame == 1 && s_loss.questions > 0))
    {
        s_loss.questions -= s_loss.running || s_loss.questions == FOREVER ? 0 : 1;
        return MTLCommandBufferStatusScheduled;
    }
    return s_loss.errors[frame] != nil ? MTLCommandBufferStatusError
                                       : MTLCommandBufferStatusCompleted;
}

static NSError* MadeError(id self, SEL command)
{
    (void)command;
    return s_loss.errors[FrameOf(self)];
}

// Submits a frame that clears a buffer.
static void SubmitClear(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &bufferDef, &buffer) == mrhi_success,
          "a frame");
    const mrhiAccess access = {.resource = buffer, .kind = mrhi_accessCopyDestination};
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.neverCull = true;
    passDef.accesses = &access;
    passDef.accessCount = 1;
    mrhiPassId pass = {0};
    mrhiRequestId token = {0};
    CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_ClearBuffer(device, pass, buffer, 0, MRHI_WHOLE_SIZE) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "submitted");
}

// A way to lose a device with two frames running: how each frame's command
// buffers end, the questions the second's take to, and what the report says,
// whose message is the text of one of the two errors.
typedef struct Loss
{
    NSInteger codes[2];
    uint32_t questions;
    mrhiDeviceLossReason reason;
    uint32_t telling;
} Loss;

static void CheckLoss(mrhiInstance* instance, mrhiAdapterId adapter, NSErrorDomain domain,
                      const Loss* loss)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request = {0};
    mrhiInstanceNotification opened;
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &request) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &opened) == mrhi_success &&
              opened.outcome == mrhi_success &&
              mrhiDevice_GetMetalDevice(device, &native, &queue) == mrhi_success,
          "a device to lose");
    if (queue == nullptr)
    {
        return;
    }
    Class class_ = [[(id<MTLCommandQueue>)queue commandBuffer] class];
    Method commit = class_getInstanceMethod(class_, @selector(commit));
    Method status = class_getInstanceMethod(class_, @selector(status));
    Method failure = class_getInstanceMethod(class_, @selector(error));
    memset(&s_loss, 0, sizeof(s_loss));
    s_loss.running = true;
    s_loss.noting = true;
    s_loss.commit = (void (*)(id, SEL))method_setImplementation(commit, (IMP)NotedCommit);
    IMP statusWas = method_setImplementation(status, (IMP)MadeStatus);
    IMP failureWas = method_setImplementation(failure, (IMP)MadeError);
    SubmitClear(device);
    s_loss.noting = false;
    SubmitClear(device);
    CHECK(s_loss.firstCount > 0, "the first frame's command buffers");
    for (uint32_t i = 0; i < 2; ++i)
    {
        NSString* text = [NSString stringWithFormat:@"made to fail, frame %u", i];
        s_loss.errors[i] = loss->codes[i] == MTLCommandBufferErrorNone
                               ? nil
                               : [NSError errorWithDomain:domain
                                                     code:loss->codes[i]
                                                 userInfo:@{NSLocalizedDescriptionKey : text}];
    }
    s_loss.questions = loss->questions;
    s_loss.running = false;
    mrhiDeviceNotification notice = {0};
    CHECK(mrhiDevice_TakeNotification(device, &notice) == mrhi_success &&
              notice.kind == mrhi_deviceLostNotice,
          "the loss told by one poll");
    mrhiDeviceLossReport report = {0};
    const char* text = s_loss.errors[loss->telling].localizedDescription.UTF8String;
    bool reported = mrhiDevice_GetLossReport(device, &report) == mrhi_success;
    if (!reported || report.reason != loss->reason || report.messageLength != strlen(text) ||
        memcmp(report.message, text, report.messageLength) != 0)
    {
        printf("codes %ld and %ld: reason %d, \"%.*s\"\n", (long)loss->codes[0],
               (long)loss->codes[1], (int)report.reason, (int)report.messageLength, report.message);
        CHECK(false, "the reason and the message of the one that tells most");
    }
    method_setImplementation(commit, (IMP)s_loss.commit);
    method_setImplementation(status, statusWas);
    method_setImplementation(failure, failureWas);
    mrhiDestroyDevice(device);
}

static void CheckLosses(mrhiInstance* instance, mrhiAdapterId adapter)
{
    enum
    {
        NONE = MTLCommandBufferErrorNone,
        INTERNAL = MTLCommandBufferErrorInternal,
        TIMEOUT = MTLCommandBufferErrorTimeout,
        PAGE_FAULT = MTLCommandBufferErrorPageFault,
        REVOKED = MTLCommandBufferErrorAccessRevoked,
    };
    static const Loss kLosses[] = {
        // One that fails alone.
        {{TIMEOUT, NONE}, 0, mrhi_lossHung, 0},
        {{REVOKED, NONE}, 0, mrhi_lossHung, 0},
        {{INTERNAL, NONE}, 0, mrhi_lossUnknown, 0},
        {{PAGE_FAULT, NONE}, 0, mrhi_lossUnknown, 0},
        // Two, the one at fault later, ended at once or after a while.
        {{INTERNAL, TIMEOUT}, 0, mrhi_lossHung, 1},
        {{INTERNAL, TIMEOUT}, 20, mrhi_lossHung, 1},
        {{REVOKED, TIMEOUT}, 0, mrhi_lossHung, 1},
        {{PAGE_FAULT, TIMEOUT}, 0, mrhi_lossHung, 1},
        {{INTERNAL, PAGE_FAULT}, 0, mrhi_lossUnknown, 1},
        // Access taken away because of the page fault, not of a hang.
        {{REVOKED, PAGE_FAULT}, 0, mrhi_lossUnknown, 1},
        // The one at fault first.
        {{TIMEOUT, INTERNAL}, 0, mrhi_lossHung, 0},
        {{PAGE_FAULT, INTERNAL}, 0, mrhi_lossUnknown, 0},
        // One that never ends does not hold the loss up for good.
        {{INTERNAL, TIMEOUT}, FOREVER, mrhi_lossUnknown, 0},
    };
    for (size_t i = 0; i < sizeof(kLosses) / sizeof(kLosses[0]); ++i)
    {
        @autoreleasepool
        {
            CheckLoss(instance, adapter, MTLCommandBufferErrorDomain, &kLosses[i]);
        }
    }
    // Another domain's code that is the timeout's number.
    static const Loss kForeign = {{TIMEOUT, NONE}, 0, mrhi_lossUnknown, 0};
    @autoreleasepool
    {
        CheckLoss(instance, adapter, NSCocoaErrorDomain, &kForeign);
    }
}

static void CheckDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    // The compressed formats the adapter has, for the zeroing checks.
    mrhiFeatures granted = {0};
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &granted) == mrhi_success, "its features");
    deviceDef.features.textureCompressionBc = granted.textureCompressionBc;
    deviceDef.features.textureCompressionEtc2 = granted.textureCompressionEtc2;
    deviceDef.features.textureCompressionAstc = granted.textureCompressionAstc;
    deviceDef.features.sharedTextures = granted.sharedTextures;
    deviceDef.allocator = (mrhiAllocator){.alloc = Allocate, .free = Release};
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    if (device == nullptr)
    {
        return;
    }
    CheckUsages(device);
    void* native = nullptr;
    void* queue = nullptr;
    void* unused[5] = {0};
    CHECK(mrhiDevice_GetMetalDevice(device, &native, &queue) == mrhi_success && native != nullptr &&
              queue != nullptr,
          "the device's native objects");
    CHECK(mrhiDevice_GetVulkanDevice(device, &unused[0], &unused[1], &unused[2], &unused[3],
                                     &unused[4]) == mrhi_errorUnsupported,
          "no Vulkan objects");
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = SIZE;
    textureDef.height = SIZE;
    textureDef.usage = mrhi_textureCopySource | mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    void* made = nullptr;
    CHECK(mrhiCreateTexture(device, &textureDef, &texture) == mrhi_success &&
              mrhiTexture_GetMetalTexture(device, texture, &made) == mrhi_success &&
              made != nullptr,
          "the texture's MTLTexture");
    if (native != nullptr && queue != nullptr && made != nullptr)
    {
        @autoreleasepool
        {
            id<MTLBuffer> buffer = nil;
            id<MTLCommandBuffer> commands = Record(
                (id<MTLDevice>)native, (id<MTLCommandQueue>)queue, (id<MTLTexture>)made, &buffer);
            CheckFrame(device, texture, commands);
            [commands release];
            [buffer release];
        }
        CheckDirtyTextures(device, (id<MTLDevice>)native, (id<MTLCommandQueue>)queue,
                           &deviceDef.features);
        CheckCompiles(device, (id<MTLDevice>)native);
        CheckSharedRange(device);
    }
#if TARGET_OS_OSX
    if (granted.sharedTextures)
    {
        CheckSharedSurfaces(device);
    }
#endif
    CheckGuardedDispatch(device);
    CheckGuardedTables(device);
    CheckGuardedIndices(device);
    CHECK(mrhiDestroyTexture(device, texture) == mrhi_success, "the texture ended");
    mrhiDestroyDevice(device);
}

// A device allowed one object of each kind, on which a program makes and
// destroys a buffer again and again with no frame between, more times
// than the device's budgets together: the destroyed buffer waits for the
// next frame, and holds the budget till then, so every making after the
// first is refused for capacity, as on the drivers whose handles are
// slots, until a frame has finished.
static void CheckRetirees(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    deviceDef.budgets.buffers = 1;
    deviceDef.budgets.textures = 1;
    deviceDef.budgets.views = 1;
    deviceDef.budgets.samplers = 1;
    deviceDef.budgets.querySets = 1;
    deviceDef.budgets.pipelines = 1;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device allowed one object of each kind");
    if (device == nullptr)
    {
        return;
    }
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 256;
    bufferDef.usage = mrhi_bufferStorage;
    int made = 0;
    int refused = 0;
    // More than the device's budgets together.
    for (int i = 0; i < 64; ++i)
    {
        mrhiBufferId buffer = {0};
        mrhiResult status = mrhiCreateBuffer(device, &bufferDef, &buffer);
        made += status == mrhi_success ? 1 : 0;
        refused += status == mrhi_errorCapacity ? 1 : 0;
        CHECK(status != mrhi_success || mrhiDestroyBuffer(device, buffer) == mrhi_success,
              "destroyed");
    }
    CHECK(made == 1 && refused == 63, "one buffer made, the rest refused until a frame");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "an empty frame finished");
    mrhiDeviceNotification taken;
    while (mrhiDevice_TakeNotification(device, &taken) == mrhi_success)
    {
    }
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, &bufferDef, &buffer) == mrhi_success &&
              mrhiDestroyBuffer(device, buffer) == mrhi_success,
          "a buffer made after the frame");
    mrhiDestroyDevice(device);
}

int main(void)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    bool found = instance != nullptr &&
                 mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
                 mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                 mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success &&
                 count >= 1;
    if (found)
    {
        CheckDevice(instance, adapter);
        CheckRetirees(instance, adapter);
        CheckLosses(instance, adapter);
    }
    else
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_METAL");
        CHECK(required == nullptr || required[0] == '\0', "Metal where required");
        printf("skip: no Metal adapter\n");
    }
    mrhiDestroyInstance(instance);
    return s_failures == 0 ? 0 : 1;
}
