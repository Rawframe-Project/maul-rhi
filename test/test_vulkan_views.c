// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The Vulkan driver's kept image views (src/vulkan_view.h), over a fake
// Vulkan that notes each view made and destroyed. First by hand: a view is
// made once and found again, one unused for long goes, a full table makes
// views that are not kept, and a refused one leaves nothing. Then frames
// chosen at random take views of images that come and go under the same few
// handles, fail, and finish late: each view taken is of the image the
// handle names now and of the shape asked, none is destroyed while a frame
// that took it may run, and every one is destroyed once. Some images are
// lent, whose textures end while a frame that uses them is open.

#include "test_harness.h"
#include "vulkan_view.h"

#include <stdlib.h>
#include <string.h>

#define CAPACITY 12
#define IMAGES   5
#define SHAPES   7
#define MADE     (STEPS * TAKES + 64)
#define FLIGHT   3
#define TAKES    24
#define STEPS    5000

// A view the fake made: the image's life it was made in, its shape, the
// last take's frame and the one before that, and whether it lives.
typedef struct Made
{
    uint32_t image;
    uint32_t life;
    uint32_t shape;
    uint64_t frame;
    uint64_t before;
    bool alive;
} Made;

static Made* s_made;
static uint32_t s_count;
static uint32_t s_alive;
static uint32_t s_wrong;
static bool s_refuse;
// Each image's life, raised as its handle names another; the last frame
// finished, and whether nothing runs.
static uint32_t s_lives[IMAGES];
// The number the views of each handle's image are found by, and one more
// than the last given.
static uint64_t s_numbers[IMAGES] = {1, 2, 3, 4, 5};
static uint64_t s_nextNumber = IMAGES + 1;
// The last frame that may use a lent image whose texture has ended, 0 for
// one that has not: once it has finished, the handle names another.
static uint64_t s_ended[IMAGES];
static uint64_t s_finished;
static bool s_idle;

static VkImage ImageOf(uint32_t image)
{
    return (VkImage)(uintptr_t)(0x1000 + image * 0x40);
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateView(VkDevice device, const VkImageViewCreateInfo* info,
                                                 const VkAllocationCallbacks* callbacks,
                                                 VkImageView* view)
{
    (void)device;
    (void)callbacks;
    if (s_refuse || s_count == MADE)
    {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    uint32_t image = 0;
    while (image < IMAGES && ImageOf(image) != info->image)
    {
        ++image;
    }
    s_wrong += image == IMAGES ? 1 : 0;
    s_made[s_count++] = (Made){
        .image = image,
        .life = s_lives[image % IMAGES],
        .shape = info->subresourceRange.baseMipLevel,
        .alive = true,
    };
    ++s_alive;
    *view = (VkImageView)(uintptr_t)s_count;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyView(VkDevice device, VkImageView view,
                                              const VkAllocationCallbacks* callbacks)
{
    (void)device;
    (void)callbacks;
    if (view == VK_NULL_HANDLE)
    {
        return;
    }
    Made* made = &s_made[(uintptr_t)view - 1];
    s_wrong += !made->alive || (!s_idle && made->frame > s_finished) ? 1 : 0;
    made->alive = false;
    --s_alive;
}

// Lets a handle name another image, with a number of its own.
static void Reborn(uint32_t image)
{
    ++s_lives[image];
    s_numbers[image] = s_nextNumber++;
}

static mrhiVulkanDevice s_api = {
    .vkCreateImageView = CreateView,
    .vkDestroyImageView = DestroyView,
};
static mrhiVulkanView s_entries[CAPACITY];
static uint32_t s_buckets[2 * 16];

// Views over so many buckets; with one, every entry meets every other.
static mrhiVulkanViews Opened(uint32_t buckets)
{
    memset(s_buckets, 0, sizeof(s_buckets));
    s_finished = 0;
    s_idle = false;
    CHECK(mrhiVulkanViewBuckets(CAPACITY) == 16, "a power of two holding the capacity");
    return (mrhiVulkanViews){
        .api = &s_api,
        .entries = s_entries,
        .capacity = CAPACITY,
        .byShape = s_buckets,
        .byImage = s_buckets + buckets,
        .bucketCount = buckets,
    };
}

static void Close(mrhiVulkanViews* views)
{
    s_idle = true;
    mrhiVulkanCloseViews(views);
    s_idle = false;
}

// Takes a view for a frame, and checks it is the one asked for: whether
// it is kept, or -1 when refused.
static int Take(mrhiVulkanViews* views, uint32_t image, uint32_t shape, uint64_t frame,
                VkImageView* viewOut)
{
    const mrhiVulkanViewShape asked = {
        .type = VK_IMAGE_VIEW_TYPE_2D,
        .format = mrhi_formatRgba8Unorm,
        .aspects = VK_IMAGE_ASPECT_COLOR_BIT,
        .mip = shape,
        .mips = 1,
        .layers = 1,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT,
    };
    bool kept = s_ended[image] == 0;
    const mrhiVulkanViewed of = {ImageOf(image), s_numbers[image]};
    if (mrhiVulkanTakeView(views, &of, &asked, frame, viewOut, &kept) != VK_SUCCESS)
    {
        return -1;
    }
    Made* made = &s_made[(uintptr_t)*viewOut - 1];
    s_wrong +=
        !made->alive || made->image != image || made->life != s_lives[image] || made->shape != shape
            ? 1
            : 0;
    made->before = made->frame;
    made->frame = frame;
    return kept ? 1 : 0;
}

static void Finish(mrhiVulkanViews* views, uint64_t frame)
{
    s_finished = frame;
    mrhiVulkanFinishViews(views, frame);
}

static void TestByHand(uint32_t buckets)
{
    mrhiVulkanViews views = Opened(buckets);
    VkImageView first = VK_NULL_HANDLE;
    VkImageView again = VK_NULL_HANDLE;
    uint32_t count = s_count;
    CHECK(Take(&views, 0, 0, 1, &first) == 1 && Take(&views, 0, 0, 2, &again) == 1 &&
              first == again && s_count == count + 1,
          "one view for two frames in flight");
    CHECK(Take(&views, 0, 1, 2, &again) == 1 && again != first, "another shape is another view");
    // The image goes while both frames run, and its handle comes back.
    mrhiVulkanDropViews(&views, s_numbers[0], false);
    Reborn(0);
    CHECK(s_alive == 2 && Take(&views, 0, 0, 3, &again) == 1 && again != first,
          "a handle that came back gets its own view");
    Finish(&views, 1);
    CHECK(s_alive == 3, "views the second frame took outlive the first");
    Finish(&views, 2);
    CHECK(s_alive == 1, "and go as it finishes");
    Finish(&views, 3 + MRHI_VULKAN_IDLE_VIEWS - 1);
    CHECK(s_alive == 1, "one unused for less than the limit stays");
    Finish(&views, 3 + MRHI_VULKAN_IDLE_VIEWS);
    CHECK(s_alive == 0, "one unused for the limit goes");
    // A handle that names another image while the old one's texture still
    // exists, as a program may do with an image it lent.
    uint64_t old = s_numbers[3];
    CHECK(Take(&views, 3, 0, s_finished, &first) == 1, "a view of a lent image");
    Reborn(3);
    CHECK(Take(&views, 3, 0, s_finished, &again) == 1 && again != first,
          "the next image of the handle gets its own view");
    mrhiVulkanDropViews(&views, old, false);
    CHECK(s_alive == 1 && Take(&views, 3, 0, s_finished, &first) == 1 && first == again,
          "and keeps it as the old texture ends");
    mrhiVulkanDropViews(&views, s_numbers[3], false);
    CHECK(Take(&views, 1, 0, s_finished, &first) == 1 &&
              Take(&views, 2, 0, s_finished, &again) == 1,
          "views of two images");
    mrhiVulkanDropViews(&views, s_numbers[1], false);
    Reborn(1);
    CHECK(s_alive == 1, "an image's end takes its own views only");
    mrhiVulkanDropViews(&views, s_numbers[2], false);
    Reborn(2);
    // A frame that takes more than there is room for.
    uint64_t frame = s_finished + 1;
    VkImageView loose = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < CAPACITY; ++i)
    {
        CHECK(Take(&views, i / SHAPES, i % SHAPES, frame, &loose) == 1, "room for a view");
    }
    CHECK(Take(&views, 4, 0, frame, &loose) == 0, "a view past the room is not kept");
    s_idle = true;
    DestroyView(VK_NULL_HANDLE, loose, nullptr);
    s_idle = false;
    Finish(&views, frame);
    CHECK(Take(&views, 4, 0, frame + 1, &loose) == 1 && s_alive == CAPACITY,
          "once the frame finished, the oldest makes room");
    s_refuse = true;
    CHECK(Take(&views, 4, 1, frame + 1, &loose) == -1 && s_alive == CAPACITY,
          "a refused view takes nothing");
    s_refuse = false;
    // A failed frame's views are kept, and may go as nothing runs them.
    mrhiVulkanFailViews(&views, frame + 1);
    s_made[(uintptr_t)loose - 1].frame = frame;
    mrhiVulkanDropViews(&views, s_numbers[4], false);
    CHECK(s_alive == CAPACITY - 1, "a failed frame holds no view");
    Close(&views);
    CHECK(s_alive == 0, "none left");
}

static uint32_t Random(uint32_t below)
{
    static uint32_t state = 0x2545F491u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state % below;
}

// The views of a frame that were not kept.
typedef struct Loose
{
    VkImageView views[TAKES];
    uint32_t count;
} Loose;

static void Release(Loose* loose)
{
    while (loose->count > 0)
    {
        DestroyView(VK_NULL_HANDLE, loose->views[--loose->count], nullptr);
    }
}

// The image itself, or the next one a frame may use: one of them never
// ends at random.
static uint32_t NamedBy(uint32_t image, uint64_t frame)
{
    while (s_ended[image] != 0 && s_ended[image] < frame)
    {
        image = (image + 1) % IMAGES;
    }
    return image;
}

static void TestAtRandom(uint32_t buckets)
{
    mrhiVulkanViews views = Opened(buckets);
    Loose loose[FLIGHT] = {0};
    uint64_t submitted = 0;
    uint32_t keptAgain = 0;
    for (uint32_t step = 0; step < STEPS; ++step)
    {
        while (submitted - s_finished > Random(FLIGHT))
        {
            Finish(&views, s_finished + 1);
            Release(&loose[s_finished % FLIGHT]);
            for (uint32_t i = 0; i < IMAGES; ++i)
            {
                if (s_ended[i] != 0 && s_ended[i] <= s_finished)
                {
                    Reborn(i);
                    s_ended[i] = 0;
                }
            }
        }
        uint64_t frame = submitted + 1;
        // What each view was last taken by, should the frame fail.
        uint32_t taken[TAKES];
        uint64_t before[TAKES];
        uint32_t takes = Random(TAKES + 1);
        for (uint32_t i = 0; i < takes; ++i)
        {
            uint32_t count = s_count;
            uint32_t image = Random(IMAGES);
            uint32_t shape = Random(SHAPES);
            // A lent image's texture may end while the frame is open; the
            // frame may still take views of it, and no later one does.
            if (Random(40) == 0 && image != 0 && s_ended[image] == 0)
            {
                mrhiVulkanDropViews(&views, s_numbers[image], false);
                s_ended[image] = frame;
            }
            image = NamedBy(image, frame);
            VkImageView view = VK_NULL_HANDLE;
            if (Take(&views, image, shape, frame, &view) == 0)
            {
                loose[frame % FLIGHT].views[loose[frame % FLIGHT].count++] = view;
            }
            taken[i] = (uint32_t)(uintptr_t)view - 1;
            before[i] = s_made[taken[i]].before;
            keptAgain += s_count == count ? 1 : 0;
        }
        if (Random(8) == 0)
        {
            while (takes > 0)
            {
                --takes;
                s_made[taken[takes]].frame = before[takes];
            }
            Release(&loose[frame % FLIGHT]);
            mrhiVulkanFailViews(&views, frame);
        }
        else
        {
            submitted = frame;
        }
        // A lent image may be destroyed before its texture, and its handle
        // given again: the old views go later, unused or with the texture.
        uint32_t image = Random(IMAGES);
        if (Random(5) == 0 && s_ended[image] == 0)
        {
            uint64_t old = s_numbers[image];
            Reborn(image);
            if (Random(2) == 0)
            {
                mrhiVulkanDropViews(&views, old, false);
            }
        }
        if (Random(3) == 0 && s_ended[image] == 0)
        {
            s_idle = Random(4) == 0;
            mrhiVulkanDropViews(&views, s_numbers[image], s_idle);
            s_idle = false;
            Reborn(image);
        }
    }
    s_idle = true;
    for (uint32_t f = 0; f < FLIGHT; ++f)
    {
        Release(&loose[f]);
    }
    Close(&views);
    memset(s_ended, 0, sizeof(s_ended));
    CHECK(keptAgain > 1000, "views found again");
    CHECK(s_wrong == 0, "every view the one asked for, and none gone while in use");
    CHECK(s_alive == 0, "every view destroyed");
}

int main(void)
{
    s_made = calloc(MADE, sizeof(Made));
    CHECK(s_made != nullptr, "room for the views made");
    if (s_made == nullptr)
    {
        return 1;
    }
    for (uint32_t buckets = 1; buckets <= 16; buckets *= 16)
    {
        TestByHand(buckets);
        TestAtRandom(buckets);
        s_count = 0;
    }
    free(s_made);
    return s_failures == 0 ? 0 : 1;
}
