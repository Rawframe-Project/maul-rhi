// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Threads for suites whose calls run on several: Windows's or POSIX's.
// The web builds have none, so a suite leaves such checks out there.

#ifndef MAUL_RHI_TEST_THREADS_H
#define MAUL_RHI_TEST_THREADS_H

#include "test_harness.h"

#include <stdint.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE TestThread;
#else
#include <pthread.h>
#include <sched.h>
typedef pthread_t TestThread;
#endif

// What a thread runs, and what it is given.
typedef struct TestWork
{
    void (*run)(void* given);
    void* given;
} TestWork;

#ifdef _WIN32
static DWORD WINAPI TestThreadMain(void* work)
{
    const TestWork* todo = work;
    todo->run(todo->given);
    return 0;
}
#else
static void* TestThreadMain(void* work)
{
    const TestWork* todo = work;
    todo->run(todo->given);
    return nullptr;
}
#endif

// Starts a thread, whose work must live until it is joined.
[[maybe_unused]] static bool TestThreadStart(TestThread* thread, TestWork* work)
{
#ifdef _WIN32
    *thread = CreateThread(nullptr, 0, TestThreadMain, work, 0, nullptr);
    bool started = *thread != nullptr;
#else
    bool started = pthread_create(thread, nullptr, TestThreadMain, work) == 0;
#endif
    CHECK(started, "a thread");
    return started;
}

[[maybe_unused]] static void TestThreadJoin(TestThread thread)
{
#ifdef _WIN32
    (void)WaitForSingleObject(thread, INFINITE);
    (void)CloseHandle(thread);
#else
    (void)pthread_join(thread, nullptr);
#endif
}

// Lets another thread run.
[[maybe_unused]] static void TestThreadYield(void)
{
#ifdef _WIN32
    (void)SwitchToThread();
#else
    (void)sched_yield();
#endif
}

#endif // MAUL_RHI_TEST_THREADS_H
