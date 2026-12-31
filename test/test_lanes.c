// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The order across pass classes a driver is handed: each kept pass names,
// by class, the latest pass of that class it must follow. A read after
// another class's write; a write after reads in two other classes; a read
// that needs no barrier, which follows the pass that set the part's state;
// parts that do not meet; memory a placed resource takes over from another
// class's resources; an object the frame unseals, which a heap may have
// read undeclared; native passes; timed passes and the passes that may
// resolve their queries; and passes of one class, which follow one
// another by order alone. A transfer pass is handed over as the class of
// the passes that use what it copies, and as its own where none does. Each
// frame is captured as the test driver is handed it.

#include "device_core.h"
#include "test_device_setup.h"

static mrhiDevice* s_device;
static mrhiDeviceDriverVtable s_capture;
static const mrhiDeviceDriverVtable* s_handedTo;

// The last submitted frame's waits, by pass index; a pass it did not
// hand the driver keeps none.
#define MAX_PASSES 16
static mrhiPassId s_waits[MAX_PASSES + 1][MRHI_PASS_CLASSES];
static bool s_handed[MAX_PASSES + 1];
static mrhiPassClass s_classes[MAX_PASSES + 1];

static mrhiResult Capture(void* self, const mrhiDriverFrame* frame, uint64_t tag,
                          mrhiDiagnosticCode* budgetOut)
{
    for (uint32_t i = 0; i <= MAX_PASSES; ++i)
    {
        s_handed[i] = false;
    }
    for (uint32_t i = 0; i < frame->passCount; ++i)
    {
        const mrhiDriverPass* pass = &frame->passes[i];
        CHECK(pass->id.index1 <= MAX_PASSES, "a pass the test made");
        uint32_t index = pass->id.index1 <= MAX_PASSES ? pass->id.index1 : 0;
        s_handed[index] = true;
        s_classes[index] = pass->passClass;
        for (uint32_t c = 0; c < MRHI_PASS_CLASSES; ++c)
        {
            s_waits[index][c] = pass->waitFor[c];
        }
    }
    return s_handedTo->submitFrame(self, frame, tag, budgetOut);
}

static void OpenDef(mrhiDeviceDef def)
{
    s_device = OpenWith(def, true);
    s_handedTo = s_device->driver.vtable;
    s_capture = *s_handedTo;
    s_capture.submitFrame = Capture;
    s_device->driver.vtable = &s_capture;
}

static void Open(void)
{
    OpenDef(mrhiDefaultDeviceDef());
}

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

// Whether a pass was handed the driver following exactly the given pass of
// each class (null ids for none).
static bool Waits(mrhiPassId pass, mrhiPassId graphics, mrhiPassId compute, mrhiPassId transfer)
{
    const mrhiPassId expected[MRHI_PASS_CLASSES] = {graphics, compute, transfer};
    bool same = pass.index1 <= MAX_PASSES && s_handed[pass.index1];
    for (uint32_t c = 0; c < MRHI_PASS_CLASSES && same; ++c)
    {
        same = s_waits[pass.index1][c].index1 == expected[c].index1 &&
               s_waits[pass.index1][c].generation == expected[c].generation;
    }
    return same;
}

// Whether a pass was handed the driver as a class.
static bool Runs(mrhiPassId pass, mrhiPassClass passClass)
{
    return pass.index1 <= MAX_PASSES && s_handed[pass.index1] &&
           s_classes[pass.index1] == passClass;
}

// The frame's first pass, the library's own, which zeroes the buffers no
// frame has used yet: a new imported buffer's first use follows it.
static mrhiPassId Zeroing(mrhiPassId any)
{
    return (mrhiPassId){1, any.generation};
}

static mrhiResourceId Buffer(void)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDeclareBuffer(s_device, &def, &buffer) == mrhi_success, "a buffer");
    return buffer;
}

static mrhiAccess Access(mrhiResourceId resource, mrhiAccessKind kind, uint32_t baseMip)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.baseMip = baseMip, .mipCount = 1, .layerCount = MRHI_REMAINING},
    };
}

static mrhiPassId Pass(mrhiPassClass passClass, mrhiAccess access, bool neverCull)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.accesses = &access;
    def.accessCount = 1;
    def.neverCull = neverCull;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(s_device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

// A pass that declares nothing, with a heap or a null id for none.
static mrhiPassId Undeclared(mrhiPassClass passClass, mrhiHeapId heap)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.heap = heap;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(s_device, &def, &pass) == mrhi_success, "a pass that declares nothing");
    return pass;
}

static const mrhiPassId kNone = {0};

// A read after another class's write follows it; the writer follows
// nothing.
static void TestReadAfterWrite(void)
{
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    mrhiPassId write =
        Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageWrite, 0), false);
    mrhiPassId read = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageRead, 0), true);
    Submit();
    CHECK(Waits(write, kNone, kNone, kNone), "the write follows nothing");
    CHECK(Waits(read, kNone, write, kNone), "the read follows the write");
    Close(s_device);
}

// A read that needs no barrier follows the pass whose barrier set the
// part's state, even with no write in the frame: an imported texture the
// last frame left as a copy's destination is sampled by two classes.
static void TestCarriedRead(void)
{
    Open();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.usage = mrhi_textureSampled | mrhi_textureCopyDestination;
    mrhiTextureId object = {0};
    CHECK(mrhiCreateTexture(s_device, &def, &object) == mrhi_success, "a texture");
    Begin();
    mrhiResourceId texture = {0};
    CHECK(mrhiImportTexture(s_device, object, &texture) == mrhi_success, "imported");
    Pass(mrhi_passTransfer, Access(texture, mrhi_accessCopyDestination, 0), true);
    Submit();
    Begin();
    CHECK(mrhiImportTexture(s_device, object, &texture) == mrhi_success, "imported again");
    mrhiPassId compute = Pass(mrhi_passAsyncCompute, Access(texture, mrhi_accessSampled, 0), true);
    mrhiPassId graphics = Pass(mrhi_passGraphics, Access(texture, mrhi_accessSampled, 0), true);
    Submit();
    CHECK(Waits(compute, kNone, kNone, kNone), "the first read follows nothing in the frame");
    CHECK(Waits(graphics, kNone, compute, kNone), "the second read follows the first's barrier");
    Close(s_device);
}

// A heap may read a sealed object in any pass that names one and takes a
// pipeline, and none declares it. So a write once the frame has unsealed
// it follows the other classes' passes added before the unseal, but no
// transfer pass, none without a heap and none added after; and a pass that declared its read before
// the last of them does not hide it.
static void TestUnsealed(void)
{
    s_adapter.features.bindlessSampling = true;
    s_adapter.limits.heapSize = 4096;
    s_adapter.limits.samplerHeapSize = 64;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.features.bindlessSampling = true;
    deviceDef.limits.heapSize = 1024;
    deviceDef.limits.samplerHeapSize = 16;
    OpenDef(deviceDef);
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    def.usage = mrhi_bufferStorage | mrhi_bufferCopyDestination;
    mrhiBufferId object = {0};
    mrhiResourceId buffer = {0};
    mrhiHeapDef heapDef = mrhiDefaultHeapDef();
    heapDef.entries = 16;
    mrhiHeapId heap = {0};
    CHECK(mrhiCreateBuffer(s_device, &def, &object) == mrhi_success &&
              mrhiCreateHeap(s_device, &heapDef, &heap) == mrhi_success,
          "a buffer and a heap");
    Begin();
    CHECK(mrhiImportBuffer(s_device, object, &buffer) == mrhi_success &&
              mrhiResource_Seal(s_device, buffer) == mrhi_success,
          "sealed");
    Submit();
    Begin();
    CHECK(mrhiImportBuffer(s_device, object, &buffer) == mrhi_success, "imported");
    Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId reader = Undeclared(mrhi_passAsyncCompute, heap);
    Undeclared(mrhi_passAsyncCompute, (mrhiHeapId){0});
    Undeclared(mrhi_passTransfer, (mrhiHeapId){0});
    CHECK(mrhiResource_Unseal(s_device, buffer) == mrhi_success, "unsealed");
    Undeclared(mrhi_passAsyncCompute, heap);
    mrhiPassId write = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageWrite, 0), true);
    mrhiPassId copy = Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopyDestination, 0), true);
    Submit();
    CHECK(Waits(write, kNone, reader, kNone), "the write follows what may have read it");
    CHECK(Waits(copy, kNone, reader, kNone), "and so does a copy after it, on the write's queue");
    Close(s_device);
}

// A write follows another class's last read since the state was set, not
// the read that set it, which a read of the write's own class follows.
static void TestLaterReader(void)
{
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopyDestination, 0), false);
    mrhiPassId set = Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId later = Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId read = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId write = Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopyDestination, 0), true);
    Submit();
    CHECK(Waits(read, kNone, set, kNone), "the graphics read follows the read that set the state");
    CHECK(Waits(write, kNone, later, kNone), "the write follows the last read of the other class");
    Close(s_device);
}

// A buffer read in a second state takes a barrier from the first, so it
// follows the reads in the first state, and a write after it follows it.
static void TestReadStates(void)
{
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageWrite, 0), false);
    mrhiPassId compute =
        Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId copy = Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopySource, 0), true);
    mrhiPassId write = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageWrite, 0), true);
    Submit();
    CHECK(Waits(copy, kNone, compute, kNone), "the copy follows the read in the other state");
    CHECK(Waits(write, kNone, kNone, kNone), "the write follows the copy by order alone");
    Close(s_device);
}

// A write after reads in two classes follows the last of the other one. The
// first read follows the first write; the second, in the same state, needs
// no barrier after the first, so it follows the pass whose barrier set the
// state.
static void TestWriteAfterReads(void)
{
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    mrhiPassId first =
        Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopyDestination, 0), false);
    mrhiPassId compute =
        Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId graphics = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId second =
        Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopyDestination, 0), true);
    Submit();
    CHECK(Waits(compute, first, kNone, kNone), "the first read follows the first write");
    CHECK(Waits(graphics, kNone, compute, kNone), "the second read follows the first");
    CHECK(Waits(second, kNone, compute, kNone), "the second write follows the other class's read");
    Close(s_device);
}

// A read that needs no barrier follows the pass whose barrier set the
// part's state, not the write before it: the order carries through.
static void TestReadAfterRead(void)
{
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    mrhiPassId write =
        Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageWrite, 0), false);
    mrhiPassId read = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId again = Pass(mrhi_passGraphics, Access(buffer, mrhi_accessStorageRead, 0), true);
    mrhiPassId copy = Pass(mrhi_passTransfer, Access(buffer, mrhi_accessCopySource, 0), true);
    Submit();
    CHECK(Waits(read, kNone, write, kNone), "the first read follows the write");
    CHECK(Waits(again, kNone, kNone, kNone), "one in the same state follows it by order alone");
    CHECK(Waits(copy, kNone, kNone, kNone), "and so does one in another state");
    Close(s_device);
}

// Parts that do not meet order nothing: another class's write to one mip
// and a read of another.
static void TestDisjointParts(void)
{
    Open();
    Begin();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.mipLevels = 2;
    mrhiResourceId texture = {0};
    CHECK(mrhiDeclareTexture(s_device, &def, &texture) == mrhi_success, "a texture");
    mrhiPassId write =
        Pass(mrhi_passAsyncCompute, Access(texture, mrhi_accessStorageWrite, 0), true);
    mrhiPassId read = Pass(mrhi_passGraphics, Access(texture, mrhi_accessSampled, 1), true);
    Submit();
    CHECK(Waits(write, kNone, kNone, kNone) && Waits(read, kNone, kNone, kNone),
          "no order between different mips");
    Close(s_device);
}

// Planes keep their order apart: after a write to both, another class's
// read of the depth plane leaves the stencil plane's writer as it was, so
// a third class's read of the stencil plane follows the writer alone.
static void TestPlanes(void)
{
    Open();
    Begin();
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatDepthStencil;
    textureDef.width = 64;
    textureDef.height = 64;
    mrhiResourceId depth = {0};
    CHECK(mrhiDeclareTexture(s_device, &textureDef, &depth) == mrhi_success, "a depth texture");
    mrhiPassDef def = mrhiDefaultPassDef();
    def.depthTarget = (mrhiDepthTarget){
        .resource = depth,
        .depthLoad = mrhi_loadClear,
        .stencilLoad = mrhi_loadClear,
    };
    mrhiPassId write = {0};
    CHECK(mrhiAddPass(s_device, &def, &write) == mrhi_success, "the write");
    mrhiAccess depthOnly = Access(depth, mrhi_accessSampled, 0);
    depthOnly.range.aspect = mrhi_aspectDepthOnly;
    mrhiPassId sample = Pass(mrhi_passAsyncCompute, depthOnly, true);
    mrhiAccess stencilOnly = Access(depth, mrhi_accessCopySource, 0);
    stencilOnly.range.aspect = mrhi_aspectStencilOnly;
    mrhiPassId copy = Pass(mrhi_passTransfer, stencilOnly, true);
    Submit();
    CHECK(Waits(sample, write, kNone, kNone), "the depth read follows the write");
    CHECK(Waits(copy, kNone, kNone, kNone), "the stencil read follows the write by order alone");
    Close(s_device);
}

// Memory a declared buffer takes over from one another class used: every
// use of it follows that class's last use of the memory.
static void TestAliasing(void)
{
    Open();
    Begin();
    mrhiResourceId early = Buffer();
    mrhiResourceId late = Buffer();
    mrhiPassId write =
        Pass(mrhi_passAsyncCompute, Access(early, mrhi_accessStorageWrite, 0), false);
    mrhiPassId read = Pass(mrhi_passAsyncCompute, Access(early, mrhi_accessStorageRead, 0), true);
    mrhiPassId copy = Pass(mrhi_passTransfer, Access(late, mrhi_accessCopyDestination, 0), false);
    mrhiPassId graphics = Pass(mrhi_passGraphics, Access(late, mrhi_accessStorageRead, 0), true);
    mrhiResourcePlan earlyPlan;
    mrhiResourcePlan latePlan;
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success &&
              mrhiResource_GetPlan(s_device, early, &earlyPlan) == mrhi_success &&
              mrhiResource_GetPlan(s_device, late, &latePlan) == mrhi_success &&
              latePlan.memoryOffset == earlyPlan.memoryOffset,
          "the later buffer takes the earlier one's memory");
    Submit();
    CHECK(Waits(write, kNone, kNone, kNone), "the first use follows nothing");
    CHECK(Waits(copy, kNone, read, kNone),
          "the new resource's first use follows the old one's last");
    CHECK(Waits(graphics, kNone, read, kNone), "its read follows that use too");
    Close(s_device);
}

// A native pass follows every class's passes before it, and every class's
// passes after it follow it.
static void TestNative(void)
{
    s_adapter.info.driver = mrhi_driverVulkan;
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    mrhiPassId compute =
        Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageWrite, 0), true);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.native = true;
    def.neverCull = true;
    mrhiPassId native = {0};
    CHECK(mrhiAddPass(s_device, &def, &native) == mrhi_success, "a native pass");
    // An imported buffer, which takes no frame memory to order it.
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 256;
    bufferDef.usage = mrhi_bufferCopyDestination;
    mrhiBufferId object = {0};
    mrhiResourceId other = {0};
    CHECK(mrhiCreateBuffer(s_device, &bufferDef, &object) == mrhi_success &&
              mrhiImportBuffer(s_device, object, &other) == mrhi_success,
          "an imported buffer");
    mrhiPassId copy = Pass(mrhi_passTransfer, Access(other, mrhi_accessCopyDestination, 0), true);
    Submit();
    CHECK(Waits(native, kNone, compute, Zeroing(native)),
          "the native pass follows the passes before it, the zeroing among them");
    CHECK(Waits(copy, native, kNone, kNone), "a later pass follows the native pass");
    Close(s_device);
}

// A pass of a class writing a buffer, timed by two queries of a set.
static mrhiPassId TimedPass(mrhiPassClass passClass, mrhiAccess access, mrhiQuerySetId set,
                            uint32_t begin)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.accesses = &access;
    def.accessCount = 1;
    def.neverCull = true;
    def.timestampQuerySet = set;
    def.timestampBegin = begin;
    def.timestampEnd = begin + 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(s_device, &def, &pass) == mrhi_success, "a timed pass");
    return pass;
}

// An imported buffer, which takes no frame memory to order it.
static mrhiResourceId Imported(mrhiBufferUsage usage)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    def.usage = usage;
    mrhiBufferId object = {0};
    mrhiResourceId buffer = {0};
    CHECK(mrhiCreateBuffer(s_device, &def, &object) == mrhi_success &&
              mrhiImportBuffer(s_device, object, &buffer) == mrhi_success,
          "an imported buffer");
    return buffer;
}

// A pass that may resolve queries, with a query resolve access, follows
// every class's timed passes before it, which share no resource with it;
// a timed pass after it follows it, and an untimed one does not. The
// resolve is recorded only after the compile, so the access is what
// orders it.
static void TestTimestamps(void)
{
    s_adapter.features.timestampQuery = true;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.features.timestampQuery = true;
    OpenDef(deviceDef);
    mrhiQuerySetDef setDef = mrhiDefaultQuerySetDef();
    setDef.kind = mrhi_queryTimestamp;
    setDef.count = 8;
    mrhiQuerySetId set = {0};
    CHECK(mrhiCreateQuerySet(s_device, &setDef, &set) == mrhi_success, "a timestamp set");
    Begin();
    mrhiPassId compute =
        TimedPass(mrhi_passAsyncCompute,
                  Access(Imported(mrhi_bufferStorage), mrhi_accessStorageWrite, 0), set, 0);
    mrhiPassId transfer = TimedPass(
        mrhi_passTransfer,
        Access(Imported(mrhi_bufferCopyDestination), mrhi_accessCopyDestination, 0), set, 2);
    mrhiPassId plain =
        Pass(mrhi_passGraphics,
             Access(Imported(mrhi_bufferCopyDestination), mrhi_accessCopyDestination, 0), true);
    mrhiPassId resolve =
        Pass(mrhi_passGraphics,
             Access(Imported(mrhi_bufferQueryResolve), mrhi_accessQueryResolve, 0), true);
    mrhiPassId later =
        TimedPass(mrhi_passAsyncCompute,
                  Access(Imported(mrhi_bufferStorage), mrhi_accessStorageWrite, 0), set, 4);
    mrhiPassId untimed =
        Pass(mrhi_passTransfer,
             Access(Imported(mrhi_bufferCopyDestination), mrhi_accessCopyDestination, 0), true);
    Submit();
    CHECK(Waits(plain, kNone, kNone, kNone),
          "a graphics pass that resolves nothing follows none on another queue");
    CHECK(Waits(resolve, kNone, compute, transfer), "the resolving pass follows the timed passes");
    CHECK(Waits(later, resolve, kNone, kNone), "a later timed pass follows the resolving pass");
    CHECK(Waits(untimed, Zeroing(untimed), kNone, kNone),
          "an untimed pass follows only its new buffer's zeroing");
    Close(s_device);
    s_adapter.features.timestampQuery = false;
}

// A transfer pass that writes or reads a buffer.
static mrhiPassId Copied(mrhiResourceId resource, bool writes)
{
    return Pass(mrhi_passTransfer,
                Access(resource, writes ? mrhi_accessCopyDestination : mrhi_accessCopySource, 0),
                true);
}

// The classes transfer passes are handed over as. One whose copies nothing
// else touches keeps its own, as an upload for a later frame. One that
// writes what a graphics pass reads, or reads what one wrote, runs as
// graphics, as does the copy that feeds it, but not another beside them. One
// that shares with async compute passes alone runs as those. The library's
// zeroing runs as what uses the objects first, and takes no copy with it.
static void TestTransferClasses(void)
{
    const mrhiBufferUsage usage =
        mrhi_bufferStorage | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    Open();
    Begin();
    mrhiPassId alone = Copied(Imported(usage), true);
    Submit();
    CHECK(Runs(alone, mrhi_passTransfer) && Runs(Zeroing(alone), mrhi_passTransfer),
          "a copy for a later frame on its own, and the zeroing with it");
    Begin();
    mrhiResourceId drawn = Imported(usage);
    mrhiResourceId fed = Imported(usage);
    mrhiResourceId streamed = Imported(usage);
    mrhiResourceId computed = Imported(usage);
    mrhiPassId feeding = Copied(fed, true);
    const mrhiAccess moves[2] = {Access(fed, mrhi_accessCopySource, 0),
                                 Access(drawn, mrhi_accessCopyDestination, 0)};
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = mrhi_passTransfer;
    def.accesses = moves;
    def.accessCount = 2;
    mrhiPassId moving = {0};
    CHECK(mrhiAddPass(s_device, &def, &moving) == mrhi_success, "a copy between two buffers");
    mrhiPassId streaming = Copied(streamed, true);
    mrhiPassId uploading = Copied(computed, true);
    mrhiPassId drawing = Pass(mrhi_passGraphics, Access(drawn, mrhi_accessStorageRead, 0), true);
    mrhiPassId computing =
        Pass(mrhi_passAsyncCompute, Access(computed, mrhi_accessStorageReadWrite, 0), true);
    mrhiPassId reading = Copied(computed, false);
    Submit();
    CHECK(Runs(Zeroing(drawing), mrhi_passGraphics), "the zeroing with the draws");
    CHECK(Runs(moving, mrhi_passGraphics) && Runs(feeding, mrhi_passGraphics),
          "a copy with the pass that reads it, and the copy before it too");
    CHECK(Runs(streaming, mrhi_passTransfer), "a copy for a later frame beside them");
    CHECK(Runs(uploading, mrhi_passAsyncCompute) && Runs(reading, mrhi_passAsyncCompute),
          "copies with the async compute pass alone that uses them");
    CHECK(Waits(drawing, kNone, kNone, kNone) && Waits(computing, kNone, kNone, kNone) &&
              Waits(uploading, Zeroing(drawing), kNone, kNone) &&
              Waits(streaming, Zeroing(drawing), kNone, kNone),
          "nothing waits for another queue but for the zeroing");
    Close(s_device);
}

// Passes of one class follow one another by order alone.
static void TestOneClass(void)
{
    Open();
    Begin();
    mrhiResourceId buffer = Buffer();
    mrhiPassId write =
        Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageWrite, 0), false);
    mrhiPassId read = Pass(mrhi_passAsyncCompute, Access(buffer, mrhi_accessStorageRead, 0), true);
    Submit();
    CHECK(Waits(write, kNone, kNone, kNone) && Waits(read, kNone, kNone, kNone),
          "no wait within a class");
    Close(s_device);
}

// A pass of a class with one access to a texture's mips and layers.
static mrhiPassId PartPass(mrhiPassClass passClass, mrhiResourceId texture, mrhiAccessKind kind,
                           mrhiTextureRange range)
{
    return Pass(passClass, (mrhiAccess){.resource = texture, .kind = kind, .range = range}, true);
}

// A transfer pass goes with the passes that use the part of a texture it
// writes, and keeps its own class where they use others, as when a mip or a
// layer is streamed into a texture in use. A 3D texture's slices are one
// part.
static void TestTransferParts(void)
{
    Open();
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.kind = mrhi_texture2dArray;
    def.format = mrhi_formatRgba8Unorm;
    def.width = 64;
    def.height = 64;
    def.depthOrLayers = 4;
    def.mipLevels = 4;
    def.usage = mrhi_textureSampled | mrhi_textureCopySource | mrhi_textureCopyDestination;
    mrhiTextureId object = {0};
    CHECK(mrhiCreateTexture(s_device, &def, &object) == mrhi_success, "a texture");
    def.kind = mrhi_texture3d;
    mrhiTextureId solid = {0};
    CHECK(mrhiCreateTexture(s_device, &def, &solid) == mrhi_success, "a 3D texture");
    Begin();
    mrhiResourceId texture = {0};
    mrhiResourceId volume = {0};
    CHECK(mrhiImportTexture(s_device, object, &texture) == mrhi_success &&
              mrhiImportTexture(s_device, solid, &volume) == mrhi_success,
          "both imported");
    const mrhiAccessKind copied = mrhi_accessCopyDestination;
    const mrhiAccessKind sampled = mrhi_accessSampled;
    mrhiPassId mip = PartPass(mrhi_passTransfer, texture, copied,
                              (mrhiTextureRange){.mipCount = 1, .layerCount = 4});
    mrhiPassId layer =
        PartPass(mrhi_passTransfer, texture, copied,
                 (mrhiTextureRange){.baseMip = 1, .mipCount = 1, .baseLayer = 3, .layerCount = 1});
    mrhiPassId read =
        PartPass(mrhi_passTransfer, texture, copied,
                 (mrhiTextureRange){.baseMip = 1, .mipCount = 1, .baseLayer = 0, .layerCount = 1});
    mrhiPassId computed =
        PartPass(mrhi_passTransfer, texture, copied,
                 (mrhiTextureRange){.baseMip = 3, .mipCount = 1, .baseLayer = 0, .layerCount = 4});
    mrhiPassId coarse = PartPass(mrhi_passTransfer, volume, copied,
                                 (mrhiTextureRange){.baseMip = 2, .mipCount = 1, .layerCount = 1});
    mrhiPassId fine = PartPass(mrhi_passTransfer, volume, copied,
                               (mrhiTextureRange){.mipCount = 1, .layerCount = 1});
    PartPass(mrhi_passGraphics, texture, sampled,
             (mrhiTextureRange){.baseMip = 1, .mipCount = 2, .layerCount = 3});
    PartPass(mrhi_passAsyncCompute, texture, sampled,
             (mrhiTextureRange){.baseMip = 3, .mipCount = 1, .layerCount = 1});
    PartPass(mrhi_passGraphics, volume, sampled,
             (mrhiTextureRange){.baseMip = 1, .mipCount = 3, .layerCount = 1});
    Submit();
    CHECK(Runs(mip, mrhi_passTransfer), "a mip no pass samples beside the frame");
    CHECK(Runs(layer, mrhi_passTransfer), "a layer no pass samples beside the frame");
    CHECK(Runs(read, mrhi_passGraphics), "a part a graphics pass samples with it");
    CHECK(Runs(computed, mrhi_passAsyncCompute), "a part async compute alone samples with it");
    CHECK(Runs(coarse, mrhi_passGraphics) && Runs(fine, mrhi_passTransfer),
          "a 3D texture's sampled mip with its reader, another beside it");
    CHECK(Waits(mip, Zeroing(mip), kNone, kNone) && Waits(layer, Zeroing(mip), kNone, kNone),
          "and they wait for the zeroing alone");
    Close(s_device);
}

int main(void)
{
    ResetAdapter();
    TestReadAfterWrite();
    TestWriteAfterReads();
    TestReadAfterRead();
    TestCarriedRead();
    TestLaterReader();
    TestUnsealed();
    TestReadStates();
    TestDisjointParts();
    TestPlanes();
    TestAliasing();
    TestNative();
    TestTimestamps();
    TestTransferClasses();
    TestTransferParts();
    TestOneClass();
    return s_failures == 0 ? 0 : 1;
}
