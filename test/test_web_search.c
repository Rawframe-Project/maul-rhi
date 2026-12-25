// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Adapter searches in a browser, one for each power preference. The runner
// (web_runner.cjs --asked) compares what the page's
// navigator.gpu.requestAdapter was asked for.

#include "test_harness.h"
#include "web_sleep.h"

#include "maul-rhi/instance.h"

// Searches, waiting up to ten seconds for the browser's answer.
static void Search(mrhiInstance* instance, mrhiPowerPreference preference)
{
    mrhiAdapterRequestDef def = mrhiDefaultAdapterRequestDef();
    def.preference = preference;
    def.maxAdapters = 1;
    mrhiRequestId request = {0};
    CHECK(mrhiInstance_RequestAdapters(instance, &def, &request) == mrhi_success, "a search");
    mrhiInstanceNotification record = {0};
    mrhiResult taken = mrhi_empty;
    for (int waited = 0; taken == mrhi_empty && waited < 10000; ++waited)
    {
        mrhiWebSleep();
        taken = mrhiInstance_TakeNotification(instance, &record);
    }
    size_t count = 0;
    CHECK(taken == mrhi_success && record.outcome == mrhi_success &&
              mrhiInstance_GetAdapters(instance, nullptr, 0, &count) == mrhi_success && count == 1,
          "the browser's adapter");
}

int main(void)
{
    mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    Search(instance, mrhi_powerDefault);
    Search(instance, mrhi_powerLow);
    Search(instance, mrhi_powerHigh);
    mrhiDestroyInstance(instance);
    return s_failures == 0 ? 0 : 1;
}
