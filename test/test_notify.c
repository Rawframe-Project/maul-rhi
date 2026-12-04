// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Request ids: never zero, even when the counter wraps, on the instance
// and on a device, where frames given ids before the wrap are still
// waited on and still end first.

#include "device_core.h"
#include "instance_core.h"
#include "test_device_setup.h"

#include "maul-rhi/encoder.h"

static void TestRequestIdsSkipZero(void)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "the instance");
    instance->nextRequest = UINT32_MAX - 1;
    CHECK(mrhiNextRequest(instance) == UINT32_MAX, "the last id");
    CHECK(mrhiNextRequest(instance) == 1, "zero is skipped");
    mrhiDestroyInstance(instance);
}

// Submits a frame of one pass that does nothing.
static mrhiRequestId Submit(mrhiDevice* device)
{
    mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiPassDef def = mrhiDefaultPassDef();
    def.neverCull = true;
    mrhiPassId pass = {0};
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiAddPass(device, &def, &pass) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiPass_Begin(device, pass) == mrhi_success &&
              mrhiPass_End(device, pass) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "a frame");
    return token;
}

// A device's ids across the wrap: the frame after UINT32_MAX takes 1;
// the frame before it, still running, is waited on, not refused; and,
// submitted first, it is the one a wait for the next notification ends.
static void TestDeviceRequestsWrap(void)
{
    ResetAdapter();
    s_adapter.holdFrames = true;
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    device->lastRequest = UINT32_MAX - 1;
    mrhiRequestId last = Submit(device);
    mrhiRequestId wrapped = Submit(device);
    CHECK(last.index1 == UINT32_MAX && wrapped.index1 == 1, "zero is skipped");
    CHECK(mrhiRequest_WaitFrame(device, last, 0) == mrhi_timeout,
          "the frame before the wrap waited on");
    mrhiDeviceNotification record;
    CHECK(mrhiDevice_WaitNotification(device, 1) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.kind == mrhi_deviceFrameDone && record.request.index1 == UINT32_MAX,
          "the frame submitted first ends first");
    CHECK(mrhiRequest_WaitFrame(device, wrapped, 1) == mrhi_success &&
              mrhiDevice_TakeNotification(device, &record) == mrhi_success &&
              record.request.index1 == 1,
          "the frame after the wrap");
    CHECK(mrhiRequest_WaitFrame(device, (mrhiRequestId){0, 1}, 0) == mrhi_errorInvalid,
          "the null id refused after the wrap");
    Close(device);
}

int main(void)
{
    TestRequestIdsSkipZero();
    TestDeviceRequestsWrap();
    return s_failures == 0 ? 0 : 1;
}
