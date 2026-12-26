// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Whether a picture's vertices run beside the pixels before them: frames of
// eight passes, each with many vertices and many pixels and each sampling
// the target of the one before, with two frames running. It prints the time
// of a frame with the vertices alone, with the pixels alone and with both,
// and with both and what may hold them up: a small copy before each pass, as
// an engine uploads what the next pass draws, all copies at the frame's
// start, a buffer made anew each frame, which the library zeroes, and an async
// compute pass at the frame's start that writes what the first pass reads and
// uses nothing of the frame before. On a
// card that overlaps them, both take little more than the longer of the two
// alone, and the rest adds nothing. Where something holds the vertices back,
// a wait between command buffers or queues, or a barrier at too early a
// stage, both take the sum. The times are of the wall clock over
// many frames, since a timestamp may itself order what it stands between.
// Skipped where there is no adapter.
//
// Arguments: a pass's vertices in millions (6), and the times its pixels
// are drawn over (24).

#include "bench_clock.h"
#include "harness.h"

#include "shaders/textured_container.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define PASSES 8
#define WIDTH  1920
#define HEIGHT 1080
// The vertices of an instance, of 16 bytes each.
#define VERTICES 300000
// The frames left out at the start, those timed, and those running.
#define WARM    20
#define FRAMES  120
#define RUNNING 2

typedef struct Bench
{
    Sample sample;
    mrhiGraphicsPipelineId pipeline;
    mrhiBufferId vertices;
    mrhiBufferId uniforms;
    mrhiBufferId triangles[PASSES];
    mrhiTextureId targets[PASSES];
    mrhiSamplerId sampler;
    uint32_t instances;
    uint32_t layers;
} Bench;

// What a frame draws, whether it copies before each pass or at its start,
// whether it makes a buffer, and whether an async compute pass prepares one.
typedef struct Mode
{
    const char* name;
    bool vertices;
    bool pixels;
    bool copies;
    bool uploads;
    bool makes;
    bool prepares;
} Mode;

static const Mode kModes[] = {
    {.name = "the vertices alone", .vertices = true},
    {.name = "the pixels alone", .pixels = true},
    {.name = "both", .vertices = true, .pixels = true},
    {.name = "both, a copy before each pass", .vertices = true, .pixels = true, .copies = true},
    {.name = "both, all copies at the start", .vertices = true, .pixels = true, .uploads = true},
    {.name = "both, a new buffer each frame", .vertices = true, .pixels = true, .makes = true},
    {.name = "both, an async compute pass first",
     .vertices = true,
     .pixels = true,
     .prepares = true},
};

// A triangle over the whole target: a position and a texture coordinate a
// vertex.
static const float kTriangle[12] = {-1, -1, 0, 1, 3, -1, 2, 1, -1, 3, 0, -1};

static void Check(Bench* bench, mrhiResult result, const char* what)
{
    SampleCheck(&bench->sample, result == mrhi_success, what);
}

static mrhiBufferId MakeBuffer(Bench* bench, uint64_t size, mrhiBufferUsage usage)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    def.usage = usage | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    Check(bench, mrhiCreateBuffer(bench->sample.device, &def, &buffer), "a buffer");
    return buffer;
}

// Blended, so that no pixel drawn over is left out.
static mrhiGraphicsPipelineId MakePipeline(Bench* bench)
{
    static const mrhiVertexBufferLayout layout = {.stride = 16};
    static const mrhiVertexAttribute attributes[2] = {
        {.location = 0, .format = mrhi_vertexFloat32x2, .offset = 0},
        {.location = 1, .format = mrhi_vertexFloat32x2, .offset = 8},
    };
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = SampleShader(&bench->sample, s_texturedContainer, sizeof(s_texturedContainer));
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.vertexBuffers = &layout;
    def.vertexBufferCount = 1;
    def.vertexAttributes = attributes;
    def.vertexAttributeCount = 2;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    def.colorTargets[0].blend = true;
    def.colorTargets[0].color = (mrhiBlendComponent){.srcFactor = mrhi_blendConstant,
                                                     .dstFactor = mrhi_blendOneMinusConstant,
                                                     .operation = mrhi_blendAdd};
    return SampleGraphics(&bench->sample, &def);
}

static void Make(Bench* bench)
{
    mrhiDevice* device = bench->sample.device;
    bench->pipeline = MakePipeline(bench);
    // Zeros, so the triangles of the many vertices are empty.
    bench->vertices = MakeBuffer(bench, (uint64_t)VERTICES * 16, mrhi_bufferVertex);
    bench->uniforms = MakeBuffer(bench, 256, mrhi_bufferUniform);
    mrhiTextureDef target = mrhiDefaultTextureDef();
    target.format = mrhi_formatRgba8Unorm;
    target.width = WIDTH;
    target.height = HEIGHT;
    target.usage = mrhi_textureSampled | mrhi_textureRenderTarget;
    mrhiSamplerDef sampler = mrhiDefaultSamplerDef();
    Check(bench, mrhiCreateSampler(device, &sampler, &bench->sampler), "a sampler");
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        bench->triangles[i] = MakeBuffer(bench, sizeof(kTriangle), mrhi_bufferVertex);
        Check(bench, mrhiCreateTexture(device, &target, &bench->targets[i]), "a target");
    }
}

static mrhiAccess Use(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = 1, .layerCount = 1},
    };
}

// A frame's resources and passes. Its copies write the triangle each pass
// draws its pixels with.
typedef struct Frame
{
    mrhiResourceId vertices;
    mrhiResourceId uniforms;
    mrhiResourceId triangles[PASSES];
    mrhiResourceId targets[PASSES];
    mrhiBufferId buffer;
    mrhiResourceId made;
    mrhiPassId prepare;
    mrhiPassId upload;
    mrhiPassId copies[PASSES];
    mrhiPassId draws[PASSES];
} Frame;

static void Declare(Bench* bench, const Mode* mode, bool first, Frame* frame)
{
    mrhiDevice* device = bench->sample.device;
    const mrhiFrameDef def = mrhiDefaultFrameDef();
    Check(bench, mrhiDevice_BeginFrame(device, &def), "a frame begun");
    Check(bench, mrhiImportBuffer(device, bench->vertices, &frame->vertices), "the vertices");
    Check(bench, mrhiImportBuffer(device, bench->uniforms, &frame->uniforms), "the uniforms");
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        Check(bench, mrhiImportBuffer(device, bench->triangles[i], &frame->triangles[i]),
              "a triangle");
        Check(bench, mrhiImportTexture(device, bench->targets[i], &frame->targets[i]), "a target");
    }
    frame->made = frame->vertices;
    if (mode->makes)
    {
        frame->buffer = MakeBuffer(bench, 256, mrhi_bufferVertex);
        Check(bench, mrhiImportBuffer(device, frame->buffer, &frame->made), "a new buffer");
    }
    if (mode->prepares)
    {
        mrhiBufferDef buffer = mrhiDefaultBufferDef();
        buffer.size = sizeof(kTriangle);
        Check(bench, mrhiDeclareBuffer(device, &buffer, &frame->made), "a declared buffer");
        const mrhiAccess write = Use(frame->made, mrhi_accessCopyDestination);
        mrhiPassDef prepare = mrhiDefaultPassDef();
        prepare.passClass = mrhi_passAsyncCompute;
        prepare.accesses = &write;
        prepare.accessCount = 1;
        Check(bench, mrhiAddPass(device, &prepare, &frame->prepare), "a preparing pass");
    }
    if (mode->uploads)
    {
        mrhiAccess writes[PASSES];
        for (uint32_t i = 0; i < PASSES; ++i)
        {
            writes[i] = Use(frame->triangles[i], mrhi_accessCopyDestination);
        }
        mrhiPassDef copy = mrhiDefaultPassDef();
        copy.passClass = mrhi_passTransfer;
        copy.accesses = writes;
        copy.accessCount = PASSES;
        Check(bench, mrhiAddPass(device, &copy, &frame->upload), "an uploading pass");
    }
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        mrhiResourceId before = frame->targets[(i + PASSES - 1) % PASSES];
        frame->copies[i] = (mrhiPassId){0};
        if (first || mode->copies)
        {
            const mrhiAccess writes[2] = {
                Use(frame->triangles[i], mrhi_accessCopyDestination),
                Use(frame->uniforms, mrhi_accessCopyDestination),
            };
            mrhiPassDef copy = mrhiDefaultPassDef();
            copy.passClass = mrhi_passTransfer;
            copy.accesses = writes;
            copy.accessCount = first && i == 0 ? 2 : 1;
            Check(bench, mrhiAddPass(device, &copy, &frame->copies[i]), "a copying pass");
        }
        const mrhiAccess reads[5] = {
            Use(frame->vertices, mrhi_accessVertex),  Use(frame->triangles[i], mrhi_accessVertex),
            Use(frame->uniforms, mrhi_accessUniform), Use(before, mrhi_accessSampled),
            Use(frame->made, mrhi_accessVertex),
        };
        mrhiPassDef draw = mrhiDefaultPassDef();
        draw.accesses = reads;
        draw.accessCount = (mode->makes || mode->prepares) && i == 0 ? 5 : 4;
        draw.colorTargetCount = 1;
        draw.colorTargets[0] =
            (mrhiColorTarget){.resource = frame->targets[i], .load = mrhi_loadClear};
        draw.neverCull = true;
        Check(bench, mrhiAddPass(device, &draw, &frame->draws[i]), "a drawing pass");
    }
    Check(bench, mrhiDevice_CompileFrame(device), "a frame compiled");
}

static void Draw(Bench* bench, const Mode* mode, const Frame* frame, uint32_t i)
{
    static const mrhiColor kBlend = {0.5, 0.5, 0.5, 0.5};
    mrhiDevice* device = bench->sample.device;
    mrhiPassId pass = frame->draws[i];
    const mrhiBinding transform = {.slot = 0, .resource = frame->uniforms, .size = MRHI_WHOLE_SIZE};
    const mrhiBinding image[2] = {
        {.slot = 0,
         .resource = frame->targets[(i + PASSES - 1) % PASSES],
         .range = {.mipCount = 1, .layerCount = 1}},
        {.slot = 1, .sampler = bench->sampler},
    };
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    Check(bench, mrhiPass_SetGraphicsPipeline(device, pass, bench->pipeline), "a pipeline");
    Check(bench, mrhiPass_SetBlendConstant(device, pass, &kBlend), "a blend constant");
    Check(bench, mrhiPass_SetBindings(device, pass, 0, &transform, 1), "a table");
    Check(bench, mrhiPass_SetBindings(device, pass, 1, image, 2), "a table");
    if (mode->vertices)
    {
        Check(bench, mrhiPass_SetVertexBuffer(device, pass, 0, frame->vertices, 0, MRHI_WHOLE_SIZE),
              "the vertices");
        Check(bench, mrhiPass_Draw(device, pass, VERTICES, bench->instances, 0, 0), "a draw");
    }
    Check(bench, mrhiPass_SetVertexBuffer(device, pass, 0, frame->triangles[i], 0, MRHI_WHOLE_SIZE),
          "the triangle");
    Check(bench, mrhiPass_Draw(device, pass, 3, mode->pixels ? bench->layers : 1, 0, 0), "a draw");
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
}

static mrhiRequestId Submit(Bench* bench, const Mode* mode, bool first)
{
    static const float kIdentity[4] = {1, 1, 0, 0};
    mrhiDevice* device = bench->sample.device;
    Frame frame;
    Declare(bench, mode, first, &frame);
    if (mode->prepares)
    {
        Check(bench, mrhiPass_Begin(device, frame.prepare), "a pass begun");
        Check(bench,
              mrhiPass_WriteBuffer(device, frame.prepare, frame.made, 0, kTriangle,
                                   sizeof(kTriangle)),
              "a buffer written");
        Check(bench, mrhiPass_End(device, frame.prepare), "a pass ended");
    }
    if (mode->uploads)
    {
        Check(bench, mrhiPass_Begin(device, frame.upload), "a pass begun");
        for (uint32_t i = 0; i < PASSES; ++i)
        {
            Check(bench,
                  mrhiPass_WriteBuffer(device, frame.upload, frame.triangles[i], 0, kTriangle,
                                       sizeof(kTriangle)),
                  "a triangle written");
        }
        Check(bench, mrhiPass_End(device, frame.upload), "a pass ended");
    }
    for (uint32_t i = 0; i < PASSES; ++i)
    {
        mrhiPassId copy = frame.copies[i];
        if (copy.index1 != 0)
        {
            Check(bench, mrhiPass_Begin(device, copy), "a pass begun");
            Check(bench,
                  mrhiPass_WriteBuffer(device, copy, frame.triangles[i], 0, kTriangle,
                                       sizeof(kTriangle)),
                  "a triangle written");
            if (first && i == 0)
            {
                Check(bench,
                      mrhiPass_WriteBuffer(device, copy, frame.uniforms, 0, kIdentity,
                                           sizeof(kIdentity)),
                      "the uniforms written");
            }
            Check(bench, mrhiPass_End(device, copy), "a pass ended");
        }
        Draw(bench, mode, &frame, i);
    }
    mrhiRequestId token = {0};
    Check(bench, mrhiDevice_SubmitFrame(device, &token), "a frame submitted");
    if (mode->makes)
    {
        // Kept until the frame is done.
        Check(bench, mrhiDestroyBuffer(device, frame.buffer), "a buffer destroyed");
    }
    return token;
}

// Runs a mode's frames, and gives the milliseconds of one.
static double Time(Bench* bench, const Mode* mode)
{
    mrhiRequestId running[RUNNING] = {{0}};
    double start = 0.0;
    for (uint32_t i = 0; i < WARM + FRAMES && bench->sample.failures == 0; ++i)
    {
        mrhiRequestId* oldest = &running[i % RUNNING];
        if (i >= RUNNING)
        {
            SampleWait(&bench->sample, *oldest);
        }
        start = i == WARM ? BenchSeconds() : start;
        *oldest = Submit(bench, mode, false);
    }
    // The last frames of those timed still run, as those left out did when
    // the time began.
    double took = BenchSeconds() - start;
    SampleWait(&bench->sample, running[(WARM + FRAMES - 1) % RUNNING]);
    return took * 1e3 / FRAMES;
}

static uint32_t Argument(int count, char** arguments, int at, uint32_t otherwise)
{
    long value = count > at ? strtol(arguments[at], nullptr, 10) : 0;
    return value > 0 && value <= 1000 ? (uint32_t)value : otherwise;
}

int main(int count, char** arguments)
{
    static Bench s_bench;
    Bench* bench = &s_bench;
    int opened = SampleOpen(&bench->sample, nullptr);
    if (opened != 0)
    {
        return opened;
    }
    const uint32_t millions = Argument(count, arguments, 1, 6);
    bench->instances = millions * 1000000 / VERTICES;
    bench->layers = Argument(count, arguments, 2, 24);
    mrhiAdapterInfo info = {0};
    Check(bench, mrhiAdapter_GetInfo(bench->sample.instance, bench->sample.adapter, &info),
          "the adapter's facts");
    printf("# %.*s: %d passes of %u million vertices and %u layers of %dx%d, ms a frame\n",
           (int)info.nameLength, info.name, PASSES, millions, bench->layers, WIDTH, HEIGHT);
    Make(bench);
    SampleWait(&bench->sample, Submit(bench, &kModes[1], true));
    for (uint32_t m = 0; m < sizeof(kModes) / sizeof(kModes[0]); ++m)
    {
        printf("  %-36s %8.2f\n", kModes[m].name, Time(bench, &kModes[m]));
    }
    return SampleClose(&bench->sample);
}
