// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Vulkan refusing a part of a device as it opens, each part in turn: the
// device's functions are read through an adopted instance that answers one
// of them with an error. The device does not open, and the instance tells
// which part it was and Vulkan's own result, so that a refused program is
// never taken for want of memory; a device opened afterwards tells of
// nothing. Skipped where there is no Vulkan 1.3 adapter, unless
// MAUL_RHI_REQUIRE_VULKAN is set.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "test_harness.h"
#include "vulkan_api.h"

#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A function that is refused, the part it makes, and what Vulkan answers.
typedef struct Refusal
{
    const char* name;
    mrhiRefusedPart part;
    VkResult result;
    bool sized;
} Refusal;

static const Refusal s_refusals[] = {
    {"vkCreateDevice", mrhi_refusedOpen, VK_ERROR_INITIALIZATION_FAILED, false},
    {"vkCreateSemaphore", mrhi_refusedQueue, VK_ERROR_OUT_OF_HOST_MEMORY, false},
    {"vkCreatePipelineCache", mrhi_refusedProgram, VK_ERROR_OUT_OF_HOST_MEMORY, false},
    {"vkCreateShaderModule", mrhi_refusedProgram, VK_ERROR_OUT_OF_DEVICE_MEMORY, false},
    {"vkCreateComputePipelines", mrhi_refusedProgram, VK_ERROR_OUT_OF_DEVICE_MEMORY, false},
    {"vkCreateCommandPool", mrhi_refusedQueue, VK_ERROR_OUT_OF_DEVICE_MEMORY, false},
    {"vkAllocateMemory", mrhi_refusedMemory, VK_ERROR_OUT_OF_DEVICE_MEMORY, true},
    {"vkMapMemory", mrhi_refusedMemory, VK_ERROR_MEMORY_MAP_FAILED, true},
};

// The loader's functions, the instance's way to a device's, and what is
// refused: nullptr for nothing.
static mrhiVulkan s_vulkan;
static PFN_vkGetDeviceProcAddr s_getDevice;
static const Refusal* s_refused;

static VKAPI_ATTR VkResult VKAPI_CALL NoDevice(VkPhysicalDevice physical,
                                               const VkDeviceCreateInfo* info,
                                               const VkAllocationCallbacks* allocator,
                                               VkDevice* deviceOut)
{
    (void)physical;
    (void)info;
    (void)allocator;
    *deviceOut = VK_NULL_HANDLE;
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoSemaphore(VkDevice device,
                                                  const VkSemaphoreCreateInfo* info,
                                                  const VkAllocationCallbacks* allocator,
                                                  VkSemaphore* semaphoreOut)
{
    (void)device;
    (void)info;
    (void)allocator;
    *semaphoreOut = VK_NULL_HANDLE;
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoCache(VkDevice device,
                                              const VkPipelineCacheCreateInfo* info,
                                              const VkAllocationCallbacks* allocator,
                                              VkPipelineCache* cacheOut)
{
    (void)device;
    (void)info;
    (void)allocator;
    *cacheOut = VK_NULL_HANDLE;
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoModule(VkDevice device,
                                               const VkShaderModuleCreateInfo* info,
                                               const VkAllocationCallbacks* allocator,
                                               VkShaderModule* moduleOut)
{
    (void)device;
    (void)info;
    (void)allocator;
    *moduleOut = VK_NULL_HANDLE;
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoPipelines(VkDevice device, VkPipelineCache cache,
                                                  uint32_t count,
                                                  const VkComputePipelineCreateInfo* infos,
                                                  const VkAllocationCallbacks* allocator,
                                                  VkPipeline* pipelinesOut)
{
    (void)device;
    (void)cache;
    (void)infos;
    (void)allocator;
    for (uint32_t i = 0; i < count; ++i)
    {
        pipelinesOut[i] = VK_NULL_HANDLE;
    }
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoPool(VkDevice device, const VkCommandPoolCreateInfo* info,
                                             const VkAllocationCallbacks* allocator,
                                             VkCommandPool* poolOut)
{
    (void)device;
    (void)info;
    (void)allocator;
    *poolOut = VK_NULL_HANDLE;
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoMemory(VkDevice device, const VkMemoryAllocateInfo* info,
                                               const VkAllocationCallbacks* allocator,
                                               VkDeviceMemory* memoryOut)
{
    (void)device;
    (void)info;
    (void)allocator;
    *memoryOut = VK_NULL_HANDLE;
    return s_refused->result;
}

static VKAPI_ATTR VkResult VKAPI_CALL NoMapping(VkDevice device, VkDeviceMemory memory,
                                                VkDeviceSize offset, VkDeviceSize size,
                                                VkMemoryMapFlags flags, void** bytesOut)
{
    (void)device;
    (void)memory;
    (void)offset;
    (void)size;
    (void)flags;
    *bytesOut = nullptr;
    return s_refused->result;
}

// The refusing function in the place of its own, where it is the one refused.
static PFN_vkVoidFunction Wrap(const char* name, PFN_vkVoidFunction own)
{
    // In the order of s_refusals.
    const PFN_vkVoidFunction refusing[] = {
        (PFN_vkVoidFunction)NoDevice, (PFN_vkVoidFunction)NoSemaphore, (PFN_vkVoidFunction)NoCache,
        (PFN_vkVoidFunction)NoModule, (PFN_vkVoidFunction)NoPipelines, (PFN_vkVoidFunction)NoPool,
        (PFN_vkVoidFunction)NoMemory, (PFN_vkVoidFunction)NoMapping,
    };
    static_assert(sizeof(refusing) / sizeof(refusing[0]) ==
                      sizeof(s_refusals) / sizeof(s_refusals[0]),
                  "a function for each");
    if (own == nullptr || s_refused == nullptr || strcmp(name, s_refused->name) != 0)
    {
        return own;
    }
    return refusing[s_refused - s_refusals];
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDevice(VkDevice device, const char* name)
{
    return Wrap(name, s_getDevice(device, name));
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstance(VkInstance instance, const char* name)
{
    PFN_vkVoidFunction own = s_vulkan.vkGetInstanceProcAddr(instance, name);
    if (own != nullptr && strcmp(name, "vkGetDeviceProcAddr") == 0)
    {
        s_getDevice = (PFN_vkGetDeviceProcAddr)own;
        return (PFN_vkVoidFunction)GetDevice;
    }
    return Wrap(name, own);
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

// Opens a device on an instance of its own over the adopted one, which reads
// Vulkan's functions as it is made, with one of them refused or none.
static void CheckOpening(VkInstance made, const Refusal* refused)
{
    s_refused = refused;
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
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId id;
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &request, &id) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success && count > 0,
          "an adapter");
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiResult status = mrhiCreateDevice(instance, &deviceDef, &device, &id);
    mrhiDeviceRefusal told;
    CHECK(mrhiInstance_GetDeviceRefusal(instance, &told) == mrhi_success && told.result == status,
          "how it ended");
    if (refused == nullptr)
    {
        CHECK(status == mrhi_success && told.part == mrhi_refusedNone && told.nativeResult == 0,
              "a device that opens tells of nothing");
    }
    else if (told.part != refused->part || told.nativeResult != (int32_t)refused->result ||
             (told.size > 0) != refused->sized)
    {
        printf("%s: part %d of size %llu, result %d\n", refused->name, (int)told.part,
               (unsigned long long)told.size, (int)told.nativeResult);
        CHECK(false, "the part that was refused, and Vulkan's result");
    }
    CHECK((device != nullptr) == (refused == nullptr), "no device where one was refused");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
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
    for (size_t i = 0; i < sizeof(s_refusals) / sizeof(s_refusals[0]); ++i)
    {
        CheckOpening(made, &s_refusals[i]);
    }
    CheckOpening(made, nullptr);
    PFN_vkDestroyInstance destroy =
        (PFN_vkDestroyInstance)s_vulkan.vkGetInstanceProcAddr(made, "vkDestroyInstance");
    if (destroy != nullptr)
    {
        destroy(made, nullptr);
    }
    mrhiCloseVulkan(&s_vulkan);
    return s_failures == 0 ? 0 : 1;
}
