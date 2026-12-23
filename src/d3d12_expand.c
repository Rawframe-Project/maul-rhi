// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The arguments the D3D12 driver writes for indirect draws
// (d3d12_expand.h). A pipeline reading the vertex information has a
// command signature that sets it from two words ahead of each record, so
// the library's kernel writes its records again with those words. All of
// a pass's are written before its first draw, between one move of the
// scratch buffer and the next, since a barrier between two draws would
// make the GPU finish the first before the second starts. A dispatch
// takes a multi-draw's records or those of many single draws, as a copy
// for each would cost the GPU about as much as the draw.

#include "d3d12_expand.h"

#include "d3d12_barrier.h"
#include "d3d12_resource.h"
#include "invariant.h"

#include <assert.h>
#include <stddef.h>

// The words ahead of each record: the base vertex and the first instance.
#define INFO_WORDS 2

// The single draws one dispatch takes at most, as the root signature has
// room for their places.
#define BATCH 56

// A pass's commands from the first, and the pipeline set at each.
typedef struct Walk
{
    const mrhiD3d12Recorder* recorder;
    uint32_t chunk;
    uint32_t at;
    const mrhiD3d12Pipeline* pipeline;
} Walk;

MRHI_NODISCARD static bool IsMulti(const mrhiCommand* command)
{
    return command->type == mrhiCommandDrawIndirectCount ||
           command->type == mrhiCommandDrawIndexedIndirectCount;
}

MRHI_NODISCARD static bool IsIndexed(const mrhiCommand* command)
{
    return command->type == mrhiCommandDrawIndexedIndirect ||
           command->type == mrhiCommandDrawIndexedIndirectCount;
}

// The words of a draw's record, the last two its base vertex and first
// instance.
MRHI_NODISCARD static uint32_t WordsOf(const mrhiCommand* command)
{
    return (uint32_t)((IsIndexed(command) ? sizeof(D3D12_DRAW_INDEXED_ARGUMENTS)
                                          : sizeof(D3D12_DRAW_ARGUMENTS)) /
                      sizeof(uint32_t));
}

// The bytes a draw's records take in the scratch buffer.
MRHI_NODISCARD static uint64_t BytesOf(const mrhiCommand* command)
{
    uint64_t most = IsMulti(command) ? (uint32_t)(command->b >> 32) : 1;
    return most * (WordsOf(command) + INFO_WORDS) * sizeof(uint32_t);
}

// The next indirect draw whose pipeline reads the vertex information:
// NULL after the last.
static const mrhiCommand* Next(Walk* walk)
{
    const mrhiD3d12Recorder* recorder = walk->recorder;
    while (walk->chunk != 0)
    {
        const mrhiCommandChunk* chunk = &recorder->frame->chunks[walk->chunk - 1];
        while (walk->at < chunk->count)
        {
            const mrhiCommand* command = &chunk->commands[walk->at];
            walk->at += 1u + command->payload;
            switch (command->type)
            {
            case mrhiCommandGraphicsPipeline:
                walk->pipeline = &recorder->pipelines->pipelines[command->b - 1];
                break;
            case mrhiCommandDrawIndirect:
            case mrhiCommandDrawIndexedIndirect:
            case mrhiCommandDrawIndirectCount:
            case mrhiCommandDrawIndexedIndirectCount:
                if (walk->pipeline != nullptr && walk->pipeline->vertexInfo)
                {
                    return command;
                }
                break;
            default:
                break;
            }
        }
        walk->chunk = chunk->next;
        walk->at = 0;
    }
    return nullptr;
}

// The kernel's root constants: the records a dispatch writes, the words
// of each, whether they follow one another, and the byte each lies at, or
// the first.
typedef struct Batch
{
    uint32_t count;
    uint32_t words;
    uint32_t run;
    uint32_t unused;
    uint32_t at[BATCH];
} Batch;

static_assert(sizeof(Batch) == 60 * sizeof(uint32_t));

// Writes the records of a batch from a buffer to a place in the scratch
// buffer with the library's kernel, which is set.
static void Expand(const mrhiD3d12Recorder* recorder, const Batch* batch, uint32_t object,
                   uint64_t to)
{
    ID3D12GraphicsCommandList* list = recorder->list;
    UINT places = batch->run != 0 ? 1 : batch->count;
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(
        list, 0, offsetof(Batch, at) / sizeof(uint32_t) + places, batch, 0);
    ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(
        list, 1, ID3D12Resource_GetGPUVirtualAddress(recorder->table[object - 1].resource));
    ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(
        list, 2, ID3D12Resource_GetGPUVirtualAddress(*recorder->scratch) + to);
    ID3D12GraphicsCommandList_Dispatch(list, (batch->count + 63) / 64, 1, 1);
}

// Writes the records of every draw of the walk from a place in the
// scratch buffer on: single draws one after another in one batch as long
// as they read one buffer and records of one size.
static void Write(const mrhiD3d12Recorder* recorder, Walk walk, uint64_t to)
{
    const mrhiCommand* command = Next(&walk);
    while (command != nullptr)
    {
        MRHI_ASSERT(command->c <= UINT32_MAX);
        uint32_t object = command->a;
        uint32_t words = WordsOf(command);
        uint64_t bytes = BytesOf(command);
        Batch batch = {.count = 1, .words = words, .at = {(uint32_t)command->c}};
        if (IsMulti(command))
        {
            batch.count = (uint32_t)(command->b >> 32);
            batch.run = 1;
            command = Next(&walk);
        }
        else
        {
            command = Next(&walk);
            while (command != nullptr && !IsMulti(command) && command->a == object &&
                   WordsOf(command) == words && batch.count < BATCH)
            {
                MRHI_ASSERT(command->c <= UINT32_MAX);
                batch.at[batch.count++] = (uint32_t)command->c;
                bytes += BytesOf(command);
                command = Next(&walk);
            }
        }
        Expand(recorder, &batch, object, to);
        to += bytes;
    }
}

void mrhiD3d12ExpandPass(mrhiD3d12Recorder* recorder, const mrhiDriverPass* pass)
{
    const Walk first = {.recorder = recorder, .chunk = pass->firstChunk};
    uint64_t bytes = 0;
    Walk walk = first;
    for (const mrhiCommand* command = Next(&walk); command != nullptr; command = Next(&walk))
    {
        bytes += BytesOf(command);
        mrhiD3d12Use(recorder, command->a, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    uint64_t at = 0;
    if (bytes == 0 || !mrhiD3d12TakeScratch(recorder, bytes, &at))
    {
        return;
    }
    recorder->expandedAt = at;
    mrhiD3d12MoveScratch(recorder, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    mrhiD3d12FlushBarriers(recorder);
    // The next compute pipeline sets its own root signature again, and the
    // pass's first pipeline its state.
    ID3D12GraphicsCommandList_SetComputeRootSignature(recorder->list, recorder->expandRoot);
    recorder->computeRoot = recorder->expandRoot;
    ID3D12GraphicsCommandList_SetPipelineState(recorder->list, recorder->expand);
    Write(recorder, first, at);
    mrhiD3d12MoveScratch(recorder, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
}

uint64_t mrhiD3d12TakeExpanded(mrhiD3d12Recorder* recorder, const mrhiCommand* command)
{
    MRHI_ASSERT(recorder->scratchState == D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    uint64_t at = recorder->expandedAt;
    recorder->expandedAt += BytesOf(command);
    return at;
}

bool mrhiD3d12TakeScratch(mrhiD3d12Recorder* recorder, uint64_t bytes, uint64_t* offsetOut)
{
    if (*recorder->scratch == nullptr)
    {
        // The kernels guarding dispatches and expanding multi-draws write
        // it as a UAV.
        const mrhiBufferDef def = {
            .size = recorder->scratchBytes,
            .usage = mrhi_bufferStorage,
        };
        *recorder->scratch = mrhiD3d12CommitBuffer(recorder->objects, &def);
    }
    if (*recorder->scratch == nullptr || recorder->scratchBytes - recorder->scratchUsed < bytes)
    {
        mrhiD3d12RunOut(recorder, mrhi_diagnosticSubmitScratch);
        return false;
    }
    *offsetOut = recorder->scratchUsed;
    recorder->scratchUsed += bytes;
    return true;
}

void mrhiD3d12MoveScratch(mrhiD3d12Recorder* recorder, D3D12_RESOURCE_STATES state)
{
    if (recorder->scratchState != state)
    {
        mrhiD3d12Transition(recorder, *recorder->scratch, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            recorder->scratchState, state);
        recorder->scratchState = state;
    }
}
