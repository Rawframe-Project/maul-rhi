// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Which dispatches of a pass a driver is told may overlap, on a test driver
// device: those that write nothing another of their group reads or writes.
// First by hand, each rule at its edges; then passes of random tables,
// where every pair told to overlap is compared byte for byte.

#include "device_core.h"
#include "test_container.h"
#include "test_device_setup.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/heap.h"

// The buffers and textures of a frame, and the bytes of a buffer.
#define BUFFERS  3
#define TEXTURES 2
#define BYTES    4096

// The dispatches of a pass at most, by hand and at random.
#define MOST   12
#define RANDOM 24

static mrhiDevice* s_device;
static mrhiComputePipelineId s_pipeline;
static mrhiBufferId s_buffers[BUFFERS];
static mrhiTextureId s_textures[TEXTURES];
static mrhiBufferId s_arguments;

// What a dispatch binds: the part of a buffer it may write, the part of one
// it reads, and the texture whose second mip it writes and whose first it
// samples. An index of 0 names an object of the dispatch's own.
typedef struct Bound
{
    uint32_t written;
    uint32_t writtenAt;
    uint32_t writtenBytes;
    uint32_t read;
    uint32_t readAt;
    uint32_t readBytes;
    uint32_t storage;
    uint32_t sampled;
} Bound;

static mrhiComputePipelineId MakePipelineOf(void);

static mrhiComputePipelineId MakePipeline(mrhiShaderHeapUses heapUses)
{
    // Table 0: a storage buffer and a read-only one. Table 1: a storage
    // texture, written, and a sampled one.
    memset(&s_sections[BINDINGS].bytes, 0, sizeof(s_sections[BINDINGS].bytes));
    s_sections[BINDINGS].size = 0;
    Binding(0, 0, 0, mrhi_bindingStorageBuffer, mrhi_stageCompute);
    Binding(1, 0, 1, mrhi_bindingReadOnlyStorageBuffer, mrhi_stageCompute);
    uint8_t* storage = Binding(2, 1, 0, mrhi_bindingStorageTexture, mrhi_stageCompute);
    storage[10] = mrhi_texture2d;
    storage[11] = mrhi_storageWriteOnly;
    Put16(storage + 12, mrhi_formatRgba8Unorm);
    uint8_t* sampled = Binding(3, 1, 1, mrhi_bindingSampledTexture, mrhi_stageCompute);
    sampled[9] = mrhi_sampleFloat;
    sampled[10] = mrhi_texture2d;
    // A shader that reads heaps has no WGSL.
    Put32(Record(ENTRIES, 2, 48) + 44, heapUses);
    s_sections[WGSL].size = heapUses != 0 ? 0 : 8;
    return MakePipelineOf();
}

// A pipeline of the sections as they stand.
static mrhiComputePipelineId MakePipelineOf(void)
{
    Assemble();
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_container;
    shaderDef.byteCount = s_size;
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(s_device, &shaderDef, &shader) == mrhi_success, "a shader");
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.shader = shader;
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request;
    mrhiDeviceNotification record;
    CHECK(mrhiCreateComputePipeline(s_device, &def, &pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(s_device, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a pipeline");
    CHECK(mrhiDestroyShader(s_device, shader) == mrhi_success, "its shader destroyed");
    return pipeline;
}

static void Open(void)
{
    s_adapter.features.bindlessSampling = true;
    s_adapter.features.bindlessHeterogeneous = true;
    s_adapter.limits.heapSize = 16;
    s_adapter.limits.samplerHeapSize = 16;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.features.bindlessSampling = true;
    def.features.bindlessHeterogeneous = true;
    def.limits.heapSize = 16;
    def.limits.samplerHeapSize = 16;
    s_device = OpenWith(def, true);
    Reset();
    s_pipeline = MakePipeline(0);
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = BYTES;
    bufferDef.usage = mrhi_bufferStorage;
    for (uint32_t i = 0; i < BUFFERS; ++i)
    {
        CHECK(mrhiCreateBuffer(s_device, &bufferDef, &s_buffers[i]) == mrhi_success, "a buffer");
    }
    bufferDef.usage = mrhi_bufferIndirect;
    CHECK(mrhiCreateBuffer(s_device, &bufferDef, &s_arguments) == mrhi_success, "arguments");
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 16;
    textureDef.height = 16;
    textureDef.mipLevels = 2;
    textureDef.usage = mrhi_textureStorage | mrhi_textureSampled;
    for (uint32_t i = 0; i < TEXTURES; ++i)
    {
        CHECK(mrhiCreateTexture(s_device, &textureDef, &s_textures[i]) == mrhi_success,
              "a texture");
    }
}

// A frame's imported objects, and those declared for one dispatch each.
typedef struct Frame
{
    mrhiResourceId buffers[BUFFERS];
    mrhiResourceId textures[TEXTURES];
    mrhiResourceId arguments;
    mrhiResourceId ownWritten[RANDOM];
    mrhiResourceId ownStorage[RANDOM];
    mrhiResourceId ownRead;
    mrhiResourceId ownSampled;
    mrhiPassId pass;
} Frame;

static mrhiAccess Access(mrhiResourceId resource, mrhiAccessKind kind, uint32_t mip)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.baseMip = mip, .mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

// Opens a frame of one compute pass for so many dispatches, begun, with its
// pipeline set.
static Frame OpenFrame(uint32_t dispatches, mrhiHeapId heap)
{
    Frame frame = {0};
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(s_device, &frameDef) == mrhi_success, "begun");
    mrhiAccess accesses[BUFFERS + 2 * TEXTURES + 1 + 2 * RANDOM + 2];
    uint32_t count = 0;
    bool made = true;
    for (uint32_t i = 0; i < BUFFERS; ++i)
    {
        made = made && mrhiImportBuffer(s_device, s_buffers[i], &frame.buffers[i]) == mrhi_success;
        accesses[count++] = Access(frame.buffers[i], mrhi_accessStorageReadWrite, 0);
    }
    for (uint32_t i = 0; i < TEXTURES; ++i)
    {
        made =
            made && mrhiImportTexture(s_device, s_textures[i], &frame.textures[i]) == mrhi_success;
        accesses[count] = Access(frame.textures[i], mrhi_accessSampled, 0);
        accesses[count++].range.mipCount = 1;
        accesses[count] = Access(frame.textures[i], mrhi_accessStorageWrite, 1);
        accesses[count++].range.mipCount = 1;
    }
    made = made && mrhiImportBuffer(s_device, s_arguments, &frame.arguments) == mrhi_success;
    accesses[count++] = Access(frame.arguments, mrhi_accessIndirect, 0);
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = BYTES;
    mrhiTextureDef textureDef = mrhiDefaultTextureDef();
    textureDef.format = mrhi_formatRgba8Unorm;
    textureDef.width = 16;
    textureDef.height = 16;
    for (uint32_t i = 0; i < dispatches; ++i)
    {
        made = made &&
               mrhiDeclareBuffer(s_device, &bufferDef, &frame.ownWritten[i]) == mrhi_success &&
               mrhiDeclareTexture(s_device, &textureDef, &frame.ownStorage[i]) == mrhi_success;
        accesses[count++] = Access(frame.ownWritten[i], mrhi_accessStorageWrite, 0);
        accesses[count++] = Access(frame.ownStorage[i], mrhi_accessStorageWrite, 0);
    }
    // What every dispatch may read: written by a pass before.
    made = made && mrhiDeclareBuffer(s_device, &bufferDef, &frame.ownRead) == mrhi_success &&
           mrhiDeclareTexture(s_device, &textureDef, &frame.ownSampled) == mrhi_success;
    CHECK(made, "its objects");
    const mrhiAccess writes[2] = {Access(frame.ownRead, mrhi_accessCopyDestination, 0),
                                  Access(frame.ownSampled, mrhi_accessCopyDestination, 0)};
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.accesses = writes;
    def.accessCount = 2;
    mrhiPassId before = {0};
    CHECK(mrhiAddPass(s_device, &def, &before) == mrhi_success, "a pass writing two");
    accesses[count++] = Access(frame.ownRead, mrhi_accessStorageRead, 0);
    accesses[count++] = Access(frame.ownSampled, mrhi_accessSampled, 0);
    def.accesses = accesses;
    def.accessCount = count;
    def.heap = heap;
    CHECK(mrhiAddPass(s_device, &def, &frame.pass) == mrhi_success &&
              mrhiDevice_CompileFrame(s_device) == mrhi_success &&
              mrhiPass_Begin(s_device, frame.pass) == mrhi_success &&
              mrhiPass_SetComputePipeline(s_device, frame.pass, s_pipeline) == mrhi_success,
          "a pass with its pipeline");
    return frame;
}

static mrhiBinding BufferPart(mrhiResourceId buffer, uint32_t slot, uint32_t at, uint32_t bytes)
{
    return (mrhiBinding){.slot = slot, .resource = buffer, .offset = at, .size = bytes};
}

static mrhiBinding Mip(mrhiResourceId texture, uint32_t slot, uint32_t mip)
{
    return (mrhiBinding){
        .slot = slot,
        .resource = texture,
        .range = {.baseMip = mip, .mipCount = 1, .layerCount = 1},
    };
}

// Sets both tables for a dispatch, by its number in the pass.
static void SetTables(const Frame* frame, uint32_t number, const Bound* bound)
{
    const mrhiBinding buffers[2] = {
        bound->written == 0 ? BufferPart(frame->ownWritten[number], 0, 0, BYTES)
                            : BufferPart(frame->buffers[bound->written - 1], 0, bound->writtenAt,
                                         bound->writtenBytes),
        bound->read == 0
            ? BufferPart(frame->ownRead, 1, 0, BYTES)
            : BufferPart(frame->buffers[bound->read - 1], 1, bound->readAt, bound->readBytes),
    };
    const mrhiBinding textures[2] = {
        bound->storage == 0 ? Mip(frame->ownStorage[number], 0, 0)
                            : Mip(frame->textures[bound->storage - 1], 0, 1),
        bound->sampled == 0 ? Mip(frame->ownSampled, 1, 0)
                            : Mip(frame->textures[bound->sampled - 1], 1, 0),
    };
    CHECK(mrhiPass_SetBindings(s_device, frame->pass, 0, buffers, 2) == mrhi_success &&
              mrhiPass_SetBindings(s_device, frame->pass, 1, textures, 2) == mrhi_success,
          "both tables");
}

static void Dispatch(const Frame* frame, bool indirect)
{
    CHECK((indirect ? mrhiPass_DispatchIndirect(s_device, frame->pass, frame->arguments, 0)
                    : mrhiPass_Dispatch(s_device, frame->pass, 1, 1, 1)) == mrhi_success,
          "a dispatch");
}

// Reads the marks of the pass's dispatches: '1' for each that may overlap.
static void Marks(const Frame* frame, char marks[RANDOM + 1])
{
    uint32_t count = 0;
    for (uint32_t chunk = s_device->framePasses[frame->pass.index1 - 1].firstChunk; chunk != 0;
         chunk = s_device->frameChunks[chunk - 1].next)
    {
        const mrhiCommandChunk* at = &s_device->frameChunks[chunk - 1];
        for (uint32_t i = 0; i < at->count; i += 1u + at->commands[i].payload)
        {
            const mrhiCommand* command = &at->commands[i];
            if (command->type == mrhiCommandDispatch ||
                command->type == mrhiCommandDispatchIndirect)
            {
                CHECK(command->d <= 1 && count < RANDOM, "a mark");
                marks[count++] = command->d == 0 ? '0' : '1';
            }
        }
    }
    marks[count] = '\0';
}

static void CloseFrame(void)
{
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

static void TestRules(void)
{
    static const struct
    {
        const char* what;
        const char* marks;
        Bound bound[MOST];
    } kCases[] = {
        {"objects of their own", "0111", {{0}, {0}, {0}, {0}}},
        {"one written by both",
         "00",
         {{.written = 1, .writtenBytes = 64}, {.written = 1, .writtenBytes = 64}}},
        {"ranges that touch",
         "0111",
         {{.written = 1, .writtenBytes = 256},
          {.written = 1, .writtenAt = 256, .writtenBytes = 256},
          {.written = 1, .writtenAt = 768, .writtenBytes = 256},
          {.written = 1, .writtenAt = 512, .writtenBytes = 256}}},
        {"a read between two writes",
         "011",
         {{.written = 1, .writtenBytes = 256},
          {.written = 1, .writtenAt = 512, .writtenBytes = 256},
          {.read = 1, .readAt = 256, .readBytes = 256}}},
        {"a read over the second of two writes",
         "010",
         {{.written = 1, .writtenBytes = 256},
          {.written = 1, .writtenAt = 512, .writtenBytes = 256},
          {.read = 1, .readAt = 256, .readBytes = 260}}},
        {"a write between two reads",
         "011",
         {{.read = 1, .readBytes = 256},
          {.read = 1, .readAt = 512, .readBytes = 256},
          {.written = 1, .writtenAt = 256, .writtenBytes = 256}}},
        {"ranges that share a word",
         "00",
         {{.written = 1, .writtenBytes = 260},
          {.written = 1, .writtenAt = 256, .writtenBytes = 4}}},
        {"a read after a write",
         "00",
         {{.written = 1, .writtenBytes = 256}, {.read = 1, .readBytes = 256}}},
        {"a write after a read",
         "00",
         {{.read = 1, .readBytes = 256}, {.written = 1, .writtenBytes = 256}}},
        {"reads of one range",
         "0111",
         {{.read = 1, .readBytes = 256},
          {.read = 1, .readBytes = 256},
          {.read = 1, .readBytes = BYTES},
          {.written = 2, .writtenBytes = 256, .read = 1, .readBytes = 256}}},
        {"a read beside a write",
         "01",
         {{.written = 1, .writtenBytes = 256}, {.read = 1, .readAt = 256, .readBytes = 256}}},
        {"another buffer",
         "01",
         {{.written = 1, .writtenBytes = 256}, {.written = 2, .writtenBytes = 256}}},
        // The third meets the first, two back; the fourth only the third.
        {"one that met an earlier one",
         "0100",
         {{.written = 1, .writtenBytes = 256},
          {0},
          {.read = 1, .readBytes = 256},
          {.written = 1, .writtenBytes = 256}}},
        // The second waits for the first, so the third, which meets only the
        // first, need not.
        {"what the last wait covers",
         "001",
         {{.written = 1, .writtenBytes = 256, .read = 2, .readBytes = 256},
          {.written = 1, .writtenBytes = 256},
          {.written = 2, .writtenBytes = 256}}},
        // Steps of two emitters, step by step and emitter by emitter.
        {"step by step",
         "0101",
         {{.written = 1, .writtenBytes = 256},
          {.written = 2, .writtenBytes = 256},
          {.read = 1, .readBytes = 256},
          {.read = 2, .readBytes = 256}}},
        {"emitter by emitter",
         "0010",
         {{.written = 1, .writtenBytes = 256},
          {.read = 1, .readBytes = 256},
          {.written = 2, .writtenBytes = 256},
          {.read = 2, .readBytes = 256}}},
        {"a texture written by both", "00", {{.storage = 1}, {.storage = 1}}},
        {"a texture written, then sampled", "00", {{.storage = 1}, {.sampled = 1}}},
        {"a texture sampled by both", "01", {{.sampled = 1}, {.sampled = 1}}},
        {"two textures", "01", {{.storage = 1, .sampled = 2}, {0}}},
    };
    Open();
    for (size_t c = 0; c < sizeof(kCases) / sizeof(kCases[0]); ++c)
    {
        uint32_t count = (uint32_t)strlen(kCases[c].marks);
        for (uint32_t indirect = 0; indirect < 2; ++indirect)
        {
            Frame frame = OpenFrame(count, (mrhiHeapId){0});
            for (uint32_t i = 0; i < count; ++i)
            {
                SetTables(&frame, i, &kCases[c].bound[i]);
                Dispatch(&frame, indirect != 0);
            }
            char marks[RANDOM + 1];
            Marks(&frame, marks);
            if (strcmp(marks, kCases[c].marks) != 0)
            {
                printf("%s: %s, wanted %s\n", kCases[c].what, marks, kCases[c].marks);
                CHECK(false, "the marks of a case");
            }
            CloseFrame();
        }
    }
    Close(s_device);
}

// Tables that stay set: a second dispatch under them writes what the first
// did, and one table set anew does not free the other.
static void TestKeptTables(void)
{
    Open();
    mrhiComputePipelineId other = MakePipeline(0);
    Frame frame = OpenFrame(3, (mrhiHeapId){0});
    const Bound none = {0};
    SetTables(&frame, 0, &none);
    Dispatch(&frame, false);
    Dispatch(&frame, false);
    // Another pipeline of the same container keeps them.
    CHECK(mrhiPass_SetComputePipeline(s_device, frame.pass, other) == mrhi_success, "another");
    Dispatch(&frame, false);
    const mrhiBinding buffers[2] = {BufferPart(frame.ownWritten[1], 0, 0, BYTES),
                                    BufferPart(frame.ownRead, 1, 0, BYTES)};
    CHECK(mrhiPass_SetBindings(s_device, frame.pass, 0, buffers, 2) == mrhi_success, "one table");
    Dispatch(&frame, false);
    char marks[RANDOM + 1];
    Marks(&frame, marks);
    CHECK(strcmp(marks, "0000") == 0, "a kept table still counts");
    CloseFrame();
    Close(s_device);
}

// A shader that uses storage through a heap waits, and so does the one
// after it, as nobody knows what it reached. One that only samples
// through a heap does not.
static void TestHeaps(void)
{
    Open();
    mrhiHeapDef heapDef = mrhiDefaultHeapDef();
    heapDef.entries = 4;
    heapDef.samplers = 4;
    mrhiHeapId heap = {0};
    CHECK(mrhiCreateHeap(s_device, &heapDef, &heap) == mrhi_success, "a heap");
    static const struct
    {
        mrhiShaderHeapUses uses;
        const char* marks;
    } kCases[] = {
        {mrhi_heapUseSampledTextures | mrhi_heapUseSamplers, "01111"},
        {mrhi_heapUseStorageBuffers, "01001"},
        {mrhi_heapUseStorageTextures, "01001"},
        {mrhi_heapUseStorageBuffers | mrhi_heapUseWrites, "01001"},
    };
    const Bound none = {0};
    for (size_t c = 0; c < sizeof(kCases) / sizeof(kCases[0]); ++c)
    {
        mrhiComputePipelineId reading = MakePipeline(kCases[c].uses);
        Frame frame = OpenFrame(5, heap);
        for (uint32_t i = 0; i < 5; ++i)
        {
            CHECK(mrhiPass_SetComputePipeline(s_device, frame.pass,
                                              i == 2 ? reading : s_pipeline) == mrhi_success,
                  "its pipeline");
            SetTables(&frame, i, &none);
            Dispatch(&frame, false);
        }
        char marks[RANDOM + 1];
        Marks(&frame, marks);
        if (strcmp(marks, kCases[c].marks) != 0)
        {
            printf("heap uses %u: %s, wanted %s\n", (unsigned)kCases[c].uses, marks,
                   kCases[c].marks);
            CHECK(false, "the marks beside a heap");
        }
        CloseFrame();
    }
    Close(s_device);
}

static uint32_t s_random = 12345;

static uint32_t Random(uint32_t below)
{
    s_random = s_random * 1664525u + 1013904223u;
    return (s_random >> 16) % below;
}

// Whether what one dispatch may write meets what another reads or writes.
static bool Conflicts(const Bound* a, const Bound* b)
{
    bool written = a->written != 0 && a->written == b->written &&
                   a->writtenAt < b->writtenAt + b->writtenBytes &&
                   b->writtenAt < a->writtenAt + a->writtenBytes;
    bool read = a->written != 0 && a->written == b->read &&
                a->writtenAt < b->readAt + b->readBytes &&
                b->readAt < a->writtenAt + a->writtenBytes;
    bool image = a->storage != 0 && (a->storage == b->storage || a->storage == b->sampled);
    return written || read || image;
}

// Many dispatches of one group whose spans meet: they are compared only so
// far, and past that one waits, which begins another group.
static void TestLongGroup(void)
{
    Open();
    memset(&s_sections[BINDINGS].bytes, 0, sizeof(s_sections[BINDINGS].bytes));
    s_sections[BINDINGS].size = 0;
    Binding(0, 0, 0, mrhi_bindingReadOnlyStorageBuffer, mrhi_stageCompute);
    mrhiComputePipelineId reading = MakePipelineOf();
    Frame frame = OpenFrame(2, (mrhiHeapId){0});
    const Bound writes[2] = {{.written = 1, .writtenBytes = 256},
                             {.written = 1, .writtenAt = 512, .writtenBytes = 256}};
    for (uint32_t i = 0; i < 2; ++i)
    {
        SetTables(&frame, i, &writes[i]);
        Dispatch(&frame, false);
    }
    CHECK(mrhiPass_SetComputePipeline(s_device, frame.pass, reading) == mrhi_success, "a reader");
    uint32_t waiting = 0;
    for (uint32_t i = 0; i < 1000; ++i)
    {
        const mrhiBinding between = BufferPart(frame.buffers[0], 0, 256, 256);
        CHECK(mrhiPass_SetBindings(s_device, frame.pass, 0, &between, 1) == mrhi_success, "set");
        Dispatch(&frame, false);
        const mrhiFramePass* pass = &s_device->framePasses[frame.pass.index1 - 1];
        const mrhiCommandChunk* last = &s_device->frameChunks[pass->lastChunk - 1];
        waiting += last->commands[last->count - 1].d == 0 ? 1 : 0;
    }
    CHECK(waiting == 1, "one wait, after which nothing written is left to meet");
    CloseFrame();
    Close(s_device);
}

static void TestRandom(void)
{
    Open();
    uint32_t overlapping = 0;
    uint32_t waiting = 0;
    for (uint32_t round = 0; round < 400; ++round)
    {
        Frame frame = OpenFrame(RANDOM, (mrhiHeapId){0});
        Bound bound[RANDOM];
        // Some rounds use few objects, some many.
        uint32_t many = 2 + Random(8);
        for (uint32_t i = 0; i < RANDOM; ++i)
        {
            bound[i] = (Bound){
                .written = Random(many) <= BUFFERS ? Random(BUFFERS + 1) : 0,
                .writtenAt = 256 * Random(8),
                .writtenBytes = 4 + 4 * Random(128),
                .read = Random(many) <= BUFFERS ? Random(BUFFERS + 1) : 0,
                .readAt = 256 * Random(8),
                .readBytes = 4 + 4 * Random(128),
                .storage = Random(many) == 0 ? Random(TEXTURES + 1) : 0,
                .sampled = Random(many) == 0 ? Random(TEXTURES + 1) : 0,
            };
            // One dispatch never both writes and reads an object.
            bound[i].read = bound[i].read == bound[i].written ? 0 : bound[i].read;
            bound[i].sampled = bound[i].sampled == bound[i].storage ? 0 : bound[i].sampled;
            SetTables(&frame, i, &bound[i]);
            Dispatch(&frame, Random(4) == 0);
        }
        char marks[RANDOM + 1];
        Marks(&frame, marks);
        CHECK(strlen(marks) == RANDOM && marks[0] == '0', "the first waits for none");
        uint32_t group = 0;
        for (uint32_t i = 1; i < RANDOM; ++i)
        {
            bool conflicts = false;
            for (uint32_t j = group; j < i; ++j)
            {
                conflicts =
                    conflicts || Conflicts(&bound[j], &bound[i]) || Conflicts(&bound[i], &bound[j]);
            }
            CHECK(marks[i] == '0' || !conflicts, "two that meet never overlap");
            CHECK(marks[i] == '1' || conflicts, "one that meets none never waits");
            overlapping += marks[i] == '1' ? 1 : 0;
            waiting += marks[i] == '0' ? 1 : 0;
            group = marks[i] == '0' ? i : group;
        }
        CloseFrame();
    }
    CHECK(overlapping > 1000 && waiting > 1000, "both kinds seen");
    Close(s_device);
}

int main(void)
{
    ResetAdapter();
    TestRules();
    TestKeptTables();
    TestHeaps();
    TestLongGroup();
    TestRandom();
    return s_failures == 0 ? 0 : 1;
}
