// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The compile's plan on a test driver device: barriers per mip, layer
// and plane, in the order they run; states carried by imported objects
// between frames and unified at a frame's end; each resource's usages,
// transience and kept passes.

#include "test_device_setup.h"

#include <string.h>

static mrhiDevice* s_device;

static void Begin(void)
{
    mrhiFrameDef def = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(s_device, &def) == mrhi_success, "begun");
}

static void Submit(void)
{
    mrhiRequestId token;
    CHECK(mrhiDevice_SubmitFrame(s_device, &token) == mrhi_success, "submitted");
}

static mrhiResourceId Declare(mrhiFormat format, uint32_t mips, uint32_t samples)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = format;
    def.width = 64;
    def.height = 64;
    def.mipLevels = mips;
    def.sampleCount = samples;
    mrhiResourceId resource = {0};
    CHECK(mrhiDeclareTexture(s_device, &def, &resource) == mrhi_success, "declared");
    return resource;
}

static mrhiTextureId MakeTexture(uint32_t mips, mrhiTextureUsage usage)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.mipLevels = mips;
    def.usage = usage;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(s_device, &def, &texture) == mrhi_success, "a device texture");
    return texture;
}

static mrhiAccess Access(mrhiResourceId resource, mrhiAccessKind kind, uint32_t baseMip,
                         uint32_t mips)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.baseMip = baseMip, .mipCount = mips, .layerCount = MRHI_REMAINING},
    };
}

static mrhiPassId AddPass(mrhiPassDef def)
{
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(s_device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

static mrhiPassId Target(mrhiResourceId target, mrhiLoadOp load, const mrhiAccess* accesses,
                         uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = load};
    def.colorTargetCount = 1;
    def.accesses = accesses;
    def.accessCount = count;
    return AddPass(def);
}

static mrhiPassId Compute(const mrhiAccess* accesses, uint32_t count, bool neverCull)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = neverCull;
    return AddPass(def);
}

// The compiled frame's barriers.
static mrhiBarrier s_barriers[32];
static size_t s_count;

static void ReadBarriers(void)
{
    CHECK(mrhiDevice_GetFrameBarriers(s_device, s_barriers, 32, &s_count) == mrhi_success, "read");
    CHECK(s_count <= 32, "room for them");
    // Room for one more: nothing is written past the count.
    static mrhiBarrier more[33];
    size_t count = 0;
    more[s_count].resource.index1 = 0xBEEF;
    CHECK(mrhiDevice_GetFrameBarriers(s_device, more, s_count + 1, &count) == mrhi_success &&
              count == s_count && more[s_count].resource.index1 == 0xBEEF,
          "nothing past the count");
}

// Whether barrier i is the one described.
static bool Is(size_t i, mrhiPassId pass, mrhiResourceId resource, uint32_t baseMip, uint32_t mips,
               mrhiTextureAspect aspect, mrhiResourceState before, mrhiResourceState after)
{
    const mrhiBarrier* barrier = &s_barriers[i];
    return i < s_count && barrier->pass.index1 == pass.index1 &&
           barrier->pass.generation == pass.generation &&
           barrier->resource.index1 == resource.index1 && barrier->range.baseMip == baseMip &&
           barrier->range.mipCount == mips && barrier->range.aspect == aspect &&
           barrier->before == before && barrier->after == after;
}

static mrhiResourcePlan Plan(mrhiResourceId resource)
{
    mrhiResourcePlan plan = {0};
    CHECK(mrhiResource_GetPlan(s_device, resource, &plan) == mrhi_success, "a plan");
    return plan;
}

static const mrhiPassId kEnd = {0, 0};

// The frame's first pass, the library's, which zeroes new objects.
static mrhiPassId Zeroing(mrhiPassId any)
{
    return (mrhiPassId){1, any.generation};
}
static const mrhiTextureAspect kAll = mrhi_aspectAll;

// Render, sample, present; the window's state carried between frames.
// The window is new, and its first use clears it whole, so no clear of
// the library's comes first.
static void TestRenderThenSample(void)
{
    mrhiTextureId windowTexture = MakeTexture(1, mrhi_textureRenderTarget | mrhi_textureSampled);
    Begin();
    mrhiResourceId scene = Declare(mrhi_formatRgba16Float, 1, 1);
    mrhiResourceId window;
    CHECK(mrhiImportTexture(s_device, windowTexture, &window) == mrhi_success, "imported");
    mrhiPassId draw = Target(scene, mrhi_loadClear, nullptr, 0);
    mrhiAccess sample = Access(scene, mrhi_accessSampled, 0, 1);
    mrhiPassId compose = Target(window, mrhi_loadClear, &sample, 1);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 3, "three barriers");
    CHECK(Is(0, draw, scene, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateColorTarget),
          "the scene made a target");
    CHECK(Is(1, compose, scene, 0, 1, kAll, mrhi_stateColorTarget, mrhi_stateSampled),
          "then sampled");
    CHECK(Is(2, compose, window, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateColorTarget),
          "the window made a target");
    mrhiResourcePlan plan = Plan(scene);
    CHECK(plan.textureUsage == (mrhi_textureRenderTarget | mrhi_textureSampled) &&
              plan.bufferUsage == 0 && !plan.transient,
          "rendered and sampled");
    CHECK(!Plan(window).transient, "an imported target is never transient");
    CHECK(plan.firstPass.index1 == draw.index1 && plan.lastPass.index1 == compose.index1 &&
              plan.lastPass.generation == compose.generation,
          "its passes");
    Submit();
    Begin();
    CHECK(mrhiImportTexture(s_device, windowTexture, &window) == mrhi_success, "again");
    sample = Access(window, mrhi_accessSampled, 0, 1);
    mrhiPassId read = Compute(&sample, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 1 && Is(0, read, window, 0, 1, kAll, mrhi_stateColorTarget, mrhi_stateSampled),
          "from the state the last frame left");
    Submit();
    Begin();
    CHECK(mrhiImportTexture(s_device, windowTexture, &window) == mrhi_success, "a third time");
    mrhiPassId again = Target(window, mrhi_loadKeep, nullptr, 0);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 1 &&
              Is(0, again, window, 0, 1, kAll, mrhi_stateSampled, mrhi_stateColorTarget),
          "sampled last frame");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    Begin();
    CHECK(mrhiImportTexture(s_device, windowTexture, &window) == mrhi_success, "after a drop");
    again = Target(window, mrhi_loadKeep, nullptr, 0);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 1 &&
              Is(0, again, window, 0, 1, kAll, mrhi_stateSampled, mrhi_stateColorTarget),
          "a dropped frame leaves no state");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CHECK(mrhiDestroyTexture(s_device, windowTexture) == mrhi_success, "done");
}

// Each mip written from the one before.
static void TestMipChain(void)
{
    Begin();
    mrhiResourceId mips = Declare(mrhi_formatRgba16Float, 3, 1);
    mrhiAccess first = Access(mips, mrhi_accessStorageWrite, 0, 1);
    mrhiPassId p1 = Compute(&first, 1, false);
    mrhiAccess second[2] = {Access(mips, mrhi_accessSampled, 0, 1),
                            Access(mips, mrhi_accessStorageWrite, 1, 1)};
    mrhiPassId p2 = Compute(second, 2, false);
    mrhiAccess third[2] = {Access(mips, mrhi_accessSampled, 1, 1),
                           Access(mips, mrhi_accessStorageWrite, 2, 1)};
    mrhiPassId p3 = Compute(third, 2, false);
    mrhiAccess all = Access(mips, mrhi_accessSampled, 0, MRHI_REMAINING);
    mrhiPassId p4 = Compute(&all, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    const mrhiResourceState undefined = mrhi_stateUndefined;
    const mrhiResourceState write = mrhi_stateStorageWrite;
    const mrhiResourceState sampled = mrhi_stateSampled;
    CHECK(s_count == 6, "six barriers");
    CHECK(Is(0, p1, mips, 0, 1, kAll, undefined, write), "mip 0 written");
    CHECK(Is(1, p2, mips, 0, 1, kAll, write, sampled), "mip 0 read");
    CHECK(Is(2, p2, mips, 1, 1, kAll, undefined, write), "mip 1 written");
    CHECK(Is(3, p3, mips, 1, 1, kAll, write, sampled), "mip 1 read");
    CHECK(Is(4, p3, mips, 2, 1, kAll, undefined, write), "mip 2 written");
    CHECK(Is(5, p4, mips, 2, 1, kAll, write, sampled), "only mip 2 changes for the last read");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// Buffers: no barrier before a first use or between reads in one state,
// and one between reads in two states.
static void TestBuffers(void)
{
    Begin();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId buffer;
    CHECK(mrhiDeclareBuffer(s_device, &def, &buffer) == mrhi_success, "declared");
    mrhiAccess upload = Access(buffer, mrhi_accessCopyDestination, 0, 1);
    mrhiPassDef transfer = mrhiDefaultPassDef();
    transfer.passClass = mrhi_passTransfer;
    transfer.accesses = &upload;
    transfer.accessCount = 1;
    AddPass(transfer);
    mrhiAccess read = Access(buffer, mrhi_accessStorageRead, 0, 1);
    mrhiPassId compute = Compute(&read, 1, true);
    Compute(&read, 1, true);
    mrhiAccess vertices = Access(buffer, mrhi_accessVertex, 0, 1);
    mrhiPassId vertex = Compute(&vertices, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 2 &&
              Is(0, compute, buffer, 0, 1, kAll, mrhi_stateCopyDestination, mrhi_stateStorageRead),
          "after the write");
    CHECK(Is(1, vertex, buffer, 0, 1, kAll, mrhi_stateStorageRead, mrhi_stateVertex),
          "before the read in another state, none between the two in one");
    mrhiResourcePlan plan = Plan(buffer);
    CHECK(plan.bufferUsage ==
                  (mrhi_bufferCopyDestination | mrhi_bufferStorage | mrhi_bufferVertex) &&
              plan.textureUsage == 0,
          "its usages");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// Writes after writes of the same kind, and writes after reads.
static void TestWritesAfter(void)
{
    Begin();
    mrhiResourceId storage = Declare(mrhi_formatRgba16Float, 1, 1);
    mrhiResourceId color = Declare(mrhi_formatRgba8Unorm, 1, 1);
    mrhiResourceId depth = Declare(mrhi_formatDepth32Float, 1, 1);
    mrhiResourceId samples = Declare(mrhi_formatRgba8Unorm, 1, 4);
    mrhiResourceId resolved = Declare(mrhi_formatRgba8Unorm, 1, 1);
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 64;
    mrhiResourceId buffer;
    CHECK(mrhiDeclareBuffer(s_device, &bufferDef, &buffer) == mrhi_success, "a buffer");
    mrhiPassId passes[4];
    for (int i = 0; i < 2; ++i)
    {
        mrhiAccess writes[2] = {Access(storage, mrhi_accessStorageWrite, 0, 1),
                                Access(buffer, mrhi_accessStorageWrite, 0, 1)};
        mrhiPassDef def = mrhiDefaultPassDef();
        def.accesses = writes;
        def.accessCount = 2;
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = color,
            .load = i == 0 ? mrhi_loadClear : mrhi_loadKeep,
        };
        def.colorTargetCount = 1;
        def.depthTarget = (mrhiDepthTarget){
            .resource = depth,
            .depthLoad = i == 0 ? mrhi_loadClear : mrhi_loadKeep,
        };
        def.neverCull = true;
        passes[i] = AddPass(def);
    }
    for (int i = 2; i < 4; ++i)
    {
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = samples,
            .load = mrhi_loadClear,
            .resolve = resolved,
        };
        def.colorTargetCount = 1;
        def.neverCull = true;
        passes[i] = AddPass(def);
    }
    mrhiAccess read = Access(buffer, mrhi_accessUniform, 0, 1);
    mrhiPassId reader = Compute(&read, 1, true);
    mrhiAccess rewrite = Access(buffer, mrhi_accessCopyDestination, 0, 1);
    mrhiPassDef copy = mrhiDefaultPassDef();
    copy.passClass = mrhi_passTransfer;
    copy.accesses = &rewrite;
    copy.accessCount = 1;
    copy.neverCull = true;
    mrhiPassId last = AddPass(copy);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 13, "thirteen barriers");
    CHECK(Is(3, passes[1], storage, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateStorageWrite),
          "storage after storage");
    CHECK(Is(4, passes[1], color, 0, 1, kAll, mrhi_stateColorTarget, mrhi_stateColorTarget),
          "a target after a target");
    CHECK(Is(5, passes[1], depth, 0, 1, kAll, mrhi_stateDepthTarget, mrhi_stateDepthTarget),
          "depth after depth");
    CHECK(Is(6, passes[1], buffer, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateStorageWrite),
          "a buffer's storage after storage");
    CHECK(Is(9, passes[3], samples, 0, 1, kAll, mrhi_stateColorTarget, mrhi_stateColorTarget),
          "samples after samples");
    CHECK(Is(10, passes[3], resolved, 0, 1, kAll, mrhi_stateResolve, mrhi_stateResolve),
          "a resolve after a resolve");
    CHECK(Is(11, reader, buffer, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateUniform),
          "a read after a write");
    CHECK(Is(12, last, buffer, 0, 1, kAll, mrhi_stateUniform, mrhi_stateCopyDestination),
          "a write after a read");
    CHECK(!Plan(storage).transient, "storage alone is not transient");
    CHECK(!Plan(resolved).transient, "a resolve alone is not transient");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// Layers of an array and slices of a volume.
static void TestLayers(void)
{
    mrhiTextureDef volumeDef = mrhiDefaultTextureDef();
    volumeDef.kind = mrhi_texture3d;
    volumeDef.format = mrhi_formatRgba8Unorm;
    volumeDef.width = 16;
    volumeDef.height = 16;
    volumeDef.depthOrLayers = 8;
    volumeDef.usage = mrhi_textureSampled | mrhi_textureStorage;
    mrhiTextureId volume;
    CHECK(mrhiCreateTexture(s_device, &volumeDef, &volume) == mrhi_success, "a volume");
    Begin();
    mrhiTextureDef arrayDef = mrhiDefaultTextureDef();
    arrayDef.kind = mrhi_texture2dArray;
    arrayDef.format = mrhi_formatRgba8Unorm;
    arrayDef.width = 16;
    arrayDef.height = 16;
    arrayDef.depthOrLayers = 4;
    mrhiResourceId array;
    CHECK(mrhiDeclareTexture(s_device, &arrayDef, &array) == mrhi_success, "an array");
    mrhiAccess layer = Access(array, mrhi_accessStorageWrite, 0, 1);
    layer.range.baseLayer = 1;
    layer.range.layerCount = 1;
    mrhiPassId first = Compute(&layer, 1, false);
    layer.range.baseLayer = 2;
    mrhiPassId second = Compute(&layer, 1, false);
    mrhiAccess all = Access(array, mrhi_accessSampled, 0, 1);
    mrhiPassId read = Compute(&all, 1, true);
    mrhiResourceId slices;
    CHECK(mrhiImportTexture(s_device, volume, &slices) == mrhi_success, "the volume");
    mrhiAccess whole = Access(slices, mrhi_accessStorageWrite, 0, 1);
    mrhiPassId fill = Compute(&whole, 1, false);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 8, "eight barriers");
    CHECK(
        Is(0, Zeroing(fill), slices, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateCopyDestination) &&
            s_barriers[0].range.layerCount == 1,
        "the new volume zeroed first, as one layer");
    CHECK(Is(1, first, array, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateStorageWrite) &&
              s_barriers[1].range.baseLayer == 1 && s_barriers[1].range.layerCount == 1,
          "layer 1 written");
    CHECK(Is(2, second, array, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateStorageWrite) &&
              s_barriers[2].range.baseLayer == 2,
          "layer 2 written, not from layer 1's state");
    CHECK(Is(3, read, array, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateSampled) &&
              s_barriers[3].range.baseLayer == 0 && s_barriers[3].range.layerCount == 1,
          "layer 0 read");
    CHECK(Is(4, read, array, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateSampled) &&
              s_barriers[4].range.baseLayer == 3,
          "layer 3 read");
    CHECK(Is(5, read, array, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateSampled) &&
              s_barriers[5].range.baseLayer == 1,
          "layer 1 read");
    CHECK(Is(6, read, array, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateSampled) &&
              s_barriers[6].range.baseLayer == 2,
          "layer 2 read");
    CHECK(Is(7, fill, slices, 0, 1, kAll, mrhi_stateCopyDestination, mrhi_stateStorageWrite) &&
              s_barriers[7].range.layerCount == 1,
          "a volume is one layer, with nothing left at the end");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CHECK(mrhiDestroyTexture(s_device, volume) == mrhi_success, "done");
}

// An imported buffer's state carried to the next frame, and its usages.
static void TestBufferCarried(void)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 64;
    def.usage = mrhi_bufferStorage;
    mrhiBufferId buffer;
    CHECK(mrhiCreateBuffer(s_device, &def, &buffer) == mrhi_success, "a buffer");
    Begin();
    mrhiResourceId imported;
    CHECK(mrhiImportBuffer(s_device, buffer, &imported) == mrhi_success, "imported");
    mrhiAccess write = Access(imported, mrhi_accessStorageWrite, 0, 1);
    Compute(&write, 1, false);
    Submit();
    Begin();
    CHECK(mrhiImportBuffer(s_device, buffer, &imported) == mrhi_success, "again");
    mrhiAccess read = Access(imported, mrhi_accessStorageRead, 0, 1);
    mrhiPassId pass = Compute(&read, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 1 &&
              Is(0, pass, imported, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateStorageRead),
          "after the last frame's write");
    mrhiResourcePlan plan = Plan(imported);
    CHECK(plan.bufferUsage == mrhi_bufferStorage && plan.textureUsage == 0,
          "an imported buffer's usages");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CHECK(mrhiDestroyBuffer(s_device, buffer) == mrhi_success, "done");
}

// Depth and stencil planes move apart and together.
static void TestPlanes(void)
{
    Begin();
    mrhiResourceId depth = Declare(mrhi_formatDepthStencil, 1, 1);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.depthTarget = (mrhiDepthTarget){
        .resource = depth,
        .depthLoad = mrhi_loadClear,
        .stencilLoad = mrhi_loadClear,
    };
    mrhiPassId write = AddPass(def);
    mrhiAccess depthOnly = Access(depth, mrhi_accessSampled, 0, 1);
    depthOnly.range.aspect = mrhi_aspectDepthOnly;
    mrhiPassId read = Compute(&depthOnly, 1, true);
    Compute(&depthOnly, 1, true);
    def.depthTarget = (mrhiDepthTarget){.resource = depth, .readOnly = true};
    def.neverCull = true;
    mrhiPassId test = AddPass(def);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 4, "four barriers");
    CHECK(Is(0, write, depth, 0, 1, kAll, mrhi_stateUndefined, mrhi_stateDepthTarget),
          "both planes made a target");
    CHECK(Is(1, read, depth, 0, 1, mrhi_aspectDepthOnly, mrhi_stateDepthTarget, mrhi_stateSampled),
          "depth sampled alone");
    CHECK(Is(2, test, depth, 0, 1, mrhi_aspectStencilOnly, mrhi_stateDepthTarget,
             mrhi_stateDepthRead),
          "stencil to read-only");
    CHECK(Is(3, test, depth, 0, 1, mrhi_aspectDepthOnly, mrhi_stateSampled, mrhi_stateDepthRead),
          "depth to read-only");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// What a pass samples of the texture of its read-only depth target has the
// target's state, the parts beside the target too, so accesses that meet
// never ask for two.
static void TestDepthReads(void)
{
    Begin();
    mrhiResourceId depth = Declare(mrhi_formatDepth32Float, 3, 1);
    mrhiPassDef def = mrhiDefaultPassDef();
    mrhiPassId writes[3] = {{0}};
    for (uint32_t mip = 0; mip < 3; ++mip)
    {
        def.depthTarget =
            (mrhiDepthTarget){.resource = depth, .mip = mip, .depthLoad = mrhi_loadClear};
        writes[mip] = AddPass(def);
    }
    const mrhiAccess reads[2] = {Access(depth, mrhi_accessSampled, 0, 2),
                                 Access(depth, mrhi_accessSampled, 1, 2)};
    def.depthTarget = (mrhiDepthTarget){.resource = depth, .readOnly = true};
    def.accesses = reads;
    def.accessCount = 2;
    def.neverCull = true;
    mrhiPassId both = AddPass(def);
    // The access that does not meet the target, first.
    const mrhiAccess turned[2] = {reads[1], reads[0]};
    def.accesses = turned;
    AddPass(def);
    // Without the target, only sampled.
    mrhiPassId after = Compute(&reads[1], 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    uint32_t toRead = 0;
    uint32_t toSampled = 0;
    for (uint32_t i = 0; i < s_count; ++i)
    {
        const mrhiBarrier* barrier = &s_barriers[i];
        if (barrier->pass.index1 == both.index1)
        {
            CHECK(barrier->before == mrhi_stateDepthTarget && barrier->after == mrhi_stateDepthRead,
                  "every mip read as the target");
            toRead += barrier->range.mipCount;
        }
        else if (barrier->pass.index1 == after.index1)
        {
            CHECK(barrier->before == mrhi_stateDepthRead && barrier->after == mrhi_stateSampled,
                  "sampled alone after it");
            toSampled += barrier->range.mipCount;
        }
        else
        {
            CHECK(barrier->pass.index1 == writes[0].index1 ||
                      barrier->pass.index1 == writes[1].index1 ||
                      barrier->pass.index1 == writes[2].index1,
                  "nothing between two passes that read alike");
        }
    }
    CHECK(toRead == 3 && toSampled == 2, "each mip once");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// Targets that live only inside their passes are transient.
static void TestTransient(void)
{
    Begin();
    mrhiResourceId samples = Declare(mrhi_formatRgba8Unorm, 1, 4);
    mrhiResourceId resolved = Declare(mrhi_formatRgba8Unorm, 1, 1);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = samples,
        .load = mrhi_loadClear,
        .store = mrhi_storeDiscard,
        .resolve = resolved,
    };
    def.colorTargetCount = 1;
    AddPass(def);
    mrhiAccess read = Access(resolved, mrhi_accessSampled, 0, 1);
    Compute(&read, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    mrhiResourcePlan plan = Plan(samples);
    CHECK(plan.transient &&
              plan.textureUsage == (mrhi_textureRenderTarget | mrhi_textureTransient) &&
              plan.bufferUsage == 0,
          "the samples live in the pass");
    plan = Plan(resolved);
    CHECK(!plan.transient, "what they resolve to is read later");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    // WebGPU's transient attachments take no view formats.
    Begin();
    mrhiTextureDef twinDef = mrhiDefaultTextureDef();
    twinDef.format = mrhi_formatRgba8Unorm;
    twinDef.width = 64;
    twinDef.height = 64;
    twinDef.viewFormats[0] = mrhi_formatRgba8UnormSrgb;
    mrhiResourceId twin = {0};
    CHECK(mrhiDeclareTexture(s_device, &twinDef, &twin) == mrhi_success, "declared");
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = twin,
        .load = mrhi_loadClear,
        .store = mrhi_storeDiscard,
        .viewFormat = mrhi_formatRgba8UnormSrgb,
    };
    def.neverCull = true;
    AddPass(def);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    CHECK(!Plan(twin).transient, "a target listing view formats is never transient");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    // Nor in a later entry, rendered in its own format.
    Begin();
    twinDef.viewFormats[0] = mrhi_formatNone;
    twinDef.viewFormats[1] = mrhi_formatRgba8UnormSrgb;
    CHECK(mrhiDeclareTexture(s_device, &twinDef, &twin) == mrhi_success, "declared");
    def.colorTargets[0].resource = twin;
    def.colorTargets[0].viewFormat = mrhi_formatNone;
    AddPass(def);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    CHECK(!Plan(twin).transient, "a target listing a view format second is never transient");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    // WebGPU's transient attachments are of one mip: a target of two,
    // each mip cleared and discarded in its pass, is not transient.
    Begin();
    mrhiResourceId mips = Declare(mrhi_formatRgba8Unorm, 2, 1);
    for (uint32_t mip = 0; mip < 2; ++mip)
    {
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = mips,
            .mip = mip,
            .load = mrhi_loadClear,
            .store = mrhi_storeDiscard,
        };
        AddPass(def);
    }
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    CHECK(!Plan(mips).transient, "a target of two mips is never transient");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    Begin();
    samples = Declare(mrhi_formatRgba8Unorm, 1, 1);
    def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){.resource = samples, .load = mrhi_loadClear};
    def.colorTargetCount = 1;
    AddPass(def);
    def.colorTargets[0].load = mrhi_loadKeep;
    def.neverCull = true;
    AddPass(def);
    mrhiResourceId unused = Declare(mrhi_formatRgba8Unorm, 1, 1);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    CHECK(!Plan(samples).transient, "contents kept between passes");
    plan = Plan(unused);
    CHECK(!plan.transient && plan.bufferUsage == 0 && plan.textureUsage == 0 &&
              plan.firstPass.index1 == 0 && plan.lastPass.generation == 0,
          "an unused resource");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// An import whose parts end in different states is unified at the end.
static void TestUnified(void)
{
    mrhiTextureId texture = MakeTexture(3, mrhi_textureStorage | mrhi_textureSampled);
    Begin();
    mrhiResourceId imported;
    CHECK(mrhiImportTexture(s_device, texture, &imported) == mrhi_success, "imported");
    mrhiAccess write = Access(imported, mrhi_accessStorageWrite, 0, 1);
    mrhiPassId pass = Compute(&write, 1, false);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 3, "three barriers");
    CHECK(
        Is(0, Zeroing(pass), imported, 0, 3, kAll, mrhi_stateUndefined, mrhi_stateCopyDestination),
        "the new texture zeroed whole first");
    CHECK(Is(1, pass, imported, 0, 1, kAll, mrhi_stateCopyDestination, mrhi_stateStorageWrite),
          "mip 0 written");
    CHECK(Is(2, kEnd, imported, 1, 2, kAll, mrhi_stateCopyDestination, mrhi_stateStorageWrite),
          "the other mips follow at the end");
    Submit();
    Begin();
    CHECK(mrhiImportTexture(s_device, texture, &imported) == mrhi_success, "again");
    mrhiAccess read = Access(imported, mrhi_accessSampled, 1, 1);
    pass = Compute(&read, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    ReadBarriers();
    CHECK(s_count == 3, "three barriers");
    CHECK(Is(0, pass, imported, 1, 1, kAll, mrhi_stateStorageWrite, mrhi_stateSampled),
          "every mip in the carried state");
    CHECK(Is(1, kEnd, imported, 0, 1, kAll, mrhi_stateStorageWrite, mrhi_stateSampled),
          "mip 0 follows");
    CHECK(Is(2, kEnd, imported, 2, 1, kAll, mrhi_stateStorageWrite, mrhi_stateSampled),
          "and mip 2");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CHECK(mrhiDestroyTexture(s_device, texture) == mrhi_success, "done");
}

static void TestRefusals(void)
{
    mrhiBarrier barrier;
    size_t count = 0;
    mrhiResourcePlan plan;
    CHECK(mrhiDevice_GetFrameBarriers(s_device, &barrier, 1, &count) == mrhi_errorState,
          "no frame");
    Begin();
    mrhiResourceId scene = Declare(mrhi_formatRgba8Unorm, 1, 1);
    Target(scene, mrhi_loadClear, nullptr, 0);
    CHECK(mrhiDevice_GetFrameBarriers(s_device, &barrier, 1, &count) == mrhi_errorState,
          "not compiled");
    CHECK(mrhiResource_GetPlan(s_device, scene, &plan) == mrhi_errorState, "no plan yet");
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    CHECK(mrhiDevice_GetFrameBarriers(s_device, nullptr, 0, &count) == mrhi_success && count == 0,
          "a culled pass makes no barrier");
    CHECK(mrhiDevice_GetFrameBarriers(s_device, nullptr, 1, &count) == mrhi_errorInvalid,
          "a capacity without an array");
    CHECK(mrhiDevice_GetFrameBarriers(s_device, &barrier, 1, nullptr) == mrhi_errorInvalid,
          "no count");
    CHECK(mrhiDevice_GetFrameBarriers(nullptr, &barrier, 1, &count) == mrhi_errorInvalid,
          "no device");
    CHECK(mrhiResource_GetPlan(s_device, scene, nullptr) == mrhi_errorInvalid, "no out");
    CHECK(mrhiResource_GetPlan(nullptr, scene, &plan) == mrhi_errorInvalid, "no device");
    CHECK(mrhiResource_GetPlan(s_device, (mrhiResourceId){0, 0}, &plan) == mrhi_errorStale,
          "no resource");
    CHECK(mrhiResource_GetPlan(s_device, (mrhiResourceId){2, scene.generation}, &plan) ==
              mrhi_errorStale,
          "past the resources");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    Begin();
    Declare(mrhi_formatRgba8Unorm, 1, 1);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    CHECK(mrhiResource_GetPlan(s_device, scene, &plan) == mrhi_errorStale, "the last frame's");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

// Whether a failed listing left the barriers' bytes zero and no count.
static bool Cleared(const mrhiBarrier* barriers, size_t bytes, size_t count)
{
    const uint8_t* at = (const uint8_t*)barriers;
    bool zeros = true;
    for (size_t i = 0; i < bytes; ++i)
    {
        zeros = zeros && at[i] == 0;
    }
    return zeros && count == 0;
}

// A failed listing clears the barriers and the count the caller filled.
static void TestFailureClears(void)
{
    mrhiBarrier barriers[2];
    size_t count = 99;
    memset(barriers, 0xA5, sizeof(barriers));
    CHECK(mrhiDevice_GetFrameBarriers(s_device, barriers, 2, &count) == mrhi_errorState &&
              Cleared(barriers, sizeof(barriers), count),
          "no frame");
    count = 99;
    memset(barriers, 0xA5, sizeof(barriers));
    CHECK(mrhiDevice_GetFrameBarriers(nullptr, barriers, 2, &count) == mrhi_errorInvalid &&
              Cleared(barriers, sizeof(barriers), count),
          "no device");
}

// Fewer barriers allowed than a frame plans: the compile refuses, and
// the frame stays open.
static void TestBarrierLimit(void)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.budgets.frameBarriers = 2;
    mrhiInstance* instance = s_instance;
    mrhiDevice* previous = s_device;
    s_device = OpenWith(deviceDef, true);
    Begin();
    mrhiResourceId mips = Declare(mrhi_formatRgba16Float, 3, 1);
    mrhiAccess first = Access(mips, mrhi_accessStorageWrite, 0, 1);
    Compute(&first, 1, false);
    mrhiAccess all = Access(mips, mrhi_accessSampled, 0, MRHI_REMAINING);
    Compute(&all, 1, true);
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_errorCapacity, "three barriers for two");
    mrhiRequestId token;
    CHECK(mrhiDevice_SubmitFrame(s_device, &token) == mrhi_errorCapacity, "not submitted either");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "still open");
    Close(s_device);
    s_device = previous;
    s_instance = instance;
}

// A texture whose mips and then layers are used apart is cut into a grid
// of parts, which grows with the square of the uses: a frame within
// frameAccesses compiles and plans each part's barrier.
static void TestGrid(void)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    // The library's first pass takes one.
    deviceDef.budgets.frameAccesses = 9;
    mrhiInstance* instance = s_instance;
    mrhiDevice* previous = s_device;
    s_device = OpenWith(deviceDef, true);
    Begin();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.kind = mrhi_texture2dArray;
    def.format = mrhi_formatRgba16Float;
    def.width = 64;
    def.height = 64;
    def.depthOrLayers = 8;
    def.mipLevels = 7;
    mrhiResourceId grid = {0};
    CHECK(mrhiDeclareTexture(s_device, &def, &grid) == mrhi_success, "declared");
    mrhiAccess accesses[8];
    for (uint32_t i = 0; i < 4; ++i)
    {
        accesses[i] = Access(grid, mrhi_accessStorageWrite, 2 * i, 1);
        Compute(&accesses[i], 1, true);
    }
    for (uint32_t i = 0; i < 4; ++i)
    {
        accesses[4 + i] = (mrhiAccess){
            .resource = grid,
            .kind = mrhi_accessSampled,
            .range = {.mipCount = MRHI_REMAINING, .baseLayer = 2 * i, .layerCount = 1},
        };
        Compute(&accesses[4 + i], 1, true);
    }
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    size_t count = 0;
    CHECK(mrhiDevice_GetFrameBarriers(s_device, nullptr, 0, &count) == mrhi_success &&
              count == 4 + 4 * 7,
          "a barrier into each written mip, then one for each mip of each read layer");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    Close(s_device);
    s_device = previous;
    s_instance = instance;
}

// The parts of a texture the replay follows, its mips by its layers, and
// the state each is in.
#define REPLAY_MIPS   3
#define REPLAY_LAYERS 2
#define REPLAY_PASSES 12
#define REPLAY_FRAMES 400
typedef struct Parts
{
    mrhiResourceState states[REPLAY_MIPS][REPLAY_LAYERS];
} Parts;

static uint32_t Random(uint32_t below)
{
    static uint32_t state = 0x2545F491u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state % below;
}

MRHI_NODISCARD static bool Writes(mrhiResourceState state)
{
    return state == mrhi_stateStorageWrite || state == mrhi_stateStorageReadWrite ||
           state == mrhi_stateCopyDestination;
}

MRHI_NODISCARD static bool Covers(const mrhiTextureRange* range, uint32_t mip, uint32_t layer)
{
    return mip - range->baseMip < range->mipCount && layer - range->baseLayer < range->layerCount;
}

// Takes the barriers of a pass, 0 for the frame's end, of which there are
// none past the pass's use (NULL for the end): how many are wrong. A
// barrier leaves the state its parts are in, and changes it or lies between
// two writes.
static uint32_t Take(Parts* parts, uint32_t pass, const mrhiAccess* use,
                     const mrhiBarrier* barriers, size_t count)
{
    uint32_t wrong = 0;
    bool taken[REPLAY_MIPS][REPLAY_LAYERS] = {0};
    for (size_t i = 0; i < count; ++i)
    {
        const mrhiBarrier* barrier = &barriers[i];
        for (uint32_t part = 0; part < REPLAY_MIPS * REPLAY_LAYERS; ++part)
        {
            uint32_t mip = part / REPLAY_LAYERS;
            uint32_t layer = part % REPLAY_LAYERS;
            if (barrier->pass.index1 != pass || !Covers(&barrier->range, mip, layer))
            {
                continue;
            }
            mrhiResourceState* state = &parts->states[mip][layer];
            wrong += taken[mip][layer] || barrier->before != *state ||
                             (barrier->after == *state && !Writes(*state)) ||
                             (use != nullptr && !Covers(&use->range, mip, layer))
                         ? 1
                         : 0;
            taken[mip][layer] = true;
            *state = barrier->after;
        }
    }
    // The states follow the access kinds.
    for (uint32_t part = 0; use != nullptr && part < REPLAY_MIPS * REPLAY_LAYERS; ++part)
    {
        uint32_t mip = part / REPLAY_LAYERS;
        uint32_t layer = part % REPLAY_LAYERS;
        mrhiResourceState wanted = (mrhiResourceState)(use->kind + 1);
        if (Covers(&use->range, mip, layer))
        {
            wrong += parts->states[mip][layer] != wanted || (Writes(wanted) && !taken[mip][layer])
                         ? 1
                         : 0;
        }
    }
    return wrong;
}

// Frames chosen at random use a texture whole or a part of it: replayed
// from the state each part is in, the barriers bring every part into the
// state of each use, wait for each write, and are no more than that. The
// frame's end leaves the whole in one state, which the next frame begins in.
static void TestReplay(void)
{
    static const mrhiAccessKind kinds[] = {mrhi_accessSampled,      mrhi_accessStorageRead,
                                           mrhi_accessStorageWrite, mrhi_accessStorageReadWrite,
                                           mrhi_accessCopySource,   mrhi_accessCopyDestination};
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.kind = mrhi_texture2dArray;
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.depthOrLayers = REPLAY_LAYERS;
    def.mipLevels = REPLAY_MIPS;
    def.usage = mrhi_textureSampled | mrhi_textureStorage | mrhi_textureCopySource |
                mrhi_textureCopyDestination;
    mrhiTextureId texture = {0};
    CHECK(mrhiCreateTexture(s_device, &def, &texture) == mrhi_success, "a texture");
    Parts parts = {0};
    uint32_t wrong = 0;
    uint32_t wholes = 0;
    size_t planned = 0;
    for (uint32_t f = 0; f < REPLAY_FRAMES && s_failures == 0; ++f)
    {
        Begin();
        mrhiResourceId resource = {0};
        CHECK(mrhiImportTexture(s_device, texture, &resource) == mrhi_success, "imported");
        mrhiAccess uses[REPLAY_PASSES];
        mrhiPassId passes[REPLAY_PASSES];
        uint32_t count = 1 + Random(REPLAY_PASSES);
        for (uint32_t p = 0; p < count; ++p)
        {
            uses[p] = (mrhiAccess){
                .resource = resource,
                .kind = kinds[Random(sizeof(kinds) / sizeof(kinds[0]))],
                .range = {.mipCount = REPLAY_MIPS, .layerCount = REPLAY_LAYERS},
            };
            if (Random(3) == 0)
            {
                uses[p].range.baseMip = Random(REPLAY_MIPS);
                uses[p].range.mipCount = 1 + Random(REPLAY_MIPS - uses[p].range.baseMip);
                uses[p].range.baseLayer = Random(REPLAY_LAYERS);
                uses[p].range.layerCount = 1 + Random(REPLAY_LAYERS - uses[p].range.baseLayer);
            }
            bool whole =
                uses[p].range.mipCount == REPLAY_MIPS && uses[p].range.layerCount == REPLAY_LAYERS;
            wholes += whole ? 1 : 0;
            passes[p] = Compute(&uses[p], 1, true);
        }
        CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
        static mrhiBarrier barriers[REPLAY_PASSES * REPLAY_MIPS * REPLAY_LAYERS * 2];
        size_t barrierCount = 0;
        CHECK(mrhiDevice_GetFrameBarriers(s_device, barriers,
                                          sizeof(barriers) / sizeof(barriers[0]),
                                          &barrierCount) == mrhi_success &&
                  barrierCount <= sizeof(barriers) / sizeof(barriers[0]),
              "its barriers");
        planned += barrierCount;
        // The library's pass, which zeroes a new texture, comes first.
        for (uint32_t p = 1; p < passes[0].index1; ++p)
        {
            wrong += Take(&parts, p, nullptr, barriers, barrierCount);
        }
        for (uint32_t p = 0; p < count; ++p)
        {
            wrong += Take(&parts, passes[p].index1, &uses[p], barriers, barrierCount);
        }
        wrong += Take(&parts, 0, nullptr, barriers, barrierCount);
        for (uint32_t part = 1; part < REPLAY_MIPS * REPLAY_LAYERS; ++part)
        {
            wrong += parts.states[part / REPLAY_LAYERS][part % REPLAY_LAYERS] != parts.states[0][0]
                         ? 1
                         : 0;
        }
        Submit();
        mrhiDeviceNotification record;
        while (mrhiDevice_TakeNotification(s_device, &record) == mrhi_success)
        {
        }
    }
    CHECK(wrong == 0, "every part in the state of each use, by no barrier too many");
    CHECK(wholes > REPLAY_FRAMES && planned > REPLAY_FRAMES, "of both sorts");
    CHECK(mrhiDestroyTexture(s_device, texture) == mrhi_success, "destroyed");
}

int main(void)
{
    ResetAdapter();
    s_device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiInstance* instance = s_instance;
    TestRenderThenSample();
    TestMipChain();
    TestBuffers();
    TestWritesAfter();
    TestLayers();
    TestBufferCarried();
    TestPlanes();
    TestDepthReads();
    TestTransient();
    TestUnified();
    TestReplay();
    TestRefusals();
    TestFailureClears();
    TestBarrierLimit();
    TestGrid();
    s_instance = instance;
    Close(s_device);
    return s_failures == 0 ? 0 : 1;
}
