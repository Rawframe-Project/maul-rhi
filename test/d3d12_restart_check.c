// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The library through a restart of the display device, as an update of its
// driver makes one in the middle of a game. One instance stays open
// throughout: afterwards it must find as many adapters as before and draw on
// each of them, and a device open meanwhile must go on or be lost. The
// restart is the caller's: this program only runs the command it is given,
// so that it never touches the screens of whoever starts it by mistake. The
// nightly run in ci.yml gives the one that restarts a CI machine's.
//
// usage: d3d12_restart_check <command>: exits 0 when all held, 1 when not, 2
// without a command.

#include "test_harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The longest a frame of no work may take.
#define FRAME_NS 10000000000u

static size_t Search(mrhiInstance* instance, mrhiAdapterId adapters[8])
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId searched = {0};
    mrhiInstanceNotification record;
    size_t count = 0;
    CHECK(mrhiInstance_RequestAdapters(instance, &request, &searched) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success &&
              mrhiInstance_GetAdapters(instance, adapters, 8, &count) == mrhi_success,
          "a search");
    return count < 8 ? count : 8;
}

// Opens a device on an adapter: how that ended, and the device if it did.
static mrhiResult Open(mrhiInstance* instance, mrhiAdapterId adapter, mrhiDevice** deviceOut)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    *deviceOut = nullptr;
    mrhiResult result = mrhiCreateDevice(instance, &def, deviceOut, &opened);
    if (result == mrhi_success)
    {
        result = mrhiInstance_TakeNotification(instance, &record);
        result = result == mrhi_success ? record.outcome : result;
    }
    return result;
}

// Runs a frame without passes to its end: what the device then says of it. A
// wait ends for a lost device too.
static mrhiResult Frame(mrhiDevice* device)
{
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiRequestId token = {0};
    mrhiResult result = mrhiDevice_BeginFrame(device, &frame);
    result = result == mrhi_success ? mrhiDevice_CompileFrame(device) : result;
    result = result == mrhi_success ? mrhiDevice_SubmitFrame(device, &token) : result;
    result = result == mrhi_success ? mrhiRequest_WaitFrame(device, token, FRAME_NS) : result;
    mrhiDeviceNotification record = {0};
    result = result == mrhi_success ? mrhiDevice_TakeNotification(device, &record) : result;
    return result == mrhi_success ? record.outcome : result;
}

// Finds the adapters and draws on each.
static size_t DrawOnAll(mrhiInstance* instance, const char* when, mrhiAdapterId adapters[8])
{
    size_t count = Search(instance, adapters);
    printf("%s: %zu adapters\n", when, count);
    for (size_t i = 0; i < count; ++i)
    {
        mrhiAdapterInfo info;
        CHECK(mrhiAdapter_GetInfo(instance, adapters[i], &info) == mrhi_success, "its name");
        mrhiDevice* device = nullptr;
        mrhiResult opened = Open(instance, adapters[i], &device);
        mrhiResult drawn = opened == mrhi_success ? Frame(device) : opened;
        printf("  %u.%u %.*s: opened %s, drew %s\n", adapters[i].index1, adapters[i].generation,
               (int)info.nameLength, info.name, mrhiGetResultName(opened),
               mrhiGetResultName(drawn));
        CHECK(opened == mrhi_success && drawn == mrhi_success, "a device that draws");
        mrhiDestroyDevice(device);
    }
    return count;
}

// Whether an adapter of before the restart is no longer listed: the restart
// did take the display device away.
static bool AnyGone(const mrhiAdapterId* before, size_t beforeCount, const mrhiAdapterId* after,
                    size_t afterCount)
{
    for (size_t i = 0; i < beforeCount; ++i)
    {
        bool listed = false;
        for (size_t k = 0; k < afterCount; ++k)
        {
            listed = listed || memcmp(&before[i], &after[k], sizeof(before[i])) == 0;
        }
        if (!listed)
        {
            return true;
        }
    }
    return false;
}

static void CheckRestart(mrhiInstance* instance, const char* command)
{
    mrhiAdapterId before[8];
    size_t count = DrawOnAll(instance, "before", before);
    CHECK(count > 0, "an adapter");
    mrhiDevice* lasting[8] = {nullptr};
    for (size_t i = 0; i < count; ++i)
    {
        CHECK(Open(instance, before[i], &lasting[i]) == mrhi_success, "a device to last");
    }
    (void)fflush(stdout);
    CHECK(system(command) == 0, "the restart");
    for (size_t i = 0; i < count; ++i)
    {
        mrhiResult drawn = lasting[i] != nullptr ? Frame(lasting[i]) : mrhi_errorInvalid;
        printf("the device open on %u.%u: %s\n", before[i].index1, before[i].generation,
               mrhiGetResultName(drawn));
        CHECK(drawn == mrhi_success || drawn == mrhi_errorDeviceLost, "it goes on or is lost");
        mrhiDestroyDevice(lasting[i]);
    }
    mrhiAdapterId after[8];
    size_t found = DrawOnAll(instance, "after", after);
    CHECK(found == count, "as many adapters as before");
    CHECK(AnyGone(before, count, after, found), "a restart that changed the adapters");
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        printf("usage: d3d12_restart_check <command that restarts the display device>\n");
        return 2;
    }
    const mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    if (instance != nullptr)
    {
        CheckRestart(instance, argv[1]);
        mrhiDestroyInstance(instance);
    }
    printf("restart check: %d failed\n", s_failures);
    return s_failures == 0 ? 0 : 1;
}
