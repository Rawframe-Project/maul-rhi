// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The blocks a frame slot keeps its transients in, over a game's frames as
// they grow by small steps, turn from a wide view to a narrow one and back,
// and stay small for good: how many transients one frame makes again, and
// what is held. Then over frames of any make, each answer held to what the
// header promises.

#include "test_harness.h"
#include "transient_blocks.h"

#include <string.h>

#define KIB     ((uint64_t)1 << 10)
#define MIB     ((uint64_t)1 << 20)
#define MOST    512
#define SECOND  UINT64_C(1000000000)
#define RESTING (31 * SECOND)

// A slot as a driver sees it: its blocks, which are there, and the place,
// the bytes and the block each of the last frame's transients had.
typedef struct Slot
{
    mrhiFrameBlocks blocks;
    uint32_t there;
    uint64_t nowNs;
    uint64_t offsets[MOST];
    uint64_t bytes[MOST];
    uint32_t in[MOST];
    uint32_t count;
} Slot;

static Slot s_slot;
static mrhiDriverResource s_resources[MOST];

static uint64_t Held(void)
{
    mrhiDeviceMemory memory = {0};
    mrhiCountBlocks(&s_slot.blocks, &memory);
    CHECK(memory.frameUsedBytes <= memory.frameBlockBytes, "no more used than held");
    CHECK(memory.bufferBlockBytes == 0 && memory.textureBlockBytes == 0,
          "counted as frames' alone");
    return memory.frameBlockBytes;
}

// Runs a frame of so many transients of the given bytes, one behind the
// other from the first place on, and gives how many a driver makes: those
// with another place or other bytes than in the last frame, whose block
// went, or that leave it.
static uint32_t Run(const uint64_t* bytes, uint32_t count)
{
    uint64_t end = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        s_resources[i] = (mrhiDriverResource){
            .kind = i % 2 == 0 ? mrhiDriverTransientTexture : mrhiDriverTransientBuffer,
            .needed = true,
            .memoryOffset = end,
            .memoryBytes = bytes[i],
        };
        end += bytes[i];
    }
    const mrhiDriverFrame frame = {
        .resources = s_resources, .resourceCount = count, .memoryBytes = end};
    s_slot.nowNs += SECOND / 60;
    const mrhiBlockChange change = mrhiFitBlocks(&s_slot.blocks, &frame, s_slot.nowNs);
    CHECK((change.released & ~s_slot.there) == 0, "only blocks that are there released");
    s_slot.there &= ~change.released;
    if (change.made != MRHI_NO_BLOCK)
    {
        CHECK((s_slot.there >> change.made & 1) == 0, "a block made where there is none");
        CHECK(change.leastBytes <= s_slot.blocks.at[change.made].bytes, "with room");
        s_slot.there |= 1u << change.made;
    }
    uint32_t made = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const mrhiDriverResource* one = &s_resources[i];
        bool kept = i < s_slot.count && s_slot.offsets[i] == one->memoryOffset &&
                    s_slot.bytes[i] == bytes[i] && (change.released >> s_slot.in[i] & 1) == 0;
        bool same = kept && mrhiStaysInBlock(&s_slot.blocks, s_slot.in[i]);
        uint32_t at = mrhiFindBlock(&s_slot.blocks, one->memoryOffset, one->memoryBytes);
        CHECK(at < MRHI_FRAME_BLOCKS && !s_slot.blocks.at[at].leaving, "a block for a new one");
        at = same ? s_slot.in[i] : at;
        CHECK(at < MRHI_FRAME_BLOCKS && (s_slot.there >> at & 1) != 0, "a block for each");
        if (at >= MRHI_FRAME_BLOCKS)
        {
            continue;
        }
        const mrhiFrameBlock* block = &s_slot.blocks.at[at];
        CHECK(one->memoryOffset >= block->base &&
                  one->memoryOffset + one->memoryBytes <= block->base + block->bytes,
              "that holds it whole");
        CHECK(block->base % (4 * MIB) == 0 && block->bytes % (64 * KIB) == 0, "aligned");
        made += same ? 0 : 1;
        s_slot.offsets[i] = one->memoryOffset;
        s_slot.bytes[i] = bytes[i];
        s_slot.in[i] = at;
    }
    s_slot.count = count;
    return made;
}

// A game's frame of 40 transients of 5 MiB, whose last one is larger by
// some bytes.
static uint32_t RunGame(uint64_t more)
{
    uint64_t bytes[40];
    for (uint32_t i = 0; i < 40; ++i)
    {
        bytes[i] = 5 * MIB;
    }
    bytes[39] += more;
    return Run(bytes, 40);
}

static void CheckGrowth(void)
{
    s_slot = (Slot){0};
    CHECK(RunGame(0) == 40 && Held() < 215 * MIB, "the first frame makes all, with little room");
    // 26 MiB more in steps of 0.4: the last one grows, and moves.
    for (uint32_t step = 1; step <= 65; ++step)
    {
        CHECK(RunGame(step * 400 * KIB) == 1, "only what grew is made");
        CHECK(RunGame(step * 400 * KIB) == 0, "and once");
    }
    CHECK(Held() < 2 * 226 * MIB, "less than twice the frame held");
    CHECK(s_slot.there == 3, "in one block more");
    // One that goes on growing leaves a block behind now and then, and the
    // slot lets it go.
    uint64_t part = 0;
    for (uint64_t more = 27 * MIB; more < 5000 * MIB; more += 400 * KIB)
    {
        CHECK(RunGame(more) == 1, "what grew alone, to 25 times the size");
        uint64_t now = Held() * 100 / (200 * MIB + more);
        part = now > part ? now : part;
    }
    CHECK(part <= 210, "little over twice the frame held on the way");
}

// A frame that has one transient more each time, and uses all it had: its
// blocks become one, a few transients a frame.
static void CheckAdding(void)
{
    s_slot = (Slot){0};
    static uint64_t bytes[MOST];
    uint32_t count = 0;
    for (; count < 8; ++count)
    {
        bytes[count] = MIB;
    }
    (void)Run(bytes, count);
    uint32_t most = 0;
    uint32_t moved = 0;
    uint64_t part = 0;
    while (count < MOST)
    {
        bytes[count++] = MIB;
        uint32_t made = Run(bytes, count);
        most = made > most ? made : most;
        moved += made - 1;
        uint64_t now = Held() * 100 / (count * MIB);
        // In a small frame the places blocks begin at weigh more.
        part = now > part && count >= 64 ? now : part;
    }
    CHECK(most == 1 + MRHI_MOVED_A_FRAME, "never more than a few in a frame");
    CHECK(moved > 0 && moved <= 2 * MOST, "each moved twice on the way to 64 times the size");
    CHECK(part <= 250, "less than two and a half frames held while they move");
}

// A frame that grows by a half each time, as while a game loads: only what
// is new is made, and a little of what was there.
static void CheckLoading(void)
{
    s_slot = (Slot){0};
    uint64_t bytes[MOST];
    uint32_t count = 0;
    for (uint32_t next = 2; next <= 64; next += next / 2)
    {
        for (; count < next; ++count)
        {
            bytes[count] = (1 + count % 7) * MIB;
        }
        uint32_t before = s_slot.count;
        CHECK(Run(bytes, count) <= count - before + MRHI_MOVED_A_FRAME, "the new ones and a few");
        CHECK(Held() < 512 * MIB, "without much beside them");
    }
}

// Runs frames of a large transient and forty small ones behind it: the most
// one makes.
static uint32_t RunLarge(uint64_t large, uint32_t frames)
{
    uint64_t bytes[41];
    for (uint32_t i = 0; i < 41; ++i)
    {
        bytes[i] = i == 0 ? large : MIB;
    }
    uint32_t most = 0;
    for (uint32_t i = 0; i < frames; ++i)
    {
        uint32_t made = Run(bytes, 41);
        most = made > most ? made : most;
    }
    return most;
}

// A frame that grows while a game loads and then stays: once it has stayed
// for a second, blocks that hold more than twice what it needs become one of
// its size, a few transients a frame. Not while it may still load, nor for a
// view turned away, nor while another slot does it. A small step later finds
// room there.
static void CheckSettling(void)
{
    s_slot = (Slot){0};
    // Each large one is past the blocks before, so each step takes a whole one.
    (void)RunLarge(20 * MIB, 1);
    (void)RunLarge(72 * MIB, 1);
    CHECK(RunLarge(150 * MIB, 1) == 41, "a frame that grows, all of it moved");
    const uint64_t loaded = Held();
    CHECK(loaded > 2 * 190 * MIB && s_slot.there == 7, "three blocks, of over twice the frame");
    CHECK(RunLarge(150 * MIB, 50) == 0, "nothing moves while it may still load");
    const uint64_t narrow[] = {MIB, MIB};
    for (uint32_t i = 0; i < 120; ++i)
    {
        (void)Run(narrow, 2);
    }
    CHECK(Held() == loaded, "nor while the view is turned away");
    s_slot.blocks.waits = true;
    (void)RunLarge(150 * MIB, 60);
    CHECK(Held() == loaded, "nor while another slot leaves its blocks");
    s_slot.blocks.waits = false;
    CHECK(RunLarge(150 * MIB, 1) == MRHI_MOVED_A_FRAME && mrhiLeavesBlocks(&s_slot.blocks),
          "it begins");
    CHECK(RunLarge(150 * MIB, 20) == MRHI_MOVED_A_FRAME, "a few a frame");
    CHECK(Held() < 203 * MIB && !mrhiLeavesBlocks(&s_slot.blocks), "to one of its size");
    const uint64_t settled = Held();
    (void)RunLarge(154 * MIB, 1);
    CHECK(RunLarge(154 * MIB, 600) == 0 && Held() == settled,
          "a small step finds room, and nothing moves again");
}

// A view turned to a wall for a second at any moment of a minute and a half,
// after a frame a little larger than those around it, which did not come
// again: whoever looks back finds everything as it was.
static void CheckGlance(void)
{
    const uint64_t narrow[] = {MIB, MIB};
    for (uint32_t before = 0; before < 90 * 60; before += 30)
    {
        s_slot = (Slot){0};
        (void)RunLarge(150 * MIB, 60);
        (void)RunLarge(154 * MIB, 1);
        (void)RunLarge(150 * MIB, before);
        const uint64_t held = Held();
        for (uint32_t i = 0; i < 60; ++i)
        {
            (void)Run(narrow, 2);
        }
        CHECK(Held() == held && !mrhiLeavesBlocks(&s_slot.blocks), "nothing left for a wall");
        // The test's slot keeps the last frame's transients alone, so what is
        // made again says nothing here: the blocks do.
        (void)RunLarge(150 * MIB, 1);
        CHECK(Held() == held, "nor for the look back");
    }
}

// A frame whose last transient begins in the first block and ends past it.
static void CheckStraddling(void)
{
    s_slot = (Slot){0};
    const uint64_t before[] = {64 * MIB, 32 * MIB, 4 * MIB};
    const uint64_t after[] = {64 * MIB, 32 * MIB, 40 * MIB};
    CHECK(Run(before, 3) == 3 && Run(after, 3) == 1, "one made, the others where they were");
    CHECK(s_slot.in[0] == 0 && s_slot.in[1] == 0 && s_slot.in[2] == 1, "whole in the next block");
    CHECK(s_slot.blocks.at[1].base == 96 * MIB, "which begins with it");
    CHECK(s_slot.blocks.at[1].bytes >= 40 * MIB && Held() < 180 * MIB, "and holds no more");
}

// A player who looks from a wide view to a narrow one and back.
static void CheckTurning(void)
{
    s_slot = (Slot){0};
    (void)RunGame(0);
    (void)RunGame(30 * MIB);
    const uint64_t held = Held();
    const uint32_t there = s_slot.there;
    const uint64_t narrow[] = {5 * MIB, 5 * MIB};
    for (uint32_t turn = 0; turn < 100; ++turn)
    {
        for (uint32_t i = 0; i < 29 * 60; ++i)
        {
            (void)Run(narrow, 2);
        }
        (void)RunGame(30 * MIB);
        CHECK(Held() == held && s_slot.there == there, "the same blocks after each turn");
    }
}

static void CheckRest(void)
{
    s_slot = (Slot){0};
    (void)RunGame(0);
    (void)RunGame(30 * MIB);
    CHECK(s_slot.there == 3, "two blocks");
    (void)RunGame(0);
    s_slot.nowNs += RESTING;
    CHECK(RunGame(0) == 0 && s_slot.there == 1, "one unused for long goes, and nothing with it");
    uint64_t narrow[10];
    for (uint32_t i = 0; i < 10; ++i)
    {
        narrow[i] = 5 * MIB;
    }
    CHECK(Run(narrow, 10) == 0 && Held() > 200 * MIB, "a small view finds its own");
    s_slot.nowNs += RESTING;
    CHECK(Run(narrow, 10) == 4 && Run(narrow, 10) == 4 && Run(narrow, 10) == 2,
          "small for long, it takes a block of its size, a few transients a frame");
    CHECK(Run(narrow, 10) == 0 && Held() < 54 * MIB, "and the large one goes");
    s_slot.nowNs += RESTING;
    CHECK(Run(narrow, 10) == 0, "it keeps that");
    CHECK(Run(nullptr, 0) == 0 && Held() != 0, "a frame of none leaves it");
    s_slot.nowNs += RESTING;
    CHECK(Run(nullptr, 0) == 0 && Run(nullptr, 0) == 0 && Held() == 0, "until it rested");
    const uint64_t tiny[] = {256};
    (void)Run(tiny, 1);
    s_slot.nowNs += RESTING;
    (void)Run(tiny, 1);
    s_slot.nowNs += RESTING;
    CHECK(Run(tiny, 1) == 0, "a frame of a few bytes keeps its block");
}

// Frames of any make, at any time.
static void CheckAny(void)
{
    s_slot = (Slot){0};
    uint32_t state = 1;
    for (uint32_t i = 0; i < 20000; ++i)
    {
        uint64_t bytes[8];
        state = state * 1664525u + 1013904223u;
        const uint32_t count = state >> 29;
        uint64_t needed = 0;
        for (uint32_t k = 0; k < count; ++k)
        {
            state = state * 1664525u + 1013904223u;
            bytes[k] = ((uint64_t)(state >> 20) + 1) << (state >> 8 & 15);
            needed += bytes[k];
        }
        s_slot.nowNs += (state >> 4 & 255) == 0 ? RESTING : 0;
        (void)Run(bytes, count);
        CHECK(Held() >= needed, "room for all");
    }
}

int main(void)
{
    CheckGrowth();
    CheckAdding();
    CheckLoading();
    CheckSettling();
    CheckGlance();
    CheckStraddling();
    CheckTurning();
    CheckRest();
    CheckAny();
    return s_failures == 0 ? 0 : 1;
}
