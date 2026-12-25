// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Waiting in a web test, whose browser answers only while its event loop
// runs: a millisecond through JSPI.

#ifndef MAUL_RHI_WEB_SLEEP_H
#define MAUL_RHI_WEB_SLEEP_H

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
// hygiene: the browser answers only while its event loop runs
static inline void mrhiWebSleep(void)
{
    emscripten_sleep(1);
}
#else
// The runner's page gives it (web_runner.cjs), through
// WebAssembly.Suspending.
__attribute__((import_module("env"), import_name("mrhiTestSleep"))) void mrhiTestSleep(void);
// hygiene: the browser answers only while its event loop runs
static inline void mrhiWebSleep(void)
{
    mrhiTestSleep();
}
#endif

#endif
