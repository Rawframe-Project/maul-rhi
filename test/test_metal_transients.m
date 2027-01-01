// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The Metal driver's transients, seen from Metal's side: the suite counts
// the textures and buffers the device makes and the bytes of those alive,
// wrapping the two methods of its class in this process. Frames one after another make their
// transients once, frames that overlap once for each that runs, and one
// of another size its own; a frame that grew makes what grew alone; a size
// that comes back is found again, one unused for long, by a clock the suite
// stands in for, is not, and neither are the sets that only overlapping
// frames needed. Each frame's colors are read back, whatever its textures
// held before. The memory is purgeable from a frame's end on, whether or not
// the program asks, and what is kept beside a frame's own is bounded by its
// bytes. Skipped where there is no Metal adapter, unless
// MAUL_RHI_REQUIRE_METAL is set.

#include "host_clock.h"
#include "test_harness.h"
#include "transient_blocks.h"

#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/metal.h"
#include "maul-rhi/resources.h"

#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// The frames that may run at once, the targets a frame declares beside a
// buffer, and many frames.
#define FLIGHT  2
#define TARGETS 2
#define OWN     (TARGETS + 1)
#define LONG    12
#define WORDS   64
// The buffer's bytes: Metal puts a small one in memory it shares among
// several, which no state makes purgeable.
#define BYTES 65536

typedef id (*MakeTexture)(id, SEL, MTLTextureDescriptor*);
typedef id (*MakeBuffer)(id, SEL, NSUInteger, MTLResourceOptions);

// The host's clock, which the suite stands in for, so that it can tell the
// driver that a long time went by.
static uint64_t s_nowNs = 1000000000;

uint64_t mrhiHostNs(void)
{
    return s_nowNs;
}

// What the last target's side is longer by.
static uint32_t s_grown;

static id<MTLDevice> s_metal;
static MakeTexture s_makeTexture;
static MakeBuffer s_makeBuffer;
static uint32_t s_made;
// The first objects made, held by the suite.
static id<MTLResource> s_objects[OWN];

// The bytes of the counted objects that are alive.
static atomic_ullong s_alive;

// Goes with the object it is tied to, and takes its bytes off the count.
@interface Tied : NSObject
{
  @public
    NSUInteger bytes;
}
@end

@implementation Tied
- (void)dealloc
{
    atomic_fetch_sub(&s_alive, bytes);
    [super dealloc];
}
@end

static id Noted(id object)
{
    static char s_key;
    Tied* tied = [[Tied alloc] init];
    tied->bytes = [(id<MTLResource>)object allocatedSize];
    atomic_fetch_add(&s_alive, tied->bytes);
    objc_setAssociatedObject(object, &s_key, tied, OBJC_ASSOCIATION_RETAIN);
    [tied release];
    if (s_made < OWN)
    {
        s_objects[s_made] = [object retain];
    }
    ++s_made;
    return object;
}

static id CountTexture(id self, SEL name, MTLTextureDescriptor* descriptor)
{
    return Noted(s_makeTexture(self, name, descriptor));
}

// Counts the private buffers: the driver's own are shared.
static id CountBuffer(id self, SEL name, NSUInteger length, MTLResourceOptions options)
{
    id buffer = s_makeBuffer(self, name, length, options);
    return (options & MTLResourceStorageModeMask) == MTLResourceStorageModePrivate ? Noted(buffer)
                                                                                   : buffer;
}

// Puts a wrapper in a method's place: its own.
static IMP Wrap(id<MTLDevice> device, SEL name, IMP wrapper)
{
    Method method = class_getInstanceMethod(object_getClass(device), name);
    CHECK(method != nullptr, "the device's method");
    return method != nullptr ? method_setImplementation(method, wrapper) : nullptr;
}

static mrhiAccess Whole(mrhiResourceId resource, mrhiAccessKind kind)
{
    return (mrhiAccess){
        .resource = resource,
        .kind = kind,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
}

static mrhiPassId AddedPass(mrhiDevice* device, const mrhiAccess* accesses, uint32_t count)
{
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = accesses;
    def.accessCount = count;
    def.neverCull = true;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(device, &def, &pass) == mrhi_success, "a pass");
    return pass;
}

// A submitted frame, its reads and what they should give.
typedef struct Ran
{
    mrhiRequestId token;
    mrhiRequestId reads[OWN];
    uint32_t number;
    // The program's command buffer, which it keeps until the frame is done.
    id<MTLCommandBuffer> waiting;
} Ran;

// The program's command buffer that waits for the event to reach 1, or nil
// where the frame is to run at once.
static id<MTLCommandBuffer> Waiting(mrhiDevice* device, id<MTLSharedEvent> event)
{
    void* native = nullptr;
    void* queue = nullptr;
    CHECK(event == nil || mrhiDevice_GetMetalDevice(device, &native, &queue) == mrhi_success,
          "the device's queue");
    if (queue == nullptr)
    {
        return nil;
    }
    id<MTLCommandBuffer> commands = nil;
    @autoreleasepool
    {
        commands = [[(id<MTLCommandQueue>)queue commandBuffer] retain];
        [commands encodeWaitForEvent:event value:1];
    }
    return commands;
}

// Submits a frame that clears targets of a size and fills a buffer, each
// with the frame's own values, and reads them back. Held by an event, its
// last pass is a native one that waits for it, so the frame runs until the
// suite signals.
static Ran Submitted(mrhiDevice* device, uint32_t size, id<MTLSharedEvent> held)
{
    static uint32_t frames;
    Ran ran = {.number = ++frames % 256};
    mrhiFrameDef frameDef = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frameDef) == mrhi_success, "a frame");
    mrhiResourceId own[OWN] = {{0}};
    mrhiPassId clears[TARGETS] = {{0}};
    mrhiAccess reads[OWN];
    for (uint32_t i = 0; i < TARGETS; ++i)
    {
        mrhiTextureDef def = mrhiDefaultTextureDef();
        def.format = mrhi_formatRgba8Unorm;
        def.width = size + (i + 1 == TARGETS ? s_grown : 0);
        def.height = def.width;
        CHECK(mrhiDeclareTexture(device, &def, &own[i]) == mrhi_success, "a declared target");
        mrhiPassDef pass = mrhiDefaultPassDef();
        pass.colorTargets[0] = (mrhiColorTarget){
            .resource = own[i],
            .load = mrhi_loadClear,
            .clear = {(float)ran.number / 255.0f, (float)i, 1.0f, 1.0f},
        };
        pass.colorTargetCount = 1;
        CHECK(mrhiAddPass(device, &pass, &clears[i]) == mrhi_success, "a clearing pass");
        reads[i] = Whole(own[i], mrhi_accessCopySource);
    }
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = BYTES;
    CHECK(mrhiDeclareBuffer(device, &bufferDef, &own[TARGETS]) == mrhi_success,
          "a declared buffer");
    const mrhiAccess write = Whole(own[TARGETS], mrhi_accessCopyDestination);
    reads[TARGETS] = Whole(own[TARGETS], mrhi_accessCopySource);
    mrhiPassId filling = AddedPass(device, &write, 1);
    mrhiPassId reading = AddedPass(device, reads, OWN);
    id<MTLCommandBuffer> waiting = Waiting(device, held);
    mrhiPassDef nativeDef = mrhiDefaultPassDef();
    nativeDef.neverCull = true;
    nativeDef.native = true;
    mrhiPassId native = {0};
    CHECK(waiting == nil || mrhiAddPass(device, &nativeDef, &native) == mrhi_success,
          "a native pass");
    uint8_t bytes[WORDS];
    memset(bytes, (int)ran.number, sizeof(bytes));
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    for (uint32_t i = 0; i < TARGETS; ++i)
    {
        CHECK(mrhiPass_Begin(device, clears[i]) == mrhi_success &&
                  mrhiPass_End(device, clears[i]) == mrhi_success,
              "cleared");
    }
    CHECK(mrhiPass_Begin(device, filling) == mrhi_success &&
              mrhiPass_WriteBuffer(device, filling, own[TARGETS], 0, bytes, sizeof(bytes)) ==
                  mrhi_success &&
              mrhiPass_End(device, filling) == mrhi_success &&
              mrhiPass_Begin(device, reading) == mrhi_success,
          "filled");
    for (uint32_t i = 0; i < TARGETS; ++i)
    {
        const mrhiTextureCopy source = {.resource = own[i]};
        const mrhiExtent3d texel = {1, 1, 1};
        CHECK(mrhiPass_ReadTexture(device, reading, &source, &texel, &ran.reads[i]) == mrhi_success,
              "a texel read");
    }
    CHECK(mrhiPass_ReadBuffer(device, reading, own[TARGETS], 0, 4, &ran.reads[TARGETS]) ==
                  mrhi_success &&
              mrhiPass_End(device, reading) == mrhi_success,
          "read");
    CHECK(waiting == nil ||
              (mrhiPass_Begin(device, native) == mrhi_success &&
               mrhiPass_SetMetalCommands(device, native, (void*)waiting) == mrhi_success &&
               mrhiPass_End(device, native) == mrhi_success),
          "the native pass recorded");
    CHECK(mrhiDevice_SubmitFrame(device, &ran.token) == mrhi_success, "submitted");
    ran.waiting = waiting;
    return ran;
}

static void Finish(mrhiDevice* device, const Ran* ran)
{
    CHECK(mrhiRequest_WaitFrame(device, ran->token, UINT64_C(10000000000)) == mrhi_success,
          "the frame finished");
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(device, &record) == mrhi_success)
    {
        CHECK(record.outcome == mrhi_success, "an answer a success");
    }
    [ran->waiting release];
    uint8_t number = (uint8_t)ran->number;
    for (uint32_t i = 0; i < OWN; ++i)
    {
        const uint8_t color[4] = {number, i == 0 ? 0 : 255, 255, 255};
        const uint8_t words[4] = {number, number, number, number};
        uint8_t got[4] = {0};
        size_t taken = 0;
        CHECK(mrhiRequest_TakeReadback(device, ran->reads[i], got, sizeof(got), &taken) ==
                      mrhi_success &&
                  taken == sizeof(got) && memcmp(got, i < TARGETS ? color : words, 4) == 0,
              "this frame's contents");
    }
}

// Runs frames of a size, so many at once, and gives the objects made.
static uint32_t RunSome(mrhiDevice* device, uint32_t size, uint32_t frames, uint32_t overlap)
{
    uint32_t made = s_made;
    Ran running[FLIGHT];
    for (uint32_t i = 0; i < frames; ++i)
    {
        if (i >= overlap)
        {
            Finish(device, &running[(i - overlap) % FLIGHT]);
        }
        running[i % FLIGHT] = Submitted(device, size, nil);
    }
    for (uint32_t i = frames < overlap ? 0 : frames - overlap; i < frames; ++i)
    {
        Finish(device, &running[i % FLIGHT]);
    }
    return s_made - made;
}

// How many of the first frame's objects are in a purgeable state.
static uint32_t InState(MTLPurgeableState state)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < OWN; ++i)
    {
        count += [s_objects[i] setPurgeableState:MTLPurgeableStateKeepCurrent] == state ? 1 : 0;
    }
    return count;
}

// Between frames the system may take the memory back, during one it may
// not; and a frame after the system took it runs as any other.
static void CheckPurged(mrhiDevice* device)
{
    CHECK(RunSome(device, 64, 1, 1) == OWN, "the first frame makes its own");
    CHECK(InState(MTLPurgeableStateVolatile) == OWN, "purgeable between frames");
    id<MTLSharedEvent> event = [s_metal newSharedEvent];
    Ran ran = Submitted(device, 64, event);
    CHECK(InState(MTLPurgeableStateNonVolatile) == OWN, "and not while one runs");
    event.signaledValue = 1;
    // Without a call of the library: a program in the background makes none.
    // The held command buffer is the frame's last, and Metal's wait returns
    // once its completion handlers, the driver's among them, have run. The
    // last of the frame's handlers lets the memory go. That those of the two
    // command buffers before it on the queue have run by then too is what
    // Metal does, not what its reference says. What was found so far is
    // written out first, in case the wait never returns.
    (void)fflush(stdout);
    [ran.waiting waitUntilCompleted];
    CHECK(InState(MTLPurgeableStateVolatile) == OWN, "purgeable once the frame has finished");
    Finish(device, &ran);
    for (uint32_t i = 0; i < OWN; ++i)
    {
        (void)[s_objects[i] setPurgeableState:MTLPurgeableStateEmpty];
    }
    [event release];
    CHECK(RunSome(device, 64, 2, 1) == 0, "a purged set used again");
    for (uint32_t i = 0; i < OWN; ++i)
    {
        [s_objects[i] release];
    }
}

static void CheckKept(mrhiDevice* device)
{
    CHECK(RunSome(device, 64, 6, 1) == 0, "the frames after it make nothing");
    // Another set for a frame begun before the last has finished.
    CHECK(RunSome(device, 64, 6, FLIGHT) == OWN, "frames that overlap make one set more");
    CHECK(RunSome(device, 64, 6, FLIGHT) == 0, "and then nothing");
    CHECK(RunSome(device, 64, LONG, 1) == 0 && RunSome(device, 64, 6, FLIGHT) == 0,
          "nor after many that do not");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, 64, 1, 1) == 0, "one after another for long");
    CHECK(RunSome(device, 64, 6, FLIGHT) == OWN, "the set none used for long was let go");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, 64, 1, 1) == 0, "back to one set");
    CHECK(RunSome(device, 96, 1, 1) == TARGETS, "other targets, and the same buffer");
    CHECK(RunSome(device, 64, 1, 1) == 0 && RunSome(device, 96, 1, 1) == 0, "in turns, both kept");
    CHECK(RunSome(device, 96, LONG, 1) == 0 && RunSome(device, 64, 1, 1) == 0,
          "after many frames too");
    s_nowNs += 2 * MRHI_REST_NS;
    CHECK(RunSome(device, 96, 1, 1) == 0 && RunSome(device, 64, 1, 1) == TARGETS,
          "targets unused for long are gone");
    for (s_grown = 4; s_grown <= 60; s_grown += 8)
    {
        CHECK(RunSome(device, 64, 1, 1) == 1, "of a frame that grew, what grew alone");
    }
    s_grown = 0;
    // As while a window is dragged: another size each frame.
    s_nowNs += 2 * MRHI_REST_NS;
    (void)RunSome(device, 64, 1, 1);
    CHECK(RunSome(device, 64, 1, 1) == 0, "one size alone");
    unsigned long long before = atomic_load(&s_alive);
    (void)RunSome(device, 512, 1, 1);
    unsigned long long frame = atomic_load(&s_alive) - before;
    for (uint32_t i = 1; i < 6; ++i)
    {
        CHECK(RunSome(device, 512 + i * 16, 1, 1) == TARGETS, "each size its own");
    }
    // The bytes of the objects alive, not the device's allocated size, in
    // which the system may still count an object that is gone. A command
    // buffer may hold its objects a little past its frame's end.
    for (uint32_t i = 0; i < 2000 && atomic_load(&s_alive) >= before + 3 * frame; ++i)
    {
        usleep(1000); // hygiene: Metal's release, which no call waits for
    }
    unsigned long long alive = atomic_load(&s_alive);
    if (alive >= before + 3 * frame)
    {
        printf("bytes alive: %llu before, %llu more with a frame, %llu now; allocated: %llu\n",
               before, frame, alive, (unsigned long long)s_metal.currentAllocatedSize);
    }
    CHECK(alive < before + 3 * frame, "but not all of them kept: as much again as one frame uses");
}

// A view turned to a wall for a frame, at any moment of a minute and a half
// after one a little larger than those around it, which did not come again:
// whoever looks back finds everything as it was. The targets are large, as
// Metal gives small ones of any size the same bytes.
static void CheckGlance(mrhiDevice* device)
{
    const uint64_t step = MRHI_REST_NS / 12;
    for (uint32_t before = 0; before < 36; ++before)
    {
        s_nowNs += 4 * MRHI_REST_NS;
        (void)RunSome(device, 528, 1, 1);
        (void)RunSome(device, 512, 1, 1);
        for (uint32_t i = 0; i < before; ++i)
        {
            s_nowNs += step;
            CHECK(RunSome(device, 512, 1, 1) == 0, "nothing made again");
        }
        s_nowNs += step;
        (void)RunSome(device, 16, 1, 1);
        CHECK(RunSome(device, 512, 1, 1) == 0, "nor after a glance at a wall");
    }
}

static void CheckDevice(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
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
    id<MTLDevice> metal = MTLCreateSystemDefaultDevice();
    s_metal = metal;
    SEL texture = @selector(newTextureWithDescriptor:);
    SEL buffer = @selector(newBufferWithLength:options:);
    s_makeTexture = (MakeTexture)Wrap(metal, texture, (IMP)CountTexture);
    s_makeBuffer = (MakeBuffer)Wrap(metal, buffer, (IMP)CountBuffer);
    if (s_makeTexture != nullptr && s_makeBuffer != nullptr)
    {
        CheckPurged(device);
        CheckKept(device);
        CheckGlance(device);
    }
    (void)Wrap(metal, texture, (IMP)s_makeTexture);
    (void)Wrap(metal, buffer, (IMP)s_makeBuffer);
    [metal release];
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
