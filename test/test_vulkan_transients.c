// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The Vulkan driver's transients, seen from Vulkan's side: the device's
// functions are read through an adopted instance whose getters hand the
// library wrappers that count the images made, bound and destroyed and
// the memory allocated and freed. A frame like one before it makes and
// allocates nothing, whether its transients share memory or not, while
// one of another size makes its own; a frame that comes back after a few
// others finds its transients, and one that stayed away too long, by a
// clock the suite stands in for, does not; a frame that grew makes what
// grew alone, in a further block, and one that stays small gives the
// memory back; a frame that needs a block of another memory type makes
// the blocks and its transients anew; and one that fails to bind an
// image is refused, and the next runs. Each frame's contents are read
// back, whatever its memory held before, and at the end nothing is left.
// Validation does not see a missing barrier between two images in the
// same memory, so the suite asks for them: each first use the plan marks
// as aliasing waits for every write, for kept images as for new ones, and
// each frame waits for the one that used its slot before it. An image is
// made for one queue family where the frame's passes use it on one, and
// for all where they use it on two, which an adapter with one family, as
// lavapipe is, has none of.
// The other memory type is added by the test, backed by the adapter's
// own. Skipped where there is no Vulkan 1.3 adapter, unless
// MAUL_RHI_REQUIRE_VULKAN is set.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "host_clock.h"
#include "test_harness.h"
#include "transient_blocks.h"
#include "vulkan_adapter.h"
#include "vulkan_api.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The frames a device runs at once by default, each with transients of
// its own, and more frames than a slot keeps an unused one through.
#define SLOTS 2
#define LONG  20

// The blocks made so far.
#define BLOCKS s_allocated

// The host's clock, which the suite stands in for, so that it can tell a
// driver that a long time went by.
static uint64_t s_nowNs = 1000000000;

uint64_t mrhiHostNs(void)
{
    return s_nowNs;
}

// The loader's functions, and the adapter's and the device's own behind
// the wrappers.
static mrhiVulkan s_vulkan;
static PFN_vkGetDeviceProcAddr s_getDevice;
static PFN_vkGetPhysicalDeviceMemoryProperties s_memoryProperties;
static PFN_vkCreateImage s_createImage;
static PFN_vkCreateBuffer s_createBuffer;
static PFN_vkDestroyImage s_destroyImage;
static PFN_vkCreateImageView s_createView;
static PFN_vkDestroyImageView s_destroyView;
static PFN_vkGetDeviceImageMemoryRequirements s_deviceImageNeeds;
static PFN_vkGetImageMemoryRequirements2 s_imageNeeds;
static PFN_vkAllocateMemory s_allocate;
static PFN_vkFreeMemory s_free;
static PFN_vkBindImageMemory s_bindImage;
static PFN_vkCmdPipelineBarrier2 s_barrier;
static PFN_vkQueueSubmit2 s_submit;

// The added type and the adapter's that backs it, the type of the last
// allocation, and the types no image takes.
static uint32_t s_addedType = UINT32_MAX;
static uint32_t s_backing;
static uint32_t s_lastType;
static uint32_t s_refused;
// The images made and destroyed, the allocations made and freed, and
// whether the next image's binding fails.
static uint32_t s_made;
// Those of them made for several families, and whether the device has
// several, as its first buffers then are.
static uint32_t s_concurrent;
static bool s_families;
static uint32_t s_viewsMade;
static uint32_t s_viewsDestroyed;
// An image, how many views of it were made, and those alive.
static VkImage s_watched;
static VkImageView s_watchedViews[4];
static uint32_t s_watchedMade;
static uint32_t s_destroyed;
static uint32_t s_allocated;
// How many of the next allocations the device has no memory for.
static uint32_t s_refusedBlocks;
static uint32_t s_freed;
static bool s_failBind;
// The aliasing barriers the frame's plan has, and the image barriers from
// the undefined layout that wait for every write.
static uint32_t s_planned;
static uint32_t s_aliased;
// The image barriers that wait at no stage, so not for the frame's wait
// for its slot either.
static uint32_t s_loose;
// The semaphore values the frame waits for at all commands, and whether
// it signalled one of those semaphores SLOTS frames on.
static VkSemaphoreSubmitInfo s_waits[8];
static uint32_t s_waitCount;
static bool s_followed;

static VKAPI_ATTR void VKAPI_CALL MemoryProperties(VkPhysicalDevice physical,
                                                   VkPhysicalDeviceMemoryProperties* properties)
{
    s_memoryProperties(physical, properties);
    uint32_t count = properties->memoryTypeCount;
    for (uint32_t i = 0; i < count && count < VK_MAX_MEMORY_TYPES; ++i)
    {
        if ((properties->memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0)
        {
            s_backing = i;
            s_addedType = count;
            properties->memoryTypes[count] = properties->memoryTypes[i];
            properties->memoryTypeCount = count + 1;
            return;
        }
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateImage(VkDevice device, const VkImageCreateInfo* info,
                                                  const VkAllocationCallbacks* callbacks,
                                                  VkImage* image)
{
    VkResult result = s_createImage(device, info, callbacks, image);
    s_made += result == VK_SUCCESS ? 1 : 0;
    s_concurrent += info->sharingMode == VK_SHARING_MODE_CONCURRENT ? 1 : 0;
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice device, const VkBufferCreateInfo* info,
                                                   const VkAllocationCallbacks* callbacks,
                                                   VkBuffer* buffer)
{
    s_families = s_families || info->sharingMode == VK_SHARING_MODE_CONCURRENT;
    return s_createBuffer(device, info, callbacks, buffer);
}

static VKAPI_ATTR void VKAPI_CALL DestroyImage(VkDevice device, VkImage image,
                                               const VkAllocationCallbacks* callbacks)
{
    s_destroyed += image != VK_NULL_HANDLE ? 1 : 0;
    s_destroyImage(device, image, callbacks);
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateView(VkDevice device, const VkImageViewCreateInfo* info,
                                                 const VkAllocationCallbacks* callbacks,
                                                 VkImageView* view)
{
    VkResult result = s_createView(device, info, callbacks, view);
    s_viewsMade += result == VK_SUCCESS ? 1 : 0;
    if (result == VK_SUCCESS && info->image == s_watched)
    {
        s_watchedViews[s_watchedMade++ % 4] = *view;
    }
    return result;
}

static VKAPI_ATTR void VKAPI_CALL DestroyView(VkDevice device, VkImageView view,
                                              const VkAllocationCallbacks* callbacks)
{
    s_viewsDestroyed += view != VK_NULL_HANDLE ? 1 : 0;
    for (uint32_t i = 0; i < 4; ++i)
    {
        s_watchedViews[i] = s_watchedViews[i] == view ? VK_NULL_HANDLE : s_watchedViews[i];
    }
    s_destroyView(device, view, callbacks);
}

// The types an image takes: the added one beside the adapter's, without
// those refused.
static uint32_t TypesOf(uint32_t types)
{
    uint32_t added = s_addedType != UINT32_MAX ? 1u << s_addedType : 0u;
    return (types | added) & ~s_refused;
}

static VKAPI_ATTR void VKAPI_CALL DeviceImageNeeds(VkDevice device,
                                                   const VkDeviceImageMemoryRequirements* info,
                                                   VkMemoryRequirements2* needs)
{
    s_deviceImageNeeds(device, info, needs);
    needs->memoryRequirements.memoryTypeBits = TypesOf(needs->memoryRequirements.memoryTypeBits);
}

static VKAPI_ATTR void VKAPI_CALL ImageNeeds(VkDevice device,
                                             const VkImageMemoryRequirementsInfo2* info,
                                             VkMemoryRequirements2* needs)
{
    s_imageNeeds(device, info, needs);
    needs->memoryRequirements.memoryTypeBits = TypesOf(needs->memoryRequirements.memoryTypeBits);
}

static VKAPI_ATTR VkResult VKAPI_CALL Allocate(VkDevice device, const VkMemoryAllocateInfo* info,
                                               const VkAllocationCallbacks* callbacks,
                                               VkDeviceMemory* memory)
{
    if (s_refusedBlocks > 0)
    {
        --s_refusedBlocks;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    VkMemoryAllocateInfo backed = *info;
    backed.memoryTypeIndex =
        info->memoryTypeIndex == s_addedType ? s_backing : info->memoryTypeIndex;
    VkResult result = s_allocate(device, &backed, callbacks, memory);
    s_allocated += result == VK_SUCCESS ? 1 : 0;
    s_lastType = info->memoryTypeIndex;
    return result;
}

static VKAPI_ATTR void VKAPI_CALL Free(VkDevice device, VkDeviceMemory memory,
                                       const VkAllocationCallbacks* callbacks)
{
    s_freed += memory != VK_NULL_HANDLE ? 1 : 0;
    s_free(device, memory, callbacks);
}

static VKAPI_ATTR VkResult VKAPI_CALL BindImage(VkDevice device, VkImage image,
                                                VkDeviceMemory memory, VkDeviceSize offset)
{
    if (s_failBind)
    {
        s_failBind = false;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return s_bindImage(device, image, memory, offset);
}

static VKAPI_ATTR void VKAPI_CALL Barrier(VkCommandBuffer commands,
                                          const VkDependencyInfo* dependency)
{
    for (uint32_t i = 0; i < dependency->imageMemoryBarrierCount; ++i)
    {
        const VkImageMemoryBarrier2* barrier = &dependency->pImageMemoryBarriers[i];
        s_aliased += barrier->oldLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
                             barrier->srcStageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT &&
                             (barrier->srcAccessMask & VK_ACCESS_2_MEMORY_WRITE_BIT) != 0
                         ? 1
                         : 0;
    }
    for (uint32_t i = 0; i < dependency->imageMemoryBarrierCount; ++i)
    {
        s_loose += dependency->pImageMemoryBarriers[i].srcStageMask == VK_PIPELINE_STAGE_2_NONE;
    }
    s_barrier(commands, dependency);
}

static VKAPI_ATTR VkResult VKAPI_CALL Submit(VkQueue queue, uint32_t count,
                                             const VkSubmitInfo2* submits, VkFence fence)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        for (uint32_t w = 0; w < submits[i].waitSemaphoreInfoCount && s_waitCount < 8; ++w)
        {
            const VkSemaphoreSubmitInfo* wait = &submits[i].pWaitSemaphoreInfos[w];
            if (wait->stageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)
            {
                s_waits[s_waitCount++] = *wait;
            }
        }
        for (uint32_t g = 0; g < submits[i].signalSemaphoreInfoCount; ++g)
        {
            const VkSemaphoreSubmitInfo* signal = &submits[i].pSignalSemaphoreInfos[g];
            for (uint32_t w = 0; w < s_waitCount; ++w)
            {
                s_followed = s_followed || (s_waits[w].semaphore == signal->semaphore &&
                                            s_waits[w].value + SLOTS == signal->value);
            }
        }
    }
    return s_submit(queue, count, submits, fence);
}

// A function the wrappers replace: its wrapper, keeping the adapter's or
// the device's own.
static PFN_vkVoidFunction Wrap(const char* name, PFN_vkVoidFunction own)
{
    static const struct
    {
        const char* name;
        PFN_vkVoidFunction* own;
        PFN_vkVoidFunction wrapper;
    } wrapped[] = {
        {"vkGetPhysicalDeviceMemoryProperties", (PFN_vkVoidFunction*)&s_memoryProperties,
         (PFN_vkVoidFunction)MemoryProperties},
        {"vkCreateImage", (PFN_vkVoidFunction*)&s_createImage, (PFN_vkVoidFunction)CreateImage},
        {"vkCreateBuffer", (PFN_vkVoidFunction*)&s_createBuffer, (PFN_vkVoidFunction)CreateBuffer},
        {"vkDestroyImage", (PFN_vkVoidFunction*)&s_destroyImage, (PFN_vkVoidFunction)DestroyImage},
        {"vkCreateImageView", (PFN_vkVoidFunction*)&s_createView, (PFN_vkVoidFunction)CreateView},
        {"vkDestroyImageView", (PFN_vkVoidFunction*)&s_destroyView,
         (PFN_vkVoidFunction)DestroyView},
        {"vkGetDeviceImageMemoryRequirements", (PFN_vkVoidFunction*)&s_deviceImageNeeds,
         (PFN_vkVoidFunction)DeviceImageNeeds},
        {"vkGetImageMemoryRequirements2", (PFN_vkVoidFunction*)&s_imageNeeds,
         (PFN_vkVoidFunction)ImageNeeds},
        {"vkAllocateMemory", (PFN_vkVoidFunction*)&s_allocate, (PFN_vkVoidFunction)Allocate},
        {"vkFreeMemory", (PFN_vkVoidFunction*)&s_free, (PFN_vkVoidFunction)Free},
        {"vkBindImageMemory", (PFN_vkVoidFunction*)&s_bindImage, (PFN_vkVoidFunction)BindImage},
        {"vkCmdPipelineBarrier2", (PFN_vkVoidFunction*)&s_barrier, (PFN_vkVoidFunction)Barrier},
        {"vkQueueSubmit2", (PFN_vkVoidFunction*)&s_submit, (PFN_vkVoidFunction)Submit},
    };
    for (size_t i = 0; own != nullptr && i < sizeof(wrapped) / sizeof(wrapped[0]); ++i)
    {
        if (strcmp(name, wrapped[i].name) == 0)
        {
            *wrapped[i].own = own;
            return wrapped[i].wrapper;
        }
    }
    return own;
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

// A device on the adopted instance's first adapter, or NULL.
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

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

// What a frame declares: how many targets of which size, whether the
// first is still read after the others are drawn, so that none may share
// its memory, the mips each has, of which only the first is drawn, and
// the last one's size when it is another.
typedef struct Shape
{
    uint32_t targets;
    uint32_t size;
    bool apart;
    uint32_t mips;
    uint32_t lastSize;
} Shape;

#define TARGETS 3
// The most a frame of a shape has.
#define MOST_TARGETS 6

static mrhiPassId AddedPass(mrhiDevice* device, mrhiPassClass passClass, const mrhiAccess* accesses,
                            uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

static mrhiResourceId DeclaredTarget(mrhiDevice* device, const Shape* shape, uint32_t index)
{
    bool other = shape->lastSize != 0 && index + 1 == shape->targets;
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = other ? shape->lastSize : shape->size;
    def.height = def.width;
    def.mipLevels = shape->mips;
    mrhiResourceId target = {0};
    CHECK(mrhiDeclareTexture(device, &def, &target) == mrhi_success, "a declared target");
    return target;
}

// Waits for a frame and takes its records.
static void Finish(mrhiDevice* device, mrhiRequestId token)
{
    CHECK(mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "the frame finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
}

// The aliasing barriers of the compiled frame's plan.
static uint32_t Planned(mrhiDevice* device)
{
    mrhiBarrier barriers[32];
    size_t count = 0;
    CHECK(mrhiDevice_GetFrameBarriers(device, barriers, 32, &count) == mrhi_success && count <= 32,
          "the plan's barriers");
    uint32_t planned = 0;
    for (size_t i = 0; i < count; ++i)
    {
        planned += barriers[i].aliasing ? 1 : 0;
    }
    return planned;
}

// Runs a frame of a shape: each target cleared to a color of its own and
// this frame's, then read back at once, or, apart, after every clear.
// Checks the colors, and gives the images made for it.
static uint32_t Run(mrhiDevice* device, const Shape* shape)
{
    static uint32_t frames;
    ++frames;
    uint32_t made = s_made;
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    mrhiResourceId targets[MOST_TARGETS] = {{0}};
    mrhiPassId clears[MOST_TARGETS] = {{0}};
    mrhiPassId reads[MOST_TARGETS] = {{0}};
    for (uint32_t i = 0; i < shape->targets; ++i)
    {
        targets[i] = DeclaredTarget(device, shape, i);
    }
    for (uint32_t step = 0; step < 2 * shape->targets; ++step)
    {
        uint32_t i = shape->apart ? step % shape->targets : step / 2;
        if (shape->apart ? step >= shape->targets : step % 2 == 1)
        {
            mrhiAccess read = Whole(targets[i], mrhi_accessCopySource);
            read.range = (mrhiTextureRange){.mipCount = 1, .layerCount = 1};
            reads[i] = AddedPass(device, mrhi_passGraphics, &read, 1);
            continue;
        }
        mrhiPassDef def = mrhiDefaultPassDef();
        def.colorTargets[0] = (mrhiColorTarget){
            .resource = targets[i],
            .load = mrhi_loadClear,
            .clear = {(float)(frames % 256) / 255.0f, (float)(i * 40) / 255.0f, 1.0f, 1.0f},
        };
        def.colorTargetCount = 1;
        CHECK(mrhiAddPass(device, &def, &clears[i]) == mrhi_success, "a clearing pass");
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    s_planned = Planned(device);
    s_aliased = 0;
    s_waitCount = 0;
    s_followed = false;
    mrhiRequestId requests[MOST_TARGETS] = {{0}};
    for (uint32_t i = 0; i < shape->targets; ++i)
    {
        const mrhiTextureCopy source = {.resource = targets[i]};
        const mrhiExtent3d texel = {1, 1, 1};
        CHECK(mrhiPass_Begin(device, clears[i]) == mrhi_success &&
                  mrhiPass_End(device, clears[i]) == mrhi_success &&
                  mrhiPass_Begin(device, reads[i]) == mrhi_success &&
                  mrhiPass_ReadTexture(device, reads[i], &source, &texel, &requests[i]) ==
                      mrhi_success &&
                  mrhiPass_End(device, reads[i]) == mrhi_success,
              "cleared and read");
    }
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
    CHECK(s_aliased == s_planned, "each first use the plan marks waits for every write");
    CHECK(frames <= SLOTS || s_followed, "the frame waits for the one that used its slot before");
    Finish(device, token);
    for (uint32_t i = 0; i < shape->targets; ++i)
    {
        const uint8_t wanted[4] = {(uint8_t)(frames % 256), (uint8_t)(i * 40), 255, 255};
        uint8_t got[4] = {0};
        size_t taken = 0;
        CHECK(mrhiRequest_TakeReadback(device, requests[i], got, sizeof(got), &taken) ==
                      mrhi_success &&
                  taken == sizeof(got) && memcmp(got, wanted, sizeof(got)) == 0,
              "this frame's color");
    }
    return s_made - made;
}

// Runs frames of a shape, and gives the images made for them all.
static uint32_t RunSome(mrhiDevice* device, const Shape* shape, uint32_t frames)
{
    uint32_t made = 0;
    for (uint32_t i = 0; i < frames; ++i)
    {
        made += Run(device, shape);
    }
    return made;
}

// Lets a long time go by and the slots run a frame of their own each, so
// that nothing is kept of what the suite ran before.
static void Forget(mrhiDevice* device)
{
    const Shape other = {.targets = 1, .size = 16, .mips = 1};
    (void)RunSome(device, &other, SLOTS);
    s_nowNs += 2 * MRHI_REST_NS;
    (void)RunSome(device, &other, SLOTS);
}

// The least that each slot holds for the wide view.
#define WIDE_BYTES ((uint64_t)3 << 20)

// A view that grows by small steps, two targets as they were and a third
// that is larger in each: nothing is made but the third, whatever block it
// lies in, and the slot takes a further block now and then. Then between
// the wide view and a narrow one, nothing is made. At last the narrow one
// alone for long: its slots give the memory of the wide one back.
static void CheckGrowth(mrhiDevice* device)
{
    Forget(device);
    const Shape narrow = {.targets = 6, .size = 128, .apart = true, .mips = 1};
    Shape wide = {.targets = 3, .size = 512, .apart = true, .mips = 1, .lastSize = 512};
    CHECK(RunSome(device, &wide, SLOTS) == 3 * SLOTS, "the first frames make all");
    uint32_t blocks = BLOCKS;
    for (wide.lastSize = 528; wide.lastSize <= 704; wide.lastSize += 16)
    {
        CHECK(RunSome(device, &wide, SLOTS) == SLOTS, "each step makes what grew alone");
    }
    wide.lastSize = 704;
    blocks = BLOCKS - blocks;
    CHECK(blocks >= SLOTS && blocks <= 3 * SLOTS, "in a few further blocks");
    CHECK(RunSome(device, &narrow, SLOTS) == 6 * SLOTS, "a narrow view's own");
    CHECK(RunSome(device, &wide, SLOTS) == 0 && RunSome(device, &narrow, LONG) == 0 &&
              RunSome(device, &wide, SLOTS) == 0,
          "wide, narrow and wide again, with nothing made");
    mrhiDeviceMemory before = {0};
    mrhiDeviceMemory after = {0};
    (void)RunSome(device, &narrow, SLOTS);
    CHECK(mrhiDevice_GetMemory(device, &before) == mrhi_success, "the memory told");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, &narrow, SLOTS) == MRHI_MOVED_A_FRAME &&
              RunSome(device, &narrow, SLOTS) == 6 - MRHI_MOVED_A_FRAME,
          "after long, one slot alone moves into a block of its size, a few a frame");
    CHECK(RunSome(device, &narrow, 6 * SLOTS) == 6 * (SLOTS - 1) &&
              RunSome(device, &narrow, SLOTS) == 0,
          "then the others, one after another");
    CHECK(mrhiDevice_GetMemory(device, &after) == mrhi_success &&
              after.frameBlockBytes + SLOTS * WIDE_BYTES < before.frameBlockBytes &&
              after.frameUsedBytes <= after.frameBlockBytes && after.frameUsedBytes > 0 &&
              after.textureBlockBytes == before.textureBlockBytes,
          "the wide view's memory given back");
}

// No memory for a further block, nor for the least of it: the frame's
// transients all go into one, and the frame runs.
static void CheckNoFurther(mrhiDevice* device)
{
    Forget(device);
    Shape shape = {.targets = 3, .size = 512, .apart = true, .mips = 1};
    CHECK(RunSome(device, &shape, SLOTS) == 3 * SLOTS, "a block for each slot");
    shape.lastSize = 768;
    s_refusedBlocks = 2;
    CHECK(Run(device, &shape) >= 3 && s_refusedBlocks == 0, "all made again in one block");
    CHECK(RunSome(device, &shape, SLOTS - 1) == SLOTS - 1, "the other slots take a further one");
    CHECK(RunSome(device, &shape, SLOTS) == 0, "and all are kept");
}

static void CheckKept(mrhiDevice* device)
{
    const Shape large = {.targets = 3, .size = 256, .apart = true, .mips = 1};
    const Shape shared = {.targets = 3, .size = 64, .mips = 1};
    const Shape apart = {.targets = 3, .size = 64, .apart = true, .mips = 1};
    const Shape scaled = {.targets = 3, .size = 96, .mips = 1};
    CHECK(RunSome(device, &shared, SLOTS) == 3 * SLOTS, "each slot's first frame makes its own");
    uint32_t allocated = s_allocated;
    uint32_t views = s_viewsMade;
    CHECK(RunSome(device, &shared, 3 * SLOTS) == 0 && s_allocated == allocated &&
              s_viewsMade == views && s_viewsDestroyed == 0,
          "a frame like the last makes no image and no view, and allocates nothing");
    uint32_t destroyed = s_destroyed;
    CHECK(RunSome(device, &large, SLOTS) == 3 * SLOTS && s_destroyed == destroyed &&
              s_allocated == allocated + SLOTS,
          "a larger frame makes its own in a further block, and the smaller one's stay");
    CHECK(RunSome(device, &large, 2 * SLOTS) == 0, "targets apart in memory kept as well");
    CHECK(RunSome(device, &shared, SLOTS) == 0 && RunSome(device, &scaled, SLOTS) == 3 * SLOTS,
          "the smaller one's found, another size made");
    CHECK(RunSome(device, &shared, SLOTS) == 0 && RunSome(device, &scaled, SLOTS) == 0,
          "in turns, both kept");
    CHECK(RunSome(device, &apart, SLOTS) > 0 && RunSome(device, &apart, SLOTS) == 0,
          "the same targets elsewhere made once");
    CHECK(RunSome(device, &scaled, LONG) == 0 && RunSome(device, &large, SLOTS) == 0,
          "one unused for many frames too");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, &large, SLOTS) == 0 && RunSome(device, &shared, SLOTS) == 3 * SLOTS,
          "one unused for long is gone");
}

// Two targets kept in the same memory, each from a frame of its own: a
// frame of both takes them, and the plan has the second's barrier.
static void CheckPlanned(mrhiDevice* device)
{
    const Shape one = {.targets = 1, .size = 64, .mips = 1};
    const Shape other = {.targets = 1, .size = 96, .mips = 1};
    const Shape both = {.targets = 2, .size = 64, .mips = 1, .lastSize = 96};
    (void)RunSome(device, &one, SLOTS);
    CHECK(s_planned == 0, "one alone needs none");
    (void)RunSome(device, &other, SLOTS);
    CHECK(RunSome(device, &both, SLOTS) == 0 && s_planned == 1 && s_aliased == 1,
          "both kept, the second after an aliasing barrier");
    CHECK(RunSome(device, &one, SLOTS) == 0 && s_planned == 0,
          "the first alone, whose memory the second had, after its slot's last frame");
}

// A clearing pass on a mip of a target.
static mrhiPassId ClearedMip(mrhiDevice* device, mrhiResourceId target, uint32_t mip)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){.resource = target, .mip = mip, .load = mrhi_loadClear};
    def.colorTargetCount = 1;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass on a mip");
    return pass;
}

// A target whose mips are first used in a pass each, as a bloom chain's,
// in memory that another had before: the plan marks its first pass only,
// and a Vulkan image barrier covers the mips it names, so each mip's
// waits for every write.
static void CheckMips(mrhiDevice* device)
{
    const Shape before = {.targets = 1, .size = 128, .mips = 1};
    const Shape chain = {.targets = 1, .size = 64, .mips = 3};
    for (uint32_t frame = 0; frame < 2 * SLOTS; ++frame)
    {
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
        mrhiPassId passes[4];
        passes[0] = ClearedMip(device, DeclaredTarget(device, &before, 0), 0);
        mrhiResourceId target = DeclaredTarget(device, &chain, 0);
        for (uint32_t mip = 0; mip < 3; ++mip)
        {
            passes[mip + 1] = ClearedMip(device, target, mip);
        }
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success && Planned(device) == 1,
              "the chain's first pass marked");
        s_aliased = 0;
        for (uint32_t i = 0; i < 4; ++i)
        {
            CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                      mrhiPass_End(device, passes[i]) == mrhi_success,
                  "cleared");
        }
        mrhiRequestId token = {0};
        CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success, "submitted");
        CHECK(s_aliased == 3, "each mip's first use waits for what had the memory");
        Finish(device, token);
    }
}

// Clears a texture in a frame of its own; with ending, the texture is
// destroyed while that frame is open.
static void ClearTexture(mrhiDevice* device, mrhiTextureId texture, bool ending)
{
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    mrhiResourceId resource = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
              mrhiImportTexture(device, texture, &resource) == mrhi_success,
          "a frame of a texture");
    mrhiPassId pass = ClearedMip(device, resource, 0);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    CHECK(!ending || mrhiDestroyTexture(device, texture) == mrhi_success, "ended in the frame");
    mrhiRequestId token = {0};
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "cleared");
    Finish(device, token);
}

// An image the program lent twice. A view is found by its texture, never
// by the image's handle: the program may destroy an image before the
// texture, and the handle may come back for another image, whose texture
// must meet no view of the first. And a texture destroyed while the frame
// that uses it is open leaves no view when that frame has finished, as the
// image may then go.
static void CheckLent(mrhiDevice* device)
{
    mrhiTextureDef def = mrhiDefaultTextureDef();
    def.format = mrhi_formatRgba8Unorm;
    def.width = 16;
    def.height = 16;
    def.usage = mrhi_textureRenderTarget;
    mrhiTextureId owner = {0};
    CHECK(mrhiCreateTexture(device, &def, &owner) == mrhi_success, "a texture to lend from");
    mrhiVulkanTextureInfo native;
    CHECK(mrhiTexture_GetVulkanTexture(device, owner, &native) == mrhi_success, "its image");
    s_watched = (VkImage)native.image;
    // The frame leaves it a color target, as a lent image rests.
    ClearTexture(device, owner, false);
    mrhiTextureVulkanAdopt adopt = {
        .chain = {.type = mrhi_structTextureVulkanAdopt},
        .image = native.image,
    };
    def.next = &adopt.chain;
    mrhiTextureId lent = {0};
    CHECK(mrhiCreateTexture(device, &def, &lent) == mrhi_success, "its image lent");
    mrhiTextureId again = {0};
    CHECK(mrhiCreateTexture(device, &def, &again) == mrhi_success, "and lent again");
    ClearTexture(device, lent, false);
    CHECK(s_watchedMade == 2, "a texture of the same handle has a view of its own");
    ClearTexture(device, again, false);
    CHECK(s_watchedMade == 3, "and so has the next");
    ClearTexture(device, lent, false);
    CHECK(s_watchedMade == 3, "each kept");
    ClearTexture(device, lent, true);
    CHECK(s_watchedMade == 4 && s_watchedViews[1] == VK_NULL_HANDLE &&
              s_watchedViews[3] == VK_NULL_HANDLE && s_watchedViews[2] != VK_NULL_HANDLE,
          "none of an ended texture's left after its last frame, and the other's kept");
    CHECK(mrhiDestroyTexture(device, again) == mrhi_success, "the second ended");
    s_watched = VK_NULL_HANDLE;
    CHECK(mrhiDestroyTexture(device, owner) == mrhi_success, "the owner ended");
}

// A frame with one kept target and one that does not take the memory type
// of the block, whichever the adapter's images led to; and then in turns
// with one that takes both types.
static void CheckOtherType(mrhiDevice* device)
{
    const Shape one = {.targets = 1, .size = 64, .mips = 1};
    const Shape both = {.targets = 2, .size = 64, .mips = 1, .lastSize = 96};
    // Larger than any before, so the block is the last allocation.
    const Shape large = {.targets = 2, .size = 512, .mips = 1};
    uint32_t allocated = s_allocated;
    CHECK(RunSome(device, &large, SLOTS) > 0 && s_allocated == allocated + SLOTS, "a larger block");
    const uint32_t type = s_lastType;
    (void)RunSome(device, &both, SLOTS);
    s_nowNs += 2 * MRHI_REST_NS;
    (void)RunSome(device, &one, LONG);
    CHECK(RunSome(device, &one, SLOTS) == 0, "one target kept");
    allocated = s_allocated;
    s_refused = 1u << type;
    // The second is made, refuses the block, and both are made for the new.
    CHECK(RunSome(device, &both, SLOTS) == 3 * SLOTS && s_allocated == allocated + SLOTS &&
              s_lastType != type,
          "a block of the other type, with both made for it");
    CHECK(RunSome(device, &both, SLOTS) == 0, "both kept in it");
    // In turns with a frame whose images take either type, and which alone
    // would have the first: the blocks stay as they are.
    const Shape either = {.targets = 2, .size = 80, .mips = 1, .lastSize = 112};
    s_refused = 0;
    CHECK(RunSome(device, &either, SLOTS) == 2 * SLOTS, "a frame of either type makes its own");
    s_refused = 1u << type;
    CHECK(RunSome(device, &both, SLOTS) == 0, "one of the other type finds its own");
    s_refused = 0;
    CHECK(RunSome(device, &either, SLOTS) == 0 && s_allocated == allocated + SLOTS,
          "in turns, with no block made");
}

// A frame whose second image fails to bind, with the first one kept.
static void CheckFailed(mrhiDevice* device)
{
    const Shape one = {.targets = 1, .size = 64, .mips = 1};
    (void)RunSome(device, &one, LONG);
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    const Shape other = {.targets = 1, .size = 32, .mips = 1};
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] =
        (mrhiColorTarget){.resource = DeclaredTarget(device, &one, 0), .load = mrhi_loadClear};
    def.colorTargetCount = 1;
    def.neverCull = true;
    mrhiPassId passes[2] = {{0}};
    CHECK(mrhiAddPass(device, &def, &passes[0]) == mrhi_success, "a pass on the kept target");
    def.colorTargets[0].resource = DeclaredTarget(device, &other, 0);
    CHECK(mrhiAddPass(device, &def, &passes[1]) == mrhi_success, "a pass on a new one");
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < 2; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                  mrhiPass_End(device, passes[i]) == mrhi_success,
              "cleared");
    }
    s_failBind = true;
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_errorMemory && !s_failBind,
          "a frame whose image has no memory refused");
    (void)RunSome(device, &one, SLOTS);
    CHECK(RunSome(device, &one, SLOTS) == 0, "the next frames run, and keep theirs");
}

// Runs as many frames as there are slots, each with a texture of a size
// that a pass of a class writes and one of another class reads: checks the
// texels, and gives the images made, those for several families apart.
static uint32_t RunAcross(mrhiDevice* device, uint32_t size, mrhiPassClass writes,
                          mrhiPassClass reads, uint32_t* concurrentOut)
{
    uint32_t made = s_made;
    uint32_t concurrent = s_concurrent;
    for (uint32_t frame = 0; frame < SLOTS; ++frame)
    {
        mrhiFrameDef frameDef = mrhiDefaultFrameDef();
        mrhiTextureDef def = mrhiDefaultTextureDef();
        def.format = mrhi_formatRgba8Unorm;
        def.width = size;
        def.height = size;
        mrhiResourceId texture = {0};
        CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success &&
                  mrhiDeclareTexture(device, &def, &texture) == mrhi_success,
              "a frame of a texture");
        const mrhiAccess written = Whole(texture, mrhi_accessCopyDestination);
        const mrhiAccess read = Whole(texture, mrhi_accessCopySource);
        mrhiPassId writing = AddedPass(device, writes, &written, 1);
        mrhiPassId reading = AddedPass(device, reads, &read, 1);
        const uint8_t texels[4] = {(uint8_t)size, (uint8_t)frame, 3, 4};
        const mrhiTextureCopy top = {.resource = texture};
        const mrhiTexelLayout layout = {.bytesPerRow = 4, .rowsPerImage = 1};
        const mrhiExtent3d texel = {1, 1, 1};
        mrhiRequestId pixel = {0};
        mrhiRequestId token = {0};
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
                  mrhiPass_Begin(device, writing) == mrhi_success &&
                  mrhiPass_WriteTexture(device, writing, &top, texels, sizeof(texels), &layout,
                                        &texel) == mrhi_success &&
                  mrhiPass_End(device, writing) == mrhi_success &&
                  mrhiPass_Begin(device, reading) == mrhi_success &&
                  mrhiPass_ReadTexture(device, reading, &top, &texel, &pixel) == mrhi_success &&
                  mrhiPass_End(device, reading) == mrhi_success &&
                  mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
              "written and read");
        Finish(device, token);
        uint8_t got[4] = {0};
        size_t taken = 0;
        CHECK(mrhiRequest_TakeReadback(device, pixel, got, sizeof(got), &taken) == mrhi_success &&
                  taken == sizeof(got) && memcmp(got, texels, sizeof(got)) == 0,
              "the written texel");
    }
    *concurrentOut = s_concurrent - concurrent;
    return s_made - made;
}

// A texture is made for the families that the frame uses it on: one, be it
// the graphics or the compute family, or both. Frames that use it otherwise
// than those before make their own, and each way back finds its own again.
static void CheckFamilies(mrhiDevice* device)
{
    const uint32_t both = s_families ? SLOTS : 0;
    uint32_t concurrent = 0;
    Forget(device);
    CHECK(RunAcross(device, 32, mrhi_passGraphics, mrhi_passGraphics, &concurrent) == SLOTS &&
              concurrent == 0,
          "on the graphics queue alone");
    CHECK(RunAcross(device, 32, mrhi_passAsyncCompute, mrhi_passGraphics, &concurrent) == both &&
              concurrent == both,
          "written on the compute queue and read on the graphics queue");
    CHECK(RunAcross(device, 32, mrhi_passAsyncCompute, mrhi_passAsyncCompute, &concurrent) == 0 &&
              concurrent == 0,
          "on the compute queue alone, the graphics queue's own");
    CHECK(RunAcross(device, 32, mrhi_passAsyncCompute, mrhi_passGraphics, &concurrent) == 0,
          "on both again, as before");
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
    CHECK(device != nullptr && s_addedType != UINT32_MAX, "a device, with the type added");
    if (device != nullptr)
    {
        CheckKept(device);
        CheckPlanned(device);
        CheckMips(device);
        CheckLent(device);
        CheckOtherType(device);
        CheckFailed(device);
        CheckGrowth(device);
        CheckNoFurther(device);
        CheckFamilies(device);
        mrhiDestroyDevice(device);
    }
    CHECK(s_loose == 0, "every transition after the frame's wait for its slot");
    CHECK(s_made > 0 && s_destroyed == s_made, "every image destroyed");
    CHECK(s_viewsMade > 0 && s_viewsDestroyed == s_viewsMade, "every view destroyed");
    CHECK(s_allocated > 0 && s_freed == s_allocated, "every allocation freed");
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
