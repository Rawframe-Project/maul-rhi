// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Adapter searches in a browser, one for each power preference, and devices
// opened by them. The runner (web_runner.cjs --asked) compares what the
// page's navigator.gpu.requestAdapter was asked for.

#include "test_harness.h"
#include "web_sleep.h"

#include "maul-rhi/device.h"
#include "maul-rhi/instance.h"

// Waits up to ten seconds for the browser's answer.
static mrhiResult Answer(mrhiInstance* instance, mrhiInstanceNotification* record)
{
    mrhiResult taken = mrhi_empty;
    for (int waited = 0; taken == mrhi_empty && waited < 10000; ++waited)
    {
        mrhiWebSleep();
        taken = mrhiInstance_TakeNotification(instance, record);
    }
    return taken == mrhi_success ? record->outcome : taken;
}

static mrhiAdapterId Search(mrhiInstance* instance, mrhiPowerPreference preference)
{
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    def.preference = preference;
    def.maxAdapters = 1;
    mrhiRequestId request = {0};
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "a search");
    mrhiInstanceNotification record = {0};
    mrhiAdapterId adapter = {0};
    size_t count = 0;
    CHECK(Answer(instance, &record) == mrhi_success &&
              mrhiInstance_GetAdapters(instance, &adapter, 1, &count) == mrhi_success && count == 1,
          "the browser's adapter");
    return adapter;
}

static void Open(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiDevice* device = nullptr;
    mrhiRequestId request = {0};
    mrhiInstanceNotification record = {0};
    CHECK(mrhiCreateDevice(instance, &def, &device, &request) == mrhi_success &&
              Answer(instance, &record) == mrhi_success,
          "a device");
    mrhiDestroyDevice(device);
}

int main(void)
{
    const mrhiInstanceDef instanceDef = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&instanceDef, &instance) == mrhi_success, "an instance");
    (void)Search(instance, mrhi_powerLow);
    Open(instance, Search(instance, mrhi_powerDefault));
    const mrhiAdapterId fast = Search(instance, mrhi_powerHigh);
    Open(instance, fast);
    // A search whose answer is not taken yet does not change what opens.
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    def.preference = mrhi_powerLow;
    mrhiRequestId request = {0};
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "another search");
    for (int waited = 0; waited < 200; ++waited)
    {
        mrhiWebSleep();
    }
    mrhiDevice* device = nullptr;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.adapter = fast;
    CHECK(mrhiCreateDevice(instance, &deviceDef, &device, &request) == mrhi_success, "a device");
    mrhiInstanceNotification record = {0};
    CHECK(Answer(instance, &record) == mrhi_success && Answer(instance, &record) == mrhi_success,
          "both answers");
    mrhiDestroyDevice(device);
    mrhiDestroyInstance(instance);
    return s_failures == 0 ? 0 : 1;
}
