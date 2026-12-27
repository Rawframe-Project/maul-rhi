// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The D3D12 driver on a graphics card whose own driver refuses the
// library's two compute programs, as one may with E_OUTOFMEMORY: the suite
// wraps the device's CreateComputePipelineState, patching the runtime's
// table in this process, and puts it back at the end. A device opens and
// runs frames without asking for either program. Each comes with the first
// pipeline that may need it, which is made though the program is refused,
// once for a device and never in a frame, and by the thread that builds the
// pipeline. A frame of indirect dispatches,
// whose counts one of them checks, or of indirect draws whose vertex shader
// reads the vertex's number, whose arguments the other writes, is then
// refused for capacity each time, with a diagnostic that says why, and the
// frames after it run. Under the debug layer, whose errors fail the suite.
// Skipped where there is no D3D12 adapter, unless MAUL_RHI_REQUIRE_D3D12 is
// set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "d3d12_debug.h"
#include "guarded_run.h"
#include "test_harness.h"
#include "test_threads.h"

#include "maul-rhi/d3d12.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "maul-rhi/shader.h"
#include "shaders/triangle_container.h"

#include <directx/d3d12.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

typedef HRESULT(STDMETHODCALLTYPE* MakeFn)(ID3D12Device*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*,
                                           REFIID, void**);

static ID3D12DeviceVtbl* s_table;
static MakeFn s_make;
// The bytes of the library's guard of dispatches and of its writer of draws'
// arguments, which tell them from the suite's programs and from those Windows
// itself asks for as a device opens; and of the program last asked for.
typedef enum Kernel
{
    Guard,
    Writer,
    KernelCount,
} Kernel;
static size_t s_kernels[KernelCount];
static size_t s_lastBytes;
// The compute programs asked of D3D12, the library's two among them, and
// those two made; whether it refuses them, or makes them slowly.
static volatile LONG s_programs;
static volatile LONG s_asked;
static volatile LONG s_made;
static bool s_refusing;
static bool s_slow;

static HRESULT STDMETHODCALLTYPE Make(ID3D12Device* device,
                                      const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, REFIID riid,
                                      void** out)
{
    size_t bytes = desc->CS.BytecodeLength;
    (void)InterlockedIncrement(&s_programs);
    if (bytes != s_kernels[Guard] && bytes != s_kernels[Writer])
    {
        if (!s_slow)
        {
            s_lastBytes = bytes;
        }
        return s_make(device, desc, riid, out);
    }
    (void)InterlockedIncrement(&s_asked);
    if (s_refusing)
    {
        *out = nullptr;
        return E_OUTOFMEMORY;
    }
    if (s_slow)
    {
        // A build that does not wait for the program is seen by its early
        // end; one that waits passes however long this takes.
        Sleep(200); // hygiene: never fails a build that waits
    }
    HRESULT result = s_make(device, desc, riid, out);
    (void)InterlockedIncrement(&s_made);
    return result;
}

static void Patch(void* entry, const void* value, size_t size)
{
    DWORD old = 0;
    CHECK(VirtualProtect(entry, size, PAGE_READWRITE, &old) != 0, "the table's page writable");
    memcpy(entry, value, size);
    CHECK(VirtualProtect(entry, size, old, &old) != 0, "the table's page as before");
}

static ID3D12DeviceVtbl* TableOf(mrhiDevice* device)
{
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiDevice_GetD3d12Device(device, &native, &queue) == mrhi_success, "the native objects");
    return native != nullptr ? (ID3D12DeviceVtbl*)((ID3D12Device*)native)->lpVtbl : nullptr;
}

static mrhiDevice* OpenDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.diagnostics = 8;
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    return device;
}

// Submits the compiled frame: refused for want of a program, which the
// device's next diagnostic says, or run to its end.
static void Submit(mrhiDevice* device, bool refused)
{
    mrhiRequestId token = {0};
    mrhiResult status = mrhiDevice_SubmitFrame(device, &token);
    mrhiDiagnostic said = {0};
    if (refused)
    {
        CHECK(status == mrhi_errorCapacity, "the frame refused");
        CHECK(mrhiDevice_TakeDiagnostic(device, &said) == mrhi_success &&
                  said.code == mrhi_diagnosticSubmitKernel,
              "a diagnostic says why");
    }
    else
    {
        CHECK(status == mrhi_success &&
                  mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
              "the frame finished");
    }
    CHECK(mrhiDevice_TakeDiagnostic(device, &said) != mrhi_success, "no other diagnostic");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
}

// A frame that clears a buffer, and so needs neither program.
static void CheckPlain(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success, "a buffer");
    const mrhiAccess use = RunAccess(buffer, mrhi_accessCopyDestination);
    mrhiPassId pass = RunPass(device, &use, 1);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_ClearBuffer(device, pass, buffer, 0, 256) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "cleared");
    Submit(device, false);
}

// Declares the arguments of one indirect dispatch or draw, and a pass that
// writes them.
static mrhiPassId DeclareArguments(mrhiDevice* device, mrhiResourceId* bufferOut)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 16;
    CHECK(mrhiDeclareBuffer(device, &def, bufferOut) == mrhi_success, "the arguments");
    const mrhiAccess use = RunAccess(*bufferOut, mrhi_accessCopyDestination);
    return RunPass(device, &use, 1);
}

static void WriteArguments(mrhiDevice* device, mrhiPassId pass, mrhiResourceId buffer)
{
    static const uint32_t kOnce[4] = {3, 1, 0, 0};
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_WriteBuffer(device, pass, buffer, 0, kOnce, sizeof(kOnce)) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "the arguments written");
}

// Whether a pipeline's answer came, a success.
static bool Ready(mrhiDevice* device)
{
    mrhiDeviceNotification record;
    return mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
           record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success;
}

// Frames with an indirect dispatch, whose counts the refused program
// checks: none may run without it.
static void CheckDispatchRefused(mrhiDevice* device)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_late_loadsContainer;
    shaderDef.byteCount = sizeof(s_late_loadsContainer);
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    s_asked = 0;
    CHECK(mrhiCreateShader(device, &shaderDef, &def.shader) == mrhi_success &&
              mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success &&
              Ready(device),
          "a compute pipeline, though the library's program is refused");
    CHECK(s_asked == 1, "the program asked for with the pipeline");
    for (uint32_t i = 0; i < 2; ++i)
    {
        mrhiFrameDef frame = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
        mrhiResourceId arguments = {0};
        mrhiPassId write = DeclareArguments(device, &arguments);
        mrhiBufferDef outputDef = mrhiDefaultBufferDef();
        outputDef.size = 256;
        mrhiResourceId output = {0};
        CHECK(mrhiDeclareBuffer(device, &outputDef, &output) == mrhi_success, "an output");
        const mrhiAccess uses[2] = {RunAccess(arguments, mrhi_accessIndirect),
                                    RunAccess(output, mrhi_accessStorageWrite)};
        mrhiPassId pass = RunPass(device, uses, 2);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
        WriteArguments(device, write, arguments);
        const mrhiBinding binding = {.slot = 0, .resource = output, .size = 32};
        CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
                  mrhiPass_SetComputePipeline(device, pass, pipeline) == mrhi_success &&
                  mrhiPass_SetBindings(device, pass, 0, &binding, 1) == mrhi_success &&
                  mrhiPass_DispatchIndirect(device, pass, arguments, 0) == mrhi_success &&
                  mrhiPass_End(device, pass) == mrhi_success,
              "dispatched");
        Submit(device, true);
        CHECK(s_asked == 1, "the program asked for once");
        CheckPlain(device);
    }
    CHECK(mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, def.shader) == mrhi_success,
          "destroyed");
}

// A frame with a direct draw, or an indirect one, of the triangle, whose
// vertex entry reads the vertex's number.
static void Draw(mrhiDevice* device, mrhiGraphicsPipelineId pipeline, bool indirect, bool refused)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame");
    mrhiResourceId arguments = {0};
    mrhiPassId write = DeclareArguments(device, &arguments);
    mrhiTextureDef targetDef = mrhiDefaultTextureDef();
    targetDef.format = mrhi_formatRgba8Unorm;
    targetDef.width = 8;
    targetDef.height = 8;
    mrhiResourceId target = {0};
    CHECK(mrhiDeclareTexture(device, &targetDef, &target) == mrhi_success, "a target");
    const mrhiAccess use = RunAccess(arguments, mrhi_accessIndirect);
    mrhiPassDef passDef = mrhiDefaultPassDef();
    passDef.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = mrhi_loadClear};
    passDef.colorTargetCount = 1;
    passDef.accesses = &use;
    passDef.accessCount = 1;
    passDef.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "a pass that draws");
    WriteArguments(device, write, arguments);
    static const float kRed[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_SetGraphicsPipeline(device, pass, pipeline) == mrhi_success &&
              mrhiPass_SetRootBlock(device, pass, 0, kRed, sizeof(kRed)) == mrhi_success &&
              (indirect ? mrhiPass_DrawIndirect(device, pass, arguments, 0)
                        : mrhiPass_Draw(device, pass, 3, 1, 0, 0)) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "drawn");
    Submit(device, refused);
}

static void CheckDraws(mrhiDevice* device, bool refused)
{
    s_programs = 0;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_triangleContainer;
    shaderDef.byteCount = sizeof(s_triangleContainer);
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    def.colorTargetCount = 1;
    mrhiGraphicsPipelineId pipeline = {0};
    mrhiRequestId request = {0};
    CHECK(mrhiCreateShader(device, &shaderDef, &def.shader) == mrhi_success &&
              mrhiCreateGraphicsPipeline(device, &def, &pipeline, &request) == mrhi_success &&
              Ready(device),
          "a graphics pipeline");
    CHECK(s_programs == 1, "the program asked for with the pipeline");
    for (uint32_t i = 0; i < 2; ++i)
    {
        Draw(device, pipeline, true, refused);
        CHECK(s_programs == 1, "the program asked for once");
        Draw(device, pipeline, false, false);
    }
    CHECK(mrhiDestroyGraphicsPipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, def.shader) == mrhi_success,
          "destroyed");
}

// The programs asked for until the run's frame, after which the count
// starts again.
static LONG s_before;

static void ClearPrograms(void)
{
    s_before = s_programs;
    s_programs = 0;
}

// A pipeline a thread builds, and whether the library's program was made
// when its build returned.
typedef struct Builder
{
    mrhiDevice* device;
    mrhiComputePipelineId pipeline;
    mrhiResult status;
    LONG made;
} Builder;

static void Build(void* given)
{
    Builder* builder = given;
    builder->status = mrhiComputePipeline_Build(builder->device, builder->pipeline);
    builder->made = s_made;
}

// Pipelines the program builds: their creation asks for no program, and two
// built at once ask for the library's once and both wait for it.
static void CheckBuilds(mrhiDevice* device)
{
    s_slow = true;
    s_made = 0;
    s_programs = 0;
    s_asked = 0;
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_late_loadsContainer;
    shaderDef.byteCount = sizeof(s_late_loadsContainer);
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.entry = "cs";
    def.entryLength = 2;
    def.build = mrhi_buildByProgram;
    CHECK(mrhiCreateShader(device, &shaderDef, &def.shader) == mrhi_success, "a shader");
    Builder builders[2] = {{.device = device}, {.device = device}};
    TestWork works[2] = {{Build, &builders[0]}, {Build, &builders[1]}};
    TestThread threads[2];
    mrhiRequestId request = {0};
    for (uint32_t i = 0; i < 2; ++i)
    {
        CHECK(mrhiCreateComputePipeline(device, &def, &builders[i].pipeline, &request) ==
                  mrhi_success,
              "a pipeline to build");
    }
    CHECK(s_programs == 0, "a creation compiles nothing");
    bool started = TestThreadStart(&threads[0], &works[0]);
    if (TestThreadStart(&threads[1], &works[1]))
    {
        TestThreadJoin(threads[1]);
    }
    if (started)
    {
        TestThreadJoin(threads[0]);
    }
    CHECK(s_programs == 3 && s_asked == 1, "two pipelines, and the library's program once");
    for (uint32_t i = 0; i < 2; ++i)
    {
        CHECK(builders[i].status == mrhi_success && builders[i].made == 1 && Ready(device),
              "built, and not before the program was made");
        CHECK(mrhiDestroyComputePipeline(device, builders[i].pipeline) == mrhi_success,
              "destroyed");
    }
    CHECK(mrhiDestroyShader(device, def.shader) == mrhi_success, "destroyed");
    s_slow = false;
}

// Learns the library's programs on a device that has them made: each is the
// last asked for with the first pipeline that may need it.
static void CheckMade(mrhiDevice* device)
{
    s_programs = 0;
    CheckGuardedRun(device, ClearPrograms);
    CHECK(s_before == 2 && s_programs == 0, "made with the first pipeline and in no frame");
    s_kernels[Guard] = s_lastBytes;
    CheckGuardedRun(device, ClearPrograms);
    CHECK(s_before == 1 && s_programs == 0, "and kept for the next");
    s_lastBytes = 0;
    CheckDraws(device, false);
    CHECK(s_programs == 1 && s_lastBytes != 0, "the other made with a graphics pipeline");
    s_kernels[Writer] = s_lastBytes;
}

static void CheckRefused(mrhiDevice* device)
{
    CheckPlain(device);
    CHECK(s_asked == 0, "a device that opens and runs a frame asks for no program");
    CheckDispatchRefused(device);
    CheckDraws(device, true);
}

// Runs a check on a device of its own. The table is every device's, so one
// opened after the patch is seen from its start.
static void On(mrhiInstance* instance, mrhiAdapterId adapter, void (*check)(mrhiDevice*))
{
    s_asked = 0;
    mrhiDevice* device = OpenDevice(instance, adapter);
    CHECK(device != nullptr && TableOf(device) == s_table, "a device of the patched table");
    if (device != nullptr)
    {
        check(device);
        mrhiDestroyDevice(device);
    }
}

// Asks before any pipeline whether the device runs indirect work: each
// program is asked for once, then, and the answer stays.
static void CheckPrepared(mrhiDevice* device)
{
    const mrhiResult answer = s_refusing ? mrhi_errorUnsupported : mrhi_success;
    CHECK(mrhiDevice_PrepareIndirect(device, false, false) == mrhi_success && s_asked == 0,
          "nothing asked for");
    CHECK(mrhiDevice_PrepareIndirect(device, true, false) == answer && s_asked == 1,
          "dispatches alone");
    CHECK(mrhiDevice_PrepareIndirect(device, false, true) == answer && s_asked == 2, "draws alone");
    CHECK(mrhiDevice_PrepareIndirect(device, true, true) == answer && s_asked == 2,
          "both, known by then");
    s_programs = 0;
    if (!s_refusing)
    {
        CheckGuardedRun(device, ClearPrograms);
        CHECK(s_before == 1 && s_programs == 0, "a pipeline finds its program made");
    }
}

static void Run(mrhiInstance* instance, mrhiAdapterId adapter)
{
    On(instance, adapter, CheckMade);
    On(instance, adapter, CheckPrepared);
    s_refusing = true;
    On(instance, adapter, CheckRefused);
    On(instance, adapter, CheckPrepared);
    s_refusing = false;
    On(instance, adapter, CheckBuilds);
}

int main(void)
{
    // Before the library opens a device, as the debug layer needs.
    mrhiTestWatchD3d12(true);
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
    mrhiDevice* device = found ? OpenDevice(instance, adapter) : nullptr;
    s_table = device != nullptr ? TableOf(device) : nullptr;
    if (s_table != nullptr)
    {
        s_make = s_table->CreateComputePipelineState;
        const MakeFn make = Make;
        Patch(&s_table->CreateComputePipelineState, &make, sizeof(make));
        mrhiDestroyDevice(device);
        Run(instance, adapter);
        Patch(&s_table->CreateComputePipelineState, &s_make, sizeof(s_make));
    }
    else
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_D3D12");
        CHECK(required == nullptr || required[0] == '\0', "D3D12 where required");
        printf("skip: no D3D12 adapter\n");
    }
    mrhiDestroyInstance(instance);
    CHECK(mrhiTestD3d12Errors() == 0, "no D3D12 debug layer error");
    return s_failures == 0 ? 0 : 1;
}
