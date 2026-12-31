// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A game's frame, for comparing the library's releases by: its CPU cost
// in each step and its time on the GPU, with a frame right after the
// other and at 60 frames a second, where the GPU and its driver rest
// between frames and some calls cost far more. All a scene's table
// binds but its samplers differs from the one before, the most a table can
// cost; a third run has tables that differ as the engine's do, by a
// material's four textures and a buffer. What a frame holds is near
// what a frame of rawframe-engine does, counted as it reaches the driver:
//
//                                      the engine's   here
//   passes                                       20     20
//     of depth alone, of color and depth          -   4, 4
//   resources                                   566    564
//     the frame's own textures, buffers      15, 19 15, 19
//   draws                                     1,178  1,179
//   pipelines set                               244    247
//   tables bound                                278    182
//     and the bindings in them, 29 at most    4,698  4,561
//   bytes uploaded                          690,176    the same
//
// and two passes more here, which read the GPU's times. When the engine's
// frame has changed, count it again and change this one with it.
// The step "finish" is what the library does once a frame has finished.
// Every triangle is empty, so the GPU's time is that of the passes, their
// targets and their barriers; it runs from the first drawing pass to the
// last, so it leaves out the upload, and with it what a copy or a compute
// queue costs. Skipped where there is no adapter.

#include "bench_clock.h"
#include "harness.h"

#include "shaders/scene_container.h"
#include "shaders/shadow_depth_container.h"
#include "shaders/textured_container.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define SHADOWS     4
#define SCENES      4
#define POSTS       11
#define OWN_BUFFERS 19
#define IMAGES      526
#define DRAWS       146
// A depth pass's runs of draws, a scene pass's with a table each, and what
// a table holds.
#define DEPTH_RUNS 20
#define TABLES     39
#define DATA       7
#define SAMPLERS   8
#define TEXTURES   13
#define SLOTS      (1 + DATA + SAMPLERS + TEXTURES)
// What differs between two tables alike, of the data and of the textures.
#define OWN_DATA     1
#define OWN_TEXTURES 4

#define SHADOW_SIZE   2048
#define PICTURE_WIDTH 1920
#define PICTURE_HIGHT 1080
// An own buffer's bytes, and what is uploaded beside them.
#define OWN_BYTES    16384
#define UPLOAD_BYTES (690176 - OWN_BUFFERS * OWN_BYTES)

// The frames left out at each start, those timed, and the rate.
#define WARM   60
#define FRAMES 240
#define RATE   60.0
// The longest wait for a frame, in nanoseconds.
#define WAIT UINT64_C(10000000000)

// What a frame's steps are timed by.
typedef enum Step
{
    stepDeclare,
    stepCompile,
    stepRecord,
    stepSubmit,
    stepFinish,
    stepGpu,
    stepCount,
} Step;

static const char* const kSteps[stepCount] = {"declare", "compile", "record",
                                              "submit",  "finish",  "on the GPU"};

typedef struct Bench
{
    Sample sample;
    mrhiShaderId depthShader;
    mrhiShaderId sceneShader;
    mrhiGraphicsPipelineId depthOnly[2];
    mrhiGraphicsPipelineId scene[2];
    mrhiGraphicsPipelineId post;
    mrhiBufferId vertices;
    mrhiBufferId indices;
    mrhiBufferId uniforms;
    mrhiBufferId upload;
    mrhiBufferId times;
    mrhiTextureId images[IMAGES];
    mrhiSamplerId samplers[SAMPLERS];
    mrhiQuerySetId queries;
    double steps[stepCount][FRAMES];
    // Whether a scene's tables differ only by what a material has.
    bool alike;
} Bench;

// A frame's resources and passes.
typedef struct Frame
{
    mrhiResourceId vertices;
    mrhiResourceId indices;
    mrhiResourceId uniforms;
    mrhiResourceId upload;
    mrhiResourceId times;
    mrhiResourceId images[IMAGES];
    mrhiResourceId own[OWN_BUFFERS];
    mrhiResourceId shadows[SHADOWS];
    mrhiResourceId colors[SCENES];
    mrhiResourceId depths[SCENES];
    mrhiResourceId posts[3];
    mrhiPassId uploading;
    mrhiPassId shadowPasses[SHADOWS];
    mrhiPassId scenePasses[SCENES];
    mrhiPassId postPasses[POSTS];
    mrhiPassId resolving;
    mrhiPassId reading;
} Frame;

static Bench s_bench;
static Frame s_frame;
static uint8_t s_bytes[UPLOAD_BYTES];

static void Check(Bench* bench, mrhiResult result, const char* what)
{
    SampleCheck(&bench->sample, result == mrhi_success, what);
}

static mrhiBufferId MakeBuffer(Bench* bench, uint64_t size, mrhiBufferUsage usage)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    def.usage = usage;
    mrhiBufferId buffer = {0};
    Check(bench, mrhiCreateBuffer(bench->sample.device, &def, &buffer), "a buffer");
    return buffer;
}

// A pipeline of the scene, or of its depth alone; two that differ in
// their culling take turns.
static mrhiGraphicsPipelineId ScenePipeline(Bench* bench, bool colored, bool other)
{
    static const mrhiVertexBufferLayout layout = {.stride = 12};
    static const mrhiVertexAttribute position = {.format = mrhi_vertexFloat32x3};
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = colored ? bench->sceneShader : bench->depthShader;
    def.vertexEntry = colored ? "vs" : "place";
    def.vertexEntryLength = colored ? 2 : 5;
    def.vertexBuffers = &layout;
    def.vertexBufferCount = 1;
    def.vertexAttributes = &position;
    def.vertexAttributeCount = 1;
    def.cullMode = other ? mrhi_cullBack : mrhi_cullNone;
    def.depthStencilFormat = mrhi_formatDepth32Float;
    def.depthWrite = true;
    def.depthCompare = mrhi_compareGreater;
    if (colored)
    {
        def.fragmentEntry = "fs";
        def.fragmentEntryLength = 2;
        def.colorTargetCount = 1;
        def.colorTargets[0].format = mrhi_formatRgba16Float;
    }
    return SampleGraphics(&bench->sample, &def);
}

static mrhiGraphicsPipelineId PostPipeline(Bench* bench)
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
    def.colorTargets[0].format = mrhi_formatRgba16Float;
    return SampleGraphics(&bench->sample, &def);
}

static void Make(Bench* bench)
{
    mrhiDevice* device = bench->sample.device;
    bench->sceneShader = SampleShader(&bench->sample, s_sceneContainer, sizeof(s_sceneContainer));
    bench->depthShader =
        SampleShader(&bench->sample, s_shadow_depthContainer, sizeof(s_shadow_depthContainer));
    for (uint32_t i = 0; i < 2; ++i)
    {
        bench->depthOnly[i] = ScenePipeline(bench, false, i == 1);
        bench->scene[i] = ScenePipeline(bench, true, i == 1);
    }
    bench->post = PostPipeline(bench);
    // Zeros, so every triangle is empty.
    bench->vertices = MakeBuffer(bench, 256, mrhi_bufferVertex);
    bench->indices = MakeBuffer(bench, 256, mrhi_bufferIndex);
    bench->uniforms = MakeBuffer(bench, 256, mrhi_bufferUniform);
    bench->upload = MakeBuffer(bench, UPLOAD_BYTES, mrhi_bufferCopyDestination);
    mrhiTextureDef texture = mrhiDefaultTextureDef();
    texture.format = mrhi_formatRgba8Unorm;
    texture.width = 4;
    texture.height = 4;
    texture.usage = mrhi_textureSampled;
    for (uint32_t i = 0; i < IMAGES; ++i)
    {
        Check(bench, mrhiCreateTexture(device, &texture, &bench->images[i]), "a texture");
    }
    for (uint32_t i = 0; i < SAMPLERS; ++i)
    {
        mrhiSamplerDef sampler = mrhiDefaultSamplerDef();
        sampler.lodMax = (float)(i + 1);
        Check(bench, mrhiCreateSampler(device, &sampler, &bench->samplers[i]), "a sampler");
    }
    mrhiQuerySetDef queries = mrhiDefaultQuerySetDef();
    queries.kind = mrhi_queryTimestamp;
    queries.count = 4;
    Check(bench, mrhiCreateQuerySet(device, &queries, &bench->queries), "a query set");
}

static mrhiAccess Use(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = 1, .layerCount = 1},
    };
}

static mrhiResourceId Target(Bench* bench, uint32_t width, uint32_t height, mrhiFormat format)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.width = width;
    def.height = height;
    def.format = format;
    mrhiResourceId target = {0};
    Check(bench, mrhiDeclareTexture(bench->sample.device, &def, &target), "a target");
    return target;
}

static void DeclareResources(Bench* bench, Frame* frame)
{
    mrhiDevice* device = bench->sample.device;
    Check(bench, mrhiImportBuffer(device, bench->vertices, &frame->vertices), "vertices");
    Check(bench, mrhiImportBuffer(device, bench->indices, &frame->indices), "indices");
    Check(bench, mrhiImportBuffer(device, bench->uniforms, &frame->uniforms), "uniforms");
    Check(bench, mrhiImportBuffer(device, bench->upload, &frame->upload), "an upload");
    for (uint32_t i = 0; i < IMAGES; ++i)
    {
        Check(bench, mrhiImportTexture(device, bench->images[i], &frame->images[i]), "an image");
    }
    mrhiBufferDef own = mrhiDefaultBufferDef();
    own.size = OWN_BYTES;
    for (uint32_t i = 0; i < OWN_BUFFERS; ++i)
    {
        Check(bench, mrhiDeclareBuffer(device, &own, &frame->own[i]), "an own buffer");
    }
    for (uint32_t i = 0; i < SHADOWS; ++i)
    {
        frame->shadows[i] = Target(bench, SHADOW_SIZE, SHADOW_SIZE, mrhi_formatDepth32Float);
    }
    for (uint32_t i = 0; i < SCENES; ++i)
    {
        frame->colors[i] = Target(bench, PICTURE_WIDTH, PICTURE_HIGHT, mrhi_formatRgba16Float);
        frame->depths[i] = Target(bench, PICTURE_WIDTH, PICTURE_HIGHT, mrhi_formatDepth32Float);
    }
    for (uint32_t i = 0; i < 3; ++i)
    {
        frame->posts[i] = Target(bench, PICTURE_WIDTH, PICTURE_HIGHT, mrhi_formatRgba16Float);
    }
}

static mrhiPassId Added(Bench* bench, mrhiPassDef* def, const mrhiAccess* accesses, uint32_t count)
{
    def->accesses = accesses;
    def->accessCount = count;
    def->neverCull = true;
    mrhiPassId pass = {0};
    Check(bench, mrhiAddPass(bench->sample.device, def, &pass), "a pass");
    return pass;
}

static mrhiPassDef Timed(const Bench* bench, bool timed, uint32_t first)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    if (timed)
    {
        def.timestampQuerySet = bench->queries;
        def.timestampBegin = first;
        def.timestampEnd = first + 1;
    }
    return def;
}

static void AddDrawingPasses(Bench* bench, Frame* frame)
{
    static mrhiAccess accesses[4 + OWN_BUFFERS + SHADOWS + IMAGES];
    accesses[0] = Use(frame->vertices, mrhi_accessVertex);
    accesses[1] = Use(frame->indices, mrhi_accessIndex);
    accesses[2] = Use(frame->uniforms, mrhi_accessUniform);
    for (uint32_t i = 0; i < SHADOWS; ++i)
    {
        mrhiPassDef def = Timed(bench, i == 0, 0);
        def.depthTarget =
            (mrhiDepthTarget){.resource = frame->shadows[i], .depthLoad = mrhi_loadClear};
        frame->shadowPasses[i] = Added(bench, &def, accesses, 2);
    }
    uint32_t count = 3;
    for (uint32_t i = 0; i < OWN_BUFFERS; ++i)
    {
        accesses[count++] = Use(frame->own[i], mrhi_accessStorageRead);
    }
    for (uint32_t i = 0; i < SHADOWS; ++i)
    {
        accesses[count++] = Use(frame->shadows[i], mrhi_accessSampled);
    }
    for (uint32_t i = 0; i < IMAGES; ++i)
    {
        accesses[count++] = Use(frame->images[i], mrhi_accessSampled);
    }
    for (uint32_t i = 0; i < SCENES; ++i)
    {
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] =
            (mrhiColorTarget){.resource = frame->colors[i], .load = mrhi_loadClear};
        def.colorTargetCount = 1;
        def.depthTarget =
            (mrhiDepthTarget){.resource = frame->depths[i], .depthLoad = mrhi_loadClear};
        frame->scenePasses[i] = Added(bench, &def, accesses, count);
    }
}

// Each reads what the one before it drew.
static mrhiResourceId PostSource(const Frame* frame, uint32_t post)
{
    return post < SCENES ? frame->colors[post] : frame->posts[(post - 1) % 3];
}

static void Declare(Bench* bench, Frame* frame)
{
    mrhiDevice* device = bench->sample.device;
    const mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    Check(bench, mrhiDevice_BeginFrame(device, &frameDef), "a frame");
    DeclareResources(bench, frame);
    mrhiAccess writes[1 + OWN_BUFFERS] = {Use(frame->upload, mrhi_accessCopyDestination)};
    for (uint32_t i = 0; i < OWN_BUFFERS; ++i)
    {
        writes[1 + i] = Use(frame->own[i], mrhi_accessCopyDestination);
    }
    mrhiPassDef uploading = mrhiDefaultPassDef();
    frame->uploading = Added(bench, &uploading, writes, 1 + OWN_BUFFERS);
    AddDrawingPasses(bench, frame);
    for (uint32_t i = 0; i < POSTS; ++i)
    {
        const mrhiAccess reads[3] = {Use(frame->vertices, mrhi_accessVertex),
                                     Use(frame->uniforms, mrhi_accessUniform),
                                     Use(PostSource(frame, i), mrhi_accessSampled)};
        mrhiPassDef def = Timed(bench, i + 1 == POSTS, 2);
        def.colorTargets[0] =
            (mrhiColorTarget){.resource = frame->posts[i % 3], .load = mrhi_loadClear};
        def.colorTargetCount = 1;
        frame->postPasses[i] = Added(bench, &def, reads, 3);
    }
    mrhiBufferDef times = mrhiDefaultBufferDef();
    times.size = 256;
    Check(bench, mrhiDeclareBuffer(device, &times, &frame->times), "the times");
    const mrhiAccess resolve = Use(frame->times, mrhi_accessQueryResolve);
    const mrhiAccess read = Use(frame->times, mrhi_accessCopySource);
    mrhiPassDef def = mrhiDefaultPassDef();
    frame->resolving = Added(bench, &def, &resolve, 1);
    def = mrhiDefaultPassDef();
    frame->reading = Added(bench, &def, &read, 1);
}

static void BindPlacement(Bench* bench, const Frame* frame, mrhiPassId pass)
{
    const mrhiBinding placement = {.resource = frame->uniforms, .size = 16};
    Check(bench, mrhiPass_SetBindings(bench->sample.device, pass, 0, &placement, 1),
          "a placement bound");
}

// The scene's table, whose images are another draw's next time, all of them
// or a material's.
static void BindScene(Bench* bench, const Frame* frame, mrhiPassId pass, uint32_t turn)
{
    mrhiBinding bindings[SLOTS] = {{.resource = frame->uniforms, .size = 16}};
    uint32_t slot = 1;
    const uint32_t data = bench->alike ? OWN_DATA : DATA;
    const uint32_t textures = bench->alike ? OWN_TEXTURES : TEXTURES;
    for (uint32_t i = 0; i < DATA; ++i, ++slot)
    {
        bindings[slot] =
            (mrhiBinding){.slot = slot,
                          .resource = frame->own[(i < data ? turn + i : i) % OWN_BUFFERS],
                          .size = 256};
    }
    for (uint32_t i = 0; i < SAMPLERS; ++i, ++slot)
    {
        bindings[slot] = (mrhiBinding){.slot = slot, .sampler = bench->samplers[i]};
    }
    for (uint32_t i = 0; i < TEXTURES; ++i, ++slot)
    {
        bindings[slot] = (mrhiBinding){
            .slot = slot,
            .resource = frame->images[i < textures ? (turn * TEXTURES + i) % IMAGES : i],
            .range = {.mipCount = 1, .layerCount = 1}};
    }
    Check(bench, mrhiPass_SetBindings(bench->sample.device, pass, 1, bindings, SLOTS),
          "a scene's table bound");
}

// A pass of the scene: its draws, in runs that share a pipeline and, with
// colors, a table.
static void RecordScene(Bench* bench, const Frame* frame, mrhiPassId pass, bool colored,
                        uint32_t index)
{
    mrhiDevice* device = bench->sample.device;
    const mrhiGraphicsPipelineId* pipelines = colored ? bench->scene : bench->depthOnly;
    const uint32_t runs = colored ? TABLES : DEPTH_RUNS;
    uint32_t run = UINT32_MAX;
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    for (uint32_t draw = 0; draw < DRAWS; ++draw)
    {
        if (draw * runs / DRAWS != run)
        {
            run = draw * runs / DRAWS;
            Check(bench, mrhiPass_SetGraphicsPipeline(device, pass, pipelines[run % 2]),
                  "a pipeline set");
            if (colored && run == 0)
            {
                BindPlacement(bench, frame, pass);
            }
            if (colored)
            {
                BindScene(bench, frame, pass, index * TABLES + run);
            }
        }
        Check(bench, mrhiPass_SetVertexBuffer(device, pass, 0, frame->vertices, 0, 256),
              "vertices set");
        Check(bench,
              mrhiPass_SetIndexBuffer(device, pass, frame->indices, mrhi_indexUint16, 0, 256),
              "indices set");
        Check(bench, mrhiPass_DrawIndexed(device, pass, 6, 1, 0, 0, 0), "a draw");
    }
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
}

static void RecordPost(Bench* bench, const Frame* frame, uint32_t index)
{
    mrhiDevice* device = bench->sample.device;
    mrhiPassId pass = frame->postPasses[index];
    const mrhiBinding source[2] = {
        {.resource = PostSource(frame, index), .range = {.mipCount = 1, .layerCount = 1}},
        {.slot = 1, .sampler = bench->samplers[0]}};
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    Check(bench, mrhiPass_SetGraphicsPipeline(device, pass, bench->post), "a pipeline set");
    BindPlacement(bench, frame, pass);
    Check(bench, mrhiPass_SetBindings(device, pass, 1, source, 2), "a source bound");
    Check(bench, mrhiPass_SetVertexBuffer(device, pass, 0, frame->vertices, 0, 256),
          "vertices set");
    Check(bench, mrhiPass_Draw(device, pass, 3, 1, 0, 0), "a draw");
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
}

static void Record(Bench* bench, const Frame* frame, mrhiRequestId* timesOut)
{
    mrhiDevice* device = bench->sample.device;
    Check(bench, mrhiPass_Begin(device, frame->uploading), "a pass begun");
    Check(bench,
          mrhiPass_WriteBuffer(device, frame->uploading, frame->upload, 0, s_bytes, UPLOAD_BYTES),
          "an upload");
    for (uint32_t i = 0; i < OWN_BUFFERS; ++i)
    {
        Check(bench,
              mrhiPass_WriteBuffer(device, frame->uploading, frame->own[i], 0, s_bytes, OWN_BYTES),
              "an own buffer written");
    }
    Check(bench, mrhiPass_End(device, frame->uploading), "a pass ended");
    for (uint32_t i = 0; i < SHADOWS; ++i)
    {
        RecordScene(bench, frame, frame->shadowPasses[i], false, i);
    }
    for (uint32_t i = 0; i < SCENES; ++i)
    {
        RecordScene(bench, frame, frame->scenePasses[i], true, i);
    }
    for (uint32_t i = 0; i < POSTS; ++i)
    {
        RecordPost(bench, frame, i);
    }
    Check(bench, mrhiPass_Begin(device, frame->resolving), "a pass begun");
    Check(bench,
          mrhiPass_ResolveQueries(device, frame->resolving, bench->queries, 0, 4, frame->times, 0),
          "the times resolved");
    Check(bench, mrhiPass_End(device, frame->resolving), "a pass ended");
    Check(bench, mrhiPass_Begin(device, frame->reading), "a pass begun");
    Check(bench, mrhiPass_ReadBuffer(device, frame->reading, frame->times, 0, 32, timesOut),
          "the times read");
    Check(bench, mrhiPass_End(device, frame->reading), "a pass ended");
}

// Runs one frame, and gives its steps in microseconds.
static void Run(Bench* bench, Frame* frame, double period, double* steps)
{
    mrhiDevice* device = bench->sample.device;
    const double start = BenchSeconds();
    Declare(bench, frame);
    const double declared = BenchSeconds();
    Check(bench, mrhiDevice_CompileFrame(device), "a frame compiled");
    const double compiled = BenchSeconds();
    mrhiRequestId times = {0};
    Record(bench, frame, &times);
    const double recorded = BenchSeconds();
    mrhiRequestId token = {0};
    Check(bench, mrhiDevice_SubmitFrame(device, &token), "a frame submitted");
    const double submitted = BenchSeconds();
    Check(bench, mrhiRequest_WaitFrame(device, token, WAIT), "a frame waited for");
    const double waited = BenchSeconds();
    // The library lets go of the frame's objects as it answers it.
    SampleWait(&bench->sample, token);
    const double finished = BenchSeconds();
    steps[stepDeclare] = (declared - start) * 1e6;
    steps[stepCompile] = (compiled - declared) * 1e6;
    steps[stepRecord] = (recorded - compiled) * 1e6;
    steps[stepSubmit] = (submitted - recorded) * 1e6;
    steps[stepFinish] = (finished - waited) * 1e6;
    uint64_t ticks[4] = {0};
    if (SampleTake(&bench->sample, times, ticks, sizeof(ticks)))
    {
        steps[stepGpu] = (double)(ticks[3] - ticks[0]) * period * 1e-3;
    }
}

static int Order(const void* a, const void* b)
{
    double one = *(const double*)a;
    double other = *(const double*)b;
    return (one > other) - (one < other);
}

// Runs the frames at a rate, 0 for one right after the other, and prints
// each step's median and the time only one frame in 20 exceeds.
static void Time(Bench* bench, Frame* frame, double period, double rate, const char* name)
{
    double next = BenchSeconds();
    for (uint32_t i = 0; i < WARM + FRAMES && bench->sample.failures == 0; ++i)
    {
        while (rate > 0.0 && BenchSeconds() < next)
        {
        }
        next += rate > 0.0 ? 1.0 / rate : 0.0;
        double steps[stepCount] = {0};
        Run(bench, frame, period, steps);
        for (uint32_t s = 0; s < stepCount && i >= WARM; ++s)
        {
            bench->steps[s][i - WARM] = steps[s];
        }
    }
    printf("%s, us: median, and 19 of 20 frames within\n", name);
    for (uint32_t s = 0; s < stepCount; ++s)
    {
        qsort(bench->steps[s], FRAMES, sizeof(double), Order);
        printf("  %-12s %8.0f %8.0f\n", kSteps[s], bench->steps[s][FRAMES / 2],
               bench->steps[s][FRAMES * 19 / 20]);
    }
}

int main(void)
{
    Bench* bench = &s_bench;
    mrhiFeatures features = {.timestampQuery = true};
    int opened = SampleOpen(&bench->sample, &features);
    if (opened != 0)
    {
        return opened;
    }
    mrhiAdapterInfo info = {0};
    Check(bench, mrhiAdapter_GetInfo(bench->sample.instance, bench->sample.adapter, &info),
          "the adapter's facts");
    printf("# %.*s\n", (int)info.nameLength, info.name);
    Make(bench);
    double period = 0.0;
    Check(bench, mrhiDevice_GetTimestampPeriod(bench->sample.device, &period),
          "the timestamps' period");
    Time(bench, &s_frame, period, 0.0, "one after the other");
    Time(bench, &s_frame, period, RATE, "60 a second");
    bench->alike = true;
    Time(bench, &s_frame, period, 0.0, "one after the other, its tables alike");
    return SampleClose(&bench->sample);
}
