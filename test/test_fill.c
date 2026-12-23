// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Transients on a test driver device made with fillTransients: each is
// filled whole before the first kept pass that uses it, in every frame,
// but for one that pass clears whole and one that lives only inside its
// render passes, and a buffer of indirect arguments with zeros. The fills
// take none of the program's budgets, and change neither which passes are
// kept, nor where the transients lie, nor which frames compile. What the
// driver is handed of each is checked by its walk of the frame.

#include "test_device_setup.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/resources.h"

static mrhiTestFrameLog s_log;

static mrhiDevice* Open(mrhiDeviceDef def, bool fills)
{
    s_adapter.frameLog = &s_log;
    def.fillTransients = fills;
    return OpenWith(def, true);
}

static void Begin(mrhiDevice* device)
{
    mrhiFrameDef def = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &def) == mrhi_success, "begun");
}

static mrhiResourceId Buffer(mrhiDevice* device, uint64_t size)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    mrhiResourceId resource = {0};
    CHECK(mrhiDeclareBuffer(device, &def, &resource) == mrhi_success, "a buffer");
    return resource;
}

static mrhiResourceId Texture(mrhiDevice* device, mrhiFormat format, uint32_t mips,
                              uint32_t samples)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = format;
    def.width = 16;
    def.height = 16;
    def.mipLevels = mips;
    def.sampleCount = samples;
    mrhiResourceId resource = {0};
    CHECK(mrhiDeclareTexture(device, &def, &resource) == mrhi_success, "a texture");
    return resource;
}

// A pass using resources whole, in one way each.
static mrhiPassId Use(mrhiDevice* device, const mrhiResourceId* resources,
                      const mrhiAccessKind* kinds, uint32_t count, bool neverCull)
{
    mrhiAccess accesses[8] = {0};
    for (uint32_t i = 0; i < count && i < 8; ++i)
    {
        accesses[i] = (mrhiAccess){
            .resource = resources[i],
            .kind = kinds[i],
            .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
        };
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = neverCull;
    def.accesses = accesses;
    def.accessCount = count;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

static mrhiPassId UseOne(mrhiDevice* device, mrhiResourceId resource, mrhiAccessKind kind)
{
    return Use(device, &resource, &kind, 1, true);
}

static mrhiPassId Render(mrhiDevice* device, mrhiResourceId target, mrhiLoadOp load,
                         mrhiStoreOp store)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = load, .store = store};
    def.colorTargetCount = 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a render pass");
    return pass;
}

static mrhiResourcePlan PlanOf(mrhiDevice* device, mrhiResourceId resource)
{
    mrhiResourcePlan plan = {0};
    CHECK(mrhiResource_GetPlan(device, resource, &plan) == mrhi_success, "its plan");
    return plan;
}

static void Compile(mrhiDevice* device)
{
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
}

// Submits the open frame, the log counting it alone.
static void Submit(mrhiDevice* device)
{
    s_log = (mrhiTestFrameLog){0};
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
}

// Without the option nothing is filled; with it a buffer and a texture are,
// by one pass before the one that uses both first, in this frame and the
// next. The pass is the library's: no id of the program's names it, and
// the frame's usage does not count it.
static void TestFilled(void)
{
    for (int fills = 0; fills < 2; ++fills)
    {
        mrhiDevice* device = Open(mrhiDefaultDeviceDef(), fills != 0);
        for (int frame = 0; frame < 2; ++frame)
        {
            Begin(device);
            const mrhiResourceId resources[2] = {Buffer(device, 30),
                                                 Texture(device, mrhi_formatRgba16Float, 3, 1)};
            const mrhiAccessKind writes[2] = {mrhi_accessStorageWrite, mrhi_accessCopyDestination};
            const mrhiAccessKind reads[2] = {mrhi_accessCopySource, mrhi_accessSampled};
            mrhiPassId first = Use(device, resources, writes, 2, true);
            mrhiPassId last = Use(device, resources, reads, 2, true);
            Compile(device);
            for (int i = 0; i < 2; ++i)
            {
                mrhiResourcePlan plan = PlanOf(device, resources[i]);
                CHECK(plan.fill == (fills ? mrhi_transientFillLoud : mrhi_transientFillNone),
                      "what it was filled with");
                CHECK(plan.firstPass.index1 == first.index1 - (uint32_t)fills &&
                          plan.lastPass.index1 == last.index1,
                      "from the pass that fills it");
            }
            bool kept = true;
            mrhiPassId before = {first.index1 - 1, first.generation};
            mrhiPassPlan plan;
            CHECK(mrhiPass_IsKept(device, before, &kept) == mrhi_errorStale &&
                      mrhiPass_GetPlan(device, before, &plan) == mrhi_errorStale &&
                      mrhiPass_Begin(device, before) == mrhi_errorStale,
                  "the library's pass is nobody's");
            mrhiFrameUsage usage = {0};
            CHECK(mrhiDevice_GetFrameUsage(device, &usage) == mrhi_success &&
                      usage.framePassCount == 2 && usage.frameAccessCount == 4 &&
                      usage.frameCommandBytes == 0,
                  "only the program's own counted");
            Submit(device);
            CHECK(s_log.fills == (fills ? 2 : 0) && s_log.commands == s_log.fills &&
                      s_log.passes == (fills ? 3 : 2),
                  "both filled by one pass");
        }
        Close(device);
    }
}

// Left alone: a target its first pass clears whole and keeps, and one that
// lives only inside its render passes. Filled: one whose first pass drops
// what it cleared, and one with another mip than the one cleared.
static void TestLeftAlone(void)
{
    mrhiDevice* device = Open(mrhiDefaultDeviceDef(), true);
    Begin(device);
    mrhiResourceId cleared = Texture(device, mrhi_formatRgba8Unorm, 1, 1);
    mrhiResourceId inside = Texture(device, mrhi_formatRgba8Unorm, 1, 1);
    mrhiResourceId dropped = Texture(device, mrhi_formatRgba8Unorm, 1, 4);
    mrhiResourceId mips = Texture(device, mrhi_formatRgba8Unorm, 2, 1);
    mrhiResourceId unused = Texture(device, mrhi_formatRgba8Unorm, 1, 1);
    (void)Render(device, cleared, mrhi_loadClear, mrhi_storeKeep);
    (void)Render(device, inside, mrhi_loadClear, mrhi_storeKeep);
    (void)Render(device, dropped, mrhi_loadClear, mrhi_storeDiscard);
    (void)Render(device, dropped, mrhi_loadKeep, mrhi_storeDiscard);
    (void)Render(device, mips, mrhi_loadClear, mrhi_storeKeep);
    (void)UseOne(device, cleared, mrhi_accessSampled);
    (void)UseOne(device, mips, mrhi_accessSampled);
    Compile(device);
    CHECK(PlanOf(device, cleared).fill == mrhi_transientFillNone &&
              PlanOf(device, inside).fill == mrhi_transientFillNone &&
              PlanOf(device, inside).transient &&
              PlanOf(device, unused).fill == mrhi_transientFillNone,
          "nothing to see in these");
    CHECK(PlanOf(device, dropped).fill == mrhi_transientFillLoud &&
              PlanOf(device, mips).fill == mrhi_transientFillLoud,
          "filled");
    Submit(device);
    CHECK(s_log.fills == 2, "two fills");
    Close(device);
}

// A buffer some kept pass reads arguments from holds zeros, one whose
// reading pass is culled set bits.
static void TestArguments(void)
{
    mrhiDevice* device = Open(mrhiDefaultDeviceDef(), true);
    Begin(device);
    mrhiResourceId arguments = Buffer(device, 64);
    mrhiResourceId culled = Buffer(device, 64);
    (void)UseOne(device, arguments, mrhi_accessStorageWrite);
    (void)UseOne(device, culled, mrhi_accessStorageWrite);
    (void)UseOne(device, arguments, mrhi_accessIndirect);
    const mrhiAccessKind indirect = mrhi_accessIndirect;
    (void)Use(device, &culled, &indirect, 1, false);
    Compile(device);
    CHECK(PlanOf(device, arguments).fill == mrhi_transientFillZeros &&
              PlanOf(device, culled).fill == mrhi_transientFillLoud,
          "zeros where arguments are read");
    Submit(device);
    CHECK(s_log.fills == 1 && s_log.commands == 2, "one of the two loud");
    Close(device);
}

// The fill comes before the first kept pass, not before a culled one that
// used the resource earlier.
static void TestCulledFirst(void)
{
    mrhiDevice* device = Open(mrhiDefaultDeviceDef(), true);
    Begin(device);
    mrhiResourceId buffer = Buffer(device, 64);
    const mrhiAccessKind write = mrhi_accessStorageWrite;
    mrhiPassId culled = Use(device, &buffer, &write, 1, false);
    mrhiPassId kept = UseOne(device, buffer, mrhi_accessStorageWrite);
    Compile(device);
    bool isKept = true;
    CHECK(mrhiPass_IsKept(device, culled, &isKept) == mrhi_success && !isKept, "culled");
    CHECK(PlanOf(device, buffer).firstPass.index1 == kept.index1 - 1, "filled before the other");
    Submit(device);
    CHECK(s_log.fills == 1 && s_log.passes == 2, "one fill");
    Close(device);
}

// As many transients as a frame holds, each used first by a pass of its
// own, and all of them by one: the fills find room for their uses, their
// barriers and their commands beside every budget the program filled.
static void TestRoom(void)
{
    enum
    {
        BUFFERS = 300,
    };
    for (int together = 0; together < 2; ++together)
    {
        mrhiDeviceDef def = mrhiDefaultDeviceDef();
        def.budgets.frameResources = BUFFERS;
        def.budgets.framePasses = together ? 1 : BUFFERS;
        def.budgets.frameAccesses = BUFFERS + 1;
        // Used one after the other they take the same memory, which costs the
        // program a barrier for each but the first.
        def.budgets.frameBarriers = together ? 1 : BUFFERS - 1;
        def.budgets.frameCommandBytes = 4096;
        mrhiDevice* device = Open(def, true);
        Begin(device);
        static mrhiAccess accesses[BUFFERS];
        for (uint32_t i = 0; i < BUFFERS; ++i)
        {
            accesses[i] =
                (mrhiAccess){.resource = Buffer(device, 16), .kind = mrhi_accessStorageWrite};
        }
        uint32_t each = together ? BUFFERS : 1;
        mrhiPassId pass = {0};
        for (uint32_t i = 0; i < BUFFERS; i += each)
        {
            mrhiPassDef passDef = mrhiDefaultPassDef();
            passDef.neverCull = true;
            passDef.accesses = &accesses[i];
            passDef.accessCount = each;
            CHECK(mrhiAddPass(device, &passDef, &pass) == mrhi_success, "a pass");
        }
        mrhiPassDef more = mrhiDefaultPassDef();
        CHECK(mrhiAddPass(device, &more, &pass) == mrhi_errorCapacity, "and no other");
        Submit(device);
        CHECK(s_log.fills == BUFFERS && s_log.passes == (together ? 2 : 2 * BUFFERS),
              "each filled");
        Close(device);
    }
}

// What a frame of random passes came to on one device.
#define RANDOM_PASSES    12u
#define RANDOM_RESOURCES 9u
typedef struct Outcome
{
    mrhiResult compiled;
    bool kept[RANDOM_PASSES];
    uint64_t offsets[RANDOM_RESOURCES];
    uint64_t bytes[RANDOM_RESOURCES];
    bool transient[RANDOM_RESOURCES];
} Outcome;

static uint32_t Next(uint32_t* state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 16;
}

// Random passes over buffers, textures and targets whose first pass clears
// them whole, which are not filled; compiled twice where the first is
// refused, as a program may.
static Outcome Try(mrhiDevice* device, uint32_t seed)
{
    static const mrhiAccessKind kWrites[] = {mrhi_accessStorageWrite, mrhi_accessCopyDestination};
    static const mrhiAccessKind kReads[] = {mrhi_accessCopySource, mrhi_accessStorageRead,
                                            mrhi_accessStorageReadWrite};
    uint32_t state = seed;
    Outcome outcome = {0};
    mrhiPassId passes[RANDOM_PASSES] = {0};
    mrhiResourceId resources[RANDOM_RESOURCES] = {0};
    bool written[RANDOM_RESOURCES] = {0};
    Begin(device);
    for (uint32_t r = 0; r < RANDOM_RESOURCES; ++r)
    {
        uint32_t size = Next(&state);
        resources[r] = r % 3 == 0   ? Buffer(device, 256 * (1 + size % 4))
                       : r % 3 == 1 ? Texture(device, mrhi_formatR32Float, 1 + size % 3, 1)
                                    : Texture(device, mrhi_formatRgba16Float, 1, 1);
    }
    for (uint32_t p = 0; p < RANDOM_PASSES; ++p)
    {
        uint32_t r = Next(&state) % RANDOM_RESOURCES;
        const uint32_t slots[2] = {r, (r + 1 + Next(&state) % (RANDOM_RESOURCES - 1)) %
                                          RANDOM_RESOURCES};
        mrhiAccess accesses[2] = {0};
        mrhiPassDef def = mrhiDefaultPassDef();
        def.accesses = accesses;
        def.neverCull = Next(&state) % 3 == 0;
        for (int i = 0; i < 2; ++i)
        {
            uint32_t slot = slots[i];
            bool read = written[slot] && Next(&state) % 2 == 0;
            uint32_t kind = Next(&state);
            if (slot % 3 == 2 && !read)
            {
                def.colorTargets[def.colorTargetCount++] = (mrhiColorTarget){
                    .resource = resources[slot],
                    .load = written[slot] ? mrhi_loadKeep : mrhi_loadClear,
                };
            }
            else
            {
                accesses[def.accessCount++] = (mrhiAccess){
                    .resource = resources[slot],
                    .kind = slot % 3 == 2 ? mrhi_accessSampled
                            : read        ? kReads[kind % 3]
                                          : kWrites[kind % 2],
                    .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
                };
            }
            written[slot] = true;
        }
        CHECK(mrhiAddPass(device, &def, &passes[p]) == mrhi_success, "a pass");
    }
    outcome.compiled = mrhiDevice_CompileFrame(device);
    if (outcome.compiled != mrhi_success)
    {
        CHECK(mrhiDevice_CompileFrame(device) == outcome.compiled &&
                  mrhiDevice_DropFrame(device) == mrhi_success,
              "refused the same again");
        return outcome;
    }
    for (uint32_t p = 0; p < RANDOM_PASSES; ++p)
    {
        CHECK(mrhiPass_IsKept(device, passes[p], &outcome.kept[p]) == mrhi_success, "asked");
    }
    for (uint32_t r = 0; r < RANDOM_RESOURCES; ++r)
    {
        mrhiResourcePlan plan = PlanOf(device, resources[r]);
        outcome.offsets[r] = plan.memoryOffset;
        outcome.bytes[r] = plan.memoryBytes;
        outcome.transient[r] = plan.transient;
    }
    Submit(device);
    return outcome;
}

// Random frames under few barriers come to the same on a device that fills
// and on one that does not: refused by both or by neither, with the same
// passes kept and the same memory for each transient.
static void TestSameFrames(void)
{
    enum
    {
        FRAMES = 200,
    };
    static Outcome outcomes[2][FRAMES];
    for (int fills = 0; fills < 2; ++fills)
    {
        mrhiDeviceDef def = mrhiDefaultDeviceDef();
        def.budgets.frameBarriers = 14;
        mrhiDevice* device = Open(def, fills != 0);
        for (uint32_t i = 0; i < FRAMES; ++i)
        {
            outcomes[fills][i] = Try(device, i * 7919u + 1u);
        }
        Close(device);
    }
    uint32_t refused = 0;
    for (uint32_t i = 0; i < FRAMES; ++i)
    {
        const Outcome* plain = &outcomes[0][i];
        const Outcome* filled = &outcomes[1][i];
        bool same = plain->compiled == filled->compiled;
        for (uint32_t p = 0; p < RANDOM_PASSES; ++p)
        {
            same = same && plain->kept[p] == filled->kept[p];
        }
        for (uint32_t r = 0; r < RANDOM_RESOURCES; ++r)
        {
            same = same && plain->offsets[r] == filled->offsets[r] &&
                   plain->bytes[r] == filled->bytes[r] &&
                   plain->transient[r] == filled->transient[r];
        }
        refused += plain->compiled != mrhi_success ? 1 : 0;
        CHECK(same, "the same frame with fills and without");
    }
    CHECK(refused > 0 && refused < FRAMES, "some refused and some not");
}

int main(void)
{
    ResetAdapter();
    TestFilled();
    TestLeftAlone();
    TestArguments();
    TestCulledFirst();
    TestRoom();
    TestSameFrames();
    return s_failures == 0 ? 0 : 1;
}
