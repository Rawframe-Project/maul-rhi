// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Pipelines the program has built (mrhi_buildByProgram) on a test driver
// device: pending and unanswered until built, on whatever thread; built
// once; refused where none waits; destroyed before, while and after they
// are built, with or without their shader; a device that is lost, or asked
// to go while a thread builds; and a driver that compiles by itself, whose
// answer the core holds back. The suite wraps the device's driver, so that
// a build waits inside until the suite lets it go. The test driver holds
// what a build is given to the rules it held the creation to, so a copy
// that lost something traps.

#include "device_core.h"
#include "test_container.h"
#include "test_device_setup.h"
#include "test_threads.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/pipeline.h"

#include <stdatomic.h>
#include <string.h>

// The device's own driver calls behind the wrapped ones, a table of the
// suite's, and whether builds wait and one has begun.
static const mrhiDeviceDriverVtable* s_inner;
static mrhiDeviceDriverVtable s_wrapped;
static atomic_bool s_hold;
static atomic_uint s_begun;
static uint32_t s_shadersEnded;
static uint32_t s_pipelinesEnded;

static mrhiResult HeldBuild(void* self, uint64_t handle, const mrhiDriverComputePipeline* compute,
                            const mrhiDriverGraphicsPipeline* graphics)
{
    atomic_fetch_add(&s_begun, 1);
    while (atomic_load(&s_hold))
    {
        TestThreadYield();
    }
    return s_inner->buildPipeline(self, handle, compute, graphics);
}

// A driver that compiles by itself: it starts the pipeline as any other,
// and has nothing to do for its build.
static mrhiResult StartAnyway(void* self, const mrhiDriverComputePipeline* pipeline, uint64_t tag,
                              uint64_t* handleOut)
{
    mrhiDriverComputePipeline at = *pipeline;
    at.byProgram = false;
    return s_inner->createComputePipeline(self, &at, tag, handleOut);
}

static mrhiResult NothingToBuild(void* self, uint64_t handle,
                                 const mrhiDriverComputePipeline* compute,
                                 const mrhiDriverGraphicsPipeline* graphics)
{
    (void)self;
    (void)handle;
    (void)compute;
    (void)graphics;
    return mrhi_empty;
}

static void EndShader(void* self, uint64_t handle)
{
    ++s_shadersEnded;
    s_inner->destroyShader(self, handle);
}

static void EndPipeline(void* self, uint64_t handle)
{
    ++s_pipelinesEnded;
    s_inner->destroyPipeline(self, handle);
}

static mrhiDevice* Open(uint32_t pipelines)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.budgets.pipelines = pipelines;
    def.budgets.notifications = 128;
    mrhiDevice* device = OpenWith(def, true);
    s_inner = device->driver.vtable;
    s_wrapped = *s_inner;
    s_wrapped.buildPipeline = HeldBuild;
    s_wrapped.destroyShader = EndShader;
    s_wrapped.destroyPipeline = EndPipeline;
    device->driver.vtable = &s_wrapped;
    atomic_store(&s_hold, false);
    atomic_store(&s_begun, 0);
    s_shadersEnded = 0;
    s_pipelinesEnded = 0;
    return device;
}

static mrhiShaderId Shader(mrhiDevice* device)
{
    Reset();
    Assemble();
    mrhiShaderDef def = mrhiDefaultShaderDef();
    def.bytes = s_container;
    def.byteCount = s_size;
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "the shader");
    return shader;
}

// Creates a pipeline to build, from memory that is overwritten before the
// call's caller sees it: a build reads none of the def's.
static mrhiComputePipelineId Create(mrhiDevice* device, mrhiShaderId shader,
                                    mrhiRequestId* requestOut)
{
    char label[] = "built later";
    char entry[] = "cs";
    mrhiConstantValue constant = {.id = 7, .value = 0.5};
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    CHECK(def.build == mrhi_buildAtCreation, "the creation builds unless told otherwise");
    def.shader = shader;
    def.entry = entry;
    def.entryLength = 2;
    def.label = label;
    def.labelLength = sizeof(label) - 1;
    def.constants = &constant;
    def.constantCount = 1;
    def.build = mrhi_buildByProgram;
    mrhiComputePipelineId pipeline = {0};
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, requestOut) == mrhi_success,
          "a pipeline to build");
    memset(label, 0xff, sizeof(label));
    memset(entry, 0xff, sizeof(entry));
    constant = (mrhiConstantValue){.id = UINT32_MAX, .value = -1.0};
    return pipeline;
}

static bool Answered(mrhiDevice* device, mrhiRequestId request, mrhiResult outcome)
{
    mrhiDeviceNotification record = {0};
    return mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
           record.kind == mrhi_devicePipelineReady && record.request.index1 == request.index1 &&
           record.outcome == outcome;
}

static bool Quiet(mrhiDevice* device)
{
    mrhiDeviceNotification record = {0};
    return mrhiDevice_TakeNotification(device, &record) == mrhi_empty;
}

// Whether a pass takes the pipeline, in a frame of its own.
static mrhiResult Set(mrhiDevice* device, mrhiComputePipelineId pipeline)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiAddPass(device, &def, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success,
          "a pass");
    mrhiResult status = mrhiPass_SetComputePipeline(device, pass, pipeline);
    mrhiRequestId token = {0};
    CHECK(mrhiPass_End(device, pass) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiDevice_WaitNotification(device, UINT64_MAX) == mrhi_success,
          "submitted");
    mrhiDeviceNotification record = {0};
    CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind != mrhi_devicePipelineReady,
          "the frame's end alone");
    return status;
}

// A thread that builds one pipeline.
typedef struct Builder
{
    mrhiDevice* device;
    mrhiComputePipelineId pipeline;
    mrhiResult status;
    TestWork work;
    TestThread thread;
} Builder;

static void RunBuild(void* given)
{
    Builder* builder = given;
    builder->status = mrhiComputePipeline_Build(builder->device, builder->pipeline);
}

static void StartBuild(Builder* builder, mrhiDevice* device, mrhiComputePipelineId pipeline)
{
    *builder = (Builder){.device = device, .pipeline = pipeline};
    builder->work = (TestWork){.run = RunBuild, .given = builder};
    (void)TestThreadStart(&builder->thread, &builder->work);
}

// Starts a build that waits inside the driver.
static void StartHeld(Builder* builder, mrhiDevice* device, mrhiComputePipelineId pipeline)
{
    atomic_store(&s_hold, true);
    uint32_t begun = atomic_load(&s_begun);
    StartBuild(builder, device, pipeline);
    while (atomic_load(&s_begun) == begun)
    {
        TestThreadYield();
    }
}

static void EndHeld(Builder* builder)
{
    atomic_store(&s_hold, false);
    TestThreadJoin(builder->thread);
    CHECK(builder->status == mrhi_success, "the build returns");
}

static void TestBuild(void)
{
    mrhiDevice* device = Open(4);
    mrhiShaderId shader = Shader(device);
    mrhiRequestId request = {0};
    mrhiComputePipelineId pipeline = Create(device, shader, &request);
    CHECK(Quiet(device) && mrhiDevice_WaitNotification(device, 0) == mrhi_timeout,
          "pending until it is built");
    CHECK(Set(device, pipeline) == mrhi_errorState, "and not usable");
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_success, "built");
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_errorState, "once");
    CHECK(Answered(device, request, mrhi_success) && Quiet(device), "answered ready, once");
    CHECK(Set(device, pipeline) == mrhi_success, "and usable");
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_errorState, "still once");
    // One its creation compiled waits for no build.
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId other = {0};
    CHECK(mrhiCreateComputePipeline(device, &def, &other, &request) == mrhi_success &&
              mrhiComputePipeline_Build(device, other) == mrhi_errorState,
          "nothing to build");
    CHECK(Answered(device, request, mrhi_success), "answered as ever");
    // Ids that name none.
    CHECK(mrhiComputePipeline_Build(nullptr, pipeline) == mrhi_errorInvalid, "no device");
    CHECK(mrhiComputePipeline_Build(device, (mrhiComputePipelineId){0}) == mrhi_errorStale &&
              mrhiComputePipeline_Build(device, (mrhiComputePipelineId){5, 1}) == mrhi_errorStale &&
              mrhiComputePipeline_Build(device, (mrhiComputePipelineId){4, 1}) == mrhi_errorStale &&
              mrhiComputePipeline_Build(
                  device, (mrhiComputePipelineId){pipeline.index1, pipeline.generation + 2}) ==
                  mrhi_errorStale &&
              mrhiGraphicsPipeline_Build(
                  device, (mrhiGraphicsPipelineId){pipeline.index1, pipeline.generation}) ==
                  mrhi_errorStale,
          "stale ids, and one of the other kind");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "none of it misuse");
    def.build = 2;
    CHECK(mrhiCreateComputePipeline(device, &def, &other, &request) == mrhi_errorInvalid &&
              mrhiDevice_GetMisuse(device) == 1,
          "a build no one knows");
    mrhiGraphicsPipelineDef drawn = mrhiDefaultGraphicsPipelineDef();
    drawn.shader = shader;
    drawn.build = 2;
    mrhiGraphicsPipelineId third = {0};
    CHECK(mrhiCreateGraphicsPipeline(device, &drawn, &third, &request) == mrhi_errorInvalid &&
              mrhiDevice_GetMisuse(device) == 2,
          "nor in a graphics pipeline");
    Close(device);
}

static void TestFailure(void)
{
    s_adapter.pipelineOutcome = mrhi_errorPlatform;
    mrhiDevice* device = Open(2);
    mrhiRequestId request = {0};
    mrhiComputePipelineId pipeline = Create(device, Shader(device), &request);
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_success, "built");
    CHECK(Answered(device, request, mrhi_errorPlatform), "its failure in the queue");
    CHECK(Set(device, pipeline) == mrhi_errorState, "not usable");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success, "destroyed");
    Close(device);
}

// Destroyed before any build, or built and not yet answered: the answer is
// stale, and the slot free for the next at once.
static void TestDestroyed(void)
{
    mrhiDevice* device = Open(1);
    mrhiShaderId shader = Shader(device);
    for (int built = 0; built < 2; ++built)
    {
        mrhiRequestId request = {0};
        mrhiComputePipelineId pipeline = Create(device, shader, &request);
        CHECK(built == 0 || mrhiComputePipeline_Build(device, pipeline) == mrhi_success, "built");
        CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success, "destroyed");
        CHECK(s_pipelinesEnded == (uint32_t)built + 1, "the driver's with it");
        CHECK(Answered(device, request, mrhi_errorStale) && Quiet(device), "answered stale, once");
        CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_errorStale, "nothing to build");
    }
    // The shader's object stays until the last pipeline that reads it was
    // built or destroyed.
    mrhiRequestId request = {0};
    mrhiComputePipelineId pipeline = Create(device, shader, &request);
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success && s_shadersEnded == 0,
          "the shader's id ends, its object stays");
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_success &&
              Answered(device, request, mrhi_success) && s_shadersEnded == 1,
          "built from it, and then it goes");
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success, "destroyed");
    // A device goes with one waiting whose shader has ended.
    shader = Shader(device);
    (void)Create(device, shader, &request);
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "ended");
    Close(device);
    CHECK(s_shadersEnded == 2, "its object with the device");
}

// While a thread builds: the device records and submits, the pipeline and
// its shader are destroyed, and the device itself refuses to go.
static void TestWhileBuilding(void)
{
    mrhiDevice* device = Open(1);
    mrhiShaderId shader = Shader(device);
    mrhiRequestId request = {0};
    mrhiComputePipelineId pipeline = Create(device, shader, &request);
    Builder builder;
    StartHeld(&builder, device, pipeline);
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_errorState, "one thread builds it");
    CHECK(Set(device, pipeline) == mrhi_errorState, "a frame meanwhile");
    mrhiDestroyDevice(device);
    CHECK(mrhiDevice_GetMisuse(device) == 1, "the device stays, and says so");
    CHECK(mrhiDestroyShader(device, shader) == mrhi_success &&
              mrhiDestroyComputePipeline(device, pipeline) == mrhi_success,
          "both destroyed");
    CHECK(Answered(device, request, mrhi_errorStale), "answered at once");
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_errorStale, "its id has ended");
    CHECK(s_pipelinesEnded == 0 && s_shadersEnded == 0, "their objects stay for the build");
    shader = Shader(device);
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_errorCapacity,
          "and so does its slot");
    mrhiDeviceObjects objects = {0};
    CHECK(mrhiDevice_GetObjects(device, &objects) == mrhi_success && objects.pipelines == 0 &&
              objects.shaders == 1,
          "which the program holds no more");
    EndHeld(&builder);
    CHECK(Quiet(device) && s_pipelinesEnded == 1 && s_shadersEnded == 1,
          "gone at the first look after it");
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success &&
              Answered(device, request, mrhi_success),
          "the slot taken again");
    Close(device);
}

// A device lost with one pipeline waiting and one being built: both are
// answered then, and nothing is answered again.
static void TestLost(void)
{
    mrhiDevice* device = Open(3);
    mrhiShaderId shader = Shader(device);
    mrhiRequestId requests[2] = {{0}};
    mrhiComputePipelineId waiting = Create(device, shader, &requests[0]);
    mrhiComputePipelineId building = Create(device, shader, &requests[1]);
    Builder builder;
    StartHeld(&builder, device, building);
    CHECK(mrhiDevice_SimulateLoss(device) == mrhi_success, "lost");
    uint32_t answered = 0;
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        answered +=
            record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_errorDeviceLost ? 1
                                                                                              : 0;
    }
    CHECK(answered == 2, "both answered lost");
    CHECK(mrhiComputePipeline_Build(device, waiting) == mrhi_errorState, "none built any more");
    EndHeld(&builder);
    CHECK(Quiet(device), "the ended build says nothing");
    Close(device);
}

// A build that finds the device lost loses it, as a call of the device's
// own would: the notice first, then the pipelines. So does one whose
// pipeline was destroyed meanwhile.
static void TestLostByBuild(void)
{
    for (int destroyed = 0; destroyed < 2; ++destroyed)
    {
        s_adapter.pipelineOutcome = mrhi_errorDeviceLost;
        mrhiDevice* device = Open(2);
        mrhiShaderId shader = Shader(device);
        mrhiRequestId requests[2] = {{0}};
        mrhiComputePipelineId pipeline = Create(device, shader, &requests[0]);
        (void)Create(device, shader, &requests[1]);
        Builder builder;
        StartHeld(&builder, device, pipeline);
        if (destroyed != 0)
        {
            CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
                      Answered(device, requests[0], mrhi_errorStale),
                  "destroyed while it is built");
        }
        EndHeld(&builder);
        mrhiDeviceNotification record = {0};
        CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
                  record.kind == mrhi_deviceLostNotice,
              "the loss first");
        CHECK(destroyed != 0 || Answered(device, requests[0], mrhi_errorDeviceLost),
              "then the pipeline built");
        CHECK(Answered(device, requests[1], mrhi_errorDeviceLost) && Quiet(device),
              "and the one that waits, once each");
        mrhiFrameDef frame = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_errorDeviceLost, "the device is lost");
        Close(device);
    }
}

// A driver that compiles by itself: its answer waits for the build, which
// may come before it or after.
static void TestDriversOwn(void)
{
    mrhiDevice* device = Open(4);
    s_wrapped.createComputePipeline = StartAnyway;
    s_wrapped.buildPipeline = NothingToBuild;
    mrhiShaderId shader = Shader(device);
    mrhiRequestId request = {0};
    mrhiComputePipelineId pipeline = Create(device, shader, &request);
    CHECK(Quiet(device) && Set(device, pipeline) == mrhi_errorState, "held back");
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_success &&
              Answered(device, request, mrhi_success) && Quiet(device),
          "answered with the build");
    pipeline = Create(device, shader, &request);
    CHECK(mrhiComputePipeline_Build(device, pipeline) == mrhi_success &&
              Answered(device, request, mrhi_success) && Set(device, pipeline) == mrhi_success,
          "the build first");
    pipeline = Create(device, shader, &request);
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              Answered(device, request, mrhi_errorStale) && Quiet(device),
          "destroyed between");
    Close(device);
}

// Threads that build side by side while the device runs frames, takes
// answers and destroys what was built: each pipeline answered once.
static void TestManyThreads(void)
{
    enum
    {
        THREADS = 4,
        ROUNDS = 16
    };
    mrhiDevice* device = Open(THREADS);
    mrhiShaderId shader = Shader(device);
    for (int round = 0; round < ROUNDS; ++round)
    {
        Builder builders[THREADS];
        mrhiRequestId requests[THREADS] = {{0}};
        mrhiComputePipelineId pipelines[THREADS];
        for (uint32_t i = 0; i < THREADS; ++i)
        {
            pipelines[i] = Create(device, shader, &requests[i]);
        }
        for (uint32_t i = 0; i < THREADS; ++i)
        {
            StartBuild(&builders[i], device, pipelines[i]);
        }
        uint32_t ready = 0;
        while (ready < THREADS)
        {
            mrhiDeviceNotification record;
            if (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
            {
                CHECK(record.outcome == mrhi_success, "each built");
                ++ready;
            }
            TestThreadYield();
        }
        for (uint32_t i = 0; i < THREADS; ++i)
        {
            CHECK(mrhiDestroyComputePipeline(device, pipelines[i]) == mrhi_success, "destroyed");
            TestThreadJoin(builders[i].thread);
            CHECK(builders[i].status == mrhi_success, "the build returned");
        }
        CHECK(Quiet(device), "each answered once");
    }
    Close(device);
}

int main(void)
{
    ResetAdapter();
    TestBuild();
    TestFailure();
    TestDestroyed();
    TestWhileBuilding();
    TestLost();
    TestLostByBuild();
    TestDriversOwn();
    TestManyThreads();
    return s_failures == 0 ? 0 : 1;
}
