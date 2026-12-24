// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// WebGPU's usage scopes among storage bindings, on a test driver device:
// every pair of two bindings of a draw or a dispatch, of buffers and of
// storage textures, that write or only read, the same object or two, whose
// parts meet, touch or lie apart, in one table or in two, is compared with
// the rules written down plainly here. Then what a pass keeps: a pass with
// targets is one scope, each dispatch one of its own, and a refused call
// leaves nothing behind.

#include "device_core.h"
#include "test_container.h"
#include "test_device_setup.h"

#include "maul-rhi/encoder.h"

static mrhiDevice* s_device;
static mrhiBufferId s_buffers[2];
static mrhiTextureId s_textures[2];
static mrhiTextureId s_target;

#define MIPS   2
#define LAYERS 4

// A binding: whether it may write, which object it names, and its part: a
// buffer's first byte and bytes, or a texture's first layer and layers at
// a mip.
typedef struct Side
{
    bool writes;
    uint32_t object;
    uint32_t mip;
    uint32_t at;
    uint32_t count;
} Side;

// The kinds of pipelines: whether each of two bindings writes, whether
// they lie in two tables, and what they bind.
typedef struct Shape
{
    bool textures;
    bool draws;
    bool apart;
    bool writes[2];
} Shape;

typedef struct Pipeline
{
    mrhiGraphicsPipelineId graphics;
    mrhiComputePipelineId compute;
} Pipeline;

static void Bind(uint32_t index, const Shape* shape)
{
    uint32_t stages = shape->draws ? mrhi_stageFragment : mrhi_stageCompute;
    uint8_t table = shape->apart ? (uint8_t)index : 0;
    uint16_t slot = shape->apart ? 0 : (uint16_t)index;
    if (!shape->textures)
    {
        Binding(index, table, slot,
                shape->writes[index] ? mrhi_bindingStorageBuffer
                                     : mrhi_bindingReadOnlyStorageBuffer,
                stages);
        return;
    }
    uint8_t* at = Binding(index, table, slot, mrhi_bindingStorageTexture, stages);
    at[10] = mrhi_texture2dArray;
    at[11] = shape->writes[index] ? mrhi_storageWriteOnly : mrhi_storageReadOnly;
    Put16(at + 12, mrhi_formatRgba8Unorm);
}

static Pipeline MakePipeline(const Shape* shape)
{
    Reset();
    // No vertex inputs and nothing between the stages.
    s_sections[INPUTS].size = 0;
    s_sections[VARIABLES].size = 0;
    Put16(Record(ENTRIES, 0, 48) + 26, 0);
    Put16(Record(ENTRIES, 0, 48) + 34, 0);
    Put16(Record(ENTRIES, 1, 48) + 32, 0);
    Put16(Record(ENTRIES, 1, 48) + 34, 0);
    memset(&s_sections[BINDINGS].bytes, 0, sizeof(s_sections[BINDINGS].bytes));
    s_sections[BINDINGS].size = 0;
    Bind(0, shape);
    Bind(1, shape);
    Assemble();
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_container;
    shaderDef.byteCount = s_size;
    mrhiShaderId shader = {0};
    CHECK(mrhiCreateShader(s_device, &shaderDef, &shader) == mrhi_success, "a shader");
    Pipeline pipeline = {{0}, {0}};
    mrhiRequestId request;
    if (shape->draws)
    {
        mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
        def.shader = shader;
        def.vertexEntry = "vs";
        def.vertexEntryLength = 2;
        def.fragmentEntry = "fs";
        def.fragmentEntryLength = 2;
        def.colorTargets[0].format = mrhi_formatRgba8Unorm;
        def.colorTargetCount = 1;
        CHECK(mrhiCreateGraphicsPipeline(s_device, &def, &pipeline.graphics, &request) ==
                  mrhi_success,
              "a graphics pipeline");
    }
    else
    {
        mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
        def.shader = shader;
        def.entry = "cs";
        def.entryLength = 2;
        CHECK(mrhiCreateComputePipeline(s_device, &def, &pipeline.compute, &request) ==
                  mrhi_success,
              "a compute pipeline");
    }
    mrhiDeviceNotification record;
    CHECK(mrhiDevice_TakeNotification(s_device, &record) == mrhi_success &&
              record.outcome == mrhi_success && mrhiDestroyShader(s_device, shader) == mrhi_success,
          "it is ready");
    return pipeline;
}

static void DestroyPipeline(const Pipeline* pipeline, bool draws)
{
    CHECK((draws ? mrhiDestroyGraphicsPipeline(s_device, pipeline->graphics)
                 : mrhiDestroyComputePipeline(s_device, pipeline->compute)) == mrhi_success,
          "a pipeline destroyed");
}

static void Open(void)
{
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.budgets.diagnostics = 8;
    s_device = OpenWith(deviceDef, true);
    mrhiBufferDef buffer = mrhiDefaultBufferDef();
    buffer.size = 2048;
    buffer.usage = mrhi_bufferStorage;
    mrhiTextureDef texture = mrhiDefaultTextureDef();
    texture.kind = mrhi_texture2dArray;
    texture.format = mrhi_formatRgba8Unorm;
    texture.width = 16;
    texture.height = 16;
    texture.depthOrLayers = LAYERS;
    texture.mipLevels = MIPS;
    texture.usage = mrhi_textureStorage;
    mrhiTextureDef target = mrhiDefaultTextureDef();
    target.format = mrhi_formatRgba8Unorm;
    target.width = 16;
    target.height = 16;
    target.usage = mrhi_textureRenderTarget;
    bool made = mrhiCreateTexture(s_device, &target, &s_target) == mrhi_success;
    for (uint32_t i = 0; i < 2; ++i)
    {
        made = made && mrhiCreateBuffer(s_device, &buffer, &s_buffers[i]) == mrhi_success &&
               mrhiCreateTexture(s_device, &texture, &s_textures[i]) == mrhi_success;
    }
    CHECK(made, "the objects");
}

// The open frame's pass, declaring every buffer and each mip of every
// texture read and written.
static mrhiPassId s_pass;
static mrhiResourceId s_bound[2][2];

static void BeginPass(bool draws)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId target = {0};
    bool made = mrhiDevice_BeginFrame(s_device, &frame) == mrhi_success &&
                mrhiImportTexture(s_device, s_target, &target) == mrhi_success;
    mrhiAccess accesses[2 + 2 * MIPS];
    uint32_t count = 0;
    for (uint32_t i = 0; i < 2; ++i)
    {
        made = made && mrhiImportBuffer(s_device, s_buffers[i], &s_bound[0][i]) == mrhi_success &&
               mrhiImportTexture(s_device, s_textures[i], &s_bound[1][i]) == mrhi_success;
        accesses[count++] =
            (mrhiAccess){.resource = s_bound[0][i], .kind = mrhi_accessStorageReadWrite};
        for (uint32_t mip = 0; mip < MIPS; ++mip)
        {
            accesses[count++] = (mrhiAccess){
                .resource = s_bound[1][i],
                .kind = mrhi_accessStorageReadWrite,
                .range = {.baseMip = mip, .mipCount = 1, .layerCount = MRHI_REMAINING},
            };
        }
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.accesses = accesses;
    def.accessCount = count;
    def.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = mrhi_loadClear};
    def.colorTargetCount = draws ? 1 : 0;
    CHECK(made && mrhiAddPass(s_device, &def, &s_pass) == mrhi_success &&
              mrhiDevice_CompileFrame(s_device) == mrhi_success &&
              mrhiPass_Begin(s_device, s_pass) == mrhi_success,
          "a pass");
}

static void DropPass(void)
{
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
}

static mrhiBinding BindingOf(const Side* side, bool textures, uint32_t slot)
{
    mrhiBinding binding = {.slot = slot, .resource = s_bound[textures ? 1 : 0][side->object]};
    if (textures)
    {
        binding.viewKind = mrhi_texture2dArray;
        binding.range = (mrhiTextureRange){
            .baseMip = side->mip, .mipCount = 1, .baseLayer = side->at, .layerCount = side->count};
    }
    else
    {
        binding.offset = side->at;
        binding.size = side->count;
    }
    return binding;
}

static void SetPipeline(const Pipeline* pipeline, bool draws)
{
    CHECK((draws
               ? mrhiPass_SetGraphicsPipeline(s_device, s_pass, pipeline->graphics)
               : mrhiPass_SetComputePipeline(s_device, s_pass, pipeline->compute)) == mrhi_success,
          "its pipeline");
}

// Sets both bindings: the first refusal, or success.
static mrhiResult SetBoth(const Shape* shape, const Side sides[2])
{
    const mrhiBinding bindings[2] = {BindingOf(&sides[0], shape->textures, 0),
                                     BindingOf(&sides[1], shape->textures, shape->apart ? 0 : 1)};
    if (!shape->apart)
    {
        return mrhiPass_SetBindings(s_device, s_pass, 0, bindings, 2);
    }
    mrhiResult status = mrhiPass_SetBindings(s_device, s_pass, 0, &bindings[0], 1);
    return status == mrhi_success ? mrhiPass_SetBindings(s_device, s_pass, 1, &bindings[1], 1)
                                  : status;
}

static mrhiResult Run(bool draws)
{
    return draws ? mrhiPass_Draw(s_device, s_pass, 3, 1, 0, 0)
                 : mrhiPass_Dispatch(s_device, s_pass, 1, 1, 1);
}

// Whether the device's latest refusal was this check's, draining its
// diagnostics.
static bool RefusedByScope(void)
{
    mrhiDiagnosticCode code = 0;
    mrhiDiagnostic record;
    while (mrhiDevice_TakeDiagnostic(s_device, &record) == mrhi_success)
    {
        code = record.code;
    }
    return code == mrhi_diagnosticBindingScope;
}

static bool Spans(uint32_t a, uint32_t aCount, uint32_t b, uint32_t bCount)
{
    for (uint32_t i = a; i < a + aCount; ++i)
    {
        if (i >= b && i < b + bCount)
        {
            return true;
        }
    }
    return false;
}

// The rules: whether a pair may be drawn or dispatched with, and whether
// it is refused as soon as it is set.
static bool Allowed(const Shape* shape, const Side sides[2], bool* earlyOut)
{
    const Side* a = &sides[0];
    const Side* b = &sides[1];
    *earlyOut = false;
    if (a->object != b->object || (!a->writes && !b->writes) ||
        (shape->textures && a->mip != b->mip))
    {
        return true;
    }
    bool meet = Spans(a->at, a->count, b->at, b->count);
    if (a->writes != b->writes)
    {
        // A pass with targets tells a texture's uses apart by the accesses
        // declared, here one a mip, not by the layers bound.
        *earlyOut = shape->draws;
        return !shape->draws && shape->textures && !meet;
    }
    return !meet;
}

static void CheckPair(const Shape* shape, const Pipeline* pipeline, const Side sides[2])
{
    bool early = false;
    bool allowed = Allowed(shape, sides, &early);
    BeginPass(shape->draws);
    SetPipeline(pipeline, shape->draws);
    mrhiResult set = SetBoth(shape, sides);
    mrhiResult ran = set == mrhi_success ? Run(shape->draws) : mrhi_success;
    bool right = set == (early ? mrhi_errorInvalid : mrhi_success) &&
                 ran == (allowed || early ? mrhi_success : mrhi_errorInvalid) &&
                 RefusedByScope() == !allowed;
    // Refused the same way again: nothing was noted as right.
    if (set == mrhi_success)
    {
        right = right && Run(shape->draws) == ran && RefusedByScope() == !allowed;
    }
    if (!right)
    {
        printf("%s, %s, %s: %s %u.%u+%u and %s %u.%u+%u%s: set %d, ran %d\n",
               shape->draws ? "draw" : "dispatch", shape->textures ? "textures" : "buffers",
               shape->apart ? "two tables" : "one table", sides[0].writes ? "writes" : "reads",
               sides[0].mip, sides[0].at, sides[0].count, sides[1].writes ? "writes" : "reads",
               sides[1].mip, sides[1].at, sides[1].count,
               sides[0].object == sides[1].object ? "" : " of another", (int)set, (int)ran);
        CHECK(false, "a pair by the rules");
    }
    DropPass();
}

static void TestPairs(void)
{
    // Parts beside the first: the same, touching it before and after,
    // meeting it in its last or first word or layer, and apart.
    static const uint32_t kBytes[][2] = {{256, 260}, {0, 256},  {512, 4},  {512, 256},
                                         {0, 260},   {0, 2048}, {768, 256}};
    static const uint32_t kLayers[][3] = {{1, 1, 2}, {1, 0, 1}, {1, 3, 1}, {1, 2, 2},
                                          {1, 0, 2}, {1, 0, 4}, {0, 1, 2}, {0, 0, 4}};
    uint32_t refused = 0;
    uint32_t ran = 0;
    for (uint32_t c = 0; c < 32; ++c)
    {
        const Shape shape = {.textures = (c & 1) != 0,
                             .draws = (c & 2) != 0,
                             .apart = (c & 4) != 0,
                             .writes = {(c & 8) != 0, (c & 16) != 0}};
        Pipeline pipeline = MakePipeline(&shape);
        uint32_t parts = shape.textures ? 8 : 7;
        for (uint32_t p = 0; p < 2 * parts; ++p)
        {
            const uint32_t* layers = kLayers[p / 2 % 8];
            const uint32_t* bytes = kBytes[p / 2 % 7];
            Side sides[2] = {
                {.writes = shape.writes[0], .at = 256, .count = 260},
                {.writes = shape.writes[1], .object = p % 2, .at = bytes[0], .count = bytes[1]}};
            if (shape.textures)
            {
                sides[0] = (Side){.writes = shape.writes[0], .mip = 1, .at = 1, .count = 2};
                sides[1] = (Side){.writes = shape.writes[1],
                                  .object = p % 2,
                                  .mip = layers[0],
                                  .at = layers[1],
                                  .count = layers[2]};
            }
            CheckPair(&shape, &pipeline, sides);
            bool early = false;
            bool allowed = Allowed(&shape, sides, &early);
            refused += allowed ? 0 : 1;
            ran += allowed ? 1 : 0;
        }
        DestroyPipeline(&pipeline, shape.draws);
    }
    CHECK(refused > 50 && ran > 50, "both outcomes seen");
}

// One scope a dispatch: a buffer written by one and only read by the next
// is what a pass of dispatches is for. One scope a pass with targets: the
// same is refused there, though each draw alone would do.
static void TestScopes(void)
{
    for (uint32_t draws = 0; draws < 2; ++draws)
    {
        const Shape writing = {.draws = draws != 0, .writes = {true, true}};
        const Shape reading = {.draws = draws != 0};
        Pipeline writer = MakePipeline(&writing);
        Pipeline reader = MakePipeline(&reading);
        const Side written[2] = {{.writes = true, .count = 256},
                                 {.writes = true, .at = 256, .count = 256}};
        const Side read[2] = {{.at = 1024, .count = 256}, {.object = 1, .count = 256}};
        BeginPass(draws != 0);
        SetPipeline(&writer, draws != 0);
        CHECK(SetBoth(&writing, written) == mrhi_success && Run(draws != 0) == mrhi_success,
              "a buffer written at two places");
        SetPipeline(&reader, draws != 0);
        mrhiResult status = SetBoth(&reading, read);
        CHECK(status == (draws != 0 ? mrhi_errorInvalid : mrhi_success), "then only read");
        CHECK(RefusedByScope() == (draws != 0), "by this check");
        // The refused table left no mark: its other buffer may be written,
        // and the first one as before.
        const Side other[2] = {{.writes = true, .object = 1, .count = 256},
                               {.writes = true, .count = 256}};
        SetPipeline(&writer, draws != 0);
        CHECK(SetBoth(&writing, other) == mrhi_success && Run(draws != 0) == mrhi_success,
              "what the refused table named, written");
        DropPass();
        // The next frame's pass starts anew.
        BeginPass(draws != 0);
        SetPipeline(&reader, draws != 0);
        CHECK(SetBoth(&reading, read) == mrhi_success && Run(draws != 0) == mrhi_success,
              "only read in another pass");
        DropPass();
        DestroyPipeline(&writer, draws != 0);
        DestroyPipeline(&reader, draws != 0);
    }
}

// Tables that stay set are looked at again with every pipeline and table:
// a pair refused by one is taken after the one at fault is set anew, and
// one taken is refused once a table changes.
static void TestTablesSetAnew(void)
{
    for (uint32_t draws = 0; draws < 2; ++draws)
    {
        const Shape shape = {.draws = draws != 0, .apart = true, .writes = {true, true}};
        Pipeline pipeline = MakePipeline(&shape);
        Side sides[2] = {{.writes = true, .count = 512}, {.writes = true, .at = 256, .count = 512}};
        BeginPass(draws != 0);
        SetPipeline(&pipeline, draws != 0);
        CHECK(SetBoth(&shape, sides) == mrhi_success && Run(draws != 0) == mrhi_errorInvalid,
              "two parts that meet");
        sides[1].at = 512;
        mrhiBinding second = BindingOf(&sides[1], false, 0);
        CHECK(mrhiPass_SetBindings(s_device, s_pass, 1, &second, 1) == mrhi_success &&
                  Run(draws != 0) == mrhi_success && Run(draws != 0) == mrhi_success,
              "moved apart");
        second.offset = 0;
        CHECK(mrhiPass_SetBindings(s_device, s_pass, 1, &second, 1) == mrhi_success &&
                  Run(draws != 0) == mrhi_errorInvalid,
              "and together again");
        SetPipeline(&pipeline, draws != 0);
        CHECK(Run(draws != 0) == mrhi_errorInvalid, "the pipeline set again changes nothing");
        DropPass();
        DestroyPipeline(&pipeline, draws != 0);
    }
}

int main(void)
{
    ResetAdapter();
    Open();
    TestPairs();
    TestScopes();
    TestTablesSetAnew();
    Close(s_device);
    return s_failures == 0 ? 0 : 1;
}
