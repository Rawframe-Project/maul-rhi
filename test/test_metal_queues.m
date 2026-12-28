// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The Metal driver's queues, seen from Metal's side: the suite wraps the
// command buffers' commit, event waits and signals and encoder openings,
// swapping the methods of their class in this process, and puts them
// back after each check. An async compute pass runs on a queue of its own,
// and every other pass on the graphics queue, whose command buffers wait
// for each other at their ends alone, before they signal, so that Metal may
// run a pass's vertices beside the pixels before them. At its start a
// command buffer waits for the other queue's work that it follows, of a frame
// before only for what used its passes' own objects, or what these may reach
// unseen, and for its own queue's only where Metal sees no
// hazard: where it writes an object that a pass before it, or a frame, may
// have read through a heap; where it reads through one what a frame before
// sealed; and where it writes a timestamp set the frame before wrote or
// resolved. Where that frame did not resolve what it timed, the wait is also for
// the shared event its completion handler signals, behind which Metal has
// written every sample. A
// native pass's command buffer comes after one that only waits for what it
// follows, and signals an event that the graphics work after it waits for.
// A pass opens no command buffer for a wait its queue has had in the frame.
// Every check reads its words back. Skipped where there is no Metal
// adapter, unless MAUL_RHI_REQUIRE_METAL is set.

#include "crossed_frame.h"
#include "test_harness.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/heap.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/metal.h"
#include "maul-rhi/pipeline.h"
#include "maul-rhi/resources.h"
#include "shaders/noop_container.h"

#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The device's label, which its queues carry, the lanes' with their
// names after.
#define LABEL "queues"

enum
{
    LANE_GRAPHICS,
    LANE_COMPUTE,
    LANES,
};

#define WAITS   8
#define BUFFERS 64

// A command buffer seen since the hooks went in: its lane, the waits
// encoded into it with the encoders opened before each, its signal and
// the encoders opened before it, the encoders it opened by kind, and
// where it was committed among the others (0 for not yet).
typedef struct Seen
{
    const void* buffer;
    int lane;
    uint32_t waitCount;
    const void* waitEvents[WAITS];
    uint64_t waitValues[WAITS];
    uint32_t encodedBeforeWait[WAITS];
    const void* signalEvent;
    uint64_t signal;
    uint32_t encodedBeforeSignal;
    uint32_t render;
    uint32_t compute;
    uint32_t blit;
    uint32_t committed;
} Seen;

typedef void (*EventFn)(id, SEL, id<MTLEvent>, uint64_t);
typedef void (*CommitFn)(id, SEL);
typedef id (*EncoderFn)(id, SEL);
typedef id (*ComputeFn)(id, SEL, MTLDispatchType);
typedef id (*RenderFn)(id, SEL, MTLRenderPassDescriptor*);
typedef void (*FenceFn)(id, SEL, id<MTLFence>, MTLRenderStages);
typedef id (*TimedComputeFn)(id, SEL, MTLComputePassDescriptor*);
typedef id (*TimedBlitFn)(id, SEL, MTLBlitPassDescriptor*);

// The methods swapped and their implementations as they were, and the
// command buffers seen.
static Method s_waitMethod;
static Method s_signalMethod;
static Method s_commitMethod;
static Method s_computeMethod;
static Method s_blitMethod;
static Method s_renderMethod;
static Method s_fenceWaitMethod;
static Method s_fenceUpdateMethod;
static Method s_timedComputeMethod;
static Method s_timedBlitMethod;
static EventFn s_wait;
static EventFn s_signal;
static CommitFn s_commit;
static ComputeFn s_compute;
static EncoderFn s_blit;
static RenderFn s_render;
static FenceFn s_fenceWait;
static FenceFn s_fenceUpdate;
static TimedComputeFn s_timedCompute;
static TimedBlitFn s_timedBlit;
static Seen s_seen[BUFFERS];
static uint32_t s_seenCount;
static uint32_t s_commitCount;
// The class of the device's command buffers. A validation layer wraps a
// command buffer in another of a class that may inherit the same methods,
// so only calls on objects of this very class are the library's.
static Class s_class;
// The class of its render encoders, and what those did with a fence, in
// order: the encoder, whether it waited or updated, and the stages.
typedef struct Fenced
{
    const void* encoder;
    const void* fence;
    bool waits;
    MTLRenderStages stages;
} Fenced;

static Class s_renderClass;
static Fenced s_fenced[BUFFERS];
static uint32_t s_fencedCount;
// The failures before the hooks went in.
static int s_failuresBefore;

static int LaneOf(id<MTLCommandBuffer> buffer)
{
    NSString* label = buffer.commandQueue.label;
    if ([label hasSuffix:@"(async compute)"])
    {
        return LANE_COMPUTE;
    }
    return [label isEqualToString:@LABEL] ? LANE_GRAPHICS : -1;
}

// The command buffer's record, made on first sight: NULL past BUFFERS,
// and for an object a layer wraps. A finished command buffer is released
// and a later one may take its address, so a record that was committed,
// and takes nothing more, is never matched again.
static Seen* See(id<MTLCommandBuffer> buffer)
{
    if (object_getClass(buffer) != s_class)
    {
        return nullptr;
    }
    for (uint32_t i = 0; i < s_seenCount; ++i)
    {
        if (s_seen[i].buffer == (const void*)buffer && s_seen[i].committed == 0)
        {
            return &s_seen[i];
        }
    }
    if (s_seenCount == BUFFERS)
    {
        return nullptr;
    }
    Seen* seen = &s_seen[s_seenCount++];
    *seen = (Seen){.buffer = (const void*)buffer, .lane = LaneOf(buffer)};
    return seen;
}

static uint32_t Encoded(const Seen* seen)
{
    return seen->render + seen->compute + seen->blit;
}

static void WaitHook(id self, SEL command, id<MTLEvent> event, uint64_t value)
{
    Seen* seen = See(self);
    if (seen != nullptr && seen->waitCount < WAITS)
    {
        seen->waitEvents[seen->waitCount] = (const void*)event;
        seen->waitValues[seen->waitCount] = value;
        seen->encodedBeforeWait[seen->waitCount++] = Encoded(seen);
    }
    s_wait(self, command, event, value);
}

static void SignalHook(id self, SEL command, id<MTLEvent> event, uint64_t value)
{
    Seen* seen = See(self);
    if (seen != nullptr)
    {
        seen->signalEvent = (const void*)event;
        seen->signal = value;
        seen->encodedBeforeSignal = Encoded(seen);
    }
    s_signal(self, command, event, value);
}

static void CommitHook(id self, SEL command)
{
    Seen* seen = See(self);
    if (seen != nullptr)
    {
        seen->committed = ++s_commitCount;
    }
    s_commit(self, command);
}

static id ComputeHook(id self, SEL command, MTLDispatchType type)
{
    Seen* seen = See(self);
    if (seen != nullptr)
    {
        ++seen->compute;
    }
    return s_compute(self, command, type);
}

static id BlitHook(id self, SEL command)
{
    Seen* seen = See(self);
    if (seen != nullptr)
    {
        ++seen->blit;
    }
    return s_blit(self, command);
}

// Swaps a method of a class, keeping the one it was.
static Method Swap(Class class_, SEL selector, IMP hook, IMP* was)
{
    Method method = class_getInstanceMethod(class_, selector);
    *was = method_setImplementation(method, hook);
    return method;
}

static void NoteFence(id self, id<MTLFence> fence, bool waits, MTLRenderStages stages)
{
    if (object_getClass(self) == s_renderClass && s_fencedCount < BUFFERS)
    {
        s_fenced[s_fencedCount++] = (Fenced){(const void*)self, (const void*)fence, waits, stages};
    }
}

static void FenceWaitHook(id self, SEL command, id<MTLFence> fence, MTLRenderStages stages)
{
    NoteFence(self, fence, true, stages);
    s_fenceWait(self, command, fence, stages);
}

static void FenceUpdateHook(id self, SEL command, id<MTLFence> fence, MTLRenderStages stages)
{
    NoteFence(self, fence, false, stages);
    s_fenceUpdate(self, command, fence, stages);
}

// The render encoders' class is known with the first of them.
static id RenderHook(id self, SEL command, MTLRenderPassDescriptor* descriptor)
{
    Seen* seen = See(self);
    id encoder = s_render(self, command, descriptor);
    if (seen != nullptr)
    {
        ++seen->render;
        if (s_fenceWaitMethod == nullptr)
        {
            s_renderClass = object_getClass(encoder);
            s_fenceWaitMethod = Swap(s_renderClass, @selector(waitForFence:beforeStages:),
                                     (IMP)FenceWaitHook, (IMP*)&s_fenceWait);
            s_fenceUpdateMethod = Swap(s_renderClass, @selector(updateFence:afterStages:),
                                       (IMP)FenceUpdateHook, (IMP*)&s_fenceUpdate);
        }
    }
    return encoder;
}

// A timed pass's encoders are opened from a descriptor.
static id TimedComputeHook(id self, SEL command, MTLComputePassDescriptor* descriptor)
{
    Seen* seen = See(self);
    if (seen != nullptr)
    {
        ++seen->compute;
    }
    return s_timedCompute(self, command, descriptor);
}

static id TimedBlitHook(id self, SEL command, MTLBlitPassDescriptor* descriptor)
{
    Seen* seen = See(self);
    if (seen != nullptr)
    {
        ++seen->blit;
    }
    return s_timedBlit(self, command, descriptor);
}

// Wraps the methods of the class of the device's command buffers, and
// forgets what was seen before.
static void Hook(mrhiDevice* device)
{
    s_seenCount = 0;
    s_commitCount = 0;
    s_fencedCount = 0;
    s_failuresBefore = s_failures;
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiDevice_GetMetalDevice(device, &native, &queue) == mrhi_success && queue != nullptr,
          "the native objects");
    if (queue == nullptr || s_commitMethod != nullptr)
    {
        return;
    }
    Class class_ = nil;
    @autoreleasepool
    {
        class_ = object_getClass([(id<MTLCommandQueue>)queue commandBuffer]);
    }
    s_class = class_;
    s_waitMethod = Swap(class_, @selector(encodeWaitForEvent:value:), (IMP)WaitHook, (IMP*)&s_wait);
    s_signalMethod =
        Swap(class_, @selector(encodeSignalEvent:value:), (IMP)SignalHook, (IMP*)&s_signal);
    s_commitMethod = Swap(class_, @selector(commit), (IMP)CommitHook, (IMP*)&s_commit);
    s_computeMethod = Swap(class_, @selector(computeCommandEncoderWithDispatchType:),
                           (IMP)ComputeHook, (IMP*)&s_compute);
    s_blitMethod = Swap(class_, @selector(blitCommandEncoder), (IMP)BlitHook, (IMP*)&s_blit);
    s_renderMethod = Swap(class_, @selector(renderCommandEncoderWithDescriptor:), (IMP)RenderHook,
                          (IMP*)&s_render);
    s_timedComputeMethod = Swap(class_, @selector(computeCommandEncoderWithDescriptor:),
                                (IMP)TimedComputeHook, (IMP*)&s_timedCompute);
    s_timedBlitMethod = Swap(class_, @selector(blitCommandEncoderWithDescriptor:),
                             (IMP)TimedBlitHook, (IMP*)&s_timedBlit);
}

// Prints the command buffers seen: lane, place among the commits,
// encoders, waits and signal.
static void Dump(void)
{
    for (uint32_t i = 0; i < s_seenCount; ++i)
    {
        const Seen* seen = &s_seen[i];
        printf("buffer %u: lane %d, committed %u, encoders %u/%u/%u, signal %p=%llu after %u\n", i,
               seen->lane, seen->committed, seen->render, seen->compute, seen->blit,
               seen->signalEvent, (unsigned long long)seen->signal, seen->encodedBeforeSignal);
        for (uint32_t w = 0; w < seen->waitCount; ++w)
        {
            printf("  wait %p>=%llu after %u\n", seen->waitEvents[w],
                   (unsigned long long)seen->waitValues[w], seen->encodedBeforeWait[w]);
        }
    }
}

// Puts the methods back as they were, after printing what was seen when a
// check since the hooks went in failed; every check ends with it, so a
// failed one leaves the next its own Metal.
static void Unhook(void)
{
    if (s_commitMethod == nullptr)
    {
        return;
    }
    if (s_failures > s_failuresBefore)
    {
        Dump();
    }
    method_setImplementation(s_waitMethod, (IMP)s_wait);
    method_setImplementation(s_signalMethod, (IMP)s_signal);
    method_setImplementation(s_commitMethod, (IMP)s_commit);
    method_setImplementation(s_computeMethod, (IMP)s_compute);
    method_setImplementation(s_blitMethod, (IMP)s_blit);
    method_setImplementation(s_renderMethod, (IMP)s_render);
    method_setImplementation(s_timedComputeMethod, (IMP)s_timedCompute);
    method_setImplementation(s_timedBlitMethod, (IMP)s_timedBlit);
    s_commitMethod = nullptr;
    if (s_fenceWaitMethod != nullptr)
    {
        method_setImplementation(s_fenceWaitMethod, (IMP)s_fenceWait);
        method_setImplementation(s_fenceUpdateMethod, (IMP)s_fenceUpdate);
        s_fenceWaitMethod = nullptr;
    }
}

// The committed command buffers on a lane (-1 for any), in the order
// they were committed: how many there are, the nth kept in *seenOut.
static uint32_t Committed(int lane, uint32_t nth, const Seen** seenOut)
{
    uint32_t count = 0;
    for (uint32_t order = 1; order <= s_commitCount; ++order)
    {
        for (uint32_t i = 0; i < s_seenCount; ++i)
        {
            const Seen* seen = &s_seen[i];
            if (seen->committed == order && (lane < 0 || seen->lane == lane))
            {
                if (count == nth && seenOut != nullptr)
                {
                    *seenOut = seen;
                }
                ++count;
            }
        }
    }
    return count;
}

// Whether a command buffer waits, before any encoder it opens, for an
// event to reach a value or past it.
static bool WaitsFor(const Seen* seen, const void* event, uint64_t value)
{
    for (uint32_t i = 0; seen != nullptr && i < seen->waitCount; ++i)
    {
        if (seen->waitEvents[i] == event && seen->waitValues[i] >= value &&
            seen->encodedBeforeWait[i] == 0)
        {
            return true;
        }
    }
    return false;
}

// Whether a command buffer waits for the signal of another committed
// before it.
static bool LaneWaitsFor(const Seen* waiter, const Seen* signaller)
{
    return waiter != nullptr && signaller != nullptr && signaller->signal != 0 &&
           signaller->committed < waiter->committed &&
           WaitsFor(waiter, signaller->signalEvent, signaller->signal);
}

// The first committed command buffer of a lane that opened an encoder.
static const Seen* Working(int lane)
{
    const Seen* seen = nullptr;
    for (uint32_t n = 0; n < Committed(lane, UINT32_MAX, nullptr); ++n)
    {
        (void)Committed(lane, n, &seen);
        if (Encoded(seen) > 0)
        {
            return seen;
        }
    }
    return nullptr;
}

// Whether a command buffer waits for its queue's one before, by its place
// among those of the queue, before any encoder it opens.
static bool WaitsForOwn(const Seen* seen)
{
    for (uint32_t i = 0; seen != nullptr && i < seen->waitCount; ++i)
    {
        if (seen->waitEvents[i] == seen->signalEvent && seen->encodedBeforeWait[i] < Encoded(seen))
        {
            return true;
        }
    }
    return false;
}

// Whether a command buffer waits for a shared event at a value: that one's own
// signal, once Metal has written the samples of the command buffer that signals
// the value on the GPU. 0 asks for a wait for any.
static bool WaitsForSamples(const Seen* seen, uint64_t value)
{
    for (uint32_t i = 0; seen != nullptr && i < seen->waitCount; ++i)
    {
        if ([(id)seen->waitEvents[i] conformsToProtocol:@protocol(MTLSharedEvent)] &&
            (value == 0 || seen->waitValues[i] == value) &&
            seen->encodedBeforeWait[i] < Encoded(seen))
        {
            return true;
        }
    }
    return false;
}

// Whether every committed command buffer signals its lane's event last,
// after its encoders, one event per lane, and waits after its encoders for
// the value before the one it signals.
static bool SignalsLast(void)
{
    const void* events[LANES] = {0};
    for (uint32_t i = 0; i < s_seenCount; ++i)
    {
        const Seen* seen = &s_seen[i];
        if (seen->committed == 0 || seen->lane < 0 || seen->signal == 0)
        {
            continue;
        }
        bool follows = seen->signal == 1;
        for (uint32_t w = 0; w < seen->waitCount; ++w)
        {
            follows = follows || (seen->waitEvents[w] == seen->signalEvent &&
                                  seen->waitValues[w] == seen->signal - 1 &&
                                  seen->encodedBeforeWait[w] == Encoded(seen));
        }
        if (!follows || seen->encodedBeforeSignal != Encoded(seen) ||
            (events[seen->lane] != nullptr && events[seen->lane] != seen->signalEvent))
        {
            return false;
        }
        events[seen->lane] = seen->signalEvent;
    }
    return true;
}

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

static mrhiPassId AddPass(mrhiDevice* device, mrhiPassClass passClass, const mrhiAccess* access,
                          bool native)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.neverCull = true;
    def.native = native;
    def.accesses = access;
    def.accessCount = access != nullptr ? 1 : 0;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

// Records a dispatch of the noop kernel in a pass.
static void Dispatch(mrhiDevice* device, mrhiPassId pass, mrhiComputePipelineId pipeline)
{
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_SetComputePipeline(device, pass, pipeline) == mrhi_success &&
              mrhiPass_Dispatch(device, pass, 1, 1, 1) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "a dispatch");
}

static void Upload(mrhiDevice* device, mrhiPassId pass, mrhiResourceId buffer, const void* words,
                   size_t bytes)
{
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_WriteBuffer(device, pass, buffer, 0, words, bytes) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "uploaded");
}

static mrhiRequestId ReadBack(mrhiDevice* device, mrhiPassId pass, mrhiResourceId buffer,
                              size_t bytes)
{
    mrhiRequestId request = {0};
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_ReadBuffer(device, pass, buffer, 0, bytes, &request) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "read back");
    return request;
}

// Begins a frame importing the buffer.
static mrhiResourceId Begin(mrhiDevice* device, mrhiBufferId buffer)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResourceId b = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiImportBuffer(device, buffer, &b) == mrhi_success,
          "a frame with the buffer");
    return b;
}

// Submits the frame and waits for it, draining the device's
// notifications.
static void Finish(mrhiDevice* device)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, UINT64_C(10000000000)) == mrhi_success,
          "submitted and finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
    }
}

static bool Took(mrhiDevice* device, mrhiRequestId request, const void* expected, size_t bytes)
{
    uint8_t taken[64] = {0};
    size_t size = 0;
    return bytes <= sizeof(taken) &&
           mrhiRequest_TakeReadback(device, request, taken, sizeof(taken), &size) == mrhi_success &&
           size == bytes && memcmp(taken, expected, bytes) == 0;
}

static const uint32_t kWords[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static const uint32_t kOther[8] = {9, 10, 11, 12, 13, 14, 15, 16};

// Records a frame of an upload in a transfer pass, a dispatch in an async
// compute pass and a readback in a graphics pass, each following the one
// before. The upload runs with the graphics pass, since both use the buffer.
static mrhiRequestId RecordLanes(mrhiDevice* device, mrhiBufferId buffer,
                                 mrhiComputePipelineId pipeline, const uint32_t* words)
{
    mrhiResourceId b = Begin(device, buffer);
    mrhiAccess write = Whole(b, mrhi_accessCopyDestination);
    mrhiAccess storage = Whole(b, mrhi_accessStorageReadWrite);
    mrhiAccess read = Whole(b, mrhi_accessCopySource);
    mrhiPassId upload = AddPass(device, mrhi_passTransfer, &write, false);
    mrhiPassId compute = AddPass(device, mrhi_passAsyncCompute, &storage, false);
    mrhiPassId back = AddPass(device, mrhi_passGraphics, &read, false);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    Upload(device, upload, b, words, sizeof(kWords));
    Dispatch(device, compute, pipeline);
    return ReadBack(device, back, b, sizeof(kWords));
}

// Two such frames. In each the upload runs on the graphics queue, the
// dispatch on the async compute queue after a wait for the upload's signal,
// and the readback on the graphics queue after a wait for the dispatch's.
// The second frame's first graphics command buffer waits at its start for
// the first frame's dispatch, and for nothing of its own queue.
static void CheckLanes(mrhiDevice* device, mrhiBufferId buffer, mrhiComputePipelineId pipeline)
{
    mrhiRequestId requests[2];
    requests[0] = RecordLanes(device, buffer, pipeline, kWords);
    Hook(device);
    Finish(device);
    requests[1] = RecordLanes(device, buffer, pipeline, kOther);
    Finish(device);
    CHECK(Committed(LANE_GRAPHICS, UINT32_MAX, nullptr) == 4 &&
              Committed(LANE_COMPUTE, UINT32_MAX, nullptr) == 2 &&
              Committed(-1, UINT32_MAX, nullptr) == 6,
          "a frame's copies on the graphics queue, its dispatch on the async compute queue");
    const Seen* before = nullptr;
    for (uint32_t frame = 0; frame < 2; ++frame)
    {
        const Seen* upload = nullptr;
        const Seen* dispatch = nullptr;
        const Seen* back = nullptr;
        (void)Committed(LANE_GRAPHICS, frame * 2, &upload);
        (void)Committed(LANE_COMPUTE, frame, &dispatch);
        (void)Committed(LANE_GRAPHICS, frame * 2 + 1, &back);
        CHECK(upload != nullptr && upload->blit > 0 && dispatch != nullptr &&
                  dispatch->compute > 0 && back != nullptr && back->blit > 0,
              "the upload, the dispatch and the readback, each on its queue");
        CHECK(LaneWaitsFor(dispatch, upload), "the async compute queue waits for the upload");
        CHECK(LaneWaitsFor(back, dispatch), "the graphics queue waits for the dispatch");
        CHECK(!WaitsForOwn(upload) && !WaitsForOwn(back) && !WaitsForOwn(dispatch),
              "at its start none waits for its own queue");
        CHECK(frame == 0 || LaneWaitsFor(upload, before),
              "the next frame waits for the other queue's work before it");
        before = dispatch;
    }
    CHECK(SignalsLast(), "each command buffer ends with a wait for the one before and a signal");
    Unhook();
    CHECK(Took(device, requests[0], kWords, sizeof(kWords)), "the first frame's words");
    CHECK(Took(device, requests[1], kOther, sizeof(kOther)), "the second frame's words");
}

// Two frames of an upload in a transfer pass and a readback in a graphics
// pass: one command buffer each, on the graphics queue, the second waiting
// at its start for nothing of that queue.
static void CheckGraphics(mrhiDevice* device, mrhiBufferId buffer)
{
    const uint32_t* words[2] = {kWords, kOther};
    mrhiRequestId requests[2];
    for (uint32_t frame = 0; frame < 2; ++frame)
    {
        mrhiResourceId b = Begin(device, buffer);
        mrhiAccess write = Whole(b, mrhi_accessCopyDestination);
        mrhiAccess read = Whole(b, mrhi_accessCopySource);
        mrhiPassId upload = AddPass(device, mrhi_passTransfer, &write, false);
        mrhiPassId back = AddPass(device, mrhi_passGraphics, &read, false);
        CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
        Upload(device, upload, b, words[frame], sizeof(kWords));
        requests[frame] = ReadBack(device, back, b, sizeof(kWords));
        if (frame == 0)
        {
            Hook(device);
        }
        Finish(device);
    }
    const Seen* second = nullptr;
    CHECK(Committed(-1, UINT32_MAX, nullptr) == 2 && Committed(LANE_GRAPHICS, 1, &second) == 2,
          "one command buffer a frame, on the graphics queue");
    CHECK(second != nullptr && !WaitsForOwn(second), "the second waits not at its start");
    CHECK(SignalsLast(), "each ends with a wait for the one before and a signal");
    Unhook();
    CHECK(Took(device, requests[0], kWords, sizeof(kWords)) &&
              Took(device, requests[1], kOther, sizeof(kOther)),
          "the words");
}

// An upload in a transfer pass, a native pass reading what it wrote, and
// a readback in a graphics pass: the program's command buffer comes right
// after one of the library's on the graphics queue that only waits, for
// the upload among the rest, and signals an event the readback's command
// buffer waits for.
static void CheckNative(mrhiDevice* device, mrhiBufferId buffer)
{
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(mrhiDevice_GetMetalDevice(device, &native, &queue) == mrhi_success && queue != nullptr,
          "the native objects");
    if (queue == nullptr)
    {
        return;
    }
    mrhiResourceId b = Begin(device, buffer);
    mrhiAccess write = Whole(b, mrhi_accessCopyDestination);
    mrhiAccess read = Whole(b, mrhi_accessCopySource);
    mrhiPassId upload = AddPass(device, mrhi_passTransfer, &write, false);
    mrhiPassId pass = AddPass(device, mrhi_passGraphics, &read, true);
    mrhiPassId back = AddPass(device, mrhi_passGraphics, &read, false);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    Upload(device, upload, b, kWords, sizeof(kWords));
    id<MTLCommandBuffer> commands = nil;
    @autoreleasepool
    {
        commands = [[(id<MTLCommandQueue>)queue commandBuffer] retain];
    }
    CHECK(mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_SetMetalCommands(device, pass, (void*)commands) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success,
          "the native pass");
    mrhiRequestId request = ReadBack(device, back, b, sizeof(kWords));
    Hook(device);
    Finish(device);
    const Seen* program = nullptr;
    const Seen* gate = nullptr;
    const Seen* after = nullptr;
    for (uint32_t i = 0; i < s_seenCount; ++i)
    {
        program = s_seen[i].buffer == (const void*)commands ? &s_seen[i] : program;
    }
    for (uint32_t i = 0; program != nullptr && i < s_seenCount; ++i)
    {
        const Seen* seen = &s_seen[i];
        gate = seen->committed + 1 == program->committed ? seen : gate;
        after =
            seen->committed > program->committed && seen->lane == LANE_GRAPHICS && Encoded(seen) > 0
                ? seen
                : after;
    }
    const Seen* uploaded = Working(LANE_GRAPHICS);
    CHECK(program != nullptr && program->committed != 0 && program->signal != 0,
          "the program's command buffer committed, signalling an event");
    CHECK(gate != nullptr && gate->lane == LANE_GRAPHICS && Encoded(gate) == 0 &&
              gate->signal == 0 && LaneWaitsFor(gate, uploaded),
          "right after one that only waits, for the upload among the rest");
    CHECK(after != nullptr && program != nullptr &&
              WaitsFor(after, program->signalEvent, program->signal),
          "the readback after the program's signal");
    CHECK(LaneWaitsFor(after, uploaded), "and after the upload by a wait of its own");
    Unhook();
    [commands release];
    CHECK(Took(device, request, kWords, sizeof(kWords)), "the words");
}

// Runs as many frames of nothing as may run at once: what the frames before
// did is over then for the driver too.
static void RunNothing(mrhiDevice* device)
{
    for (int frame = 0; frame < 3; ++frame)
    {
        mrhiFrameDef def = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &def) == mrhi_success, "a frame of nothing");
        Finish(device);
    }
}

// Submits a recorded frame and counts the command buffers it commits.
static void FinishCrossed(mrhiDevice* device, const CrossedFrame* crossed, uint32_t wanted)
{
    Hook(device);
    Finish(device);
    uint32_t count = Committed(-1, UINT32_MAX, nullptr);
    if (count != wanted)
    {
        printf("%u command buffers, wanted %u\n", count, wanted);
    }
    CHECK(count == wanted && s_seenCount < BUFFERS, "a command buffer for each new wait alone");
    CHECK(SignalsLast(), "each signals its lane's event last");
    Unhook();
    CHECK(CrossedRead(device, crossed), "each pass read the last word written");
}

// Frames whose passes follow passes on other queues: a pass opens a
// command buffer only for a wait its queue has not had in the frame, each
// time the frame runs. Uploads among a picture's passes split nothing.
static void CheckCrossed(mrhiDevice* device)
{
    CrossedFrame crossed;
    MakeCrossed(device, &crossed);
    Finish(device);
    for (int run = 0; run < 2; ++run)
    {
        // The dispatches of the frames before are over, which its passes
        // would wait for where they use the same.
        RunNothing(device);
        RecordCrossed(device, &crossed, kGameFrame, sizeof(kGameFrame) / sizeof(kGameFrame[0]));
        FinishCrossed(device, &crossed, 1);
        RecordCrossed(device, &crossed, kThreeQueues,
                      sizeof(kThreeQueues) / sizeof(kThreeQueues[0]));
        // The uploads, the passes that follow the first dispatch, the pass
        // that follows none, those that follow the second, and a command
        // buffer for each dispatch.
        FinishCrossed(device, &crossed, 6);
        RecordCrossed(device, &crossed, kOneUpload, sizeof(kOneUpload) / sizeof(kOneUpload[0]));
        FinishCrossed(device, &crossed, 1);
    }
    EndCrossed(device, &crossed);
}

// The noop kernel's pipeline, which takes no tables.
static mrhiComputePipelineId NoopPipeline(mrhiDevice* device, mrhiShaderId* shaderOut)
{
    mrhiShaderDef shaderDef = mrhiDefaultShaderDef();
    shaderDef.bytes = s_noopContainer;
    shaderDef.byteCount = sizeof(s_noopContainer);
    mrhiComputePipelineDef def = mrhiDefaultComputePipelineDef();
    def.entry = "cs";
    def.entryLength = 2;
    mrhiComputePipelineId pipeline = {0};
    mrhiRequestId request = {0};
    mrhiDeviceNotification record;
    CHECK(mrhiCreateShader(device, &shaderDef, shaderOut) == mrhi_success, "the shader");
    def.shader = *shaderOut;
    CHECK(mrhiCreateComputePipeline(device, &def, &pipeline, &request) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_devicePipelineReady && record.outcome == mrhi_success,
          "the pipeline");
    return pipeline;
}

// Two async compute passes, one that declares nothing and, once the frame
// has unsealed the buffer, one that writes it. Where the first names a
// heap, the write waits for it in a command buffer of its own.
static void CheckUnsealed(mrhiDevice* device, mrhiBufferId buffer, mrhiComputePipelineId pipeline,
                          mrhiHeapId heap)
{
    bool heaped = heap.index1 != 0;
    mrhiResourceId b = Begin(device, buffer);
    CHECK(mrhiResource_Seal(device, b) == mrhi_success, "sealed");
    Finish(device);
    b = Begin(device, buffer);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = mrhi_passAsyncCompute;
    def.heap = heap;
    def.neverCull = true;
    mrhiPassId reader = {0};
    CHECK(mrhiAddPass(device, &def, &reader) == mrhi_success &&
              mrhiResource_Unseal(device, b) == mrhi_success,
          "unsealed after a pass");
    mrhiAccess write = Whole(b, mrhi_accessStorageReadWrite);
    mrhiPassId writer = AddPass(device, mrhi_passAsyncCompute, &write, false);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    Dispatch(device, reader, pipeline);
    Dispatch(device, writer, pipeline);
    Hook(device);
    Finish(device);
    const Seen* first = nullptr;
    const Seen* second = nullptr;
    (void)Committed(LANE_COMPUTE, 0, &first);
    (void)Committed(LANE_COMPUTE, 1, &second);
    CHECK(Committed(LANE_COMPUTE, UINT32_MAX, nullptr) == (heaped ? 2 : 1),
          "a second command buffer only after a pass with a heap");
    CHECK(!heaped || (second != nullptr && Encoded(first) > 0 && Encoded(second) > 0 &&
                      LaneWaitsFor(second, first)),
          "the write in the second, which waits for the first");
    Unhook();
}

// Runs a frame of one graphics pass and gives whether the command buffer it
// is in waits for its queue's work at its start.
static bool WaitsAlone(mrhiDevice* device, mrhiPassId pass, mrhiComputePipelineId pipeline)
{
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    if (pass.index1 != 0)
    {
        Dispatch(device, pass, pipeline);
    }
    Hook(device);
    Finish(device);
    const Seen* seen = Working(LANE_GRAPHICS);
    bool waits = WaitsForOwn(seen);
    CHECK((seen != nullptr) == (pass.index1 != 0) && SignalsLast(), "the pass's command buffer");
    Unhook();
    return waits;
}

static mrhiPassId AddHeaped(mrhiDevice* device, mrhiHeapId heap)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.heap = heap;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass naming a heap");
    return pass;
}

// Frames on the graphics queue between which Metal may see no hazard: a
// write that a pass naming a heap follows once a frame sealed the buffer,
// and a write of the buffer, unsealed, after that pass. Each waits at its
// start for its own queue.
static void CheckHeapFrames(mrhiDevice* device, mrhiBufferId buffer, mrhiComputePipelineId pipeline,
                            mrhiHeapId heap)
{
    mrhiResourceId b = Begin(device, buffer);
    mrhiAccess write = Whole(b, mrhi_accessStorageReadWrite);
    mrhiPassId writer = AddPass(device, mrhi_passGraphics, &write, false);
    CHECK(mrhiResource_Seal(device, b) == mrhi_success, "sealed");
    CHECK(!WaitsAlone(device, writer, pipeline), "the write waits for nothing");
    for (uint32_t after = 1; after <= 3; ++after)
    {
        (void)Begin(device, buffer);
        bool waits = WaitsAlone(device, AddHeaped(device, heap), pipeline);
        CHECK(waits == (after < 3), "a pass naming a heap waits for the frame that sealed, until "
                                    "as many frames later as may run");
    }
    b = Begin(device, buffer);
    write = Whole(b, mrhi_accessStorageReadWrite);
    CHECK(mrhiResource_Unseal(device, b) == mrhi_success, "unsealed");
    writer = AddPass(device, mrhi_passGraphics, &write, false);
    CHECK(WaitsAlone(device, writer, pipeline), "the write waits for what may have read it");
}

// Runs a frame of a pass timed by two queries, which a second pass of it may
// resolve, on the graphics queue, and gives the timed pass's command buffer.
static const Seen* RunTimed(mrhiDevice* device, mrhiBufferId buffer, mrhiQuerySetId times,
                            bool resolves, mrhiComputePipelineId pipeline)
{
    (void)Begin(device, buffer);
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    def.timestampQuerySet = times;
    def.timestampBegin = 0;
    def.timestampEnd = 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a timed pass");
    mrhiBufferDef resultsDef = mrhiDefaultBufferDef();
    resultsDef.size = 16;
    mrhiResourceId results = {0};
    CHECK(mrhiDeclareBuffer(device, &resultsDef, &results) == mrhi_success, "for the times");
    const mrhiAccess access = Whole(results, mrhi_accessQueryResolve);
    const mrhiPassId resolve =
        resolves ? AddPass(device, mrhi_passGraphics, &access, false) : (mrhiPassId){0};
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    Dispatch(device, pass, pipeline);
    CHECK(!resolves ||
              (mrhiPass_Begin(device, resolve) == mrhi_success &&
               mrhiPass_ResolveQueries(device, resolve, times, 0, 2, results, 0) == mrhi_success &&
               mrhiPass_End(device, resolve) == mrhi_success),
          "resolved");
    Hook(device);
    Finish(device);
    const Seen* seen = Working(LANE_GRAPHICS);
    CHECK(seen != nullptr && SignalsLast(), "the pass's command buffer");
    Unhook();
    return seen;
}

// Frames of a pass timed by the same queries, on the graphics queue: Metal
// tracks no timestamp set, so each waits at its start for the one before, which
// wrote it. Where that one resolved its times, no sample of it is left to come;
// where it did not, a late one could land in a query written again.
static void CheckTimedFrames(mrhiDevice* device, mrhiBufferId buffer,
                             mrhiComputePipelineId pipeline)
{
    mrhiQuerySetDef queries = mrhiDefaultQuerySetDef();
    queries.kind = mrhi_queryTimestamp;
    queries.count = 2;
    mrhiQuerySetId times = {0};
    CHECK(mrhiCreateQuerySet(device, &queries, &times) == mrhi_success, "a timestamp set");
    static const bool kResolves[5] = {false, false, true, false, false};
    uint64_t signalled = 0;
    for (uint32_t frame = 0; frame < 5; ++frame)
    {
        const Seen* seen = RunTimed(device, buffer, times, kResolves[frame], pipeline);
        CHECK(WaitsForOwn(seen) == (frame > 0),
              "a timed pass waits for the frame before that wrote its set");
        const bool late = frame > 0 && !kResolves[frame - 1];
        CHECK(WaitsForSamples(seen, late ? signalled : 0) == late,
              "a timed pass waits for the samples of the frame before that it did not resolve");
        signalled = seen != nullptr ? seen->signal : 0;
    }
    CHECK(mrhiDestroyQuerySet(device, times) == mrhi_success, "the set ended");
}

// Runs a frame of passes that clear a target each, none for a frame that
// draws nothing.
static void RunTargets(mrhiDevice* device, mrhiBufferId buffer, uint32_t count,
                       mrhiComputePipelineId pipeline)
{
    (void)Begin(device, buffer);
    mrhiPassId passes[4] = {{0}};
    for (uint32_t i = 0; i < count; ++i)
    {
        mrhiTextureDef texture = mrhiDefaultTextureDef();
        texture.format = mrhi_formatRgba8Unorm;
        texture.width = 4;
        texture.height = 4;
        mrhiResourceId target = {0};
        CHECK(mrhiDeclareTexture(device, &texture, &target) == mrhi_success, "a target");
        mrhiPassDef def = mrhiDefaultPassDef();
        def.neverCull = true;
        def.colorTargets[0] = (mrhiColorTarget){.resource = target, .load = mrhi_loadClear};
        def.colorTargetCount = 1;
        CHECK(mrhiAddPass(device, &def, &passes[i]) == mrhi_success, "a pass with a target");
    }
    mrhiPassId last = AddPass(device, mrhi_passGraphics, nullptr, false);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    for (uint32_t i = 0; i < count; ++i)
    {
        CHECK(mrhiPass_Begin(device, passes[i]) == mrhi_success &&
                  mrhiPass_End(device, passes[i]) == mrhi_success,
              "cleared");
    }
    Dispatch(device, last, pipeline);
    Finish(device);
}

// The vertices of a frame's passes wait for those of the last pass with
// targets before the frame, and for nothing else: a frame updates the fence
// once, in its last such pass, after the vertices.
static void CheckTurn(mrhiDevice* device, mrhiBufferId buffer, mrhiComputePipelineId pipeline)
{
    RunTargets(device, buffer, 1, pipeline);
    Hook(device);
    RunTargets(device, buffer, 3, pipeline);
    RunTargets(device, buffer, 0, pipeline);
    RunTargets(device, buffer, 1, pipeline);
    // Three waits and an update, then a wait and an update.
    const bool waits[] = {true, true, true, false, true, false};
    CHECK(s_fencedCount == 6, "a wait in each pass with targets, an update in each frame");
    for (uint32_t i = 0; i < s_fencedCount && i < 6; ++i)
    {
        CHECK(s_fenced[i].waits == waits[i] && s_fenced[i].stages == MTLRenderStageVertex &&
                  s_fenced[i].fence == s_fenced[0].fence,
              "the vertices of one frame after those of the frame before");
    }
    CHECK(s_fencedCount == 6 && s_fenced[3].encoder == s_fenced[2].encoder,
          "the frame's last pass with targets updates");
    Unhook();
}

// Two passes on two queues, each in a frame of its own, with frames of
// nothing between: the first's class, the other's, what each does with a
// buffer, whether it is the same one, the frames between, whether the pass of
// a frame between reads the buffer in the graphics class, and whether the
// second has to wait for the first.
typedef struct Apart
{
    mrhiPassClass first;
    mrhiPassClass second;
    mrhiAccessKind did;
    mrhiAccessKind does;
    bool same;
    uint32_t between;
    bool read;
    bool waits;
} Apart;

#define GRAPHICS mrhi_passGraphics
#define COMPUTE  mrhi_passAsyncCompute
#define WRITES   mrhi_accessStorageReadWrite
#define READS    mrhi_accessStorageRead

static const Apart kApart[] = {
    {GRAPHICS, COMPUTE, WRITES, READS, true, 0, false, true},
    {GRAPHICS, COMPUTE, READS, WRITES, true, 0, false, true},
    {GRAPHICS, COMPUTE, WRITES, WRITES, true, 0, false, true},
    {GRAPHICS, COMPUTE, READS, READS, true, 0, false, false},
    {GRAPHICS, COMPUTE, WRITES, WRITES, false, 0, false, false},
    {COMPUTE, GRAPHICS, WRITES, READS, true, 0, false, true},
    {COMPUTE, GRAPHICS, READS, WRITES, true, 0, false, true},
    {COMPUTE, GRAPHICS, WRITES, WRITES, true, 0, false, true},
    {COMPUTE, GRAPHICS, READS, READS, true, 0, false, false},
    {COMPUTE, GRAPHICS, WRITES, WRITES, false, 0, false, false},
    // A frame that runs beside one two before it follows it as well.
    {GRAPHICS, COMPUTE, WRITES, READS, true, 1, false, true},
    {COMPUTE, GRAPHICS, READS, WRITES, true, 1, false, true},
    {COMPUTE, GRAPHICS, WRITES, READS, false, 1, false, false},
    // What the frame between does with the buffer hides nothing before it.
    {GRAPHICS, COMPUTE, WRITES, READS, true, 1, true, true},
    // A copy into a buffer writes it.
    {GRAPHICS, COMPUTE, mrhi_accessCopyDestination, READS, true, 0, false, true},
    {COMPUTE, GRAPHICS, mrhi_accessCopyDestination, READS, true, 0, false, true},
};

// Runs a frame of nothing, or of a pass that dispatches and does something
// with a buffer.
static void RunApart(mrhiDevice* device, const mrhiBufferId* buffer, mrhiPassClass passClass,
                     mrhiAccessKind kind, mrhiComputePipelineId pipeline)
{
    if (buffer == nullptr)
    {
        mrhiFrameDef frame = mrhiDefaultFrameDef();
        CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "a frame of nothing");
        Finish(device);
        return;
    }
    mrhiAccess access = Whole(Begin(device, *buffer), kind);
    mrhiPassId pass = AddPass(device, passClass, &access, false);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    Dispatch(device, pass, pipeline);
    Finish(device);
}

// A queue waits for the other's work of an earlier frame only where that
// used what its own pass writes, or wrote what it reads.
static void CheckApart(mrhiDevice* device, mrhiBufferId buffer, mrhiComputePipelineId pipeline)
{
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = sizeof(kWords);
    def.usage = mrhi_bufferStorage | mrhi_bufferCopyDestination;
    mrhiBufferId other = {0};
    CHECK(mrhiCreateBuffer(device, &def, &other) == mrhi_success, "another buffer");
    // Its first use fills it with zeros.
    RunApart(device, &other, GRAPHICS, WRITES, pipeline);
    for (size_t i = 0; i < sizeof(kApart) / sizeof(kApart[0]); ++i)
    {
        const Apart* apart = &kApart[i];
        RunNothing(device);
        Hook(device);
        RunApart(device, &buffer, apart->first, apart->did, pipeline);
        for (uint32_t frame = 0; frame < apart->between; ++frame)
        {
            RunApart(device, apart->read ? &buffer : nullptr, GRAPHICS, READS, pipeline);
        }
        RunApart(device, apart->same ? &buffer : &other, apart->second, apart->does, pipeline);
        const Seen* first = Working(apart->first == COMPUTE ? LANE_COMPUTE : LANE_GRAPHICS);
        const Seen* second = Working(apart->second == COMPUTE ? LANE_COMPUTE : LANE_GRAPHICS);
        bool waits = LaneWaitsFor(second, first);
        if (waits != apart->waits)
        {
            printf("case %zu\n", i);
        }
        CHECK(first != nullptr && second != nullptr && waits == apart->waits,
              "the second waits for the first where they share what one writes");
        Unhook();
    }
    CHECK(mrhiDestroyBuffer(device, other) == mrhi_success, "the other buffer ended");
}

// What two passes share that neither declares: a timestamp set both write; a
// buffer the first writes and its frame seals, which the second's shaders may
// read through a heap; the same after the first named the heap, unsealed and
// written; and that where a frame between unseals and only reads.
typedef enum Unseen
{
    UNSEEN_TIMES,
    UNSEEN_SEALED,
    UNSEEN_UNSEALED,
    UNSEEN_LATER,
} Unseen;

// Runs one of the two passes in a frame of its own.
static void RunUnseen(mrhiDevice* device, Unseen shares, bool second, mrhiPassClass passClass,
                      mrhiBufferId buffer, mrhiQuerySetId set, mrhiHeapId heap,
                      mrhiComputePipelineId pipeline)
{
    mrhiResourceId b = Begin(device, buffer);
    mrhiAccess access = Whole(b, WRITES);
    bool writes = second ? shares >= UNSEEN_UNSEALED : shares == UNSEEN_SEALED;
    if (shares == UNSEEN_UNSEALED && second)
    {
        CHECK(mrhiResource_Unseal(device, b) == mrhi_success, "unsealed");
    }
    mrhiPassDef def = mrhiDefaultPassDef();
    def.passClass = passClass;
    def.neverCull = true;
    if (shares == UNSEEN_TIMES)
    {
        def.timestampQuerySet = set;
        def.timestampBegin = 0;
        def.timestampEnd = 1;
    }
    else if (!writes)
    {
        def.heap = heap;
    }
    def.accesses = &access;
    def.accessCount = writes ? 1 : 0;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    if (shares == UNSEEN_SEALED && !second)
    {
        CHECK(mrhiResource_Seal(device, b) == mrhi_success, "sealed");
    }
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    Dispatch(device, pass, pipeline);
    Finish(device);
}

// Whether the second pass's queue waits for the first's, on the other one.
static bool WaitsUnseen(mrhiDevice* device, Unseen shares, mrhiPassClass first, mrhiBufferId buffer,
                        mrhiQuerySetId set, mrhiHeapId heap, mrhiComputePipelineId pipeline)
{
    RunNothing(device);
    Hook(device);
    RunUnseen(device, shares, false, first, buffer, set, heap, pipeline);
    RunUnseen(device, shares, true, first == COMPUTE ? GRAPHICS : COMPUTE, buffer, set, heap,
              pipeline);
    const Seen* before = Working(first == COMPUTE ? LANE_COMPUTE : LANE_GRAPHICS);
    const Seen* after = Working(first == COMPUTE ? LANE_GRAPHICS : LANE_COMPUTE);
    CHECK(before != nullptr && after != nullptr, "a pass on each queue");
    bool waits = LaneWaitsFor(after, before) &&
                 (shares != UNSEEN_TIMES || WaitsForSamples(after, before->signal));
    Unhook();
    return waits;
}

// Whether a write waits for a pass that may have read the buffer sealed, by
// itself, where another frame's graphics pass took it out of that state and
// names it without binding it: on another queue than the first pass, and on
// the same, where Metal sees no hazard either. The first pass is in a frame
// before that one, or with it, and a frame that only reads comes between.
static bool WaitsLater(mrhiDevice* device, mrhiPassClass first, mrhiPassClass second, bool with,
                       mrhiBufferId buffer, mrhiHeapId heap, mrhiComputePipelineId pipeline)
{
    // Sealed, by a write that has finished long before.
    RunUnseen(device, UNSEEN_SEALED, false, GRAPHICS, buffer, (mrhiQuerySetId){0}, heap, pipeline);
    RunNothing(device);
    Hook(device);
    if (!with)
    {
        RunUnseen(device, UNSEEN_LATER, false, first, buffer, (mrhiQuerySetId){0}, heap, pipeline);
    }
    mrhiResourceId b = Begin(device, buffer);
    mrhiPassId reader = {0};
    if (with)
    {
        mrhiPassDef def = mrhiDefaultPassDef();
        def.passClass = first;
        def.neverCull = true;
        def.heap = heap;
        CHECK(mrhiAddPass(device, &def, &reader) == mrhi_success, "a pass naming a heap");
    }
    CHECK(mrhiResource_Unseal(device, b) == mrhi_success, "unsealed");
    mrhiAccess read = Whole(b, READS);
    mrhiPassId pass = AddPass(device, GRAPHICS, &read, false);
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "the frame compiled");
    if (with)
    {
        Dispatch(device, reader, pipeline);
    }
    Dispatch(device, pass, pipeline);
    Finish(device);
    if (with)
    {
        RunApart(device, &buffer, GRAPHICS, READS, pipeline);
    }
    RunUnseen(device, UNSEEN_LATER, true, second, buffer, (mrhiQuerySetId){0}, heap, pipeline);
    const Seen* before = Working(first == COMPUTE ? LANE_COMPUTE : LANE_GRAPHICS);
    // The writing frame's own command buffer, the last that did work.
    const Seen* after = nullptr;
    int lane = second == COMPUTE ? LANE_COMPUTE : LANE_GRAPHICS;
    for (uint32_t n = 0; n < Committed(lane, UINT32_MAX, nullptr); ++n)
    {
        const Seen* seen = nullptr;
        (void)Committed(lane, n, &seen);
        after = Encoded(seen) > 0 ? seen : after;
    }
    bool waits =
        before != nullptr && after != nullptr && before != after && LaneWaitsFor(after, before);
    Unhook();
    return waits;
}

// What no access names is waited for between the queues as well.
static void CheckUnseenApart(mrhiDevice* device, mrhiBufferId buffer, bool timestamps,
                             mrhiHeapId heap, mrhiComputePipelineId pipeline)
{
    const mrhiPassClass classes[2] = {GRAPHICS, COMPUTE};
    mrhiQuerySetDef def = mrhiDefaultQuerySetDef();
    def.count = 2;
    mrhiQuerySetId times = {0};
    def.kind = mrhi_queryTimestamp;
    CHECK(!timestamps || mrhiCreateQuerySet(device, &def, &times) == mrhi_success,
          "a timestamp set");
    for (int i = 0; i < 2; ++i)
    {
        CHECK(!timestamps ||
                  WaitsUnseen(device, UNSEEN_TIMES, classes[i], buffer, times, heap, pipeline),
              "a timed pass waits for the other queue's that wrote its set");
        if (heap.index1 != 0)
        {
            CHECK(WaitsUnseen(device, UNSEEN_SEALED, classes[i], buffer, times, heap, pipeline),
                  "a pass naming a heap waits for the other queue's write that was sealed");
            CHECK(WaitsUnseen(device, UNSEEN_UNSEALED, classes[i], buffer, times, heap, pipeline),
                  "a write waits for the other queue's pass that may have read it sealed");
            for (int j = 0; j < 2; ++j)
            {
                CHECK(WaitsLater(device, classes[i], classes[j], false, buffer, heap, pipeline) &&
                          WaitsLater(device, classes[i], classes[j], true, buffer, heap, pipeline),
                      "a write waits for a pass that may have read it sealed two frames before");
            }
        }
    }
    CHECK(!timestamps || mrhiDestroyQuerySet(device, times) == mrhi_success, "the set ended");
}

static void CheckDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiFeatures features;
    CHECK(mrhiAdapter_GetFeatures(instance, adapter, &features) == mrhi_success, "the features");
    def.features.bindlessSampling = features.bindlessSampling;
    def.features.timestampQuery = features.timestampQuery;
    def.limits.heapSize = features.bindlessSampling ? 16 : 0;
    def.label = LABEL;
    def.labelLength = strlen(LABEL);
    mrhiDevice* device = nullptr;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    if (device == nullptr)
    {
        return;
    }
    mrhiShaderId shader = {0};
    mrhiComputePipelineId pipeline = NoopPipeline(device, &shader);
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = sizeof(kWords);
    bufferDef.usage = mrhi_bufferStorage | mrhi_bufferCopySource | mrhi_bufferCopyDestination;
    mrhiBufferId buffer = {0};
    CHECK(mrhiCreateBuffer(device, &bufferDef, &buffer) == mrhi_success, "the buffer");
    CheckLanes(device, buffer, pipeline);
    CheckApart(device, buffer, pipeline);
    CheckGraphics(device, buffer);
    CheckNative(device, buffer);
    CheckCrossed(device);
    CheckTurn(device, buffer, pipeline);
    if (features.timestampQuery)
    {
        CheckTimedFrames(device, buffer, pipeline);
    }
    CheckUnseenApart(device, buffer, features.timestampQuery, (mrhiHeapId){0}, pipeline);
    if (features.bindlessSampling)
    {
        mrhiHeapDef heapDef = mrhiDefaultHeapDef();
        heapDef.entries = 16;
        heapDef.samplers = 0;
        mrhiHeapId heap = {0};
        CHECK(mrhiCreateHeap(device, &heapDef, &heap) == mrhi_success, "a heap");
        // Without a heap first, since a frame's passes follow the heaps that
        // the frames before it read.
        CheckUnsealed(device, buffer, pipeline, (mrhiHeapId){0});
        CheckUnsealed(device, buffer, pipeline, heap);
        CheckHeapFrames(device, buffer, pipeline, heap);
        CheckUnseenApart(device, buffer, features.timestampQuery, heap, pipeline);
        CHECK(mrhiDestroyHeap(device, heap) == mrhi_success, "the heap ended");
    }
    CHECK(mrhiDestroyBuffer(device, buffer) == mrhi_success &&
              mrhiDestroyComputePipeline(device, pipeline) == mrhi_success &&
              mrhiDestroyShader(device, shader) == mrhi_success,
          "the objects ended");
    mrhiDestroyDevice(device);
}

int main(void)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    bool found = instance != nullptr &&
                 mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
                 mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                 mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success &&
                 count >= 1;
    if (found)
    {
        CheckDevice(instance, adapter);
    }
    else
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_METAL");
        CHECK(required == nullptr || required[0] == '\0', "Metal where required");
        printf("skip: no Metal adapter\n");
    }
    mrhiDestroyInstance(instance);
    return s_failures == 0 ? 0 : 1;
}
