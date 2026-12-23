// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The views a D3D12 device keeps for its tables (d3d12_kept.h): found
// where they were put by all that makes them what they are, given up for
// others by the table that took them longest ago, and never while the
// table under way still copies from them.

#include "d3d12_kept.h"
#include "test_harness.h"

#include "maul-rhi/shader.h"

// The entries one hash chooses from, all there are here.
#define WAYS 4

static mrhiD3d12KeptView s_entries[WAYS];

// Kept views over the entries, which hold those of the test before.
static mrhiD3d12KeptViews Fresh(void)
{
    mrhiD3d12KeptViews kept;
    mrhiD3d12LayKept(&kept, s_entries, WAYS);
    kept.start.ptr = 1000;
    kept.step = 10;
    return kept;
}

static mrhiCommandBinding Range(uint64_t offset)
{
    return (mrhiCommandBinding){
        .offset = offset, .size = 256, .kind = mrhi_bindingReadOnlyStorageBuffer};
}

static void TestFound(void)
{
    mrhiD3d12KeptViews kept = Fresh();
    mrhiD3d12BeginKept(&kept);
    mrhiCommandBinding binding = Range(0);
    D3D12_CPU_DESCRIPTOR_HANDLE first;
    D3D12_CPU_DESCRIPTOR_HANDLE at;
    CHECK(!mrhiD3d12FindKept(&kept, 7, &binding, &first) && first.ptr >= 1000 &&
              first.ptr < 1000 + 10 * WAYS,
          "a place to write a new view at");
    CHECK(mrhiD3d12FindKept(&kept, 7, &binding, &at) && at.ptr == first.ptr,
          "found again in the same table");
    mrhiD3d12BeginKept(&kept);
    // Neither the slot nor the frame's number of the resource makes a view.
    binding.slot = 3;
    binding.object = 9;
    CHECK(mrhiD3d12FindKept(&kept, 7, &binding, &at) && at.ptr == first.ptr,
          "found by another table, in another slot");
    CHECK(!mrhiD3d12FindKept(&kept, 8, &binding, &at) && at.ptr != first.ptr,
          "not another resource's");
    binding.kind = mrhi_bindingStorageBuffer;
    CHECK(!mrhiD3d12FindKept(&kept, 7, &binding, &at) && at.ptr != first.ptr, "nor another kind's");
}

static void TestGivenUp(void)
{
    mrhiD3d12KeptViews kept = Fresh();
    D3D12_CPU_DESCRIPTOR_HANDLE places[WAYS];
    D3D12_CPU_DESCRIPTOR_HANDLE at;
    for (uint32_t i = 0; i < WAYS; ++i)
    {
        mrhiD3d12BeginKept(&kept);
        mrhiCommandBinding binding = Range(UINT64_C(256) * i);
        CHECK(!mrhiD3d12FindKept(&kept, 1, &binding, &places[i]) && places[i].ptr != 0, "put");
    }
    mrhiD3d12BeginKept(&kept);
    mrhiCommandBinding oldest = Range(0);
    mrhiCommandBinding another = Range(4096);
    CHECK(mrhiD3d12FindKept(&kept, 1, &oldest, &at) && at.ptr == places[0].ptr, "used again");
    mrhiD3d12BeginKept(&kept);
    CHECK(!mrhiD3d12FindKept(&kept, 1, &another, &at) && at.ptr == places[1].ptr,
          "the one used longest ago gives way");
    CHECK(mrhiD3d12FindKept(&kept, 1, &oldest, &at) && at.ptr == places[0].ptr, "the first stays");
}

static void TestOneTable(void)
{
    mrhiD3d12KeptViews kept = Fresh();
    mrhiD3d12BeginKept(&kept);
    D3D12_CPU_DESCRIPTOR_HANDLE at;
    for (uint32_t i = 0; i < WAYS; ++i)
    {
        mrhiCommandBinding binding = Range(UINT64_C(256) * i);
        CHECK(!mrhiD3d12FindKept(&kept, 1, &binding, &at) && at.ptr != 0, "put");
    }
    mrhiCommandBinding more = Range(4096);
    CHECK(!mrhiD3d12FindKept(&kept, 1, &more, &at) && at.ptr == 0,
          "no place while the table copies from them all");
    for (uint32_t i = 0; i < WAYS; ++i)
    {
        mrhiCommandBinding binding = Range(UINT64_C(256) * i);
        CHECK(mrhiD3d12FindKept(&kept, 1, &binding, &at), "each still there");
    }
    mrhiD3d12BeginKept(&kept);
    CHECK(!mrhiD3d12FindKept(&kept, 1, &more, &at) && at.ptr != 0, "a place for the next table");
}

int main(void)
{
    TestFound();
    TestGivenUp();
    TestOneTable();
    return s_failures == 0 ? 0 : 1;
}
