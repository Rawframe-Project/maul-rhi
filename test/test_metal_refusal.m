// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Metal refusing a part of a device as it opens, each part in turn: the
// suite swaps one method of the MTLDevice's class at a time, in this
// process, for one that answers nil. The device does not open, and the
// instance tells which part it was, so that a refused program is never taken
// for want of memory; a device opened afterwards tells of nothing. Skipped
// where there is no Metal adapter, unless MAUL_RHI_REQUIRE_METAL is set.

#include "test_harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"

#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

static id NoObject(id self, SEL name)
{
    (void)self;
    (void)name;
    return nil;
}

static id NoPipeline(id self, SEL name, id<MTLFunction> function, NSError** error)
{
    (void)self;
    (void)name;
    (void)function;
    (void)error;
    return nil;
}

static id NoState(id self, SEL name, MTLDepthStencilDescriptor* descriptor)
{
    (void)self;
    (void)name;
    (void)descriptor;
    return nil;
}

static id NoBuffer(id self, SEL name, NSUInteger length, MTLResourceOptions options)
{
    (void)self;
    (void)name;
    (void)length;
    (void)options;
    return nil;
}

// Opens a device, which fails for want of a part, or opens for none.
static void CheckOpening(mrhiInstance* instance, mrhiAdapterId adapter, mrhiRefusedPart part)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request;
    mrhiResult status = mrhiCreateDevice(instance, &def, &device, &request);
    mrhiDeviceRefusal told;
    CHECK(mrhiInstance_GetDeviceRefusal(instance, &told) == mrhi_success && told.result == status,
          "how it ended");
    if (told.part != part || (told.size > 0) != (part == mrhi_refusedMemory))
    {
        printf("part %d of size %llu, not %d\n", (int)told.part, (unsigned long long)told.size,
               (int)part);
        CHECK(false, "the part that was refused");
    }
    CHECK((status == mrhi_success) == (part == mrhi_refusedNone) &&
              (device != nullptr) == (part == mrhi_refusedNone),
          "no device where one was refused");
    mrhiInstanceNotification record;
    CHECK(device == nullptr || (mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
                                record.outcome == mrhi_success),
          "ready where it opened");
    mrhiDestroyDevice(device);
}

static void Run(mrhiInstance* instance, mrhiAdapterId adapter)
{
    const struct
    {
        SEL name;
        IMP refusing;
        mrhiRefusedPart part;
    } refusals[] = {
        {@selector(newCommandQueue), (IMP)NoObject, mrhi_refusedQueue},
        {@selector(newSharedEvent), (IMP)NoObject, mrhi_refusedQueue},
        {@selector(newFence), (IMP)NoObject, mrhi_refusedQueue},
        {@selector(newDepthStencilStateWithDescriptor:), (IMP)NoState, mrhi_refusedProgram},
        {@selector(newComputePipelineStateWithFunction:error:), (IMP)NoPipeline,
         mrhi_refusedProgram},
        {@selector(newBufferWithLength:options:), (IMP)NoBuffer, mrhi_refusedMemory},
    };
    id<MTLDevice> native = MTLCreateSystemDefaultDevice();
    Class class_ = object_getClass(native);
    for (size_t i = 0; i < sizeof(refusals) / sizeof(refusals[0]); ++i)
    {
        Method method = class_getInstanceMethod(class_, refusals[i].name);
        CHECK(method != nullptr, "the device's method");
        if (method != nullptr)
        {
            IMP was = method_setImplementation(method, refusals[i].refusing);
            CheckOpening(instance, adapter, refusals[i].part);
            method_setImplementation(method, was);
        }
    }
    [native release];
    CheckOpening(instance, adapter, mrhi_refusedNone);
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
        @autoreleasepool
        {
            Run(instance, adapter);
        }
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
