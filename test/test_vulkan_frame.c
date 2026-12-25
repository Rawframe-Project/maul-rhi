// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A Vulkan frame whose command buffer fails to begin: the device's
// functions are read through an adopted instance whose
// vkGetDeviceProcAddr hands the library a vkBeginCommandBuffer that
// fails on the begin chosen. The frame then records nothing more into
// that buffer, ends nothing it holds, submits nothing, reports the
// failure under the command lists budget, and the device runs its next
// frame. A command pool that fails to reset is refused the same way. Each begin a frame makes
// fails in turn: the frame's first, the one after its native pass, and
// with a lane per class each lane's batches'. Each pass class's batches
// go to the queue of its family where the adapter has one
// (mrhiVulkanQueueFamilies), the frame's first and last to the graphics
// queue; passes that follow what their queue has waited for already share
// its batch; and a submission refused after others were taken refuses the
// frame, and the next one runs. Between two indirect dispatches of a pass
// that share nothing written lies nothing, and between two that do one
// barrier. Skipped where there is no Vulkan 1.3 adapter, unless MAUL_RHI_REQUIRE_VULKAN is set.

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "crossed_frame.h"
#include "guarded_run.h"
#include "test_harness.h"
#include "vulkan_adapter.h"
#include "vulkan_api.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The loader's functions.
static mrhiVulkan s_vulkan;
// The device's own functions behind the wrappers.
static PFN_vkGetDeviceProcAddr s_getDevice;
static PFN_vkBeginCommandBuffer s_begin;
static PFN_vkEndCommandBuffer s_end;
static PFN_vkCmdPipelineBarrier2 s_barrier;
static PFN_vkCmdResetQueryPool s_resetQueries;
static PFN_vkCmdWriteTimestamp2 s_timestamp;
static PFN_vkQueueSubmit2 s_submit;
static PFN_vkResetCommandPool s_reset;
static PFN_vkCmdCopyBuffer s_copy;
static PFN_vkCmdDispatch s_dispatch;
static PFN_vkCmdDispatchIndirect s_indirect;
static PFN_vkGetDeviceQueue s_getQueue;

// The begins of the frame so far, the one that fails (0 for none), and
// the command buffer it failed.
static uint32_t s_begins;
static uint32_t s_failAt;
static VkCommandBuffer s_failed;
// The calls made on the failed buffer, and the submissions after it.
static uint32_t s_misuses;
// Whether the next reset of a command pool fails.
static bool s_failReset;
// The queue handles the device took and their families. A driver may
// hand out another handle for the same queue on each call: in the
// Android emulator no submission went to a handle the test fetched
// itself. So a submission's queue is known by a handle the device took,
// not by one the test asks for.
static VkQueue s_taken[8];
static uint32_t s_takenFamilies[8];
static uint32_t s_takenCount;
// The submissions of the frame so far, the one that fails (0 for none),
// and the family of the queue each went to (UINT32_MAX for a queue the
// device did not take).
static uint32_t s_submits;
static uint32_t s_failSubmitAt;
// The batches the submissions held since the count was cleared.
static uint32_t s_batches;
static uint32_t s_queueFamilies[16];
// The indirect dispatches a frame recorded, the barriers, copies and other
// dispatches since the last of them, and those before each of the first
// ones.
static uint32_t s_dispatches;
static uint32_t s_since;
static uint32_t s_before[RUN_ALL];

static VKAPI_ATTR VkResult VKAPI_CALL Begin(VkCommandBuffer commands,
                                            const VkCommandBufferBeginInfo* info)
{
    if (++s_begins == s_failAt)
    {
        s_failed = commands;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return s_begin(commands, info);
}

static VKAPI_ATTR VkResult VKAPI_CALL End(VkCommandBuffer commands)
{
    if (commands == s_failed)
    {
        ++s_misuses;
        return VK_SUCCESS;
    }
    return s_end(commands);
}

static VKAPI_ATTR void VKAPI_CALL Barrier(VkCommandBuffer commands,
                                          const VkDependencyInfo* dependency)
{
    ++s_since;
    s_misuses += commands == s_failed ? 1 : 0;
    if (commands != s_failed)
    {
        s_barrier(commands, dependency);
    }
}

static VKAPI_ATTR void VKAPI_CALL Copy(VkCommandBuffer commands, VkBuffer from, VkBuffer to,
                                       uint32_t count, const VkBufferCopy* regions)
{
    ++s_since;
    s_copy(commands, from, to, count, regions);
}

static VKAPI_ATTR void VKAPI_CALL Dispatch(VkCommandBuffer commands, uint32_t x, uint32_t y,
                                           uint32_t z)
{
    ++s_since;
    s_dispatch(commands, x, y, z);
}

static VKAPI_ATTR void VKAPI_CALL Indirect(VkCommandBuffer commands, VkBuffer counts,
                                           VkDeviceSize at)
{
    if (s_dispatches < RUN_ALL)
    {
        s_before[s_dispatches] = s_since;
    }
    s_since = 0;
    ++s_dispatches;
    s_indirect(commands, counts, at);
}

static VKAPI_ATTR void VKAPI_CALL ResetQueries(VkCommandBuffer commands, VkQueryPool pool,
                                               uint32_t first, uint32_t count)
{
    s_misuses += commands == s_failed ? 1 : 0;
    if (commands != s_failed)
    {
        s_resetQueries(commands, pool, first, count);
    }
}

static VKAPI_ATTR void VKAPI_CALL Timestamp(VkCommandBuffer commands, VkPipelineStageFlags2 stage,
                                            VkQueryPool pool, uint32_t query)
{
    s_misuses += commands == s_failed ? 1 : 0;
    if (commands != s_failed)
    {
        s_timestamp(commands, stage, pool, query);
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL Submit(VkQueue queue, uint32_t count,
                                             const VkSubmitInfo2* submits, VkFence fence)
{
    s_misuses += s_failed != VK_NULL_HANDLE ? 1 : 0;
    if (s_failed != VK_NULL_HANDLE)
    {
        return VK_SUCCESS;
    }
    if (++s_submits == s_failSubmitAt)
    {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    s_batches += count;
    uint32_t family = UINT32_MAX;
    for (uint32_t i = 0; i < s_takenCount; ++i)
    {
        family = s_taken[i] == queue ? s_takenFamilies[i] : family;
    }
    s_queueFamilies[(s_submits - 1) % 16] = family;
    return s_submit(queue, count, submits, fence);
}

// Records each queue handle the device takes, always a family's first
// queue.
static VKAPI_ATTR void VKAPI_CALL GetQueue(VkDevice device, uint32_t family, uint32_t index,
                                           VkQueue* queue)
{
    s_getQueue(device, family, index, queue);
    CHECK(index == 0, "a family's first queue");
    CHECK(s_takenCount < 8, "room for the queues taken");
    if (s_takenCount < 8)
    {
        s_taken[s_takenCount] = *queue;
        s_takenFamilies[s_takenCount++] = family;
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL Reset(VkDevice device, VkCommandPool pool,
                                            VkCommandPoolResetFlags flags)
{
    if (s_failReset)
    {
        s_failReset = false;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return s_reset(device, pool, flags);
}

// A function the wrappers replace: its wrapper, keeping the device's own.
static PFN_vkVoidFunction Wrap(const char* name, PFN_vkVoidFunction own)
{
    static const struct
    {
        const char* name;
        PFN_vkVoidFunction* own;
        PFN_vkVoidFunction wrapper;
    } wrapped[] = {
        {"vkBeginCommandBuffer", (PFN_vkVoidFunction*)&s_begin, (PFN_vkVoidFunction)Begin},
        {"vkEndCommandBuffer", (PFN_vkVoidFunction*)&s_end, (PFN_vkVoidFunction)End},
        {"vkCmdPipelineBarrier2", (PFN_vkVoidFunction*)&s_barrier, (PFN_vkVoidFunction)Barrier},
        {"vkCmdResetQueryPool", (PFN_vkVoidFunction*)&s_resetQueries,
         (PFN_vkVoidFunction)ResetQueries},
        {"vkCmdWriteTimestamp2", (PFN_vkVoidFunction*)&s_timestamp, (PFN_vkVoidFunction)Timestamp},
        {"vkQueueSubmit2", (PFN_vkVoidFunction*)&s_submit, (PFN_vkVoidFunction)Submit},
        {"vkCmdCopyBuffer", (PFN_vkVoidFunction*)&s_copy, (PFN_vkVoidFunction)Copy},
        {"vkCmdDispatch", (PFN_vkVoidFunction*)&s_dispatch, (PFN_vkVoidFunction)Dispatch},
        {"vkCmdDispatchIndirect", (PFN_vkVoidFunction*)&s_indirect, (PFN_vkVoidFunction)Indirect},
        {"vkResetCommandPool", (PFN_vkVoidFunction*)&s_reset, (PFN_vkVoidFunction)Reset},
        {"vkGetDeviceQueue", (PFN_vkVoidFunction*)&s_getQueue, (PFN_vkVoidFunction)GetQueue},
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

// A device on the adopted instance's first adapter, with timestamps
// where it has them, or NULL.
static mrhiDevice* OpenDevice(mrhiInstance* instance, bool* timestampsOut)
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId id;
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    mrhiFeatures features = {0};
    if (mrhiInstance_RequestAdapters(instance, &request, &id) != mrhi_success ||
        mrhiInstance_TakeNotification(instance, &record) != mrhi_success ||
        mrhiInstance_GetAdapters(instance, &adapter, 1, &count) != mrhi_success || count == 0 ||
        mrhiAdapter_GetFeatures(instance, adapter, &features) != mrhi_success)
    {
        return nullptr;
    }
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    def.features.timestampQuery = features.timestampQuery;
    def.budgets.diagnostics = 8;
    *timestampsOut = features.timestampQuery;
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

// A pass of a class with one access (none when NULL), timed when the set
// is not null.
static mrhiPassId AddPass(mrhiDevice* device, mrhiPassClass passClass, const mrhiAccess* access,
                          mrhiQuerySetId times)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.accesses = access;
    def.accessCount = access != nullptr ? 1 : 0;
    def.native = access == nullptr;
    def.neverCull = true;
    if (times.index1 != 0)
    {
        def.timestampQuerySet = times;
        def.timestampBegin = 0;
        def.timestampEnd = 1;
    }
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

// Submits a frame of three classes: a transfer upload that nothing else in
// the frame uses, another with an async compute pass reading it, a native
// pass with no command buffer of its own, and a graphics pass, timed where
// the device can be, reading the second back.
// Returns what the submission returned; when the frame ran, the bytes it
// read back are checked.
static mrhiResult SubmitFrame(mrhiDevice* device, mrhiQuerySetId times)
{
    const uint32_t words[4] = {1, 2, 3, 4};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = sizeof(words);
    mrhiResourceId buffer = {0};
    mrhiResourceId alone = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &alone) == mrhi_success,
          "a frame and two buffers");
    mrhiAccess aside = Whole(alone, mrhi_accessCopyDestination);
    mrhiPassId streamed = AddPass(device, mrhi_passTransfer, &aside, (mrhiQuerySetId){0});
    mrhiAccess write = Whole(buffer, mrhi_accessCopyDestination);
    mrhiAccess back = Whole(buffer, mrhi_accessCopySource);
    mrhiPassId upload = AddPass(device, mrhi_passTransfer, &write, (mrhiQuerySetId){0});
    mrhiPassId compute = AddPass(device, mrhi_passAsyncCompute, &back, (mrhiQuerySetId){0});
    mrhiPassId native = AddPass(device, mrhi_passGraphics, nullptr, (mrhiQuerySetId){0});
    mrhiPassId graphics = AddPass(device, mrhi_passGraphics, &back, times);
    mrhiRequestId bytes = {0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, streamed) == mrhi_success &&
              mrhiPass_WriteBuffer(device, streamed, alone, 0, words, sizeof(words)) ==
                  mrhi_success &&
              mrhiPass_End(device, streamed) == mrhi_success &&
              mrhiPass_Begin(device, upload) == mrhi_success &&
              mrhiPass_WriteBuffer(device, upload, buffer, 0, words, sizeof(words)) ==
                  mrhi_success &&
              mrhiPass_End(device, upload) == mrhi_success &&
              mrhiPass_Begin(device, compute) == mrhi_success &&
              mrhiPass_End(device, compute) == mrhi_success &&
              mrhiPass_Begin(device, native) == mrhi_success &&
              mrhiPass_End(device, native) == mrhi_success &&
              mrhiPass_Begin(device, graphics) == mrhi_success &&
              mrhiPass_ReadBuffer(device, graphics, buffer, 0, sizeof(words), &bytes) ==
                  mrhi_success &&
              mrhiPass_End(device, graphics) == mrhi_success,
          "recorded");
    mrhiRequestId token = {0};
    mrhiResult status = mrhiDevice_SubmitFrame(device, &token);
    if (status != mrhi_success)
    {
        return status;
    }
    CHECK(mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success, "finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    uint32_t taken[4] = {0};
    size_t size = 0;
    CHECK(mrhiRequest_TakeReadback(device, bytes, taken, sizeof(taken), &size) == mrhi_success &&
              size == sizeof(words) && memcmp(taken, words, size) == 0,
          "the words back");
    return status;
}

// The code of the device's latest diagnostic, draining them; 0 for none.
static mrhiDiagnosticCode LastDiagnostic(mrhiDevice* device)
{
    mrhiDiagnosticCode code = 0;
    mrhiDiagnostic record;
    while (mrhiDevice_TakeDiagnostic(device, &record) == mrhi_success)
    {
        code = record.code;
    }
    return code;
}

// Fails each begin of the frame in turn: each failed frame is refused for
// want of memory under the command lists budget, with nothing recorded
// into or ended on the failed buffer and nothing submitted, and the next
// frame runs.
static void CheckFailedBegins(mrhiDevice* device, bool timestamps)
{
    mrhiQuerySetId times = {0};
    if (timestamps)
    {
        mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
        def.kind = mrhi_queryTimestamp;
        def.count = 2;
        CHECK(mrhiCreateQuerySet(device, &def, &times) == mrhi_success, "a timestamp set");
    }
    s_begins = 0;
    CHECK(SubmitFrame(device, times) == mrhi_success, "a frame");
    uint32_t begins = s_begins;
    CHECK(begins >= 2, "the frame began a command buffer, and another after its native pass");
    for (uint32_t n = 1; n <= begins; ++n)
    {
        s_begins = 0;
        s_failAt = n;
        s_failed = VK_NULL_HANDLE;
        s_misuses = 0;
        CHECK(SubmitFrame(device, times) == mrhi_errorCapacity, "a failed begin refused");
        CHECK(s_failed != VK_NULL_HANDLE, "the begin failed");
        CHECK(LastDiagnostic(device) == mrhi_diagnosticSubmitCommandLists,
              "the command lists budget named");
        if (s_misuses != 0)
        {
            printf("begin %u of %u: %u calls after it\n", n, begins, s_misuses);
        }
        CHECK(s_misuses == 0, "nothing recorded, ended or submitted after it");
        s_failAt = 0;
        s_failed = VK_NULL_HANDLE;
        CHECK(SubmitFrame(device, times) == mrhi_success, "the next frame runs");
    }
    s_failReset = true;
    CHECK(SubmitFrame(device, times) == mrhi_errorCapacity &&
              LastDiagnostic(device) == mrhi_diagnosticSubmitCommandLists,
          "a failed reset refused under the command lists budget");
    CHECK(SubmitFrame(device, times) == mrhi_success, "the next frame runs");
    CHECK(!timestamps || mrhiDestroyQuerySet(device, times) == mrhi_success, "destroyed");
}

// The family of the device's queue of each pass class: the class's own
// where the adapter has one, else the graphics queue's; and whether any
// class has its own.
static bool ClassQueues(mrhiDevice* device, VkInstance made,
                        uint32_t familiesOut[MRHI_PASS_CLASSES])
{
    void* instance = nullptr;
    void* physical = nullptr;
    void* native = nullptr;
    void* getInstance = nullptr;
    void* getDevice = nullptr;
    uint32_t family = 0;
    uint32_t index = 0;
    CHECK(mrhiDevice_GetVulkanDevice(device, &instance, &physical, &native, &getInstance,
                                     &getDevice) == mrhi_success &&
              mrhiDevice_GetVulkanQueue(device, &family, &index) == mrhi_success,
          "the device's objects and queue");
    mrhiVulkan vulkan = {0};
    vulkan.vkGetPhysicalDeviceQueueFamilyProperties =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)s_vulkan.vkGetInstanceProcAddr(
            made, "vkGetPhysicalDeviceQueueFamilyProperties");
    uint32_t families[MRHI_PASS_CLASSES];
    mrhiVulkanQueueFamilies(&vulkan, (VkPhysicalDevice)physical, families);
    printf("families by class: %u %u %u\n", families[0], families[1], families[2]);
    CHECK(families[mrhi_passGraphics] == family && index == 0, "the graphics queue");
    bool own = false;
    for (uint32_t c = 0; c < MRHI_PASS_CLASSES; ++c)
    {
        bool apart = c != mrhi_passGraphics && families[c] != UINT32_MAX;
        familiesOut[c] = apart ? families[c] : family;
        own = own || apart;
    }
    return own;
}

// Submits a frame of a graphics pass, a timed transfer pass, on a queue
// of its own where the adapter has one, and a graphics pass that
// resolves the times, waiting for them on the GPU; returns what the
// submission returned, and waits for a frame that ran. The first
// graphics pass opens a batch before the transfer pass's, which the
// resolve must not join.
static mrhiResult SubmitTimed(mrhiDevice* device, mrhiQuerySetId times)
{
    const uint32_t words[4] = {1, 2, 3, 4};
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    mrhiResourceId first = {0};
    mrhiResourceId buffer = {0};
    mrhiResourceId resolved = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &first) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &buffer) == mrhi_success &&
              mrhiDeclareBuffer(device, &def, &resolved) == mrhi_success,
          "a frame and buffers");
    mrhiAccess fill = Whole(first, mrhi_accessCopyDestination);
    mrhiAccess write = Whole(buffer, mrhi_accessCopyDestination);
    // The resolving pass reads the first pass's buffer too, which keeps it
    // from sharing memory with the transfer pass's, an edge of its own.
    const mrhiAccess reads[2] = {Whole(resolved, mrhi_accessQueryResolve),
                                 Whole(first, mrhi_accessCopySource)};
    mrhiPassId before = AddPass(device, mrhi_passGraphics, &fill, (mrhiQuerySetId){0});
    mrhiPassId upload = AddPass(device, mrhi_passTransfer, &write, times);
    mrhiPassDef resolving = mrhiDefaultPassDef();
    resolving.accesses = reads;
    resolving.accessCount = 2;
    resolving.neverCull = true;
    mrhiPassId graphics = {0};
    CHECK(mrhiAddPass(device, &resolving, &graphics) == mrhi_success, "a resolving pass");
    CHECK(
        mrhiDevice_CompileFrame(device) == mrhi_success &&
            mrhiPass_Begin(device, before) == mrhi_success &&
            mrhiPass_WriteBuffer(device, before, first, 0, words, sizeof(words)) == mrhi_success &&
            mrhiPass_End(device, before) == mrhi_success &&
            mrhiPass_Begin(device, upload) == mrhi_success &&
            mrhiPass_WriteBuffer(device, upload, buffer, 0, words, sizeof(words)) == mrhi_success &&
            mrhiPass_End(device, upload) == mrhi_success &&
            mrhiPass_Begin(device, graphics) == mrhi_success &&
            mrhiPass_ResolveQueries(device, graphics, times, 0, 2, resolved, 0) == mrhi_success &&
            mrhiPass_End(device, graphics) == mrhi_success,
        "recorded");
    mrhiRequestId token = {0};
    mrhiResult status = mrhiDevice_SubmitFrame(device, &token);
    if (status == mrhi_success)
    {
        CHECK(mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
              "finished");
        mrhiDeviceNotification record;
        while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
        {
        }
    }
    return status;
}

// Fails each submission of a frame that resolves another lane's times
// in turn. Its runs are the graphics queue's resets and first pass, the
// transfer queue's timed upload, then the graphics queue's resolve, which
// waits for the times on the GPU: the resolve follows the timed pass, so
// it opens a batch of its own rather than join the one the first pass
// opened before the upload's. A run is taken only after every run it
// waits for, so a refusal leaves no taken run waiting for a time or a
// value that never comes: the frame is refused without hanging, and the
// next one runs.
static void CheckTimedRuns(mrhiDevice* device, VkInstance made)
{
    uint32_t classFamilies[MRHI_PASS_CLASSES];
    bool own = ClassQueues(device, made, classFamilies);
    mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
    def.kind = mrhi_queryTimestamp;
    def.count = 2;
    mrhiQuerySetId times = {0};
    CHECK(mrhiCreateQuerySet(device, &def, &times) == mrhi_success, "a timestamp set");
    s_submits = 0;
    CHECK(SubmitTimed(device, times) == mrhi_success, "a timed frame");
    uint32_t submits = s_submits;
    CHECK(submits == (own ? 3u : 1u),
          "with queues of their own, the times written apart from their resolve");
    for (uint32_t n = 1; n <= submits; ++n)
    {
        s_submits = 0;
        s_failSubmitAt = n;
        CHECK(SubmitTimed(device, times) == mrhi_errorCapacity, "a refused run refuses the frame");
        CHECK(LastDiagnostic(device) == mrhi_diagnosticSubmitMemory, "the memory budget named");
        s_failSubmitAt = 0;
        CHECK(SubmitTimed(device, times) == mrhi_success, "the next frame runs");
    }
    CHECK(mrhiDestroyQuerySet(device, times) == mrhi_success, "destroyed");
}

// Submits a frame and checks the queues its batches went to: the first
// and the last to the graphics queue, and with queues of the classes'
// own, a batch to each of them and none elsewhere; else every batch to
// the graphics queue, in one submission.
static void CheckQueues(mrhiDevice* device, VkInstance made)
{
    uint32_t classFamilies[MRHI_PASS_CLASSES];
    bool own = ClassQueues(device, made, classFamilies);
    s_submits = 0;
    CHECK(SubmitFrame(device, (mrhiQuerySetId){0}) == mrhi_success, "a frame");
    uint32_t submits = s_submits;
    CHECK(submits >= 1 && submits <= 16, "submitted");
    CHECK(s_queueFamilies[0] == classFamilies[mrhi_passGraphics] &&
              s_queueFamilies[submits - 1] == classFamilies[mrhi_passGraphics],
          "the first and last batches on the graphics queue");
    CHECK(own || submits == 1, "one submission on one queue");
    for (uint32_t c = 0; c < MRHI_PASS_CLASSES; ++c)
    {
        bool used = false;
        for (uint32_t i = 0; i < submits; ++i)
        {
            used = used || s_queueFamilies[i] == classFamilies[c];
        }
        CHECK(used, "each class's queue used");
    }
    for (uint32_t i = 0; i < submits; ++i)
    {
        bool known = false;
        for (uint32_t c = 0; c < MRHI_PASS_CLASSES; ++c)
        {
            known = known || s_queueFamilies[i] == classFamilies[c];
        }
        CHECK(known, "no other queue");
    }
    // Each submission fails in turn: the frame is refused, waiting for
    // what the queues took before it, and the next one runs.
    for (uint32_t n = 1; n <= submits; ++n)
    {
        s_submits = 0;
        s_failSubmitAt = n;
        CHECK(SubmitFrame(device, (mrhiQuerySetId){0}) == mrhi_errorCapacity,
              "a refused submission refuses the frame");
        CHECK(LastDiagnostic(device) == mrhi_diagnosticSubmitMemory, "the memory budget named");
        s_failSubmitAt = 0;
        CHECK(SubmitFrame(device, (mrhiQuerySetId){0}) == mrhi_success, "the next frame runs");
    }
}

// Submits the frame recorded and checks its batches: as many as given, the
// frame's first among them, which stands apart where the frame runs on more
// than one lane. One is right for a device with one lane, and for a frame of
// two where the driver finds that its passes share a lane.
static void SubmitCrossed(mrhiDevice* device, CrossedFrame* crossed, bool own, uint32_t batches)
{
    s_batches = 0;
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "a frame across queues");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
    CHECK(batches == 0 || s_batches == batches || (s_batches == 1 && (!own || batches == 2)),
          "a batch only for a wait its queue has not had");
    CHECK(CrossedRead(device, crossed), "each pass read the last word written");
}

// Passes that follow another queue's take a batch of their own only for a
// wait their queue has not had. Beside the frame's first batch, the game's
// frame of forty passes has one, its uploads among the passes that read
// them, as has a frame of one upload. Beside two compute passes the graphics
// queue has four: the uploads, the passes that follow the first dispatch,
// the one that follows none after the batch the second waited for, and
// those that follow the second. Each frame runs twice, with one refused between,
// as what one waited for says nothing in the next.
static void CheckMetWaits(mrhiDevice* device, VkInstance made)
{
    uint32_t families[MRHI_PASS_CLASSES];
    bool own = ClassQueues(device, made, families);
    CrossedFrame crossed;
    MakeCrossed(device, &crossed);
    SubmitCrossed(device, &crossed, own, 0);
    for (int run = 0; run < 2; ++run)
    {
        RecordCrossed(device, &crossed, kGameFrame, sizeof(kGameFrame) / sizeof(kGameFrame[0]));
        SubmitCrossed(device, &crossed, own, 2);
        if (run == 0)
        {
            s_submits = 0;
            s_failSubmitAt = 1;
            CHECK(SubmitFrame(device, (mrhiQuerySetId){0}) == mrhi_errorCapacity,
                  "a frame refused between");
            s_failSubmitAt = 0;
        }
        RecordCrossed(device, &crossed, kThreeQueues,
                      sizeof(kThreeQueues) / sizeof(kThreeQueues[0]));
        SubmitCrossed(device, &crossed, own, 7);
        RecordCrossed(device, &crossed, kOneUpload, sizeof(kOneUpload) / sizeof(kOneUpload[0]));
        SubmitCrossed(device, &crossed, own, 2);
    }
    EndCrossed(device, &crossed);
}

static void ClearCounts(void)
{
    s_dispatches = 0;
    s_since = 0;
}

// Two passes of indirect dispatches: those of the first share nothing and
// take no barrier, those of the second each wait for the one before by one,
// and the driver's own work comes before a pass's first.
static void CheckDispatches(mrhiDevice* device)
{
    CheckGuardedRun(device, ClearCounts);
    CHECK(s_dispatches == RUN_ALL, "every dispatch recorded");
    CheckRunWaits(s_before);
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
    bool timestamps = false;
    mrhiDevice* device = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success &&
              (device = OpenDevice(instance, &timestamps)) != nullptr,
          "a device on the adopted instance");
    if (device != nullptr)
    {
        CheckFailedBegins(device, timestamps);
        CheckQueues(device, made);
        CheckMetWaits(device, made);
        CheckDispatches(device);
        if (timestamps)
        {
            CheckTimedRuns(device, made);
        }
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
