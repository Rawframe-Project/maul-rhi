// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Vulkan refusing what a program makes on an open device, for want of
// memory and for another reason (refused_calls.h): the device's functions
// are read through an adopted instance that answers every one that makes an
// object with an error. And Vulkan losing a device, told by each of the calls
// a frame meets, after which the instance opens another on the same adapter.
// Skipped where there is no Vulkan 1.3 adapter, unless MAUL_RHI_REQUIRE_VULKAN
// is set.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "refused_calls.h"
#include "test_harness.h"
#include "vulkan_api.h"

#include "maul-rhi/device.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static mrhiVulkan s_vulkan;
static PFN_vkGetDeviceProcAddr s_getDevice;
// What every wrapped call answers; VK_SUCCESS to have the device answer.
static VkResult s_answer;

static void Refuse(Refusing refusing)
{
    s_answer = refusing == RefusingMemory  ? VK_ERROR_OUT_OF_DEVICE_MEMORY
               : refusing == RefusingOther ? VK_ERROR_UNKNOWN
                                           : VK_SUCCESS;
}

// A wrapper of a call that makes one object through its last argument.
#define WRAPPED(X)                                                                                 \
    X(vkAllocateMemory, VkMemoryAllocateInfo, VkDeviceMemory)                                      \
    X(vkCreateQueryPool, VkQueryPoolCreateInfo, VkQueryPool)                                       \
    X(vkCreateShaderModule, VkShaderModuleCreateInfo, VkShaderModule)

#define WRAPPER(name, Info, Object)                                                                \
    static PFN_##name s_##name;                                                                    \
    static VKAPI_ATTR VkResult VKAPI_CALL Wrapped_##name(                                          \
        VkDevice device, const Info* info, const VkAllocationCallbacks* allocator, Object* out)    \
    {                                                                                              \
        return s_answer != VK_SUCCESS ? s_answer : s_##name(device, info, allocator, out);         \
    }
WRAPPED(WRAPPER)
#undef WRAPPER

// Vulkan sets a pipeline it does not make to VK_NULL_HANDLE.
#define PIPELINES(name, Info)                                                                      \
    static PFN_##name s_##name;                                                                    \
    static VKAPI_ATTR VkResult VKAPI_CALL Wrapped_##name(                                          \
        VkDevice device, VkPipelineCache cache, uint32_t count, const Info* infos,                 \
        const VkAllocationCallbacks* allocator, VkPipeline* out)                                   \
    {                                                                                              \
        if (s_answer != VK_SUCCESS)                                                                \
        {                                                                                          \
            memset(out, 0, count * sizeof(*out));                                                  \
            return s_answer;                                                                       \
        }                                                                                          \
        return s_##name(device, cache, count, infos, allocator, out);                              \
    }
PIPELINES(vkCreateComputePipelines, VkComputePipelineCreateInfo)
PIPELINES(vkCreateGraphicsPipelines, VkGraphicsPipelineCreateInfo)
#undef PIPELINES

// The call that tells that the device is lost.
typedef enum LostAt
{
    LostNowhere,
    LostAtSubmit,
    LostAtPoll,
    LostAtWait,
} LostAt;

static LostAt s_lostAt;

static PFN_vkQueueSubmit2 s_vkQueueSubmit2;
static VKAPI_ATTR VkResult VKAPI_CALL Wrapped_vkQueueSubmit2(VkQueue queue, uint32_t count,
                                                             const VkSubmitInfo2* submits,
                                                             VkFence fence)
{
    return s_lostAt == LostAtSubmit ? VK_ERROR_DEVICE_LOST
                                    : s_vkQueueSubmit2(queue, count, submits, fence);
}

// Where the wait tells of the loss, the value only stands still.
static PFN_vkGetSemaphoreCounterValue s_vkGetSemaphoreCounterValue;
static VKAPI_ATTR VkResult VKAPI_CALL Wrapped_vkGetSemaphoreCounterValue(VkDevice device,
                                                                         VkSemaphore semaphore,
                                                                         uint64_t* value)
{
    VkResult result = s_vkGetSemaphoreCounterValue(device, semaphore, value);
    *value = s_lostAt == LostNowhere ? *value : 0;
    return s_lostAt == LostAtPoll ? VK_ERROR_DEVICE_LOST : result;
}

static PFN_vkWaitSemaphores s_vkWaitSemaphores;
static VKAPI_ATTR VkResult VKAPI_CALL Wrapped_vkWaitSemaphores(VkDevice device,
                                                               const VkSemaphoreWaitInfo* info,
                                                               uint64_t timeout)
{
    return s_lostAt == LostAtWait ? VK_ERROR_DEVICE_LOST
                                  : s_vkWaitSemaphores(device, info, timeout);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDevice(VkDevice device, const char* name)
{
    PFN_vkVoidFunction own = s_getDevice(device, name);
#define WRAP(call, ...)                                                                            \
    if (own != nullptr && strcmp(name, #call) == 0)                                                \
    {                                                                                              \
        s_##call = (PFN_##call)own;                                                                \
        return (PFN_vkVoidFunction)Wrapped_##call;                                                 \
    }
    WRAPPED(WRAP)
    WRAP(vkCreateComputePipelines)
    WRAP(vkCreateGraphicsPipelines)
    WRAP(vkQueueSubmit2)
    WRAP(vkGetSemaphoreCounterValue)
    WRAP(vkWaitSemaphores)
#undef WRAP
    return own;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstance(VkInstance instance, const char* name)
{
    PFN_vkVoidFunction own = s_vulkan.vkGetInstanceProcAddr(instance, name);
    if (own != nullptr && strcmp(name, "vkGetDeviceProcAddr") == 0)
    {
        s_getDevice = (PFN_vkGetDeviceProcAddr)own;
        return (PFN_vkVoidFunction)GetDevice;
    }
    return own;
}

// An instance the test makes, Vulkan 1.3, or VK_NULL_HANDLE.
static VkInstance MakeInstance(void)
{
    uint32_t version = 0;
    if (!mrhiOpenVulkan(&s_vulkan) || s_vulkan.vkEnumerateInstanceVersion(&version) != VK_SUCCESS ||
        version < VK_API_VERSION_1_3)
    {
        return VK_NULL_HANDLE;
    }
    const VkApplicationInfo application = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .apiVersion = VK_API_VERSION_1_3,
    };
    const VkInstanceCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &application,
    };
    VkInstance instance = VK_NULL_HANDLE;
    return s_vulkan.vkCreateInstance(&info, nullptr, &instance) == VK_SUCCESS ? instance
                                                                              : VK_NULL_HANDLE;
}

// A device with a diagnostic queue on the adopted instance's first adapter,
// or NULL.
static mrhiDevice* OpenDevice(mrhiInstance* instance)
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId id;
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    if (mrhiInstance_RequestAdapters(instance, &request, &id) != mrhi_success ||
        mrhiInstance_TakeNotification(instance, &record) != mrhi_success ||
        mrhiInstance_GetAdapters(instance, &adapter, 1, &count) != mrhi_success || count == 0)
    {
        return nullptr;
    }
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.budgets.diagnostics = 8;
    mrhiDevice* device = nullptr;
    mrhiRequestId ready;
    if (mrhiCreateDevice(instance, &def, &device, &ready) != mrhi_success ||
        mrhiInstance_TakeNotification(instance, &record) != mrhi_success ||
        record.outcome != mrhi_success)
    {
        return nullptr;
    }
    return device;
}

static mrhiResult Submit(mrhiDevice* device, mrhiRequestId* tokenOut)
{
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success,
          "a frame");
    return mrhiDevice_SubmitFrame(device, tokenOut);
}

// A device Vulkan loses, as one of a frame's calls tells: a wait for the
// frame ends, the device is lost, and the next device on the adapter draws.
static void CheckLoss(mrhiInstance* instance, LostAt lostAt, const char* where)
{
    mrhiDevice* device = OpenDevice(instance);
    if (device == nullptr)
    {
        CHECK(false, where);
        return;
    }
    mrhiRequestId token = {0};
    mrhiDeviceNotification record = {0};
    // A submission also polls before it: the others are lost after it.
    s_lostAt = lostAt == LostAtSubmit ? lostAt : LostNowhere;
    const mrhiResult submitted = Submit(device, &token);
    CHECK(submitted == (lostAt == LostAtSubmit ? mrhi_errorDeviceLost : mrhi_success), where);
    s_lostAt = lostAt;
    if (lostAt == LostAtWait)
    {
        CHECK(mrhiRequest_WaitFrame(device, token, UINT64_MAX) == mrhi_success,
              "a wait without end ends");
    }
    CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_deviceLostNotice &&
              mrhiDevice_GetState(device) == mrhi_deviceLost,
          where);
    if (lostAt != LostAtSubmit)
    {
        CHECK(mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
                  record.kind == mrhi_deviceFrameDone && record.request.index1 == token.index1 &&
                  record.outcome == mrhi_errorDeviceLost,
              "the frame answered lost");
    }
    s_lostAt = LostNowhere;
    mrhiDestroyDevice(device);
    device = OpenDevice(instance);
    CHECK(device != nullptr && Submit(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_MAX) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_deviceFrameDone && record.outcome == mrhi_success,
          "the next device draws");
    mrhiDestroyDevice(device);
}

int main(void)
{
    VkInstance made = MakeInstance();
    if (made == VK_NULL_HANDLE)
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_VULKAN");
        CHECK(required == nullptr || required[0] == '\0', "Vulkan where required");
        printf("skip: no Vulkan 1.3 adapter on this host\n");
        mrhiCloseVulkan(&s_vulkan);
        return s_failures == 0 ? 0 : 1;
    }
    PFN_vkGetInstanceProcAddr entry = GetInstance;
    mrhiInstanceVulkanAdopt adopt = {
        .chain = {.type = mrhi_structInstanceVulkanAdopt},
        .instance = (void*)made,
        .apiVersion = VK_API_VERSION_1_3,
    };
    static_assert(sizeof(adopt.getInstanceProcAddr) == sizeof(entry), "function pointers");
    memcpy((void*)&adopt.getInstanceProcAddr, (const void*)&entry, sizeof(entry));
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    def.next = &adopt.chain;
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an adopted instance");
    mrhiDevice* device = OpenDevice(instance);
    CHECK(device != nullptr, "a device");
    if (device != nullptr)
    {
        CheckRefusedCalls(device, Refuse);
        mrhiDestroyDevice(device);
        CheckLoss(instance, LostAtSubmit, "lost at a submission");
        CheckLoss(instance, LostAtPoll, "lost at a poll");
        CheckLoss(instance, LostAtWait, "lost at a wait");
    }
    mrhiDestroyInstance(instance);
    PFN_vkDestroyInstance destroy =
        (PFN_vkDestroyInstance)s_vulkan.vkGetInstanceProcAddr(made, "vkDestroyInstance");
    if (destroy != nullptr)
    {
        destroy(made, nullptr);
    }
    mrhiCloseVulkan(&s_vulkan);
    return s_failures == 0 ? 0 : 1;
}
