// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Who chooses what is drawn, the processor or the card: some models, each a
// tree of pieces of 2,048 triangles where a piece stands for the two under it
// with half their triangles, in one, two and six views: the eye, a mirror and
// four of the sun's cascades. A piece is drawn where it is in sight and is
// the coarsest that is near enough to its model's surface. The models are in
// groups, as materials with textures of their own part them, and a group has
// its own table. The same picture is drawn in four ways:
//
//   plain     the processor goes down each tree, and records a draw for each
//             run of pieces that lie together
//   gathered  the processor chooses so too, but writes the draws into a
//             buffer, and records one multi-draw for each group
//   counted   a kernel asks every piece by itself, writes the draws of those
//             taken and counts them; one counted multi-draw for each group
//   emptied   the same without a count: every piece has a draw, and those not
//             taken are empty
//
// It prints the medians of the processor's time in each step of a frame, and
// of the card's from the first pass of the choosing or drawing to the last,
// with one frame running at a time. Before that it checks that all four draw
// the same picture. The kernel may be off by a last bit where the processor
// is not, so a few pixels in ten thousand are let pass.
// The models and the rule are made up after rawframe-engine's pieces; no
// frame of a game was counted for them, so the times are not the engine's.
// Skipped where there is no adapter.
//
// Arguments: how many views (all three in turn), how many groups a view has
// (40, then 390), and how many models there are (800; 3200 at most).

#include "bench_clock.h"
#include "harness.h"

#include "shaders/choose_container.h"
#include "shaders/chosen_container.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The models at most, which keep the possible draws within a frame's budget of
// them, and those there are where none are asked for.
#define MODELS      3200
#define SOME_MODELS 800
#define VIEWS       6
#define PIPELINES   4
// A mesh is a strip of leaves, halved until one piece holds it all: the
// larger one has 8 leaves and 15 pieces, the smaller 4 and 7.
#define MESHES 2
#define LEAVES 8
#define PIECES (15 + 7)
// A piece's squares along each side, and what they come to.
#define SQUARES        32
#define PIECE_VERTICES ((SQUARES + 1) * (SQUARES + 1))
#define PIECE_INDICES  (SQUARES * SQUARES * 6)
// Five models in eight are of the larger mesh.
#define CANDIDATES_OF(models) ((models) / 8 * (5 * 15 + 3 * 7))
#define CANDIDATES            CANDIDATES_OF(MODELS)
#define MOST_DRAWS            (VIEWS * CANDIDATES)
#define GROUPS                390
#define DRAW_BYTES            20

// The frames left out at each start, and those timed.
#define WARM   30
#define FRAMES 150
// The part of the last view's picture that is compared, from its middle.
#define CHECKED_WIDTH  640
#define CHECKED_HEIGHT 320

#define PI 3.14159265f

// As the kernel reads them (choose.comp).
typedef struct View
{
    float clip[4][4];
    float sides[6][4];
    float eye[4];
    float enough[4];
    uint32_t many[4];
    float room[3][4];
} View;

typedef struct Model
{
    float rows[3][4];
    float scale[4];
} Model;

typedef struct Piece
{
    float sphere[4];
    float over[4];
    float error;
    float overError;
    uint32_t first;
    uint32_t count;
} Piece;

// A piece as the processor walks them: with how many lie under it.
typedef struct Node
{
    float sphere[4];
    float error;
    uint32_t first;
    uint32_t beneath;
} Node;

typedef struct DrawRecord
{
    uint32_t count;
    uint32_t instances;
    uint32_t first;
    int32_t baseVertex;
    uint32_t model;
} DrawRecord;

typedef enum Way
{
    wayPlain,
    wayGathered,
    wayCounted,
    wayEmptied,
    wayCount,
} Way;

static const char* const kWays[wayCount] = {"plain", "gathered", "counted", "emptied"};

typedef enum Step
{
    stepChoose,
    stepDeclare,
    stepRecord,
    stepSubmit,
    stepAll,
    stepCard,
    stepCount,
} Step;

typedef struct Bench
{
    Sample sample;
    mrhiGraphicsPipelineId pipelines[PIPELINES];
    mrhiComputePipelineId kernel;
    mrhiQuerySetId queries;
    mrhiBufferId vertices;
    mrhiBufferId indices;
    mrhiBufferId models;
    mrhiBufferId pieces;
    mrhiBufferId candidates;
    mrhiBufferId colors;
    double period;
    double steps[stepCount][FRAMES];
} Bench;

// What is drawn in this turn.
typedef struct Turn
{
    Way way;
    uint32_t views;
    uint32_t groups;
    uint32_t models;
    uint32_t candidates;
} Turn;

// A frame's resources and passes.
typedef struct Frame
{
    mrhiResourceId vertices;
    mrhiResourceId indices;
    mrhiResourceId models;
    mrhiResourceId pieces;
    mrhiResourceId candidates;
    mrhiResourceId colors;
    mrhiResourceId views;
    mrhiResourceId draws;
    mrhiResourceId counts;
    mrhiResourceId times;
    mrhiResourceId targets[VIEWS];
    mrhiPassId writing;
    mrhiPassId choosing;
    mrhiPassId drawing[VIEWS];
    mrhiPassId resolving;
    mrhiPassId reading;
} Frame;

static Bench s_bench;
static float s_vertices[PIECES * PIECE_VERTICES][4];
static uint32_t s_indices[PIECES * PIECE_INDICES];
static Node s_nodes[PIECES];
static Piece s_pieces[PIECES];
static Model s_models[MODELS];
static uint32_t s_candidates[CANDIDATES][4];
static float s_colors[GROUPS][64];
static View s_views[VIEWS];
// Where each group's candidates begin.
static uint32_t s_groupAt[GROUPS + 1];
// What the processor chose: all views' draws one after another, and where
// each group's of each view begin.
static DrawRecord s_draws[MOST_DRAWS];
static uint32_t s_drawAt[VIEWS][GROUPS + 1];
static uint8_t s_pictures[2][CHECKED_HEIGHT][CHECKED_WIDTH * 4];

static const uint32_t kNodeAt[MESHES + 1] = {0, 15, PIECES};
static const uint32_t kWidth[VIEWS] = {1920, 960, 2048, 2048, 2048, 2048};
static const uint32_t kHeight[VIEWS] = {1080, 540, 2048, 2048, 2048, 2048};

static void Check(Bench* bench, mrhiResult result, const char* what)
{
    SampleCheck(&bench->sample, result == mrhi_success, what);
}

static uint32_t MeshOf(uint32_t model)
{
    return model % 8 < 5 ? 0 : 1;
}

static uint32_t GroupOf(const Turn* turn, uint32_t model)
{
    return model * turn->groups / turn->models;
}

// A number from 0 to 1 that a seed gives always.
static float Chance(uint32_t* seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return (float)(*seed >> 8) / 16777216.0f;
}

// A piece's grid over some of the strip's leaves. Its ground is hilly, so
// that a coarser one does look otherwise.
static void MakeGrid(uint32_t piece, float from, float width)
{
    for (uint32_t i = 0; i < PIECE_VERTICES; ++i)
    {
        float x = from + width * (float)(i % (SQUARES + 1)) / SQUARES;
        float z = (float)(i / (SQUARES + 1)) / SQUARES;
        float* at = s_vertices[piece * PIECE_VERTICES + i];
        at[0] = x - LEAVES / 2.0f;
        at[1] = 0.2f * sinf(x * 9.0f) * cosf(z * 7.0f);
        at[2] = z * 2.0f - 1.0f;
        at[3] = 0.5f + 0.5f * cosf(x * 9.0f);
    }
    for (uint32_t i = 0; i < SQUARES * SQUARES; ++i)
    {
        uint32_t corner = piece * PIECE_VERTICES + i / SQUARES * (SQUARES + 1) + i % SQUARES;
        const uint32_t square[6] = {corner,     corner + SQUARES + 1, corner + 1,
                                    corner + 1, corner + SQUARES + 1, corner + SQUARES + 2};
        memcpy(&s_indices[piece * PIECE_INDICES + i * 6], square, sizeof(square));
    }
}

// The piece over some leaves, and after it those under it. A sphere holds
// those of the pieces under it, and an error is larger than theirs, which the
// kernel's asking each by itself rests on. Returns the pieces made.
static uint32_t MakeTree(uint32_t at, uint32_t over, uint32_t from, uint32_t leaves)
{
    float half = (float)leaves / 2.0f;
    Node* node = &s_nodes[at];
    *node = (Node){.sphere = {(float)from + half - LEAVES / 2.0f, 0, 0, half + 1.2f},
                   .error = leaves == 1 ? 0.0f : 0.001f * (float)(leaves * leaves),
                   .first = at * PIECE_INDICES};
    MakeGrid(at, (float)from, (float)leaves);
    uint32_t made = 1;
    if (leaves > 1)
    {
        made += MakeTree(at + made, at, from, leaves / 2);
        made += MakeTree(at + made, at, from + leaves / 2, leaves / 2);
    }
    node->beneath = made - 1;
    Piece* piece = &s_pieces[at];
    *piece = (Piece){.error = node->error,
                     .overError = over == at ? 1e30f : s_nodes[over].error,
                     .first = node->first,
                     .count = PIECE_INDICES};
    memcpy(piece->sphere, node->sphere, sizeof(piece->sphere));
    memcpy(piece->over, s_nodes[over].sphere, sizeof(piece->over));
    return made;
}

static void MakeModels(void)
{
    uint32_t seed = 7;
    for (uint32_t i = 0; i < MODELS; ++i)
    {
        float angle = Chance(&seed) * 2.0f * PI;
        float away = 4.0f + 156.0f * sqrtf(Chance(&seed));
        float turn = Chance(&seed) * 2.0f * PI;
        float scale = 0.5f + 1.5f * Chance(&seed);
        float c = cosf(turn) * scale;
        float s = sinf(turn) * scale;
        s_models[i] = (Model){.rows = {{c, 0, s, away * cosf(angle)},
                                       {0, scale, 0, 4.0f * Chance(&seed) - 2.0f},
                                       {-s, 0, c, away * sinf(angle)}},
                              .scale = {scale}};
    }
    for (uint32_t i = 0; i < GROUPS; ++i)
    {
        for (uint32_t c = 0; c < 3; ++c)
        {
            s_colors[i][c] = 0.2f + 0.6f * Chance(&seed);
        }
    }
}

// Every piece of every model, a group's one after another.
static void MakeCandidates(const Turn* turn)
{
    uint32_t count = 0;
    uint32_t group = UINT32_MAX;
    for (uint32_t i = 0; i < turn->models; ++i)
    {
        if (GroupOf(turn, i) != group)
        {
            group = GroupOf(turn, i);
            s_groupAt[group] = count;
        }
        for (uint32_t p = kNodeAt[MeshOf(i)]; p < kNodeAt[MeshOf(i) + 1]; ++p)
        {
            const uint32_t candidate[4] = {i, p, group, s_groupAt[group]};
            memcpy(s_candidates[count++], candidate, sizeof(candidate));
        }
    }
    s_groupAt[turn->groups] = count;
}

static mrhiAccess Use(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = 1, .layerCount = 1},
    };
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

static mrhiResourceId Imported(Bench* bench, mrhiBufferId buffer)
{
    mrhiResourceId resource = {0};
    Check(bench, mrhiImportBuffer(bench->sample.device, buffer, &resource), "an import");
    return resource;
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

// Fills a buffer in a frame of its own, since they do not fit in one.
static void Fill(Bench* bench, mrhiBufferId buffer, const void* bytes, uint64_t size)
{
    mrhiDevice* device = bench->sample.device;
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    Check(bench, mrhiDevice_BeginFrame(device, &frame), "a frame");
    mrhiResourceId resource = Imported(bench, buffer);
    const mrhiAccess write = Use(resource, mrhi_accessCopyDestination);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = mrhi_passTransfer;
    mrhiPassId pass = Added(bench, &def, &write, 1);
    Check(bench, mrhiDevice_CompileFrame(device), "a frame compiled");
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    Check(bench, mrhiPass_WriteBuffer(device, pass, resource, 0, bytes, size), "a buffer filled");
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
    SampleFinish(&bench->sample);
}

static mrhiGraphicsPipelineId MakePipeline(Bench* bench)
{
    static const mrhiVertexBufferLayout layouts[2] = {
        {.stride = 16}, {.stride = sizeof(Model), .stepMode = mrhi_stepInstance}};
    static const mrhiVertexAttribute attributes[4] = {
        {.location = 0, .format = mrhi_vertexFloat32x4},
        {.buffer = 1, .location = 1, .format = mrhi_vertexFloat32x4},
        {.buffer = 1, .location = 2, .format = mrhi_vertexFloat32x4, .offset = 16},
        {.buffer = 1, .location = 3, .format = mrhi_vertexFloat32x4, .offset = 32},
    };
    mrhiGraphicsPipelineDef def = mrhiDefaultGraphicsPipelineDef();
    def.shader = SampleShader(&bench->sample, s_chosenContainer, sizeof(s_chosenContainer));
    def.vertexEntry = "vs";
    def.vertexEntryLength = 2;
    def.fragmentEntry = "fs";
    def.fragmentEntryLength = 2;
    def.vertexBuffers = layouts;
    def.vertexBufferCount = 2;
    def.vertexAttributes = attributes;
    def.vertexAttributeCount = 4;
    def.depthStencilFormat = mrhi_formatDepth32Float;
    def.depthWrite = true;
    def.depthCompare = mrhi_compareLess;
    def.colorTargetCount = 1;
    def.colorTargets[0].format = mrhi_formatRgba8Unorm;
    return SampleGraphics(&bench->sample, &def);
}

static void Make(Bench* bench)
{
    MakeTree(kNodeAt[0], kNodeAt[0], 0, LEAVES);
    MakeTree(kNodeAt[1], kNodeAt[1], 0, LEAVES / 2);
    MakeModels();
    for (uint32_t i = 0; i < PIPELINES; ++i)
    {
        bench->pipelines[i] = MakePipeline(bench);
    }
    mrhiComputePipelineDef kernel = mrhiDefaultComputePipelineDef();
    kernel.shader = SampleShader(&bench->sample, s_chooseContainer, sizeof(s_chooseContainer));
    kernel.entry = "choose";
    kernel.entryLength = 6;
    bench->kernel = SampleCompute(&bench->sample, &kernel);
    mrhiQuerySetDef queries = mrhiDefaultQuerySetDef();
    queries.kind = mrhi_queryTimestamp;
    queries.count = 4;
    Check(bench, mrhiCreateQuerySet(bench->sample.device, &queries, &bench->queries),
          "a query set");
    Check(bench, mrhiDevice_GetTimestampPeriod(bench->sample.device, &bench->period),
          "the timestamps' period");
    bench->vertices = MakeBuffer(bench, sizeof(s_vertices), mrhi_bufferVertex);
    bench->indices = MakeBuffer(bench, sizeof(s_indices), mrhi_bufferIndex);
    bench->models = MakeBuffer(bench, sizeof(s_models), mrhi_bufferVertex | mrhi_bufferStorage);
    bench->pieces = MakeBuffer(bench, sizeof(s_pieces), mrhi_bufferStorage);
    bench->candidates = MakeBuffer(bench, sizeof(s_candidates), mrhi_bufferStorage);
    bench->colors = MakeBuffer(bench, sizeof(s_colors), mrhi_bufferUniform);
    Fill(bench, bench->vertices, s_vertices, sizeof(s_vertices));
    Fill(bench, bench->indices, s_indices, sizeof(s_indices));
    Fill(bench, bench->models, s_models, sizeof(s_models));
    Fill(bench, bench->pieces, s_pieces, sizeof(s_pieces));
    Fill(bench, bench->colors, s_colors, sizeof(s_colors));
}

// A view from an eye along three axes, by how a point's place on them makes
// its clip coordinates: x and y by a factor each, and z and w by one and an
// addend each.
static void Look(View* view, const float axes[3][3], const float eye[3], const float across[2],
                 const float depth[2], const float share[2])
{
    float rows[4][4];
    float along[3];
    for (uint32_t i = 0; i < 3; ++i)
    {
        along[i] = -(axes[i][0] * eye[0] + axes[i][1] * eye[1] + axes[i][2] * eye[2]);
    }
    for (uint32_t c = 0; c < 4; ++c)
    {
        float place[3];
        for (uint32_t i = 0; i < 3; ++i)
        {
            place[i] = c < 3 ? axes[i][c] : along[i];
        }
        rows[0][c] = place[0] * across[0];
        rows[1][c] = place[1] * across[1];
        rows[2][c] = place[2] * depth[0] + (c == 3 ? depth[1] : 0.0f);
        rows[3][c] = place[2] * share[0] + (c == 3 ? share[1] : 0.0f);
    }
    for (uint32_t s = 0; s < 6; ++s)
    {
        // The sides: x and y from -w to w, and z from 0 to w.
        float sign = s % 2 == 0 ? 1.0f : -1.0f;
        float whole = s == 4 ? 0.0f : 1.0f;
        float side[4];
        for (uint32_t c = 0; c < 4; ++c)
        {
            side[c] = rows[3][c] * whole + rows[s / 2][c] * sign;
            view->clip[c][s / 2] = rows[s / 2][c];
            view->clip[c][3] = rows[3][c];
        }
        float length = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        for (uint32_t c = 0; c < 4; ++c)
        {
            view->sides[s][c] = side[c] / length;
        }
    }
    memcpy(view->eye, eye, 3 * sizeof(float));
}

// The frame's views, which turn a little with each: the eye and the mirror
// look opposite ways, and the cascades are wider each than the last.
static void MakeViews(const Turn* turn, uint32_t frame)
{
    static const float kEye[3] = {0, 3, 0};
    static const float kSun[3][3] = {
        {0.7474f, 0, -0.6644f}, {0.5315f, 0.6f, 0.5979f}, {0.3986f, -0.8f, 0.4484f}};
    static const float kExtent[4] = {12, 35, 90, 200};
    const float yaw = (float)frame * 0.01f;
    const float lens = 1.0f / tanf(PI / 6.0f);
    for (uint32_t v = 0; v < 2; ++v)
    {
        float s = sinf(yaw + (float)v * PI);
        float c = cosf(yaw + (float)v * PI);
        const float axes[3][3] = {{c, 0, -s}, {0, 1, 0}, {s, 0, c}};
        const float across[2] = {lens * 9.0f / 16.0f, lens};
        const float depth[2] = {500.0f / 499.9f, -50.0f / 499.9f};
        const float share[2] = {1, 0};
        Look(&s_views[v], axes, kEye, across, depth, share);
        // Half a line of the picture.
        s_views[v].enough[0] = 1.0f / (lens * (float)kHeight[v]);
        s_views[v].enough[1] = 0.0f;
    }
    for (uint32_t i = 0; i < 4; ++i)
    {
        const float across[2] = {1.0f / kExtent[i], 1.0f / kExtent[i]};
        const float depth[2] = {1.0f / 800.0f, 0.5f};
        const float share[2] = {0, 1};
        Look(&s_views[2 + i], kSun, kEye, across, depth, share);
        // Half a texel.
        s_views[2 + i].enough[0] = 0.0f;
        s_views[2 + i].enough[1] = kExtent[i] / (float)kWidth[2 + i];
    }
    for (uint32_t v = 0; v < VIEWS; ++v)
    {
        const uint32_t many[4] = {turn->candidates, turn->groups, turn->way == wayCounted, 0};
        memcpy(s_views[v].many, many, sizeof(many));
    }
}

static bool IsOutside(const View* view, const float center[3], float radius)
{
    for (uint32_t i = 0; i < 6; ++i)
    {
        const float* side = view->sides[i];
        if (side[0] * center[0] + side[1] * center[1] + side[2] * center[2] + side[3] < -radius)
        {
            return true;
        }
    }
    return false;
}

static bool IsEnough(const View* view, const float center[3], float radius, float error)
{
    float x = center[0] - view->eye[0];
    float y = center[1] - view->eye[1];
    float z = center[2] - view->eye[2];
    float away = fmaxf(sqrtf(x * x + y * y + z * z) - radius, 0.0f);
    return error <= away * view->enough[0] + view->enough[1];
}

// A model's draws in a view: down its tree, a draw for each run of pieces
// that lie together. Returns the draws there are then.
static uint32_t ChooseModel(const View* view, uint32_t model, uint32_t draws)
{
    const Model* placed = &s_models[model];
    const uint32_t end = kNodeAt[MeshOf(model) + 1];
    const uint32_t begin = draws;
    for (uint32_t at = kNodeAt[MeshOf(model)]; at < end;)
    {
        const Node* node = &s_nodes[at];
        float center[3];
        for (uint32_t r = 0; r < 3; ++r)
        {
            const float* row = placed->rows[r];
            center[r] = row[0] * node->sphere[0] + row[1] * node->sphere[1] +
                        row[2] * node->sphere[2] + row[3];
        }
        const float radius = node->sphere[3] * placed->scale[0];
        const bool outside = IsOutside(view, center, radius);
        if (!outside && !IsEnough(view, center, radius, node->error * placed->scale[0]))
        {
            ++at;
            continue;
        }
        at += node->beneath + 1;
        if (outside)
        {
            continue;
        }
        DrawRecord* last = draws > begin ? &s_draws[draws - 1] : nullptr;
        if (last != nullptr && last->first + last->count == node->first)
        {
            last->count += PIECE_INDICES;
            continue;
        }
        s_draws[draws++] = (DrawRecord){
            .count = PIECE_INDICES, .instances = 1, .first = node->first, .model = model};
    }
    return draws;
}

// Every view's draws, a group's one after another.
static void Choose(const Turn* turn)
{
    uint32_t draws = 0;
    for (uint32_t v = 0; v < turn->views; ++v)
    {
        uint32_t group = UINT32_MAX;
        for (uint32_t i = 0; i < turn->models; ++i)
        {
            if (GroupOf(turn, i) != group)
            {
                group = GroupOf(turn, i);
                s_drawAt[v][group] = draws;
            }
            draws = ChooseModel(&s_views[v], i, draws);
        }
        s_drawAt[v][turn->groups] = draws;
    }
}

static bool IsByCard(const Turn* turn)
{
    return turn->way == wayCounted || turn->way == wayEmptied;
}

static mrhiResourceId Declared(Bench* bench, uint64_t size)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = size;
    mrhiResourceId buffer = {0};
    Check(bench, mrhiDeclareBuffer(bench->sample.device, &def, &buffer), "a declared buffer");
    return buffer;
}

static void DeclareDrawing(Bench* bench, const Turn* turn, Frame* frame)
{
    const mrhiAccess reads[7] = {
        Use(frame->vertices, mrhi_accessVertex), Use(frame->indices, mrhi_accessIndex),
        Use(frame->models, mrhi_accessVertex),   Use(frame->colors, mrhi_accessUniform),
        Use(frame->views, mrhi_accessUniform),   Use(frame->draws, mrhi_accessIndirect),
        Use(frame->counts, mrhi_accessIndirect),
    };
    const uint32_t count = turn->way == wayPlain ? 5 : turn->way == wayCounted ? 7 : 6;
    for (uint32_t v = 0; v < turn->views; ++v)
    {
        mrhiTextureDef target = mrhiDefaultTextureDef();
        target.width = kWidth[v];
        target.height = kHeight[v];
        target.format = mrhi_formatRgba8Unorm;
        Check(bench, mrhiDeclareTexture(bench->sample.device, &target, &frame->targets[v]),
              "a target");
        target.format = mrhi_formatDepth32Float;
        mrhiResourceId depth = {0};
        Check(bench, mrhiDeclareTexture(bench->sample.device, &target, &depth), "a depth target");
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] =
            (mrhiColorTarget){.resource = frame->targets[v], .load = mrhi_loadClear};
        def.colorTargetCount = 1;
        def.depthTarget =
            (mrhiDepthTarget){.resource = depth, .depthLoad = mrhi_loadClear, .clearDepth = 1.0f};
        if (v + 1 == turn->views)
        {
            def.timestampQuerySet = bench->queries;
            def.timestampBegin = 2;
            def.timestampEnd = 3;
        }
        else if (v == 0 && !IsByCard(turn))
        {
            def.timestampQuerySet = bench->queries;
            def.timestampBegin = 0;
            def.timestampEnd = 1;
        }
        frame->drawing[v] = Added(bench, &def, reads, count);
    }
}

static void Declare(Bench* bench, const Turn* turn, Frame* frame)
{
    const mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    Check(bench, mrhiDevice_BeginFrame(bench->sample.device, &frameDef), "a frame");
    *frame = (Frame){
        .vertices = Imported(bench, bench->vertices),
        .indices = Imported(bench, bench->indices),
        .models = Imported(bench, bench->models),
        .colors = Imported(bench, bench->colors),
        .views = Declared(bench, sizeof(s_views)),
        .draws = Declared(bench, (uint64_t)turn->views * turn->candidates * DRAW_BYTES),
        .counts = Declared(bench, sizeof(uint32_t) * VIEWS * GROUPS),
        .times = Declared(bench, 256),
    };
    const mrhiAccess writes[3] = {
        Use(frame->views, mrhi_accessCopyDestination),
        Use(IsByCard(turn) ? frame->counts : frame->draws, mrhi_accessCopyDestination),
    };
    mrhiPassDef writing = mrhiDefaultPassDef();
    frame->writing = Added(bench, &writing, writes, turn->way == wayPlain ? 1 : 2);
    if (IsByCard(turn))
    {
        frame->pieces = Imported(bench, bench->pieces);
        frame->candidates = Imported(bench, bench->candidates);
        const mrhiAccess uses[6] = {
            Use(frame->views, mrhi_accessUniform),
            Use(frame->models, mrhi_accessStorageRead),
            Use(frame->pieces, mrhi_accessStorageRead),
            Use(frame->candidates, mrhi_accessStorageRead),
            Use(frame->draws, mrhi_accessStorageWrite),
            Use(frame->counts, mrhi_accessStorageReadWrite),
        };
        mrhiPassDef choosing = mrhiDefaultPassDef();
        choosing.timestampQuerySet = bench->queries;
        choosing.timestampBegin = 0;
        choosing.timestampEnd = 1;
        frame->choosing = Added(bench, &choosing, uses, 6);
    }
    DeclareDrawing(bench, turn, frame);
    const mrhiAccess resolve = Use(frame->times, mrhi_accessQueryResolve);
    const mrhiAccess read[2] = {Use(frame->times, mrhi_accessCopySource),
                                Use(frame->targets[turn->views - 1], mrhi_accessCopySource)};
    mrhiPassDef def = mrhiDefaultPassDef();
    frame->resolving = Added(bench, &def, &resolve, 1);
    def = mrhiDefaultPassDef();
    frame->reading = Added(bench, &def, read, 2);
    Check(bench, mrhiDevice_CompileFrame(bench->sample.device), "a frame compiled");
}

static void RecordChoosing(Bench* bench, const Turn* turn, const Frame* frame)
{
    mrhiDevice* device = bench->sample.device;
    const mrhiResourceId bound[6] = {frame->views,      frame->models, frame->pieces,
                                     frame->candidates, frame->draws,  frame->counts};
    mrhiBinding bindings[6];
    for (uint32_t i = 0; i < 6; ++i)
    {
        bindings[i] = (mrhiBinding){.slot = i, .resource = bound[i], .size = MRHI_WHOLE_SIZE};
    }
    mrhiPassId pass = frame->choosing;
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    Check(bench, mrhiPass_SetComputePipeline(device, pass, bench->kernel), "a kernel set");
    Check(bench, mrhiPass_SetBindings(device, pass, 0, bindings, 6), "a table bound");
    Check(bench, mrhiPass_Dispatch(device, pass, (turn->candidates + 63) / 64, turn->views, 1),
          "a dispatch");
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
}

// A group's draws in a view.
static void RecordGroup(Bench* bench, const Turn* turn, const Frame* frame, uint32_t view,
                        uint32_t group)
{
    mrhiDevice* device = bench->sample.device;
    mrhiPassId pass = frame->drawing[view];
    const mrhiResourceId none = {0};
    if (IsByCard(turn))
    {
        const uint64_t first = view * turn->candidates + s_groupAt[group];
        Check(bench,
              mrhiPass_DrawIndexedIndirectCount(device, pass, frame->draws, first * DRAW_BYTES,
                                                turn->way == wayCounted ? frame->counts : none,
                                                (view * turn->groups + group) * sizeof(uint32_t),
                                                s_groupAt[group + 1] - s_groupAt[group]),
              "the card's draws");
        return;
    }
    const uint32_t first = s_drawAt[view][group];
    const uint32_t end = s_drawAt[view][group + 1];
    if (turn->way == wayGathered)
    {
        Check(bench,
              mrhiPass_DrawIndexedIndirectCount(device, pass, frame->draws,
                                                (uint64_t)first * DRAW_BYTES, none, 0, end - first),
              "the gathered draws");
        return;
    }
    for (uint32_t i = first; i < end; ++i)
    {
        const DrawRecord* draw = &s_draws[i];
        Check(bench,
              mrhiPass_DrawIndexed(device, pass, draw->count, 1, draw->first, 0, draw->model),
              "a draw");
    }
}

static void RecordView(Bench* bench, const Turn* turn, const Frame* frame, uint32_t view)
{
    mrhiDevice* device = bench->sample.device;
    mrhiPassId pass = frame->drawing[view];
    const mrhiBinding place = {
        .resource = frame->views, .offset = view * sizeof(View), .size = sizeof(View)};
    uint32_t pipeline = UINT32_MAX;
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    for (uint32_t group = 0; group < turn->groups; ++group)
    {
        // A group out of sight has nothing to record, where that is known.
        if (!IsByCard(turn) && s_drawAt[view][group] == s_drawAt[view][group + 1])
        {
            continue;
        }
        if (group * PIPELINES / turn->groups != pipeline)
        {
            bool first = pipeline == UINT32_MAX;
            pipeline = group * PIPELINES / turn->groups;
            Check(bench, mrhiPass_SetGraphicsPipeline(device, pass, bench->pipelines[pipeline]),
                  "a pipeline set");
            if (first)
            {
                Check(bench, mrhiPass_SetBindings(device, pass, 0, &place, 1), "a view bound");
                Check(
                    bench,
                    mrhiPass_SetVertexBuffer(device, pass, 0, frame->vertices, 0, MRHI_WHOLE_SIZE),
                    "vertices set");
                Check(bench,
                      mrhiPass_SetVertexBuffer(device, pass, 1, frame->models, 0, MRHI_WHOLE_SIZE),
                      "models set");
                Check(bench,
                      mrhiPass_SetIndexBuffer(device, pass, frame->indices, mrhi_indexUint32, 0,
                                              MRHI_WHOLE_SIZE),
                      "indices set");
            }
        }
        const mrhiBinding color = {.resource = frame->colors,
                                   .offset = group * sizeof(s_colors[0]),
                                   .size = sizeof(s_colors[0])};
        Check(bench, mrhiPass_SetBindings(device, pass, 1, &color, 1), "a group's table bound");
        RecordGroup(bench, turn, frame, view, group);
    }
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
}

static void Record(Bench* bench, const Turn* turn, const Frame* frame, mrhiRequestId* times,
                   mrhiRequestId* picture)
{
    mrhiDevice* device = bench->sample.device;
    mrhiPassId pass = frame->writing;
    Check(bench, mrhiPass_Begin(device, pass), "a pass begun");
    Check(bench, mrhiPass_WriteBuffer(device, pass, frame->views, 0, s_views, sizeof(s_views)),
          "the views written");
    if (IsByCard(turn))
    {
        Check(
            bench,
            mrhiPass_ClearBuffer(device, pass, frame->counts, 0, sizeof(uint32_t) * VIEWS * GROUPS),
            "the counts cleared");
    }
    if (turn->way == wayGathered)
    {
        const uint64_t draws = s_drawAt[turn->views - 1][turn->groups];
        Check(bench,
              mrhiPass_WriteBuffer(device, pass, frame->draws, 0, s_draws, draws * DRAW_BYTES),
              "the draws written");
    }
    Check(bench, mrhiPass_End(device, pass), "a pass ended");
    if (IsByCard(turn))
    {
        RecordChoosing(bench, turn, frame);
    }
    for (uint32_t v = 0; v < turn->views; ++v)
    {
        RecordView(bench, turn, frame, v);
    }
    // One view that the processor draws has one pass to time.
    const uint32_t from = turn->views == 1 && !IsByCard(turn) ? 2 : 0;
    Check(bench, mrhiPass_Begin(device, frame->resolving), "a pass begun");
    Check(bench,
          mrhiPass_ResolveQueries(device, frame->resolving, bench->queries, from, 4 - from,
                                  frame->times, 0),
          "the times resolved");
    Check(bench, mrhiPass_End(device, frame->resolving), "a pass ended");
    Check(bench, mrhiPass_Begin(device, frame->reading), "a pass begun");
    Check(bench,
          mrhiPass_ReadBuffer(device, frame->reading, frame->times, 0, (4 - from) * 8, times),
          "the times read");
    if (picture != nullptr)
    {
        const uint32_t view = turn->views - 1;
        // The rest of the eye's is mostly sky.
        const mrhiTextureCopy source = {.resource = frame->targets[view],
                                        .x = (kWidth[view] - CHECKED_WIDTH) / 2,
                                        .y = (kHeight[view] - CHECKED_HEIGHT) / 2};
        const mrhiExtent3d size = {CHECKED_WIDTH, CHECKED_HEIGHT, 1};
        Check(bench, mrhiPass_ReadTexture(device, frame->reading, &source, &size, picture),
              "the picture read");
    }
    Check(bench, mrhiPass_End(device, frame->reading), "a pass ended");
}

// Draws one frame, and gives its steps in microseconds, and a picture of it
// where one is asked for.
static void Run(Bench* bench, const Turn* turn, uint32_t number, double* steps, void* picture)
{
    MakeViews(turn, number);
    const double start = BenchSeconds();
    if (!IsByCard(turn))
    {
        Choose(turn);
    }
    const double chosen = BenchSeconds();
    Frame frame;
    Declare(bench, turn, &frame);
    const double declared = BenchSeconds();
    mrhiRequestId times = {0};
    mrhiRequestId read = {0};
    Record(bench, turn, &frame, &times, picture != nullptr ? &read : nullptr);
    const double recorded = BenchSeconds();
    mrhiRequestId token = {0};
    Check(bench, mrhiDevice_SubmitFrame(bench->sample.device, &token), "a frame submitted");
    const double submitted = BenchSeconds();
    SampleWait(&bench->sample, token);
    steps[stepChoose] = (chosen - start) * 1e6;
    steps[stepDeclare] = (declared - chosen) * 1e6;
    steps[stepRecord] = (recorded - declared) * 1e6;
    steps[stepSubmit] = (submitted - recorded) * 1e6;
    steps[stepAll] = (submitted - start) * 1e6;
    uint64_t ticks[4] = {0};
    const uint32_t count = turn->views == 1 && !IsByCard(turn) ? 2 : 4;
    if (SampleTake(&bench->sample, times, ticks, count * sizeof(ticks[0])))
    {
        steps[stepCard] = (double)(ticks[count - 1] - ticks[0]) * bench->period * 1e-3;
    }
    if (picture != nullptr)
    {
        SampleTake(&bench->sample, read, picture, sizeof(s_pictures[0]));
    }
}

static int Order(const void* a, const void* b)
{
    double one = *(const double*)a;
    double other = *(const double*)b;
    return (one > other) - (one < other);
}

// Holds a way's picture against the plain one's.
static void Compare(Bench* bench, Turn turn)
{
    double steps[stepCount];
    uint32_t different = 0;
    Run(bench, &turn, 40, steps, s_pictures[1]);
    for (uint32_t y = 0; y < CHECKED_HEIGHT; ++y)
    {
        for (uint32_t x = 0; x < CHECKED_WIDTH; ++x)
        {
            different += memcmp(&s_pictures[0][y][x * 4], &s_pictures[1][y][x * 4], 4) != 0 ? 1 : 0;
        }
    }
    printf("  %s: %u of %d pixels are not the plain one's\n", kWays[turn.way], different,
           CHECKED_WIDTH * CHECKED_HEIGHT);
    SampleCheck(&bench->sample, different <= CHECKED_WIDTH * CHECKED_HEIGHT / 2000,
                "the same picture");
}

static void Time(Bench* bench, const Turn* turn)
{
    for (uint32_t i = 0; i < WARM + FRAMES && bench->sample.failures == 0; ++i)
    {
        double steps[stepCount] = {0};
        Run(bench, turn, i, steps, nullptr);
        for (uint32_t s = 0; s < stepCount && i >= WARM; ++s)
        {
            bench->steps[s][i - WARM] = steps[s];
        }
    }
    printf("  %-9s", kWays[turn->way]);
    for (uint32_t s = 0; s < stepCount; ++s)
    {
        qsort(bench->steps[s], FRAMES, sizeof(double), Order);
        printf(" %8.0f", bench->steps[s][FRAMES / 2]);
    }
    printf("\n");
}

// Draws some views of some groups in every way.
static void Turns(Bench* bench, uint32_t views, uint32_t groups, uint32_t models)
{
    // A group has a model at least.
    groups = groups < models ? groups : models;
    Turn turn = {
        .views = views, .groups = groups, .models = models, .candidates = CANDIDATES_OF(models)};
    double steps[stepCount];
    MakeCandidates(&turn);
    Fill(bench, bench->candidates, s_candidates, turn.candidates * sizeof(s_candidates[0]));
    Run(bench, &turn, 40, steps, s_pictures[0]);
    uint64_t indices = 0;
    const uint32_t draws = s_drawAt[views - 1][groups];
    for (uint32_t i = 0; i < draws; ++i)
    {
        indices += s_draws[i].count;
    }
    printf("%u models, %u views, %u groups: %u draws of %.2f million triangles, of %u possible\n",
           models, views, groups, draws, (double)indices / 3e6, views * turn.candidates);
    for (turn.way = wayGathered; turn.way < wayCount; ++turn.way)
    {
        Compare(bench, turn);
    }
    if (bench->sample.failures != 0)
    {
        return;
    }
    printf("  us        %8s %8s %8s %8s %8s %8s\n", "choose", "declare", "record", "submit", "all",
           "card");
    for (turn.way = wayPlain; turn.way < wayCount; ++turn.way)
    {
        Time(bench, &turn);
    }
}

static uint32_t Argument(int count, char** arguments, int at, uint32_t most)
{
    long value = count > at ? strtol(arguments[at], nullptr, 10) : 0;
    return value > 0 && value <= (long)most ? (uint32_t)value : 0;
}

int main(int count, char** arguments)
{
    Bench* bench = &s_bench;
    const mrhiFeatures features = {
        .timestampQuery = true, .indirectFirstInstance = true, .multiDrawIndirectCount = true};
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
    static const uint32_t kViews[3] = {1, 2, VIEWS};
    static const uint32_t kGroups[2] = {40, GROUPS};
    const uint32_t views = Argument(count, arguments, 1, VIEWS);
    const uint32_t groups = Argument(count, arguments, 2, GROUPS);
    // By eights, as the two meshes are dealt out.
    const uint32_t models = Argument(count, arguments, 3, MODELS) / 8 * 8;
    for (uint32_t g = 0; g < (groups != 0 ? 1 : 2); ++g)
    {
        for (uint32_t v = 0; v < (views != 0 ? 1 : 3) && bench->sample.failures == 0; ++v)
        {
            Turns(bench, views != 0 ? views : kViews[v], groups != 0 ? groups : kGroups[g],
                  models != 0 ? models : SOME_MODELS);
        }
    }
    return SampleClose(&bench->sample);
}
