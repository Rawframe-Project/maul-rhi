// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Vulkan present times against a fake driver whose swapchain offers
// timing in the host's clock and whose queue of reports holds one: a
// timed present asks for its time only while the queue has room, so a
// full queue never fails a present; one that cannot ask is presented
// untimed and answered unknown once its frame has finished; the report
// read frees the room, and answers its present shown at its time. A
// frame whose submission fails, never presented, takes no room.

#include "test_harness.h"
#include "vulkan_adapter.h"
#include "vulkan_swapchain.h"
#include "vulkan_timing.h"

#include <string.h>

// The fake queue's room, the presents it holds unread, and the stage
// each present asked; whether a present found it full; and the reports
// it gives at the next read, of presents 1 to s_released, at
// s_reportTime.
#define QUEUE 1
static uint32_t s_held;
static VkPresentStageFlagsEXT s_asked[8];
static uint32_t s_presents;
static bool s_overflowed;
static uint32_t s_released;
static uint64_t s_reportTime;
static uint64_t s_nextHandle;

static uint64_t NextHandle(void)
{
    return ++s_nextHandle;
}

static VKAPI_ATTR VkResult VKAPI_CALL Caps(VkPhysicalDevice physical, VkSurfaceKHR surface,
                                           VkSurfaceCapabilitiesKHR* caps)
{
    (void)physical;
    (void)surface;
    *caps = (VkSurfaceCapabilitiesKHR){
        .minImageCount = 2,
        .maxImageCount = 8,
        .currentExtent = {UINT32_MAX, UINT32_MAX},
        .minImageExtent = {1, 1},
        .maxImageExtent = {4096, 4096},
        .supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
    };
    return VK_SUCCESS;
}

// The surface offers timing at the first pixel out, with present ids.
static VKAPI_ATTR VkResult VKAPI_CALL Caps2(VkPhysicalDevice physical,
                                            const VkPhysicalDeviceSurfaceInfo2KHR* info,
                                            VkSurfaceCapabilities2KHR* caps)
{
    (void)physical;
    (void)info;
    for (VkBaseOutStructure* node = caps->pNext; node != nullptr; node = node->pNext)
    {
        if (node->sType == VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT)
        {
            VkPresentTimingSurfaceCapabilitiesEXT* timing =
                (VkPresentTimingSurfaceCapabilitiesEXT*)node;
            timing->presentTimingSupported = VK_TRUE;
            timing->presentStageQueries = VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT;
        }
        if (node->sType == VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR)
        {
            ((VkSurfaceCapabilitiesPresentId2KHR*)node)->presentId2Supported = VK_TRUE;
        }
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL Formats(VkPhysicalDevice physical, VkSurfaceKHR surface,
                                              uint32_t* count, VkSurfaceFormatKHR* formats)
{
    (void)physical;
    (void)surface;
    *count = 1;
    formats[0] = (VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchain(VkDevice device,
                                                      const VkSwapchainCreateInfoKHR* info,
                                                      const VkAllocationCallbacks* callbacks,
                                                      VkSwapchainKHR* swapchain)
{
    (void)device;
    (void)callbacks;
    CHECK((info->flags & VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT) != 0 &&
              (info->flags & VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR) != 0,
          "made for timing, with present ids");
    uint64_t handle = NextHandle();
    memcpy((void*)swapchain, &handle, sizeof(handle));
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroySwapchain(VkDevice device, VkSwapchainKHR swapchain,
                                                   const VkAllocationCallbacks* callbacks)
{
    (void)device;
    (void)swapchain;
    (void)callbacks;
}

static VKAPI_ATTR VkResult VKAPI_CALL Images(VkDevice device, VkSwapchainKHR swapchain,
                                             uint32_t* count, VkImage* images)
{
    (void)device;
    (void)swapchain;
    *count = 3;
    for (uint32_t i = 0; i < 3; ++i)
    {
        uint64_t handle = NextHandle();
        memcpy((void*)&images[i], &handle, sizeof(handle));
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateSemaphore(VkDevice device,
                                                      const VkSemaphoreCreateInfo* info,
                                                      const VkAllocationCallbacks* callbacks,
                                                      VkSemaphore* semaphore)
{
    (void)device;
    (void)info;
    (void)callbacks;
    uint64_t handle = NextHandle();
    memcpy((void*)semaphore, &handle, sizeof(handle));
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroySemaphore(VkDevice device, VkSemaphore semaphore,
                                                   const VkAllocationCallbacks* callbacks)
{
    (void)device;
    (void)semaphore;
    (void)callbacks;
}

// Every frame has finished, so every acquire semaphore is free.
static VKAPI_ATTR VkResult VKAPI_CALL Counter(VkDevice device, VkSemaphore semaphore,
                                              uint64_t* value)
{
    (void)device;
    (void)semaphore;
    *value = UINT32_MAX;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL Acquire(VkDevice device, VkSwapchainKHR swapchain,
                                              uint64_t timeout, VkSemaphore semaphore,
                                              VkFence fence, uint32_t* index)
{
    (void)device;
    (void)swapchain;
    (void)timeout;
    (void)semaphore;
    (void)fence;
    *index = 0;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL WaitIdle(VkQueue queue)
{
    (void)queue;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL SetQueueSize(VkDevice device, VkSwapchainKHR swapchain,
                                                   uint32_t size)
{
    (void)device;
    (void)swapchain;
    CHECK(size == QUEUE, "the queue sized as asked");
    return VK_SUCCESS;
}

// One domain, the host's clock.
static VKAPI_ATTR VkResult VKAPI_CALL Domains(VkDevice device, VkSwapchainKHR swapchain,
                                              VkSwapchainTimeDomainPropertiesEXT* properties,
                                              uint64_t* counter)
{
    (void)device;
    (void)swapchain;
    properties->timeDomainCount = 1;
    properties->pTimeDomains[0] = mrhiVulkanHostDomain();
    properties->pTimeDomainIds[0] = 7;
    *counter = 1;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL TimingProperties(VkDevice device, VkSwapchainKHR swapchain,
                                                       VkSwapchainTimingPropertiesEXT* properties,
                                                       uint64_t* counter)
{
    (void)device;
    (void)swapchain;
    properties->refreshDuration = 4166900;
    properties->refreshInterval = 4166900;
    *counter = 1;
    return VK_SUCCESS;
}

// A present that asks for a time takes room in the queue, and fails as
// the API would if there is none.
static VKAPI_ATTR VkResult VKAPI_CALL Present(VkQueue queue, const VkPresentInfoKHR* info)
{
    (void)queue;
    const VkPresentTimingsInfoEXT* timings = nullptr;
    for (const VkBaseInStructure* node = info->pNext; node != nullptr; node = node->pNext)
    {
        timings = node->sType == VK_STRUCTURE_TYPE_PRESENT_TIMINGS_INFO_EXT
                      ? (const VkPresentTimingsInfoEXT*)node
                      : timings;
    }
    VkPresentStageFlagsEXT asked =
        timings != nullptr ? timings->pTimingInfos[0].presentStageQueries : 0;
    s_asked[s_presents++] = asked;
    bool full = asked != 0 && s_held == QUEUE;
    s_overflowed = s_overflowed || full;
    s_held += asked != 0 && !full ? 1 : 0;
    info->pResults[0] = full ? VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT : VK_SUCCESS;
    return info->pResults[0];
}

// The reports of presents 1 to s_released, complete, leaving the queue.
static VKAPI_ATTR VkResult VKAPI_CALL PastTiming(VkDevice device,
                                                 const VkPastPresentationTimingInfoEXT* info,
                                                 VkPastPresentationTimingPropertiesEXT* properties)
{
    (void)device;
    (void)info;
    uint32_t count = 0;
    for (uint64_t id = 1; id <= s_released && count < properties->presentationTimingCount; ++id)
    {
        VkPastPresentationTimingEXT* report = &properties->pPresentationTimings[count++];
        report->presentId = id;
        report->presentStageCount = 1;
        report->pPresentStages[0] = (VkPresentStageTimeEXT){
            .stage = VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT,
            .time = s_reportTime,
        };
        report->timeDomain = mrhiVulkanHostDomain();
        report->timeDomainId = 7;
        report->reportComplete = VK_TRUE;
    }
    s_held -= count;
    properties->presentationTimingCount = count;
    s_released = 0;
    return VK_SUCCESS;
}

static mrhiVulkan s_vulkan;
static mrhiVulkanDevice s_api;
// The views frames took: none.
static mrhiVulkanViews s_views;
static mrhiVulkanSwapchain s_slots[1];
static VkSemaphoreSubmitInfo s_waits[2];
static VkSemaphoreSubmitInfo s_signals[2];
static VkSwapchainKHR s_chains[1];
static uint32_t s_images[1];
static VkSemaphore s_presentWaits[1];
static VkResult s_results[1];
static uint32_t s_presentSlots[1];
static uint64_t s_ids[1];
static VkPresentTimingInfoEXT s_timings[1];
static mrhiVulkanTimed s_timed[8];

// A timed swapchain of the fake driver, with a queue of QUEUE: its handle.
static uint64_t Configured(mrhiVulkanSwapchains* swapchains)
{
    s_vulkan = (mrhiVulkan){
        .vkGetPhysicalDeviceSurfaceCapabilitiesKHR = Caps,
        .vkGetPhysicalDeviceSurfaceCapabilities2KHR = Caps2,
        .vkGetPhysicalDeviceSurfaceFormatsKHR = Formats,
    };
    s_api = (mrhiVulkanDevice){
        .vkCreateSwapchainKHR = CreateSwapchain,
        .vkDestroySwapchainKHR = DestroySwapchain,
        .vkGetSwapchainImagesKHR = Images,
        .vkCreateSemaphore = CreateSemaphore,
        .vkDestroySemaphore = DestroySemaphore,
        .vkQueueWaitIdle = WaitIdle,
        .vkGetSemaphoreCounterValue = Counter,
        .vkAcquireNextImageKHR = Acquire,
        .vkQueuePresentKHR = Present,
        .vkSetSwapchainPresentTimingQueueSizeEXT = SetQueueSize,
        .vkGetSwapchainTimeDomainPropertiesEXT = Domains,
        .vkGetSwapchainTimingPropertiesEXT = TimingProperties,
        .vkGetPastPresentationTimingEXT = PastTiming,
    };
    memset(s_slots, 0, sizeof(s_slots));
    *swapchains = (mrhiVulkanSwapchains){
        .vulkan = &s_vulkan,
        .api = &s_api,
        .views = &s_views,
        .slots = s_slots,
        .capacity = 1,
        .timingQueue = QUEUE,
        .waits = s_waits,
        .signals = s_signals,
        .presentChains = s_chains,
        .presentImages = s_images,
        .presentWaits = s_presentWaits,
        .presentResults = s_results,
        .presentSlots = s_presentSlots,
        .presentIds = s_ids,
        .presentTimings = s_timings,
    };
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    config.color = (mrhiSurfaceColor){.format = mrhi_formatBgra8Unorm};
    config.width = 64;
    config.height = 64;
    uint64_t handle = 0;
    CHECK(mrhiVulkanConfigure(swapchains, VK_NULL_HANDLE, &config, 0, &handle) == mrhi_success &&
              s_slots[0].timed && s_slots[0].domainId == 7,
          "a timed swapchain in the host's clock");
    return handle;
}

// Acquires the swapchain's image, presents it timed as the serial'th
// frame, and keeps its time owed: whether the present went through.
static bool PresentTimed(mrhiVulkanSwapchains* swapchains, mrhiVulkanTiming* timing,
                         uint64_t handle, uint64_t serial)
{
    uint64_t image = 0;
    CHECK(mrhiVulkanAcquire(swapchains, handle, &image) == mrhi_success, "an image");
    const mrhiDriverResource resource = {
        .kind = mrhiDriverSurfaceImage,
        .needed = true,
        .handle = handle,
        .image = image,
        .timed = true,
    };
    const mrhiDriverFrame frame = {.resources = &resource, .resourceCount = 1};
    CHECK(mrhiVulkanPresentSemaphores(swapchains, &frame, serial) == 1, "one image presented");
    bool presented = mrhiVulkanPresent(swapchains);
    mrhiVulkanKeepTimed(timing, &frame, serial * 10, serial);
    return presented && s_results[0] == VK_SUCCESS;
}

static void TestFullQueue(void)
{
    mrhiVulkanSwapchains swapchains;
    uint64_t handle = Configured(&swapchains);
    mrhiVulkanTiming timing;
    mrhiVulkanLayTiming(&timing, s_timed, 8, &swapchains);
    for (uint64_t serial = 1; serial <= 2; ++serial)
    {
        CHECK(PresentTimed(&swapchains, &timing, handle, serial), "presented");
    }
    CHECK(!s_overflowed && s_asked[0] != 0 && s_asked[1] == 0,
          "the second present, the queue full, asks for no time and still presents");
    mrhiDriverPresentTime times[4];
    CHECK(mrhiVulkanAnswerTimed(&timing, 1, times, 4) == 0,
          "nothing before the second frame has finished");
    CHECK(mrhiVulkanAnswerTimed(&timing, 2, times, 4) == 1 && times[0].tag == 20 &&
              times[0].time.outcome == mrhi_presentUnknown,
          "its time unknown once its frame has finished; the first still owed");
    s_released = 1;
    s_reportTime = timing.frequency;
    CHECK(mrhiVulkanAnswerTimed(&timing, 2, times, 4) == 1 && times[0].tag == 10 &&
              times[0].time.outcome == mrhi_presentShown &&
              times[0].time.shownNs == UINT64_C(1000000000) && times[0].time.refreshNs == 4166900,
          "the report read answers its present, a second of the host's clock");
    CHECK(PresentTimed(&swapchains, &timing, handle, 3) && s_asked[2] != 0 && !s_overflowed,
          "the room freed, a present asks again");
    mrhiVulkanSwapchainsDestroy(&swapchains);
}

// Frames whose submission failed: their images were named for presenting
// but never presented, as mrhiVulkanSubmit leaves them; the queue keeps
// its room, and the next present asks for its time.
static void TestFailedSubmissions(void)
{
    mrhiVulkanSwapchains swapchains;
    uint64_t handle = Configured(&swapchains);
    mrhiVulkanTiming timing;
    mrhiVulkanLayTiming(&timing, s_timed, 8, &swapchains);
    s_presents = 0;
    s_held = 0;
    for (uint64_t failedFrame = 0; failedFrame < 3; ++failedFrame)
    {
        uint64_t image = 0;
        CHECK(mrhiVulkanAcquire(&swapchains, handle, &image) == mrhi_success, "an image");
        const mrhiDriverResource resource = {
            .kind = mrhiDriverSurfaceImage,
            .needed = true,
            .handle = handle,
            .image = image,
            .timed = true,
        };
        const mrhiDriverFrame frame = {.resources = &resource, .resourceCount = 1};
        CHECK(mrhiVulkanPresentSemaphores(&swapchains, &frame, failedFrame + 1) == 1,
              "named for presenting");
        // The submission fails: nothing is presented.
        mrhiVulkanGiveBack(&swapchains, handle, image);
    }
    CHECK(s_presents == 0 && s_slots[0].pending == 0, "no room taken");
    CHECK(PresentTimed(&swapchains, &timing, handle, 1) && s_asked[0] != 0 && !s_overflowed,
          "the next present asks for its time");
    mrhiVulkanSwapchainsDestroy(&swapchains);
}

int main(void)
{
    TestFullQueue();
    TestFailedSubmissions();
    return s_failures == 0 ? 0 : 1;
}
