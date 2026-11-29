// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Present times: a request on a surface image of the open frame, given
// its frame's token when the frame is submitted, answered by the driver
// once the frame has finished, often a few frames later, and taken out
// once by the program. Records are found by scanning, the presentTimings
// budget being small, and each owed answer holds its room in the queue.

#include "device_core.h"
#include "invariant.h"
#include "outputs.h"

#include "generated/out_copies.h"

// Driver answers moved at a time.
#define TIMES_BATCH 8

// A free record, or NULL.
static mrhiPresentTimeRecord* FreeRecord(mrhiDevice* device)
{
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        if (device->presentTimes[i].state == mrhiPresentTimeFree)
        {
            return &device->presentTimes[i];
        }
    }
    return nullptr;
}

mrhiResult mrhiResource_RequestPresentTime(mrhiDevice* device, mrhiResourceId resource,
                                           mrhiRequestId* requestOut)
{
    if (requestOut != nullptr)
    {
        *requestOut = (mrhiRequestId){0};
    }
    if (device == nullptr)
    {
        return mrhi_errorInvalid;
    }
    if (device->allocatorGuard.busy)
    {
        return mrhiDeviceBusy(device);
    }
    if (requestOut == nullptr)
    {
        return mrhiDeviceMisuse(device, mrhi_diagnosticNullArgument);
    }
    if (!device->features.presentTiming)
    {
        return mrhi_errorUnsupported;
    }
    if (!device->frameOpen || device->frameCompiled)
    {
        return mrhi_errorState;
    }
    uint32_t index1 = mrhiFindFrameResource(device, resource);
    if (index1 == 0)
    {
        return mrhi_errorStale;
    }
    mrhiFrameResource* found = &device->frameResources[index1 - 1];
    if (found->kind != mrhiSurfaceImage || found->timed)
    {
        return mrhiDeviceMisuse(device, mrhi_diagnosticPresentTimeRequest);
    }
    mrhiPresentTimeRecord* record = FreeRecord(device);
    if (record == nullptr)
    {
        return mrhiDeviceFull(device, mrhi_diagnosticPresentTimings);
    }
    // Room for its answer and its frame's.
    if (mrhiAnswerRoom(device) < 2)
    {
        return mrhiDeviceFull(device, mrhi_diagnosticNotifications);
    }
    *record = (mrhiPresentTimeRecord){
        .request = ++device->lastRequest,
        .state = mrhiPresentTimeRequested,
        .resource = index1,
    };
    ++device->presentTimesOwed;
    found->timed = true;
    *requestOut = (mrhiRequestId){record->request, 1};
    return mrhi_success;
}

void mrhiDropPresentTimes(mrhiDevice* device)
{
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        mrhiPresentTimeRecord* record = &device->presentTimes[i];
        if (record->state == mrhiPresentTimeRequested)
        {
            record->state = mrhiPresentTimeFree;
            --device->presentTimesOwed;
        }
    }
}

void mrhiSubmitPresentTimes(mrhiDevice* device, uint32_t token)
{
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        mrhiPresentTimeRecord* record = &device->presentTimes[i];
        if (record->state == mrhiPresentTimeRequested)
        {
            record->state = mrhiPresentTimeSubmitted;
            record->token = token;
        }
    }
}

// Answers a record and queues its answer, whose room it held.
static void Answer(mrhiDevice* device, mrhiPresentTimeRecord* record, mrhiResult outcome,
                   mrhiPresentTime time)
{
    MRHI_ASSERT(record->state == mrhiPresentTimeSubmitted && device->presentTimesOwed > 0);
    record->state = mrhiPresentTimeAnswered;
    record->outcome = outcome;
    record->time = time;
    --device->presentTimesOwed;
    mrhiQueueAnswer(device, mrhi_devicePresentTimed, record->request, outcome);
}

bool mrhiPresentTimesSubmitted(const mrhiDevice* device)
{
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        if (device->presentTimes[i].state == mrhiPresentTimeSubmitted)
        {
            return true;
        }
    }
    return false;
}

void mrhiFailPresentTimes(mrhiDevice* device, uint32_t token, mrhiResult outcome)
{
    MRHI_ASSERT(outcome != mrhi_success);
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        mrhiPresentTimeRecord* record = &device->presentTimes[i];
        if (record->state == mrhiPresentTimeSubmitted && record->token == token)
        {
            Answer(device, record, outcome, (mrhiPresentTime){0});
        }
    }
}

void mrhiLosePresentTimes(mrhiDevice* device)
{
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        mrhiPresentTimeRecord* record = &device->presentTimes[i];
        if (record->state == mrhiPresentTimeSubmitted)
        {
            Answer(device, record, mrhi_errorDeviceLost, (mrhiPresentTime){0});
        }
    }
}

// The submitted record a driver's answer names, of a frame the core has
// seen finish: or NULL, for an answer it was never owed.
static mrhiPresentTimeRecord* Owed(mrhiDevice* device, const mrhiDriverPresentTime* answer)
{
    for (uint32_t i = 0; i < device->runningCount; ++i)
    {
        if (device->running[i] == answer->tag)
        {
            return nullptr;
        }
    }
    for (uint32_t i = 0; i < device->budgets.presentTimings; ++i)
    {
        mrhiPresentTimeRecord* record = &device->presentTimes[i];
        if (record->state == mrhiPresentTimeSubmitted && record->token == answer->tag &&
            record->resource == answer->resource)
        {
            return record;
        }
    }
    return nullptr;
}

// A driver's time as the program reads it: an outcome the contract
// names, and times only for an image shown.
static mrhiPresentTime Checked(mrhiPresentTime time)
{
    if (time.outcome != mrhi_presentShown)
    {
        mrhiPresentOutcome outcome =
            time.outcome == mrhi_presentSkipped ? mrhi_presentSkipped : mrhi_presentUnknown;
        return (mrhiPresentTime){.outcome = outcome};
    }
    return time;
}

void mrhiTakePresentTimes(mrhiDevice* device)
{
    if (!device->features.presentTiming)
    {
        return;
    }
    mrhiDriverPresentTime answers[TIMES_BATCH];
    size_t moved;
    while (device->state != mrhi_deviceLost && (moved = device->driver.vtable->presentTimes(
                                                    device->driver.self, answers, TIMES_BATCH)) > 0)
    {
        // A driver may claim more than the room it was given; the rest is
        // not there to read.
        moved = moved <= TIMES_BATCH ? moved : TIMES_BATCH;
        for (size_t i = 0; i < moved; ++i)
        {
            mrhiPresentTimeRecord* record = Owed(device, &answers[i]);
            // An answer never owed, or owed no more, is the driver's
            // mistake: the validation layer reports it, and the core drops
            // it.
            if (record != nullptr)
            {
                Answer(device, record, mrhi_success, Checked(answers[i].time));
            }
        }
    }
}

static mrhiResult Take(mrhiDevice* device, mrhiRequestId request, mrhiPresentTime* timeOut)
{
    if (device == nullptr)
    {
        return mrhi_errorInvalid;
    }
    if (timeOut == nullptr)
    {
        return mrhiDeviceMisuse(device, mrhi_diagnosticNullArgument);
    }
    mrhiPresentTimeRecord* record = nullptr;
    for (uint32_t i = 0; i < device->budgets.presentTimings && request.generation == 1; ++i)
    {
        mrhiPresentTimeRecord* candidate = &device->presentTimes[i];
        if (candidate->state != mrhiPresentTimeFree && candidate->request == request.index1)
        {
            record = candidate;
        }
    }
    if (record == nullptr)
    {
        return mrhi_errorStale;
    }
    if (record->state != mrhiPresentTimeAnswered)
    {
        return mrhi_errorState;
    }
    record->state = mrhiPresentTimeFree;
    if (record->outcome != mrhi_success)
    {
        return record->outcome;
    }
    mrhiOutPresentTime(timeOut, &record->time);
    return mrhi_success;
}

mrhiResult mrhiRequest_TakePresentTime(mrhiDevice* device, mrhiRequestId request,
                                       mrhiPresentTime* timeOut)
{
    // Refused as busy, it leaves the time: the call the allocator runs in
    // may be filling it.
    if (device != nullptr && device->allocatorGuard.busy)
    {
        return mrhiDeviceBusy(device);
    }
    mrhiResult status = Take(device, request, timeOut);
    if (status != mrhi_success)
    {
        mrhiClearOutput(timeOut, sizeof(*timeOut));
    }
    return status;
}
