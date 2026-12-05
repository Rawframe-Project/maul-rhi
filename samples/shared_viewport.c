// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A viewport another process renders: the producer, this program, makes
// a ring of shared textures, starts itself again as the consumer and
// moves the textures' handles to it (share.h). Each of the producer's
// frames renders into a texture of the ring that is its own, clearing
// it to the frame's color, and hands it over. The consumer never waits
// for the producer: it takes every texture that has become its own,
// reads which frame each holds, draws the newest into its viewport,
// reads the viewport back and hands the others back, as a viewport
// shows the newest picture a renderer has finished. A frame's color
// names its number, so the consumer checks that each picture is whole,
// that the frames it shows only move forward, and that it shows the
// last one. Neither side ever waits on the GPU for the other.
//
// An adapter without the sharedTextures feature shares nothing, which
// passes unless MAUL_RHI_REQUIRE_SHARING asks for sharing.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "harness.h"
#include "share.h"

#include "maul-rhi/capabilities.h"
#include "shaders/textured_container.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The textures' and the viewport's width and height.
#define SIZE 64
// The textures in the ring.
#define RING 3
// The frames the producer renders.
#define FRAMES 120
// How long either side waits for a texture to become its own, which
// covers the consumer's start, and the producer for the consumer to
// exit.
#define TURN_MS    30000
#define CONSUMER_S 90
// What OpenSharing returns for an adapter that shares no textures.
#define NOT_SHARING 2

// The quad over the whole viewport: each vertex's position and texture
// coordinates, and the transform that keeps it whole.
static const float kVertices[4][4] = {
    {-1.0f, 1.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {-1.0f, -1.0f, 0.0f, 1.0f},
    {1.0f, -1.0f, 1.0f, 1.0f},
};
static const uint16_t kIndices[6] = {0, 1, 2, 2, 1, 3};
static const float kTransform[4] = {1.0f, 1.0f, 0.0f, 0.0f};

// A frame's color: red is its number, green and blue follow from it.
static void ColorOf(int frame, uint8_t color[4])
{
    color[0] = (uint8_t)frame;
    color[1] = (uint8_t)(frame * 37 + 11);
    color[2] = (uint8_t)(255 - frame);
    color[3] = 255;
}

// The frame a picture holds: the number its first pixel's color names,
// when every pixel has that color; -1 otherwise.
static int FrameOf(const uint8_t* image)
{
    int frame = image[0];
    uint8_t color[4];
    ColorOf(frame, color);
    for (size_t i = 0; i < (size_t)SIZE * SIZE; ++i)
    {
        if (!SampleNear(&image[i * 4], color, 1))
        {
            return -1;
        }
    }
    return frame;
}

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = 1, .layerCount = 1},
    };
}

// Opens the sample with the sharedTextures feature: 0, SAMPLE_SKIPPED,
// NOT_SHARING when the adapter shares no textures, or 1.
static int OpenSharing(Sample* sample)
{
    int opened = SampleOpen(sample, nullptr);
    if (opened != 0)
    {
        return opened;
    }
    mrhiFeatures offered = {0};
    bool shares =
        mrhiAdapter_GetFeatures(sample->instance, sample->adapter, &offered) == mrhi_success &&
        offered.sharedTextures;
    if (SampleClose(sample) != 0)
    {
        return 1;
    }
    if (!shares)
    {
        return NOT_SHARING;
    }
    const mrhiFeatures asked = {.sharedTextures = true};
    return SampleOpen(sample, &asked);
}

// Whether a shared texture is this side's to use.
static bool IsOwn(Sample* sample, mrhiTextureId texture)
{
    bool ready = false;
    SampleCheck(sample, mrhiTexture_IsSharedReady(sample->device, texture, &ready) == mrhi_success,
                "a shared texture's turn read");
    return ready;
}

// The producer's frame: one texture of the ring cleared to the frame's
// color, and handed over.
static void Render(Sample* sample, mrhiTextureId texture, int frame)
{
    mrhiDevice* device = sample->device;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    SampleCheck(sample,
                mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                    mrhiImportTexture(device, texture, &t) == mrhi_success,
                "the producer's frame, in its turn");
    uint8_t color[4];
    ColorOf(frame, color);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = t,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f},
    };
    def.colorTargetCount = 1;
    def.neverCull = true;
    mrhiPassId pass = {0};
    SampleCheck(sample,
                mrhiAddPass(device, &def, &pass) == mrhi_success &&
                    mrhiResource_HandOver(device, t) == mrhi_success &&
                    mrhiDevice_CompileFrame(device) == mrhi_success &&
                    mrhiPass_Begin(device, pass) == mrhi_success &&
                    mrhiPass_End(device, pass) == mrhi_success,
                "the texture rendered and handed over");
    SampleFinish(sample);
}

// A texture of the ring that is the producer's, waiting for one: its
// index, or -1.
static int OwnTexture(Sample* sample, const mrhiTextureId* ring)
{
    uint64_t deadline = ShareNow() + TURN_MS;
    do
    {
        for (int i = 0; i < RING; ++i)
        {
            if (IsOwn(sample, ring[i]))
            {
                return i;
            }
        }
        ShareNap();
    } while (ShareNow() < deadline && sample->failures == 0);
    return -1;
}

static int Produce(void)
{
    Sample sample;
    int opened = OpenSharing(&sample);
    if (opened == NOT_SHARING)
    {
        bool required = getenv("MAUL_RHI_REQUIRE_SHARING") != nullptr &&
                        getenv("MAUL_RHI_REQUIRE_SHARING")[0] != '\0';
        printf("%s: the adapter shares no textures\n", required ? "FAIL" : "nothing shared");
        return required ? 1 : 0;
    }
    if (opened != 0)
    {
        return opened;
    }
    mrhiDevice* device = sample.device;
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = SIZE;
    def.height = SIZE;
    def.usage = mrhi_textureRenderTarget | mrhi_textureShared;
    mrhiTextureId ring[RING] = {0};
    mrhiSharedTexture shared[RING] = {0};
    for (int i = 0; i < RING; ++i)
    {
        SampleCheck(&sample,
                    mrhiCreateTexture(device, &def, &ring[i]) == mrhi_success &&
                        mrhiTexture_ExportShared(device, ring[i], &shared[i]) == mrhi_success,
                    "a texture made and exported");
    }
    ShareChild child;
    bool started =
        SampleCheck(&sample, ShareStart(&child), "the consumer started") &&
        SampleCheck(&sample, ShareSend(&child, shared, RING), "the textures moved to the consumer");
    for (int frame = 0; started && frame < FRAMES && sample.failures == 0; ++frame)
    {
        int own = OwnTexture(&sample, ring);
        if (SampleCheck(&sample, own >= 0, "a texture of the producer's in time"))
        {
            Render(&sample, ring[own], frame);
        }
    }
    int status = ShareWait(&child, sample.failures == 0 ? CONSUMER_S : 1);
    SampleCheck(&sample, !started || status == 0, "the consumer passed");
    for (int i = 0; i < RING; ++i)
    {
        SampleCheck(&sample, mrhiDestroyTexture(device, ring[i]) == mrhi_success,
                    "a texture destroyed");
    }
    return SampleClose(&sample);
}

// The consumer's viewport: the quad, its buffers, the pipeline drawing
// a texture onto it and a sampler.
typedef struct Viewport
{
    mrhiShaderId shader;
    mrhiGraphicsPipelineId pipeline;
    mrhiBufferId vertices;
    mrhiBufferId indices;
    mrhiBufferId transform;
    mrhiSamplerId sampler;
} Viewport;

static mrhiBufferId MakeBuffer(Sample* sample, uint64_t size, mrhiBufferUsage usage)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    def.usage = usage | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    SampleCheck(sample, mrhiCreateBuffer(sample->device, &def, &buffer) == mrhi_success,
                "a buffer");
    return buffer;
}

// Makes the viewport and uploads its buffers in a frame of their own.
static void MakeViewport(Sample* sample, Viewport* view)
{
    mrhiDevice* device = sample->device;
    view->shader = SampleShader(sample, s_texturedContainer, sizeof(s_texturedContainer));
    static const mrhiVertexBufferLayout buffer = {.stride = sizeof(kVertices[0])};
    static const mrhiVertexAttribute attributes[2] = {
        {.buffer = 0, .location = 0, .format = mrhi_vertexFloat32x2, .offset = 0},
        {.buffer = 0, .location = 1, .format = mrhi_vertexFloat32x2, .offset = 8},
    };
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = view->shader;
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.vertexBuffers = &buffer;
    def.vertexBufferCount = 1;
    def.vertexAttributes = attributes;
    def.vertexAttributeCount = 2;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    view->pipeline = SampleGraphics(sample, &def);
    view->vertices = MakeBuffer(sample, sizeof(kVertices), mrhi_bufferVertex);
    view->indices = MakeBuffer(sample, sizeof(kIndices), mrhi_bufferIndex);
    view->transform = MakeBuffer(sample, sizeof(kTransform), mrhi_bufferUniform);
    mrhiSamplerDef samplerDef = mrhiDefaultSamplerDef();
    samplerDef.magFilter = mrhi_filterNearest;
    samplerDef.minFilter = mrhi_filterNearest;
    SampleCheck(sample, mrhiCreateSampler(device, &samplerDef, &view->sampler) == mrhi_success,
                "a sampler");
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId v = {0};
    mrhiResourceId i = {0};
    mrhiResourceId u = {0};
    SampleCheck(sample,
                mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                    mrhiImportBuffer(device, view->vertices, &v) == mrhi_success &&
                    mrhiImportBuffer(device, view->indices, &i) == mrhi_success &&
                    mrhiImportBuffer(device, view->transform, &u) == mrhi_success,
                "an uploading frame");
    const mrhiAccess writes[3] = {Whole(v, mrhi_accessCopyDestination),
                                  Whole(i, mrhi_accessCopyDestination),
                                  Whole(u, mrhi_accessCopyDestination)};
    mrhiPassDef pass = mrhiDefaultPassDef();
    pass.passClass = mrhi_passTransfer;
    pass.accesses = writes;
    pass.accessCount = 3;
    pass.neverCull = true;
    mrhiPassId upload = {0};
    SampleCheck(sample,
                mrhiAddPass(device, &pass, &upload) == mrhi_success &&
                    mrhiDevice_CompileFrame(device) == mrhi_success &&
                    mrhiPass_Begin(device, upload) == mrhi_success &&
                    mrhiPass_WriteBuffer(device, upload, v, 0, kVertices, sizeof(kVertices)) ==
                        mrhi_success &&
                    mrhiPass_WriteBuffer(device, upload, i, 0, kIndices, sizeof(kIndices)) ==
                        mrhi_success &&
                    mrhiPass_WriteBuffer(device, upload, u, 0, kTransform, sizeof(kTransform)) ==
                        mrhi_success &&
                    mrhiPass_End(device, upload) == mrhi_success,
                "the viewport uploaded");
    SampleFinish(sample);
}

// The consumer's first frame of an update: the textures that have become
// its own, read back whole, keeping their turns. Each one's frame goes to
// frames, -1 for a picture that is not whole.
static void ReadPictures(Sample* sample, const mrhiTextureId* ring, const int* taken, int count,
                         int* frames)
{
    mrhiDevice* device = sample->device;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId t[RING] = {0};
    mrhiAccess reads[RING];
    bool ok = mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success;
    for (int i = 0; i < count; ++i)
    {
        ok = ok && mrhiImportTexture(device, ring[taken[i]], &t[i]) == mrhi_success;
        reads[i] = Whole(t[i], mrhi_accessCopySource);
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = mrhi_passTransfer;
    def.accesses = reads;
    def.accessCount = (uint32_t)count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    ok = ok && mrhiAddPass(device, &def, &pass) == mrhi_success &&
         mrhiDevice_CompileFrame(device) == mrhi_success &&
         mrhiPass_Begin(device, pass) == mrhi_success;
    const mrhiExtent3d extent = {SIZE, SIZE, 1};
    mrhiRequestId requests[RING] = {0};
    for (int i = 0; i < count; ++i)
    {
        const mrhiTextureCopy source = {.resource = t[i]};
        ok = ok &&
             mrhiPass_ReadTexture(device, pass, &source, &extent, &requests[i]) == mrhi_success;
    }
    ok = ok && mrhiPass_End(device, pass) == mrhi_success;
    SampleCheck(sample, ok, "the producer's pictures read");
    static uint8_t image[SIZE * SIZE * 4];
    bool finished = SampleFinish(sample);
    for (int i = 0; i < count; ++i)
    {
        frames[i] =
            finished && SampleTake(sample, requests[i], image, sizeof(image)) ? FrameOf(image) : -1;
    }
}

// The consumer's second frame of an update: the newest picture drawn
// into the viewport, which is read back, and the others handed back;
// whether the viewport shows the newest frame whole.
static bool Show(Sample* sample, const Viewport* view, mrhiTextureId newest, int frame,
                 const mrhiTextureId* back, int backCount)
{
    mrhiDevice* device = sample->device;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId v = {0};
    mrhiResourceId i = {0};
    mrhiResourceId u = {0};
    mrhiResourceId s = {0};
    mrhiResourceId target = {0};
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = SIZE;
    targetDef.height = SIZE;
    bool ok = mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportBuffer(device, view->vertices, &v) == mrhi_success &&
              mrhiImportBuffer(device, view->indices, &i) == mrhi_success &&
              mrhiImportBuffer(device, view->transform, &u) == mrhi_success &&
              mrhiImportTexture(device, newest, &s) == mrhi_success &&
              mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success;
    const mrhiAccess reads[4] = {Whole(v, mrhi_accessVertex), Whole(i, mrhi_accessIndex),
                                 Whole(u, mrhi_accessUniform), Whole(s, mrhi_accessSampled)};
    mrhiPassDef drawDef = mrhiDefaultPassDef();
    drawDef.colorTargets[0] = (mrhiColorTarget){
        .resource = target,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {0.0f, 0.0f, 0.0f, 1.0f},
    };
    drawDef.colorTargetCount = 1;
    drawDef.accesses = reads;
    drawDef.accessCount = 4;
    const mrhiAccess copy = Whole(target, mrhi_accessCopySource);
    mrhiPassDef readDef = mrhiDefaultPassDef();
    readDef.passClass = mrhi_passTransfer;
    readDef.accesses = &copy;
    readDef.accessCount = 1;
    readDef.neverCull = true;
    mrhiPassId draw = {0};
    mrhiPassId reading = {0};
    ok = ok && mrhiAddPass(device, &drawDef, &draw) == mrhi_success &&
         mrhiAddPass(device, &readDef, &reading) == mrhi_success;
    // The textures the viewport no longer needs go back unused.
    for (int b = 0; b < backCount; ++b)
    {
        mrhiResourceId old = {0};
        ok = ok && mrhiImportTexture(device, back[b], &old) == mrhi_success &&
             mrhiResource_HandOver(device, old) == mrhi_success;
    }
    ok = ok && mrhiDevice_CompileFrame(device) == mrhi_success;
    const mrhiBinding table0[1] = {{.slot = 0, .resource = u, .size = MRHI_WHOLE_SIZE}};
    const mrhiBinding table1[2] = {
        {.slot = 0, .resource = s, .range = {.mipCount = 1, .layerCount = 1}},
        {.slot = 1, .sampler = view->sampler},
    };
    ok = ok && mrhiPass_Begin(device, draw) == mrhi_success &&
         mrhiPass_SetGraphicsPipeline(device, draw, view->pipeline) == mrhi_success &&
         mrhiPass_SetBindings(device, draw, 0, table0, 1) == mrhi_success &&
         mrhiPass_SetBindings(device, draw, 1, table1, 2) == mrhi_success &&
         mrhiPass_SetVertexBuffer(device, draw, 0, v, 0, sizeof(kVertices)) == mrhi_success &&
         mrhiPass_SetIndexBuffer(device, draw, i, mrhi_indexUint16, 0, sizeof(kIndices)) ==
             mrhi_success &&
         mrhiPass_DrawIndexed(device, draw, 6, 1, 0, 0, 0) == mrhi_success &&
         mrhiPass_End(device, draw) == mrhi_success;
    const mrhiTextureCopy source = {.resource = target};
    const mrhiExtent3d extent = {SIZE, SIZE, 1};
    mrhiRequestId pixels = {0};
    ok = ok && mrhiPass_Begin(device, reading) == mrhi_success &&
         mrhiPass_ReadTexture(device, reading, &source, &extent, &pixels) == mrhi_success &&
         mrhiPass_End(device, reading) == mrhi_success;
    SampleCheck(sample, ok, "the newest picture drawn and the others handed back");
    static uint8_t image[SIZE * SIZE * 4];
    return SampleFinish(sample) && SampleTake(sample, pixels, image, sizeof(image)) &&
           SampleCheck(sample, FrameOf(image) == frame, "the viewport showing the newest frame");
}

// The consumer's last frame: the texture it shows handed back.
static void HandBack(Sample* sample, mrhiTextureId texture)
{
    mrhiDevice* device = sample->device;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId t = {0};
    SampleCheck(sample,
                mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                    mrhiImportTexture(device, texture, &t) == mrhi_success &&
                    mrhiResource_HandOver(device, t) == mrhi_success &&
                    mrhiDevice_CompileFrame(device) == mrhi_success,
                "the last texture handed back");
    SampleFinish(sample);
}

// Opens the textures the producer moved here, closing their handles.
static void OpenRing(Sample* sample, mrhiSharedTexture* shared, mrhiTextureId* ring)
{
    for (int i = 0; i < RING; ++i)
    {
        mrhiSharedTextureDef def = mrhiDefaultSharedTextureDef();
        def.shared = shared[i];
        SampleCheck(sample, mrhiImportSharedTexture(sample->device, &def, &ring[i]) == mrhi_success,
                    "a shared texture opened");
        ShareClose(&shared[i]);
    }
}

static int Consume(int argc, char** argv)
{
    mrhiSharedTexture shared[RING] = {0};
    if (!ShareReceive(argc, argv, shared, RING))
    {
        printf("FAIL: the consumer received no textures\n");
        return 1;
    }
    Sample sample;
    int opened = OpenSharing(&sample);
    if (opened != 0)
    {
        printf("FAIL: the consumer opened no device sharing textures\n");
        return 1;
    }
    mrhiTextureId ring[RING] = {0};
    OpenRing(&sample, shared, ring);
    Viewport view = {0};
    MakeViewport(&sample, &view);
    int shown = -1;
    int last = -1;
    int updates = 0;
    uint64_t deadline = ShareNow() + TURN_MS;
    while (last < FRAMES - 1 && sample.failures == 0)
    {
        int taken[RING];
        int count = 0;
        for (int i = 0; i < RING; ++i)
        {
            if (i != shown && IsOwn(&sample, ring[i]))
            {
                taken[count++] = i;
            }
        }
        if (count == 0)
        {
            if (!SampleCheck(&sample, ShareNow() < deadline, "a picture of the producer's in time"))
            {
                break;
            }
            ShareNap();
            continue;
        }
        int frames[RING];
        ReadPictures(&sample, ring, taken, count, frames);
        int newest = 0;
        for (int i = 0; i < count; ++i)
        {
            SampleCheck(&sample, frames[i] > last, "a whole picture of a later frame");
            newest = frames[i] > frames[newest] ? i : newest;
        }
        mrhiTextureId back[RING];
        int backCount = 0;
        for (int i = 0; i < count; ++i)
        {
            if (i != newest)
            {
                back[backCount++] = ring[taken[i]];
            }
        }
        if (shown >= 0)
        {
            back[backCount++] = ring[shown];
        }
        if (sample.failures != 0 ||
            !Show(&sample, &view, ring[taken[newest]], frames[newest], back, backCount))
        {
            break;
        }
        shown = taken[newest];
        last = frames[newest];
        ++updates;
        deadline = ShareNow() + TURN_MS;
    }
    if (shown >= 0)
    {
        HandBack(&sample, ring[shown]);
    }
    printf("the consumer showed %d of the producer's %d frames, the last %d\n", updates, FRAMES,
           last);
    mrhiDevice* device = sample.device;
    bool destroyed = mrhiDestroyGraphicsPipeline(device, view.pipeline) == mrhi_success &&
                     mrhiDestroyShader(device, view.shader) == mrhi_success &&
                     mrhiDestroyBuffer(device, view.vertices) == mrhi_success &&
                     mrhiDestroyBuffer(device, view.indices) == mrhi_success &&
                     mrhiDestroyBuffer(device, view.transform) == mrhi_success &&
                     mrhiDestroySampler(device, view.sampler) == mrhi_success;
    for (int i = 0; i < RING; ++i)
    {
        destroyed = mrhiDestroyTexture(device, ring[i]) == mrhi_success && destroyed;
    }
    SampleCheck(&sample, destroyed, "the viewport destroyed");
    return SampleClose(&sample);
}

int main(int argc, char** argv)
{
    if (argc > 1 && strcmp(argv[1], SHARE_CONSUMER) == 0)
    {
        return Consume(argc, argv);
    }
    return Produce();
}
