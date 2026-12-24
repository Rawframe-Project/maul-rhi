// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Vulkan device memory as the implementation describes it: a buffer it
// gives a size and a power-of-two alignment is placed and bound, and
// one of no bytes, or with an alignment of zero or not a power of two,
// is refused as the implementation's failure, never placed.

#include "test_harness.h"
#include "vulkan_memory.h"

#include <string.h>

#define BLOCKS 8
#define NODES  16
#define BLOCK  (UINT64_C(64) << 20)

// The fake implementation's answers and what it was asked.
static VkMemoryRequirements s_needs;
static uint32_t s_allocated;
static uint32_t s_live;
// How many allocations it still makes, and what it answers past them.
static uint32_t s_left;
static VkResult s_refusal;
static uint32_t s_bound;
static uint64_t s_nextHandle;

static VKAPI_ATTR void VKAPI_CALL BufferNeeds(VkDevice device,
                                              const VkBufferMemoryRequirementsInfo2* info,
                                              VkMemoryRequirements2* needs)
{
    (void)device;
    (void)info;
    needs->memoryRequirements = s_needs;
}

static VKAPI_ATTR VkResult VKAPI_CALL Allocate(VkDevice device, const VkMemoryAllocateInfo* info,
                                               const VkAllocationCallbacks* callbacks,
                                               VkDeviceMemory* memory)
{
    (void)device;
    (void)info;
    (void)callbacks;
    if (s_left == 0)
    {
        return s_refusal;
    }
    --s_left;
    ++s_allocated;
    ++s_live;
    uint64_t handle = ++s_nextHandle;
    memcpy((void*)memory, &handle, sizeof(handle));
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL Free(VkDevice device, VkDeviceMemory memory,
                                       const VkAllocationCallbacks* callbacks)
{
    (void)device;
    (void)memory;
    (void)callbacks;
    --s_live;
}

static VKAPI_ATTR VkResult VKAPI_CALL Bind(VkDevice device, VkBuffer buffer, VkDeviceMemory memory,
                                           VkDeviceSize offset)
{
    (void)device;
    (void)buffer;
    (void)memory;
    (void)offset;
    ++s_bound;
    return VK_SUCCESS;
}

static mrhiVulkanDevice s_api;
static mrhiVulkanPool s_pools[2 * VK_MAX_MEMORY_TYPES];
static mrhiVulkanBlock s_blocks[BLOCKS];
static mrhiTlsfNode s_nodes[NODES];

// Memory of one device-local type in a heap of 1 GiB, nothing asked of
// the fake yet.
static void Fresh(mrhiVulkanMemory* memory)
{
    s_api = (mrhiVulkanDevice){
        .vkGetBufferMemoryRequirements2 = BufferNeeds,
        .vkAllocateMemory = Allocate,
        .vkFreeMemory = Free,
        .vkBindBufferMemory = Bind,
    };
    const VkPhysicalDeviceMemoryProperties properties = {
        .memoryTypeCount = 1,
        .memoryTypes = {{.propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, .heapIndex = 0}},
        .memoryHeapCount = 1,
        .memoryHeaps = {{.size = UINT64_C(1) << 30, .flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT}},
    };
    mrhiVulkanMemoryInit(memory, &s_api, VK_NULL_HANDLE, &properties, s_pools, s_blocks, BLOCKS,
                         s_nodes, NODES);
    s_allocated = 0;
    s_live = 0;
    s_left = UINT32_MAX;
    s_bound = 0;
}

// What placing a buffer the fake describes so returns, and whether it
// was left untouched: nothing allocated and nothing bound.
static mrhiResult Place(VkDeviceSize size, VkDeviceSize alignment, bool* untouchedOut)
{
    mrhiVulkanMemory memory;
    Fresh(&memory);
    s_needs = (VkMemoryRequirements){.size = size, .alignment = alignment, .memoryTypeBits = 1};
    uint64_t handle = 1;
    VkBuffer buffer = VK_NULL_HANDLE;
    memcpy((void*)&buffer, &handle, sizeof(handle));
    mrhiVulkanAllocation allocation;
    mrhiResult status = mrhiVulkanPlace(&memory, buffer, VK_NULL_HANDLE, &allocation);
    *untouchedOut = s_allocated == 0 && s_bound == 0;
    mrhiVulkanMemoryDestroy(&memory);
    return status;
}

static void TestDescribed(void)
{
    bool untouched = false;
    CHECK(Place(256, 256, &untouched) == mrhi_success && !untouched, "placed and bound");
    CHECK(Place(0, 256, &untouched) == mrhi_errorPlatform && untouched, "no bytes");
    CHECK(Place(256, 0, &untouched) == mrhi_errorPlatform && untouched, "an alignment of zero");
    CHECK(Place(256, 48, &untouched) == mrhi_errorPlatform && untouched,
          "an alignment not a power of two");
}

static mrhiResult PlaceOne(mrhiVulkanMemory* memory, VkDeviceSize size,
                           mrhiVulkanAllocation* allocationOut)
{
    s_needs = (VkMemoryRequirements){.size = size, .alignment = 256, .memoryTypeBits = 1};
    uint64_t handle = 1;
    VkBuffer buffer = VK_NULL_HANDLE;
    memcpy((void*)&buffer, &handle, sizeof(handle));
    return mrhiVulkanPlace(memory, buffer, VK_NULL_HANDLE, allocationOut);
}

// The budget the fake tells: four blocks, of which the live ones are used.
static VKAPI_ATTR void VKAPI_CALL TellBudget(VkPhysicalDevice physical,
                                             VkPhysicalDeviceMemoryProperties2* properties)
{
    (void)physical;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT* budget =
        (VkPhysicalDeviceMemoryBudgetPropertiesEXT*)properties->pNext;
    budget->heapBudget[0] = 4 * BLOCK;
    budget->heapUsage[0] = s_live * BLOCK;
}

static mrhiResult Keep(mrhiVulkanMemory* memory, uint64_t buffers, uint64_t textures)
{
    const uint64_t bytes[2] = {
        [mrhiVulkanBuffers] = buffers,
        [mrhiVulkanTextures] = textures,
    };
    return mrhiVulkanKeepBlocks(memory, bytes);
}

// Blocks a program has kept ahead: made up to the budget, used by what is
// placed, kept when they are empty, and given back when asked for less.
static void TestKept(void)
{
    mrhiVulkanMemory memory;
    Fresh(&memory);
    memory.keptTypes[mrhiVulkanBuffers] = 1;
    memory.keptTypes[mrhiVulkanTextures] = 1;
    memory.readBudget = TellBudget;
    CHECK(Keep(&memory, BLOCK + 1, 0) == mrhi_success && s_live == 2, "whole blocks ahead");
    mrhiVulkanAllocation halves[4];
    for (int i = 0; i < 4; ++i)
    {
        CHECK(PlaceOne(&memory, BLOCK / 2, &halves[i]) == mrhi_success, "placed in them");
    }
    mrhiDeviceMemory report = {0};
    mrhiVulkanReportMemory(&memory, &report);
    CHECK(s_allocated == 2 && report.bufferBlockBytes == 2 * BLOCK &&
              report.bufferUsedBytes == 2 * BLOCK && report.textureBlockBytes == 0 &&
              report.budgetBytes == 4 * BLOCK && report.usedBytes == 2 * BLOCK,
          "told");
    for (int i = 0; i < 4; ++i)
    {
        mrhiVulkanRelease(&memory, &halves[i]);
    }
    CHECK(s_live == 2, "kept when they are empty");
    CHECK(Keep(&memory, 2 * BLOCK, 8 * BLOCK) == mrhi_errorCapacity && s_live == 4,
          "up to the budget, and those stay");
    CHECK(Keep(&memory, 3 * BLOCK, BLOCK) == mrhi_success && s_live == 4, "moved to buffers");
    CHECK(Keep(&memory, BLOCK, 3 * BLOCK) == mrhi_success && s_live == 4, "moved to textures");
    CHECK(Keep(&memory, 2 * BLOCK, 2 * BLOCK) == mrhi_success && s_live == 4, "and shared again");
    for (int i = 0; i < 4; ++i)
    {
        CHECK(PlaceOne(&memory, BLOCK / 2, &halves[i]) == mrhi_success, "placed again");
    }
    mrhiVulkanAllocation small[2];
    CHECK(PlaceOne(&memory, 4096, &small[0]) == mrhi_success &&
              PlaceOne(&memory, 4096, &small[1]) == mrhi_success && small[0].node != 0 &&
              small[0].memory == small[1].memory && s_live == 5,
          "past the budget, small ones still share a block");
    mrhiVulkanRelease(&memory, &small[0]);
    mrhiVulkanRelease(&memory, &small[1]);
    CHECK(Keep(&memory, 2 * BLOCK, 2 * BLOCK) == mrhi_success && s_live == 5,
          "asking again changes nothing, though the budget is passed");
    CHECK(Keep(&memory, 3 * BLOCK, 2 * BLOCK) == mrhi_success && s_live == 5,
          "what is there counts");
    CHECK(Keep(&memory, 0, 0) == mrhi_success && s_live == 2, "those in use stay");
    mrhiVulkanMemoryDestroy(&memory);
    CHECK(s_live == 0, "all freed");
}

// The system refuses a reservation's second block: the first stays and is
// kept, nothing more is asked for, and the same call succeeds later.
static void TestRefusedMidway(VkResult refusal, mrhiResult answer)
{
    mrhiVulkanMemory memory;
    Fresh(&memory);
    memory.keptTypes[mrhiVulkanBuffers] = 1;
    memory.keptTypes[mrhiVulkanTextures] = 1;
    s_refusal = refusal;
    s_left = 1;
    CHECK(Keep(&memory, 3 * BLOCK, BLOCK) == answer && s_live == 1, "one made");
    mrhiDeviceMemory report = {0};
    mrhiVulkanReportMemory(&memory, &report);
    CHECK(report.bufferBlockBytes == BLOCK && report.textureBlockBytes == 0, "for buffers");
    CHECK(memory.pools[mrhiVulkanBuffers].keptBlocks == 1 &&
              memory.pools[mrhiVulkanTextures].keptBlocks == 0,
          "and kept");
    CHECK(Keep(&memory, 3 * BLOCK, BLOCK) == answer && s_live == 1, "refused again");
    s_left = UINT32_MAX;
    CHECK(Keep(&memory, 3 * BLOCK, BLOCK) == mrhi_success && s_live == 4 && s_allocated == 4,
          "the rest once the system gives again");
    mrhiVulkanMemoryDestroy(&memory);
}

// A program that makes and lets go of one buffer past a full block asks
// for a block once, not each time.
static void TestEdge(void)
{
    mrhiVulkanMemory memory;
    Fresh(&memory);
    mrhiVulkanAllocation full[2];
    mrhiVulkanAllocation more;
    CHECK(PlaceOne(&memory, BLOCK / 2, &full[0]) == mrhi_success &&
              PlaceOne(&memory, BLOCK / 2, &full[1]) == mrhi_success && s_allocated == 1,
          "a full block");
    for (int i = 0; i < 4; ++i)
    {
        CHECK(PlaceOne(&memory, BLOCK / 2, &more) == mrhi_success, "one more");
        mrhiVulkanRelease(&memory, &more);
    }
    CHECK(s_allocated == 2 && s_live == 2, "in the same block each time");
    mrhiVulkanRelease(&memory, &full[0]);
    mrhiVulkanRelease(&memory, &full[1]);
    CHECK(s_live == 1, "the second empty one goes");
    mrhiVulkanMemoryDestroy(&memory);
    CHECK(s_live == 0, "all freed");
}

int main(void)
{
    TestDescribed();
    TestKept();
    TestRefusedMidway(VK_ERROR_OUT_OF_DEVICE_MEMORY, mrhi_errorCapacity);
    TestRefusedMidway(VK_ERROR_UNKNOWN, mrhi_errorPlatform);
    TestEdge();
    return s_failures == 0 ? 0 : 1;
}
