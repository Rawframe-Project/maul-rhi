// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The sampler tables of a D3D12 frame (d3d12_samplers.h), against a plain
// list of the tables given: each found where it was put, by all of its
// samplers in their order, whatever shares its hash; a table that does not
// fit refused, with the ring as it was; and nothing left of a frame in the
// next.

#include "d3d12_samplers.h"
#include "test_harness.h"

#include <string.h>

#define MOST_ROOM   64
#define MOST_TABLES 64

static uint64_t s_numbers[MOST_ROOM];
static mrhiD3d12SamplerRun s_places[4 * MOST_ROOM];

// The tables of a ring over the arrays, which hold those of the test before.
static mrhiD3d12SamplerRuns Fresh(uint32_t capacity)
{
    mrhiD3d12SamplerRuns runs = {
        .numbers = s_numbers,
        .places = s_places,
        .placeCount = mrhiD3d12SamplerPlaces(capacity),
        .capacity = capacity,
    };
    mrhiD3d12BeginSamplers(&runs);
    return runs;
}

static void TestPlaces(void)
{
    for (uint32_t capacity = 0; capacity <= 2048; ++capacity)
    {
        uint32_t places = mrhiD3d12SamplerPlaces(capacity);
        if ((places & (places - 1)) != 0 || places <= capacity || places > 4 * (capacity + 1))
        {
            CHECK(false, "a power of two of places, more than there can be tables");
            return;
        }
    }
}

static void TestTables(void)
{
    mrhiD3d12SamplerRuns runs = Fresh(16);
    const uint64_t numbers[] = {7, 8, 7, 8, 8};
    uint32_t first = 99;
    uint32_t at = 99;
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers, 2, &first) == mrhiD3d12SamplersNew && first == 0,
          "a new table");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers, 2, &at) == mrhiD3d12SamplersFound && at == 0,
          "taken again at once");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers + 1, 2, &at) == mrhiD3d12SamplersNew && at == 2,
          "the same samplers in another order are another table");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers, 1, &at) == mrhiD3d12SamplersNew && at == 4,
          "so is a part of one");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers, 4, &at) == mrhiD3d12SamplersNew && at == 5,
          "and one that begins with it");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers + 2, 2, &at) == mrhiD3d12SamplersFound && at == 0,
          "the first again after others");
    CHECK(runs.taken == 9, "each written once");
    mrhiD3d12BeginSamplers(&runs);
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers + 1, 2, &at) == mrhiD3d12SamplersNew && at == 0,
          "nothing is left in the next frame");
}

static void TestFull(void)
{
    mrhiD3d12SamplerRuns runs = Fresh(5);
    const uint64_t numbers[] = {1, 2, 3, 4};
    uint32_t at = 99;
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers, 3, &at) == mrhiD3d12SamplersNew, "three of five");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers + 1, 3, &at) == mrhiD3d12SamplersFull &&
              runs.taken == 3,
          "three more do not fit");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers, 3, &at) == mrhiD3d12SamplersFound && at == 0,
          "the first is still found");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers + 2, 2, &at) == mrhiD3d12SamplersNew && at == 3,
          "two fill it");
    CHECK(mrhiD3d12TakeSamplers(&runs, numbers + 3, 1, &at) == mrhiD3d12SamplersFull,
          "then not one");
}

// Many tables of few samplers in few places, so that hashes meet all the
// time, beside a list searched from its start.
static void TestMany(void)
{
    uint32_t random = 1;
    uint32_t found = 0;
    uint32_t full = 0;
    for (uint32_t round = 0; round < 400; ++round)
    {
        mrhiD3d12SamplerRuns runs = Fresh(1 + round % MOST_ROOM);
        uint64_t tables[MOST_TABLES][4];
        uint32_t counts[MOST_TABLES];
        uint32_t firsts[MOST_TABLES];
        uint32_t known = 0;
        uint32_t taken = 0;
        for (uint32_t i = 0; i < 200; ++i)
        {
            uint64_t wanted[4];
            random = random * 1664525u + 1013904223u;
            uint32_t count = 1 + (random >> 28) % 4;
            for (uint32_t n = 0; n < 4; ++n)
            {
                random = random * 1664525u + 1013904223u;
                wanted[n] = 1 + (random >> 24) % 3;
            }
            uint32_t k = 0;
            while (k < known && (counts[k] != count ||
                                 memcmp(tables[k], wanted, count * sizeof(wanted[0])) != 0))
            {
                ++k;
            }
            mrhiD3d12Samplers expected = k < known                       ? mrhiD3d12SamplersFound
                                         : runs.capacity - taken < count ? mrhiD3d12SamplersFull
                                                                         : mrhiD3d12SamplersNew;
            uint32_t at = 0;
            mrhiD3d12Samplers got = mrhiD3d12TakeSamplers(&runs, wanted, count, &at);
            if (got == mrhiD3d12SamplersNew && expected == got && known < MOST_TABLES)
            {
                memcpy(tables[known], wanted, sizeof(wanted));
                counts[known] = count;
                firsts[known++] = taken;
                taken += count;
            }
            found += expected == mrhiD3d12SamplersFound ? 1 : 0;
            full += expected == mrhiD3d12SamplersFull ? 1 : 0;
            if (got != expected || (got != mrhiD3d12SamplersFull && at != firsts[k]) ||
                runs.taken != taken)
            {
                CHECK(false, "a table as the list has it");
                return;
            }
        }
    }
    CHECK(found > 1000 && full > 1000, "tables found and refused");
}

int main(void)
{
    TestPlaces();
    TestTables();
    TestFull();
    TestMany();
    return s_failures == 0 ? 0 : 1;
}
