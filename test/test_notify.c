// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Request ids: never zero, even when the counter wraps, on the instance
// and on a device, where frames given ids before the wrap are still
// waited on and still end first; and the number a frame's ids carry, which
// wraps the same way.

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

// Submits a frame of one pass that writes the buffer, imported twice, and
// returns the frame's id of the buffer and of the pass.
static mrhiResourceId Written(mrhiDevice* device, mrhiBufferId buffer, mrhiPassId* passOut)
{
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "begun");
    mrhiResourceId id;
    mrhiResourceId again;
    CHECK(mrhiImportBuffer(device, buffer, &id) == mrhi_success && id.index1 == 1,
          "imported anew in each frame");
    CHECK(mrhiImportBuffer(device, buffer, &again) == mrhi_success && again.index1 == 1 &&
              again.generation == id.generation,
          "once a frame");
    mrhiAccess access = {
        .resource = id,
        .kind = mrhi_accessStorageWrite,
        .range = {.mipCount = MRHI_REMAINING, .layerCount = MRHI_REMAINING},
    };
    mrhiPassDef def = mrhiDefaultPassDef();
    def.accesses = &access;
    def.accessCount = 1;
    def.neverCull = true;
    mrhiResourcePlan plan;
    mrhiRequestId token;
    CHECK(mrhiAddPass(device, &def, passOut) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiResource_GetPlan(device, id, &plan) == mrhi_success &&
              plan.lastPass.index1 == passOut->index1 &&
              plan.lastPass.generation == passOut->generation,
          "planned");
    CHECK(mrhiPass_Begin(device, *passOut) == mrhi_success &&
              mrhiPass_End(device, *passOut) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success &&
              mrhiRequest_WaitFrame(device, token, 1) == mrhi_success,
          "run");
    return id;
}

// The number a frame's ids carry, across its wrap: the frame after
// UINT32_MAX takes 1, never the null id's zero; an object imported before
// the wrap is imported anew; and the ids of the frame before are stale.
static void TestFramesWrap(void)
{
    ResetAdapter();
    mrhiDevice* device = OpenWith(mrhiDefaultDeviceDef(), true);
    mrhiBufferDef def = mrhiDefaultBufferDef();
    def.size = 256;
    def.usage = mrhi_bufferStorage;
    mrhiBufferId buffer;
    CHECK(mrhiCreateBuffer(device, &def, &buffer) == mrhi_success, "a device buffer");
    device->frameSerial = UINT32_MAX - 1;
    mrhiPassId lastPass;
    mrhiResourceId last = Written(device, buffer, &lastPass);
    CHECK(last.generation == UINT32_MAX && lastPass.generation == UINT32_MAX, "the last number");
    mrhiPassId pass;
    mrhiResourceId first = Written(device, buffer, &pass);
    CHECK(first.generation == 1 && pass.generation == 1, "zero is skipped");
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success, "begun");
    CHECK(mrhiImportBuffer(device, buffer, &first) == mrhi_success && first.generation == 2,
          "the next frame");
    CHECK(mrhiDevice_CompileFrame(device) == mrhi_success, "compiled");
    mrhiResourcePlan plan;
    mrhiPassPlan passPlan;
    CHECK(mrhiResource_GetPlan(device, last, &plan) == mrhi_errorStale &&
              mrhiPass_GetPlan(device, lastPass, &passPlan) == mrhi_errorStale,
          "ids from before the wrap");
    CHECK(mrhiResource_GetPlan(device, (mrhiResourceId){1, 0}, &plan) == mrhi_errorStale,
          "a null generation");
    CHECK(mrhiDevice_DropFrame(device) == mrhi_success, "dropped");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "none is misuse");
    Close(device);
}

int main(void)
{
    TestRequestIdsSkipZero();
    TestDeviceRequestsWrap();
    TestFramesWrap();
    return s_failures == 0 ? 0 : 1;
}
