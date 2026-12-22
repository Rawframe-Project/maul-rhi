// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The CPU cost of the library on the build's native driver: per draw
// recorded, per pass declared and
// recorded, the compile of a fixed frame, a pass that declares many
// buffers, its frame's compile and its buffers' binding, and a frame's
// start to its submission; then what zeroing a new buffer of 1 MiB, 64 MiB and 1 GiB
// adds to a frame, from its submission to its end; each the best of five
// runs. Then, exactly, the bytes an
// instance and a device with the default defs take from their
// allocators. Given a baseline file, an earlier run's output on the same
// machine, it prints each number's ratio to the recorded one as well. Skipped where
// there is no adapter.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "bench_clock.h"
#include "harness.h"

#include "shaders/triangle_container.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The draws one frame records, and the passes of the pass frame.
#define DRAWS  10000
#define PASSES 200
// The buffers each pass of the wide frame reads, and its passes.
#define WIDE        1000
#define WIDE_PASSES 4
#define RUNS        5

// The sizes of new buffers whose zeroing is timed.
#define ZERO_SIZES 3

// The width of a result's name, as printed and as read back.
#define NAME_WIDTH 32

// The baseline's lines, read whole.
static char s_baseline[16384];

// The value the baseline records for a name, or 0.
static double Recorded(const char* name)
{
    for (const char* line = s_baseline; *line != '\0';)
    {
        const char* end = strchr(line, '\n');
        size_t length = end != nullptr ? (size_t)(end - line) : strlen(line);
        size_t named = strlen(name);
        if (line[0] != '#' && length > NAME_WIDTH && strncmp(line, name, named) == 0 &&
            line[named] == ' ')
        {
            return strtod(line + NAME_WIDTH, nullptr);
        }
        line += length + (end != nullptr ? 1 : 0);
    }
    return 0.0;
}

// Prints a result, and its ratio to the baseline's where it has one.
static void Report(const char* name, double value, const char* unit)
{
    double recorded = Recorded(name);
    if (recorded > 0.0)
    {
        printf("%-*s %12.1f %-6s (%.2fx the baseline)\n", NAME_WIDTH, name, value, unit,
               value / recorded);
    }
    else
    {
        printf("%-*s %12.1f %s\n", NAME_WIDTH, name, value, unit);
    }
}

static mrhiGraphicsPipelineId MakePipeline(Sample* sample)
{
    mrhiShaderId shader = SampleShader(sample, s_triangleContainer, sizeof(s_triangleContainer));
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = shader;
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    return SampleGraphics(sample, &def);
}

// One frame of DRAWS draws into a declared target, each with its own
// root block: the seconds the draws' recording took, and the frame's
// from its start to its submission.
static void DrawFrame(Sample* sample, mrhiGraphicsPipelineId pipeline, double* drawsOut,
                      double* frameOut)
{
    mrhiDevice* device = sample->device;
    double start = BenchSeconds();
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 64;
    targetDef.height = 64;
    mrhiResourceId target = {0};
    mrhiPassDef drawDef = mrhiDefaultPassDef();
    mrhiPassId draw = {0};
    bool ready = mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                 mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success;
    drawDef.colorTargets[0] = (mrhiColorTarget){
        .resource = target,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
    };
    drawDef.colorTargetCount = 1;
    drawDef.neverCull = true;
    ready = ready && mrhiAddPass(device, &drawDef, &draw) == mrhi_success &&
            mrhiDevice_CompileFrame(device) == mrhi_success &&
            mrhiPass_Begin(device, draw) == mrhi_success &&
            mrhiPass_SetGraphicsPipeline(device, draw, pipeline) == mrhi_success;
    double drawing = BenchSeconds();
    for (uint32_t i = 0; i < DRAWS && ready; ++i)
    {
        const float color[4] = {(float)(i % 7) / 7.0f, 0.5f, 0.25f, 1.0f};
        ready = mrhiPass_SetRootBlock(device, draw, 0, color, sizeof(color)) == mrhi_success &&
                mrhiPass_Draw(device, draw, 3, 1, 0, 0) == mrhi_success;
    }
    double drawn = BenchSeconds();
    mrhiRequestId token = {0};
    ready = ready && mrhiPass_End(device, draw) == mrhi_success &&
            mrhiDevice_SubmitFrame(device, &token) == mrhi_success;
    double submitted = BenchSeconds();
    SampleCheck(sample, ready && SampleWait(sample, token), "the draw frame");
    *drawsOut = drawn - drawing;
    *frameOut = submitted - start;
}

// One frame of PASSES transfer passes: the first writes a buffer, and
// each after it copies the one before it wrote into its own. The
// seconds from the frame's start to its submission, and the compile's.
static void PassFrame(Sample* sample, double* passesOut, double* compileOut)
{
    mrhiDevice* device = sample->device;
    double start = BenchSeconds();
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 256;
    static mrhiResourceId buffers[PASSES];
    static mrhiPassId passes[PASSES];
    bool ready = mrhiDevice_BeginFrame(device, &frame) == mrhi_success;
    for (uint32_t i = 0; i < PASSES && ready; ++i)
    {
        ready = mrhiDeclareBuffer(device, &bufferDef, &buffers[i]) == mrhi_success;
    }
    for (uint32_t i = 0; i < PASSES && ready; ++i)
    {
        const mrhiAccess accesses[2] = {
            {.resource = buffers[i], .kind = mrhi_accessCopyDestination},
            {.resource = buffers[i == 0 ? 0 : i - 1], .kind = mrhi_accessCopySource},
        };
        mrhiPassDef def = mrhiDefaultPassDef();
        def.passClass = mrhi_passTransfer;
        def.accesses = accesses;
        def.accessCount = i == 0 ? 1 : 2;
        def.neverCull = i + 1 == PASSES;
        ready = mrhiAddPass(device, &def, &passes[i]) == mrhi_success;
    }
    double compiling = BenchSeconds();
    ready = ready && mrhiDevice_CompileFrame(device) == mrhi_success;
    double compiled = BenchSeconds();
    static const uint8_t bytes[16] = {1, 2, 3, 4};
    for (uint32_t i = 0; i < PASSES && ready; ++i)
    {
        ready =
            mrhiPass_Begin(device, passes[i]) == mrhi_success &&
            (i == 0 ? mrhiPass_WriteBuffer(device, passes[i], buffers[0], 0, bytes, sizeof(bytes))
                    : mrhiPass_CopyBuffer(device, passes[i], buffers[i - 1], 0, buffers[i], 0,
                                          sizeof(bytes))) == mrhi_success &&
            mrhiPass_End(device, passes[i]) == mrhi_success;
    }
    mrhiRequestId token = {0};
    ready = ready && mrhiDevice_SubmitFrame(device, &token) == mrhi_success;
    double submitted = BenchSeconds();
    SampleCheck(sample, ready && SampleWait(sample, token), "the pass frame");
    *passesOut = submitted - start;
    *compileOut = compiled - compiling;
}

// Makes the wide frame's buffers.
static bool MakeWide(Sample* sample, mrhiBufferId* buffers)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    def.usage = mrhi_bufferVertex;
    bool made = true;
    for (uint32_t i = 0; i < WIDE && made; ++i)
    {
        made = mrhiCreateBuffer(sample->device, &def, &buffers[i]) == mrhi_success;
    }
    return made;
}

// One frame of WIDE_PASSES render passes, each reading the same WIDE
// buffers and binding each once: the seconds adding the passes took, the
// compile's, and the bindings'.
static void WideFrame(Sample* sample, const mrhiBufferId* buffers, double* addOut,
                      double* compileOut, double* bindOut)
{
    mrhiDevice* device = sample->device;
    static mrhiAccess accesses[WIDE];
    mrhiPassId passes[WIDE_PASSES];
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 64;
    targetDef.height = 64;
    mrhiResourceId target = {0};
    bool ready = mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                 mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success;
    for (uint32_t i = 0; i < WIDE && ready; ++i)
    {
        accesses[i] = (mrhiAccess){.kind = mrhi_accessVertex};
        ready = mrhiImportBuffer(device, buffers[i], &accesses[i].resource) == mrhi_success;
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = mrhi_loadClear};
    def.colorTargetCount = 1;
    def.accesses = accesses;
    def.accessCount = WIDE;
    def.neverCull = true;
    double adding = BenchSeconds();
    for (uint32_t p = 0; p < WIDE_PASSES && ready; ++p)
    {
        ready = mrhiAddPass(device, &def, &passes[p]) == mrhi_success;
    }
    double added = BenchSeconds();
    ready = ready && mrhiDevice_CompileFrame(device) == mrhi_success;
    double compiled = BenchSeconds();
    for (uint32_t p = 0; p < WIDE_PASSES && ready; ++p)
    {
        ready = mrhiPass_Begin(device, passes[p]) == mrhi_success;
        for (uint32_t i = 0; i < WIDE && ready; ++i)
        {
            ready = mrhiPass_SetVertexBuffer(device, passes[p], 0, accesses[i].resource, 0,
                                             MRHI_WHOLE_SIZE) == mrhi_success;
        }
        ready = ready && mrhiPass_End(device, passes[p]) == mrhi_success;
    }
    double bound = BenchSeconds();
    mrhiRequestId token = {0};
    ready = ready && mrhiDevice_SubmitFrame(device, &token) == mrhi_success;
    SampleCheck(sample, ready && SampleWait(sample, token), "the wide frame");
    *addOut = added - adding;
    *compileOut = compiled - added;
    *bindOut = bound - compiled;
}

// Times the wide frame, the best of RUNS.
static void WideTimes(Sample* sample)
{
    static mrhiBufferId buffers[WIDE];
    SampleCheck(sample, MakeWide(sample, buffers), "the wide frame's buffers");
    double add = 1e9;
    double compile = 1e9;
    double bind = 1e9;
    for (int run = 0; run < RUNS && sample->failures == 0; ++run)
    {
        double a = 0.0;
        double b = 0.0;
        double c = 0.0;
        WideFrame(sample, buffers, &a, &b, &c);
        add = a < add ? a : add;
        compile = b < compile ? b : compile;
        bind = c < bind ? c : bind;
    }
    for (uint32_t i = 0; i < WIDE; ++i)
    {
        SampleCheck(sample, mrhiDestroyBuffer(sample->device, buffers[i]) == mrhi_success,
                    "a wide frame's buffer destroyed");
    }
    if (sample->failures == 0)
    {
        Report("pass of 1000 uses, declared", add * 1e6 / WIDE_PASSES, "us");
        Report("compile, 4 passes of 1000 uses", compile * 1e6, "us");
        Report("vertex buffer bound, of 1000", bind * 1e9 / (WIDE * WIDE_PASSES), "ns");
    }
}

// The seconds from submitting a frame that imports a new buffer of the
// size given, and does nothing else, to its end, less the same frame's
// once the buffer is no longer new: what the library's clear of it
// costs. False where the device refuses such a buffer.
static bool ZeroFrame(Sample* sample, uint64_t bytes, double* zeroOut)
{
    mrhiDevice* device = sample->device;
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = bytes;
    def.usage = mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    if (mrhiCreateBuffer(device, &def, &buffer) != mrhi_success)
    {
        return false;
    }
    double took[2] = {0.0, 0.0};
    for (int i = 0; i < 2; ++i)
    {
        mrhiFrameDef frame = mrhiDefaultFrameDef();
        mrhiResourceId resource = {0};
        mrhiRequestId token = {0};
        bool ready = mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
                     mrhiImportBuffer(device, buffer, &resource) == mrhi_success;
        double start = BenchSeconds();
        ready = ready && mrhiDevice_SubmitFrame(device, &token) == mrhi_success;
        SampleCheck(sample, ready && SampleWait(sample, token), "the zeroing frame");
        took[i] = BenchSeconds() - start;
    }
    SampleCheck(sample, mrhiDestroyBuffer(device, buffer) == mrhi_success, "the buffer destroyed");
    *zeroOut = took[0] - took[1];
    return true;
}

// Reopens the sample's device with the adapter's limits, which may allow
// larger buffers than the default's, and reports what zeroing a new
// buffer of each size costs.
static void ZeroTimes(Sample* sample)
{
    mrhiDestroyDevice(sample->device);
    sample->device = nullptr;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = sample->adapter;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    bool open =
        mrhiAdapter_GetLimits(sample->instance, sample->adapter, &def.limits) == mrhi_success &&
        mrhiCreateDevice(sample->instance, &def, &sample->device, &opened) == mrhi_success &&
        mrhiInstance_TakeNotification(sample->instance, &record) == mrhi_success &&
        record.outcome == mrhi_success;
    if (!SampleCheck(sample, open, "a device with the adapter's limits"))
    {
        return;
    }
    static const uint64_t sizes[ZERO_SIZES] = {UINT64_C(1) << 20, UINT64_C(64) << 20,
                                               UINT64_C(1) << 30};
    static const char* const names[ZERO_SIZES] = {
        "zero a new buffer, 1 MiB", "zero a new buffer, 64 MiB", "zero a new buffer, 1 GiB"};
    for (int i = 0; i < ZERO_SIZES; ++i)
    {
        double best = 1e9;
        bool made = true;
        for (int run = 0; run < RUNS && made && sample->failures == 0; ++run)
        {
            double took = 0.0;
            made = ZeroFrame(sample, sizes[i], &took);
            best = took < best ? took : best;
        }
        if (made)
        {
            Report(names[i], best * 1e6, "us");
        }
        else
        {
            printf("%-*s refused by the device\n", NAME_WIDTH, names[i]);
        }
    }
}

// The bytes an allocator has handed out and not taken back.
typedef struct Counted
{
    size_t live;
} Counted;

// Memory with its size and offset before it, so that free needs no
// platform's aligned allocation.
static void* CountedAlloc(size_t size, size_t alignment, void* context)
{
    size_t head = alignment > sizeof(size_t) * 2 ? alignment : sizeof(size_t) * 2;
    unsigned char* block = malloc(size + head + alignment);
    if (block == nullptr)
    {
        return nullptr;
    }
    uintptr_t at = ((uintptr_t)block + head + alignment - 1) & ~(uintptr_t)(alignment - 1);
    unsigned char* memory = (unsigned char*)at;
    size_t offset = (size_t)(memory - block);
    memcpy(memory - sizeof(size_t) * 2, &offset, sizeof(size_t));
    ((Counted*)context)->live += size;
    return memory;
}

static void CountedFree(void* memory, size_t size, size_t alignment, void* context)
{
    (void)alignment;
    if (memory == nullptr)
    {
        return;
    }
    size_t offset = 0;
    memcpy(&offset, (unsigned char*)memory - sizeof(size_t) * 2, sizeof(size_t));
    ((Counted*)context)->live -= size;
    free((unsigned char*)memory - offset);
}

// The bytes an instance and a device with the default defs take, on the
// first adapter: false where either cannot be made.
static bool Footprint(size_t* instanceOut, size_t* deviceOut)
{
    static Counted instanceBytes;
    static Counted deviceBytes;
    mrhiInstanceDef instanceDef = mrhiDefaultInstanceDef();
    instanceDef.allocator = (mrhiAllocator){CountedAlloc, CountedFree, &instanceBytes};
    mrhiInstance* instance = nullptr;
    if (mrhiCreateInstance(&instanceDef, &instance) != mrhi_success)
    {
        return false;
    }
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    bool found = mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
                 mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                 mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success &&
                 count >= 1;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    deviceDef.allocator = (mrhiAllocator){CountedAlloc, CountedFree, &deviceBytes};
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    found = found && mrhiCreateDevice(instance, &deviceDef, &device, &opened) == mrhi_success &&
            mrhiInstance_TakeNotification(instance, &record) == mrhi_success;
    *instanceOut = instanceBytes.live;
    *deviceOut = deviceBytes.live;
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    return found;
}

int main(int argc, char** argv)
{
    if (argc > 1)
    {
        FILE* file = fopen(argv[1], "rb");
        size_t read = file != nullptr ? fread(s_baseline, 1, sizeof(s_baseline) - 1, file) : 0;
        s_baseline[read] = '\0';
        if (file != nullptr)
        {
            fclose(file);
        }
    }
    Sample sample;
    int opened = SampleOpen(&sample, nullptr);
    if (opened != 0)
    {
        printf("skip: no adapter\n");
        return opened == SAMPLE_SKIPPED ? 0 : opened;
    }
    mrhiAdapterInfo info;
    if (mrhiAdapter_GetInfo(sample.instance, sample.adapter, &info) == mrhi_success)
    {
        printf("# %.*s, best of %d runs\n", (int)info.nameLength, info.name, RUNS);
    }
    mrhiGraphicsPipelineId pipeline = MakePipeline(&sample);
    double draws = 1e9;
    double drawFrame = 1e9;
    double passes = 1e9;
    double compile = 1e9;
    for (int run = 0; run < RUNS && sample.failures == 0; ++run)
    {
        double a = 0.0;
        double b = 0.0;
        DrawFrame(&sample, pipeline, &a, &b);
        draws = a < draws ? a : draws;
        drawFrame = b < drawFrame ? b : drawFrame;
        PassFrame(&sample, &a, &b);
        passes = a < passes ? a : passes;
        compile = b < compile ? b : compile;
    }
    if (sample.failures == 0)
    {
        Report("draw, recorded", draws * 1e9 / DRAWS, "ns");
        Report("draw frame, start to submit", drawFrame * 1e6, "us");
        Report("pass, declared and recorded", passes * 1e9 / PASSES, "ns");
        Report("compile, 200 chained passes", compile * 1e6, "us");
        WideTimes(&sample);
        ZeroTimes(&sample);
    }
    int status = SampleClose(&sample);
    size_t instanceBytes = 0;
    size_t deviceBytes = 0;
    if (status == 0 && Footprint(&instanceBytes, &deviceBytes))
    {
        Report("instance, default def", (double)instanceBytes, "bytes");
        Report("device, default def", (double)deviceBytes, "bytes");
    }
    return status;
}
