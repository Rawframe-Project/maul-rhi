// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Internals at limits no public call reaches in a test: a diagnostic's
// repeat count held at UINT32_MAX, the C library's allocation
// serving max_align_t's own alignment, and which copies of a Vulkan pass
// follow those before them.

#include "allocator.h"
#include "diagnostics.h"
#include "test_harness.h"
#include "vulkan_writes.h"

#include <stdalign.h>
#include <stddef.h>

static void TestRepeatCount(void)
{
    mrhiDiagnostic records[2];
    mrhiDiagnosticQueue queue;
    mrhiInitDiagnostics(&queue, records, 2);
    mrhiRecordDiagnostic(&queue, mrhi_diagnosticNullArgument);
    records[0].callsRefused = UINT32_MAX - 1;
    mrhiRecordDiagnostic(&queue, mrhi_diagnosticNullArgument);
    mrhiRecordDiagnostic(&queue, mrhi_diagnosticNullArgument);
    mrhiDiagnostic record = {0};
    CHECK(mrhiTakeDiagnostic(&queue, &record) == mrhi_success &&
              record.code == mrhi_diagnosticNullArgument && record.callsRefused == UINT32_MAX,
          "repeats counted up to UINT32_MAX and held there");
    CHECK(mrhiTakeDiagnostic(&queue, &record) == mrhi_empty, "folded into one record");
}

static void TestLibraryAlignment(void)
{
    mrhiAllocator allocator = {0};
    void* memory = mrhiAllocate(&allocator, 64, alignof(max_align_t));
    CHECK(memory != nullptr, "max_align_t's alignment served");
    mrhiRelease(&allocator, memory, 64, alignof(max_align_t));
    CHECK(mrhiAllocate(&allocator, 64, alignof(max_align_t) * 2) == nullptr,
          "a larger one refused");
}

// A write of a buffer's bytes, from one up to another.
static mrhiVulkanWrite Bytes(uint32_t object, uint64_t from, uint64_t to)
{
    return (mrhiVulkanWrite){.object = object, .from = {from}, .to = {to, 1, 1, 1}};
}

// A write follows those it meets, and only those.
static void TestVulkanWrites(void)
{
    mrhiVulkanWrites writes = {0};
    mrhiVulkanWrite write = Bytes(1, 0, 64);
    CHECK(!mrhiVulkanAddWrite(&writes, &write), "the first");
    write = Bytes(1, 64, 128);
    CHECK(!mrhiVulkanAddWrite(&writes, &write), "one beside it");
    write = Bytes(2, 0, 128);
    CHECK(!mrhiVulkanAddWrite(&writes, &write), "the same bytes of another buffer");
    write = Bytes(1, 32, 40);
    CHECK(mrhiVulkanAddWrite(&writes, &write), "one it meets");
    write = Bytes(1, 64, 128);
    CHECK(!mrhiVulkanAddWrite(&writes, &write), "what the one before followed is done");
    write = Bytes(1, 36, 37);
    CHECK(mrhiVulkanAddWrite(&writes, &write), "but not that one");
    // Texels meet only where their mips, layers, rows and columns do.
    const mrhiVulkanWrite texels = {.object = 3, .from = {1, 2, 4, 4}, .to = {2, 3, 8, 8}};
    CHECK(!mrhiVulkanAddWrite(&writes, &texels), "a texture's box");
    for (uint32_t d = 0; d < MRHI_VULKAN_BOX; ++d)
    {
        mrhiVulkanWrites one = {.kept = {texels}, .count = 1};
        write = texels;
        write.from[d] = texels.to[d];
        write.to[d] = texels.to[d] + 1;
        CHECK(!mrhiVulkanAddWrite(&one, &write), "apart in one dimension");
        CHECK(mrhiVulkanAddWrite(&one, &texels), "and then the first again");
    }
    writes.count = 0;
    for (uint32_t i = 1; i <= MRHI_VULKAN_WRITES; ++i)
    {
        write = Bytes(i, 0, 4);
        CHECK(!mrhiVulkanAddWrite(&writes, &write), "as many resources as are kept");
    }
    write = Bytes(MRHI_VULKAN_WRITES + 1, 0, 4);
    CHECK(mrhiVulkanAddWrite(&writes, &write), "one more follows them all");
}

int main(void)
{
    TestVulkanWrites();
    TestRepeatCount();
    TestLibraryAlignment();
    return s_failures == 0 ? 0 : 1;
}
