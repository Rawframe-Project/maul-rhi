// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Vulkan refusing what a program makes on an open device, for want of
// memory and for another reason (refused_calls.h): the device's functions
// are read through an adopted instance that answers every one that makes an
// object with an error. Skipped where there is no Vulkan 1.3 adapter, unless
// MAUL_RHI_REQUIRE_VULKAN is set.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "refused_calls.h"
#include "test_harness.h"
#include "vulkan_api.h"

#include "maul-rhi/device.h"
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
