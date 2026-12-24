// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The tables a Vulkan frame sets (src/vulkan_pass.c), over a fake Vulkan
// that keeps what each descriptor set was written with. Frames chosen at
// random set tables that are often those before them, whole or but for a few
// bindings, under several pipelines and in passes of which some only read
// their depth target: every set bound holds what its table names, in the
// layout of the texture's format, and none is written once bound. A table
// equal to the last one of its place under the same pipeline takes no new
// set. A heap's entries (src/vulkan_heap.c) name the same layouts.

#include "test_harness.h"
#include "vulkan_heap.h"
#include "vulkan_pass.h"

#include <string.h>

#define FRAMES               300
#define PASSES               6
#define DRAWS                10
#define SLOTS                7
#define BUFFERS              4
#define TEXTURES             4
#define SAMPLERS             3
#define PIPELINES            2
#define SETS                 (PASSES * DRAWS)
#define VIEWS                64
#define NUMBER(id)           ((uint64_t)(uintptr_t)(id))
#define HANDLE(type, number) ((type)(uintptr_t)(number))

// A set of the frame: its layout, whether a table bound it, and what each
// slot was written with.
typedef struct Set
{
    VkDescriptorSetLayout layout;
    bool bound;
    uint32_t written;
    VkDescriptorType types[SLOTS];
    mrhiVulkanInfo infos[SLOTS];
} Set;

static Set s_sets[SETS];
static uint32_t s_setCount;
static uint32_t s_boundSet;
static uint32_t s_wrong;
// What each view made is of: the image, and its first mip.
static struct
{
    VkImage image;
    uint32_t mip;
} s_views[VIEWS];
static uint32_t s_viewCount;

static uint32_t Random(uint32_t below)
{
    static uint32_t state = 0x2545F491u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state % below;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateView(VkDevice device, const VkImageViewCreateInfo* info,
                                                 const VkAllocationCallbacks* callbacks,
                                                 VkImageView* view)
{
    (void)device;
    (void)callbacks;
    if (s_viewCount == VIEWS)
    {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    s_views[s_viewCount].image = info->image;
    s_views[s_viewCount].mip = info->subresourceRange.baseMipLevel;
    *view = HANDLE(VkImageView, ++s_viewCount);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyView(VkDevice device, VkImageView view,
                                              const VkAllocationCallbacks* callbacks)
{
    (void)device;
    (void)view;
    (void)callbacks;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreatePool(VkDevice device,
                                                 const VkDescriptorPoolCreateInfo* info,
                                                 const VkAllocationCallbacks* callbacks,
                                                 VkDescriptorPool* pool)
{
    (void)device;
    (void)info;
    (void)callbacks;
    *pool = HANDLE(VkDescriptorPool, 1);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL AllocateSets(VkDevice device,
                                                   const VkDescriptorSetAllocateInfo* info,
                                                   VkDescriptorSet* sets)
{
    (void)device;
    if (s_setCount == SETS)
    {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    s_sets[s_setCount++] = (Set){.layout = info->pSetLayouts[0]};
    *sets = HANDLE(VkDescriptorSet, s_setCount);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL UpdateSets(VkDevice device, uint32_t count,
                                             const VkWriteDescriptorSet* writes, uint32_t copies,
                                             const VkCopyDescriptorSet* copied)
{
    (void)device;
    (void)copied;
    s_wrong += copies;
    for (uint32_t i = 0; i < count; ++i)
    {
        const VkWriteDescriptorSet* write = &writes[i];
        Set* set = &s_sets[NUMBER(write->dstSet) - 1];
        uint32_t slot = write->dstBinding;
        s_wrong += set->bound || slot >= SLOTS || write->descriptorCount != 1 ? 1 : 0;
        if (slot >= SLOTS)
        {
            continue;
        }
        set->written |= 1u << slot;
        set->types[slot] = write->descriptorType;
        if (write->descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
            write->descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
        {
            set->infos[slot].buffer = *write->pBufferInfo;
        }
        else
        {
            set->infos[slot].image = *write->pImageInfo;
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL BindSets(VkCommandBuffer commands, VkPipelineBindPoint point,
                                           VkPipelineLayout layout, uint32_t first, uint32_t count,
                                           const VkDescriptorSet* sets, uint32_t offsetCount,
                                           const uint32_t* offsets)
{
    (void)commands;
    (void)point;
    (void)layout;
    (void)first;
    (void)offsets;
    s_wrong += count != 1 || offsetCount != 0 ? 1 : 0;
    s_boundSet = (uint32_t)NUMBER(sets[0]);
    s_wrong += s_boundSet == 0 ? 1 : 0;
    if (s_boundSet != 0)
    {
        s_sets[s_boundSet - 1].bound = true;
    }
}

static VKAPI_ATTR void VKAPI_CALL BeginRendering(VkCommandBuffer commands,
                                                 const VkRenderingInfo* info)
{
    (void)commands;
    (void)info;
}

static VKAPI_ATTR void VKAPI_CALL SetViewports(VkCommandBuffer commands, uint32_t first,
                                               uint32_t count, const VkViewport* viewports)
{
    (void)commands;
    (void)first;
    (void)count;
    (void)viewports;
}

static VKAPI_ATTR void VKAPI_CALL SetScissors(VkCommandBuffer commands, uint32_t first,
                                              uint32_t count, const VkRect2D* scissors)
{
    (void)commands;
    (void)first;
    (void)count;
    (void)scissors;
}

static VKAPI_ATTR void VKAPI_CALL SetBlend(VkCommandBuffer commands, const float constants[4])
{
    (void)commands;
    (void)constants;
}

static VKAPI_ATTR void VKAPI_CALL SetStencil(VkCommandBuffer commands, VkStencilFaceFlags faces,
                                             uint32_t reference)
{
    (void)commands;
    (void)faces;
    (void)reference;
}

static const mrhiVulkanDevice s_api = {
    .vkCreateImageView = CreateView,
    .vkDestroyImageView = DestroyView,
    .vkCreateDescriptorPool = CreatePool,
    .vkAllocateDescriptorSets = AllocateSets,
    .vkUpdateDescriptorSets = UpdateSets,
    .vkCmdBindDescriptorSets = BindSets,
    .vkCmdBeginRendering = BeginRendering,
    .vkCmdSetViewport = SetViewports,
    .vkCmdSetScissor = SetScissors,
    .vkCmdSetBlendConstants = SetBlend,
    .vkCmdSetStencilReference = SetStencil,
};

// The format of the texture of a frame's index plus one: every second one a
// depth texture.
static mrhiFormat FormatOf(uint32_t object)
{
    return object % 2 == 0 ? mrhi_formatDepth32Float : mrhi_formatRgba8Unorm;
}

// A binding for a slot: a buffer's range, a sampler, or a mip of a
// texture. A slot's kind never changes, as a layout's does not.
static mrhiCommandBinding BindingOf(uint32_t slot)
{
    mrhiCommandBinding binding;
    memset(&binding, 0, sizeof(binding));
    binding.slot = slot;
    if (slot == 0)
    {
        binding.kind = mrhi_bindingSampler;
        binding.offset = 1 + Random(SAMPLERS);
        return binding;
    }
    if (slot % 2 == 0)
    {
        binding.kind = slot == 2 ? mrhi_bindingUniformBuffer : mrhi_bindingReadOnlyStorageBuffer;
        binding.object = 1 + Random(BUFFERS);
        binding.offset = (uint64_t)256 * Random(3);
        binding.size = 256;
        return binding;
    }
    binding.kind = mrhi_bindingSampledTexture;
    binding.object = 1 + BUFFERS + Random(TEXTURES);
    binding.viewKind = mrhi_texture2d;
    binding.viewFormat = FormatOf(binding.object);
    binding.baseMip = (uint8_t)Random(2);
    binding.mipCount = 1;
    binding.size = 1;
    return binding;
}

// Whether a set holds what a binding names: a depth texture in the layout
// of a read-only target, whatever the pass tests.
static bool Holds(const Set* set, const mrhiCommandBinding* binding)
{
    uint32_t slot = binding->slot;
    const mrhiVulkanInfo* info = &set->infos[slot];
    if ((set->written & (1u << slot)) == 0)
    {
        return false;
    }
    switch (binding->kind)
    {
    case mrhi_bindingSampler:
        return set->types[slot] == VK_DESCRIPTOR_TYPE_SAMPLER &&
               NUMBER(info->image.sampler) == 0x500 + binding->offset;
    case mrhi_bindingUniformBuffer:
    case mrhi_bindingReadOnlyStorageBuffer:
        return set->types[slot] == (binding->kind == mrhi_bindingUniformBuffer
                                        ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                        : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) &&
               NUMBER(info->buffer.buffer) == 0x100 + binding->object &&
               info->buffer.offset == binding->offset && info->buffer.range == binding->size;
    default:
        break;
    }
    uint64_t view = NUMBER(info->image.imageView);
    return set->types[slot] == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && view != 0 &&
           NUMBER(s_views[view - 1].image) == 0x200 + binding->object &&
           s_views[view - 1].mip == binding->baseMip &&
           info->image.imageLayout == (FormatOf(binding->object) == mrhi_formatDepth32Float
                                           ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                           : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// An empty table set, then one the device has no set left for, then the
// empty one again: it asks for a set of its own and fails as that one did,
// and binds nothing.
static void CheckRefused(mrhiVulkanFrames* frames, const mrhiDriverFrame* frame,
                         const mrhiVulkanPipeline* pipeline)
{
    static mrhiVulkanSlot slot;
    const mrhiDriverPass pass = {.width = 4, .height = 4, .viewCount = 1};
    mrhiVulkanRecording recording = {
        .frames = frames, .slot = &slot, .frame = frame, .pass = &pass, .pipeline = pipeline};
    const mrhiCommand empty = {.a = 1};
    mrhiCommand one[2] = {{.a = 1, .b = 1}};
    const mrhiCommandBinding sampler = BindingOf(0);
    memcpy(&one[1], &sampler, sizeof(sampler));
    s_setCount = SETS - 1;
    mrhiVulkanBindTable(&recording, &empty);
    CHECK(recording.status == mrhi_success && s_boundSet == SETS, "an empty table");
    s_boundSet = 0;
    mrhiVulkanBindTable(&recording, one);
    CHECK(recording.status != mrhi_success && s_boundSet == 0, "no set for another");
    recording.status = mrhi_success;
    mrhiVulkanBindTable(&recording, &empty);
    CHECK(recording.status != mrhi_success && s_boundSet == 0, "nor for the empty one again");
}

// A heap's entries are written once for whatever pass reads them: a depth
// texture's in the layout of a read-only target, as a table's.
static void CheckHeapEntries(void)
{
    mrhiVulkanObjectView views[3] = {
        {HANDLE(VkImageView, 0x701), mrhi_formatRgba8Unorm},
        {HANDLE(VkImageView, 0x702), mrhi_formatDepth32Float},
        {HANDLE(VkImageView, 0x703), mrhi_formatDepthStencil},
    };
    mrhiVulkanObjects objects = {.views = views};
    s_setCount = 1;
    s_sets[0].written = 0;
    mrhiVulkanHeap heap = {.set = HANDLE(VkDescriptorSet, 1)};
    const mrhiVulkanHeaps heaps = {
        .api = &s_api, .objects = &objects, .entries = 1, .heaps = &heap};
    for (uint32_t i = 0; i < 3; ++i)
    {
        const mrhiDriverHeapEntry entry = {.kind = mrhi_heapSampledTexture, .handle = i + 1};
        mrhiVulkanWriteHeapEntry(&heaps, 1, 0, &entry);
        const VkDescriptorImageInfo* image = &s_sets[0].infos[0].image;
        CHECK(NUMBER(image->imageView) == 0x701 + i &&
                  image->imageLayout == (i == 0 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                                : VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL),
              "a heap's entry in its format's layout");
    }
}

int main(void)
{
    CheckHeapEntries();
    mrhiVulkanBuffer buffers[BUFFERS] = {0};
    mrhiVulkanTexture textures[TEXTURES] = {0};
    VkSampler samplers[SAMPLERS];
    mrhiDriverResource resources[BUFFERS + TEXTURES] = {0};
    mrhiTextureDef defs[TEXTURES] = {0};
    for (uint32_t i = 0; i < BUFFERS; ++i)
    {
        buffers[i].buffer = HANDLE(VkBuffer, 0x101 + i);
        resources[i] = (mrhiDriverResource){.kind = mrhiDriverDeviceBuffer, .handle = i + 1};
    }
    for (uint32_t i = 0; i < TEXTURES; ++i)
    {
        textures[i].image = HANDLE(VkImage, 0x201 + BUFFERS + i);
        textures[i].number = i + 1;
        resources[BUFFERS + i] = (mrhiDriverResource){
            .kind = mrhiDriverDeviceTexture, .handle = i + 1, .texture = &defs[i]};
        defs[i].format = FormatOf(BUFFERS + i + 1);
    }
    for (uint32_t i = 0; i < SAMPLERS; ++i)
    {
        samplers[i] = HANDLE(VkSampler, 0x501 + i);
    }
    mrhiVulkanPipeline pipelines[PIPELINES] = {0};
    for (uint32_t p = 0; p < PIPELINES; ++p)
    {
        pipelines[p].setCount = MRHI_VULKAN_TABLES;
        for (uint32_t t = 0; t < MRHI_VULKAN_TABLES; ++t)
        {
            pipelines[p].sets[t] =
                HANDLE(VkDescriptorSetLayout, 0x300 + p * MRHI_VULKAN_TABLES + t);
        }
    }
    static mrhiVulkanView entries[VIEWS];
    static uint32_t tables[2 * VIEWS];
    mrhiVulkanViews views = {
        .api = &s_api,
        .entries = entries,
        .capacity = VIEWS,
        .byShape = tables,
        .byImage = tables + VIEWS,
        .bucketCount = VIEWS,
    };
    mrhiVulkanObjects objects = {.buffers = buffers, .textures = textures, .samplers = samplers};
    mrhiVulkanFrames frames = {.api = &s_api, .objects = &objects, .views = &views};
    const mrhiDriverFrame frame = {.resources = resources, .resourceCount = BUFFERS + TEXTURES};
    static mrhiVulkanSlot slot;
    uint32_t again = 0;
    uint32_t partly = 0;
    uint32_t besideDepth = 0;
    for (uint32_t f = 0; f < FRAMES; ++f)
    {
        static mrhiCommand commands[PASSES * DRAWS][1 + SLOTS];
        mrhiVulkanRecording recording = {.frames = &frames, .slot = &slot, .frame = &frame};
        s_setCount = 0;
        mrhiDriverPass pass = {.width = 4, .height = 4, .viewCount = 1};
        for (uint32_t c = 0; c < PASSES * DRAWS; ++c)
        {
            if (c % DRAWS == 0)
            {
                uint32_t target = Random(3);
                pass.depthTarget.resource.index1 = target != 0 ? BUFFERS + target : 0;
                pass.depthTarget.readOnly = target != 0 && Random(3) != 0;
                recording.pass = &pass;
                mrhiVulkanBeginPass(&recording);
            }
            uint32_t table = Random(2);
            const mrhiVulkanPipeline* pipeline = &pipelines[Random(4) == 0 ? 1 : 0];
            recording.pipeline = pipeline;
            // The table before, wherever it was set, or its first bindings,
            // with none to a few of them changed.
            mrhiCommand* command = commands[c];
            uint32_t count = Random(SLOTS + 1);
            uint32_t from = c > 0 ? (uint32_t)commands[c - 1][0].b : 0;
            count = from != 0 && Random(3) != 0 ? from : count;
            command[0] = (mrhiCommand){.a = table, .b = count};
            uint32_t changes = Random(3) == 0 ? 2 : 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                mrhiCommandBinding binding = BindingOf(i);
                bool kept = i < from && (changes == 0 || Random(SLOTS) >= changes);
                memcpy(&command[1 + i], kept ? &commands[c - 1][1 + i] : (const void*)&binding,
                       sizeof(mrhiCommand));
            }
            // What the driver may set again.
            const mrhiVulkanTable* last = &recording.lastTables[table];
            const mrhiCommand* before = last->command;
            bool equal = before != nullptr && before->b == count &&
                         last->layout == pipeline->sets[table] &&
                         memcmp(&before[1], &command[1], count * sizeof(mrhiCommand)) == 0;
            partly += before != nullptr && !equal ? 1 : 0;
            uint32_t taken = s_setCount;
            mrhiVulkanBindTable(&recording, command);
            CHECK(recording.status == mrhi_success, "a table set");
            s_wrong += s_setCount != taken + (equal ? 0 : 1) ? 1 : 0;
            again += equal ? 1 : 0;
            const Set* set = &s_sets[s_boundSet - 1];
            s_wrong += set->layout != pipeline->sets[table] ? 1 : 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                mrhiCommandBinding binding;
                memcpy(&binding, &command[1 + i], sizeof(binding));
                s_wrong += Holds(set, &binding) ? 0 : 1;
                besideDepth += binding.object != 0 && pass.depthTarget.readOnly &&
                                       binding.object == pass.depthTarget.resource.index1
                                   ? 1
                                   : 0;
            }
        }
        ++frames.submitted;
        mrhiVulkanFinishViews(&views, frames.submitted);
    }
    CheckRefused(&frames, &frame, &pipelines[0]);
    CHECK(again > 1000 && partly > 1000 && besideDepth > 1000, "tables of every sort");
    CHECK(s_wrong == 0, "every set as its table says, and none more than needed");
    return s_failures == 0 ? 0 : 1;
}
