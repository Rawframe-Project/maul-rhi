// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// D3D12 present times against a fake DXGI swapchain whose frame
// statistics the suite sets before each read: presents reported in
// order are answered shown at their refresh's time, with the refresh
// period once enough intervals agree; a present passed between two
// reads a refresh apart was skipped; reads all zero, as DXGI gives on
// some runs of a windowed swapchain, answer nothing until the bound and
// then unknown; and a read of a time still to come, or one that goes
// back in time, count or refresh, as a variable refresh gives, is never
// kept, so no time is answered out of order. A read DXGI calls disjoint
// clears the swapchain's history; one that fails otherwise, or whose
// present was not shown at the refresh it reports, is not kept.

#include "d3d12_swapchain.h"
#include "d3d12_timing.h"
#include "test_harness.h"

#include <string.h>

// The statistics the next read gives, with its result, and the
// swapchain's last present count.
static DXGI_FRAME_STATISTICS s_stats;
static HRESULT s_result;
static UINT s_lastCount;

static HRESULT STDMETHODCALLTYPE Statistics(IDXGISwapChain3* self, DXGI_FRAME_STATISTICS* stats)
{
    (void)self;
    *stats = s_stats;
    return s_result;
}

static HRESULT STDMETHODCALLTYPE LastCount(IDXGISwapChain3* self, UINT* count)
{
    (void)self;
    *count = s_lastCount;
    return S_OK;
}

static IDXGISwapChain3Vtbl s_table = {.GetFrameStatistics = Statistics,
                                      .GetLastPresentCount = LastCount};
static IDXGISwapChain3 s_fake = {.lpVtbl = &s_table};

// A device's timing over one fake swapchain.
typedef struct Fixture
{
    mrhiD3d12Swapchain swapchain;
    uint32_t next[1];
    mrhiD3d12Swapchains swapchains;
    mrhiD3d12Timed timed[16];
    mrhiD3d12History histories[1];
    mrhiD3d12Timing timing;
    uint64_t handle;
    // The ticks a refresh takes, and the QueryPerformanceCounter time a
    // second before the fixture was made, which the reads' times count
    // from, so that they lie in the past.
    int64_t period;
    int64_t base;
} Fixture;

static void Make(Fixture* fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->swapchain.swapchain = &s_fake;
    fixture->swapchains.swapchains = &fixture->swapchain;
    (void)mrhiD3d12InitSlots(&fixture->swapchains.slots, fixture->next, 1);
    fixture->handle = mrhiD3d12TakeSlot(&fixture->swapchains.slots);
    LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    (void)QueryPerformanceFrequency(&frequency);
    (void)QueryPerformanceCounter(&now);
    fixture->timing = (mrhiD3d12Timing){
        .swapchains = &fixture->swapchains,
        .timed = fixture->timed,
        .limit = 16,
        .histories = fixture->histories,
        .frequency = (uint64_t)frequency.QuadPart,
    };
    // A 240 Hz display.
    fixture->period = frequency.QuadPart / 240;
    fixture->base = now.QuadPart - frequency.QuadPart;
    s_stats = (DXGI_FRAME_STATISTICS){0};
    s_result = S_OK;
}

// The nanoseconds of a QueryPerformanceCounter time.
static uint64_t Ns(const Fixture* fixture, int64_t ticks)
{
    uint64_t perSecond = fixture->timing.frequency;
    uint64_t at = (uint64_t)ticks;
    return at / perSecond * UINT64_C(1000000000) +
           at % perSecond * UINT64_C(1000000000) / perSecond;
}

// Submits the frames'th frame, presenting the swapchain's image timed,
// with the given present count.
static void Present(Fixture* fixture, uint64_t frames, UINT count)
{
    const mrhiDriverResource image = {
        .kind = mrhiDriverSurfaceImage,
        .handle = fixture->handle,
        .timed = true,
    };
    const mrhiDriverFrame frame = {.resources = &image, .resourceCount = 1};
    s_lastCount = count;
    mrhiD3d12KeepTimed(&fixture->timing, &frame, frames, frames);
}

// The statistics of a present shown at a refresh, a time in ticks after
// the base.
static void Report(const Fixture* fixture, UINT count, UINT refresh, int64_t ticks)
{
    s_stats = (DXGI_FRAME_STATISTICS){
        .PresentCount = count,
        .PresentRefreshCount = refresh,
        .SyncRefreshCount = refresh,
        .SyncQPCTime = {.QuadPart = fixture->base + ticks},
    };
}

// Takes the answers of the frames finished up to finished.
static size_t Answer(Fixture* fixture, uint64_t finished, mrhiDriverPresentTime* times)
{
    return mrhiD3d12AnswerTimed(&fixture->timing, finished, times, 16);
}

// Presents reported in order, one a refresh: each is answered shown at
// its refresh's time, the refresh period reported once three intervals
// agree; a present the statistics pass over between two reads a refresh
// apart was skipped.
static void TestOrdered(void)
{
    static Fixture fixture;
    Make(&fixture);
    mrhiDriverPresentTime times[16];
    for (UINT count = 1; count <= 5; ++count)
    {
        Present(&fixture, count, count);
        int64_t at = (int64_t)count * fixture.period;
        Report(&fixture, count, 100 + count, at);
        bool shown = Answer(&fixture, count, times) == 1 && times[0].tag == count &&
                     times[0].time.outcome == mrhi_presentShown &&
                     times[0].time.shownNs == Ns(&fixture, fixture.base + at);
        CHECK(shown, "a present reported in order shown at its time");
        uint64_t period = Ns(&fixture, fixture.base + 4 * fixture.period) -
                          Ns(&fixture, fixture.base + 3 * fixture.period);
        bool agreed = count < 4 ? times[0].time.refreshNs == 0
                                : times[0].time.refreshNs + 1 >= period &&
                                      times[0].time.refreshNs <= period + 1;
        CHECK(agreed, "the refresh period once three intervals agree");
    }
    // Present 6 is replaced by 7 at the next refresh.
    Present(&fixture, 6, 6);
    Present(&fixture, 7, 7);
    Report(&fixture, 7, 106, 7 * fixture.period);
    size_t moved = Answer(&fixture, 7, times);
    bool skipped = false;
    bool shown = false;
    for (size_t i = 0; i < moved; ++i)
    {
        skipped = skipped || (times[i].tag == 6 && times[i].time.outcome == mrhi_presentSkipped);
        shown = shown || (times[i].tag == 7 && times[i].time.outcome == mrhi_presentShown);
    }
    CHECK(moved == 2 && skipped && shown, "a present passed over in a refresh skipped");
}

// Reads all zero, as DXGI gives on some runs of a windowed flip-model
// swapchain: a present is not answered before the bound, and is unknown
// at it.
static void TestNothingReported(void)
{
    static Fixture fixture;
    Make(&fixture);
    mrhiDriverPresentTime times[16];
    Present(&fixture, 1, 1);
    CHECK(Answer(&fixture, 1, times) == 0, "nothing answered before the bound");
    // The frame was seen finished a second ago.
    CHECK(fixture.timing.count == 1 && fixture.timed[0].finishedNs > UINT64_C(1000000000),
          "the present waits, seen finished");
    fixture.timed[0].finishedNs -= UINT64_C(1000000000);
    CHECK(Answer(&fixture, 1, times) == 1 && times[0].tag == 1 &&
              times[0].time.outcome == mrhi_presentUnknown && times[0].time.shownNs == 0,
          "unknown at the bound");
}

// A variable refresh's reads: one of a time still to come, and ones that
// go back in time, in count or in refresh, are never kept, so no present
// is answered with them; the next read in order is. The refresh period
// of intervals that do not agree is 0.
static void TestOutOfOrder(void)
{
    static Fixture fixture;
    Make(&fixture);
    mrhiDriverPresentTime times[16];
    Present(&fixture, 1, 1);
    Report(&fixture, 1, 101, 10 * fixture.period);
    CHECK(Answer(&fixture, 1, times) == 1 && times[0].time.outcome == mrhi_presentShown,
          "the first present shown");
    Present(&fixture, 2, 2);
    // A time still to come: two seconds past the base, a second from now.
    LARGE_INTEGER frequency;
    (void)QueryPerformanceFrequency(&frequency);
    Report(&fixture, 2, 102, 2 * frequency.QuadPart);
    CHECK(Answer(&fixture, 2, times) == 0, "a time still to come not kept");
    // Before the time kept already.
    Report(&fixture, 2, 102, 9 * fixture.period);
    CHECK(Answer(&fixture, 2, times) == 0, "a time back from the last kept not kept");
    // The same refresh as the last kept.
    Report(&fixture, 2, 101, 11 * fixture.period);
    CHECK(Answer(&fixture, 2, times) == 0, "a refresh not moving on not kept");
    // The same count as the last kept.
    Report(&fixture, 1, 102, 11 * fixture.period);
    CHECK(Answer(&fixture, 2, times) == 0, "a count not moving on not kept");
    // In order at last, at irregular intervals.
    Report(&fixture, 2, 102, 13 * fixture.period);
    CHECK(Answer(&fixture, 2, times) == 1 && times[0].tag == 2 &&
              times[0].time.outcome == mrhi_presentShown &&
              times[0].time.shownNs == Ns(&fixture, fixture.base + 13 * fixture.period),
          "the read in order kept");
    const int64_t gaps[] = {1, 3, 2};
    int64_t at = 13 * fixture.period;
    for (UINT i = 0; i < 3; ++i)
    {
        Present(&fixture, 3 + i, 3 + i);
        at += gaps[i] * 5 * fixture.period / 4;
        Report(&fixture, 3 + i, 103 + i, at);
        CHECK(Answer(&fixture, 3 + i, times) == 1 && times[0].time.outcome == mrhi_presentShown &&
                  times[0].time.refreshNs == 0,
              "no refresh period for intervals that do not agree");
    }
}

// A disjoint read clears the history: a present between the last one
// kept and the next one read a refresh on is unknown, not skipped, and
// a read whose refresh starts over, as after the display's mode
// changes, is kept.
static void TestDisjoint(void)
{
    static Fixture fixture;
    Make(&fixture);
    mrhiDriverPresentTime times[16];
    Present(&fixture, 1, 1);
    Report(&fixture, 1, 101, 10 * fixture.period);
    CHECK(Answer(&fixture, 1, times) == 1 && times[0].time.outcome == mrhi_presentShown,
          "the first present shown");
    Present(&fixture, 2, 2);
    Present(&fixture, 3, 3);
    Report(&fixture, 3, 102, 11 * fixture.period);
    s_result = DXGI_ERROR_FRAME_STATISTICS_DISJOINT;
    CHECK(Answer(&fixture, 3, times) == 0, "nothing answered from a disjoint read");
    s_result = S_OK;
    Report(&fixture, 3, 5, 12 * fixture.period);
    size_t moved = Answer(&fixture, 3, times);
    bool unknown = false;
    bool shown = false;
    for (size_t i = 0; i < moved; ++i)
    {
        unknown = unknown || (times[i].tag == 2 && times[i].time.outcome == mrhi_presentUnknown);
        shown =
            shown || (times[i].tag == 3 && times[i].time.outcome == mrhi_presentShown &&
                      times[i].time.shownNs == Ns(&fixture, fixture.base + 12 * fixture.period));
    }
    CHECK(moved == 2 && unknown && shown,
          "after a disjoint read, a refresh starting over kept and the present before unknown");
}

// A read that fails otherwise is not kept and leaves the history as it
// was: a present between the last one kept and the next read a refresh
// on is still skipped.
static void TestFailed(void)
{
    static Fixture fixture;
    Make(&fixture);
    mrhiDriverPresentTime times[16];
    Present(&fixture, 1, 1);
    Report(&fixture, 1, 101, 10 * fixture.period);
    CHECK(Answer(&fixture, 1, times) == 1 && times[0].time.outcome == mrhi_presentShown,
          "the first present shown");
    Present(&fixture, 2, 2);
    Report(&fixture, 2, 102, 11 * fixture.period);
    s_result = DXGI_ERROR_INVALID_CALL;
    CHECK(Answer(&fixture, 2, times) == 0, "a failed read not kept");
    s_result = S_OK;
    Present(&fixture, 3, 3);
    Report(&fixture, 3, 102, 11 * fixture.period);
    size_t moved = Answer(&fixture, 3, times);
    bool skipped = false;
    bool shown = false;
    for (size_t i = 0; i < moved; ++i)
    {
        skipped = skipped || (times[i].tag == 2 && times[i].time.outcome == mrhi_presentSkipped);
        shown = shown || (times[i].tag == 3 && times[i].time.outcome == mrhi_presentShown);
    }
    CHECK(moved == 2 && skipped && shown, "the history kept across a failed read");
}

// A read whose present was shown at another refresh than the one it
// reports, as when DXGI's statistics lag the display, is not kept; the
// next read that agrees is.
static void TestUnsynced(void)
{
    static Fixture fixture;
    Make(&fixture);
    mrhiDriverPresentTime times[16];
    Present(&fixture, 1, 1);
    Report(&fixture, 1, 101, 10 * fixture.period);
    s_stats.SyncRefreshCount = 102;
    CHECK(Answer(&fixture, 1, times) == 0, "a read whose refreshes differ not kept");
    Report(&fixture, 1, 102, 11 * fixture.period);
    CHECK(Answer(&fixture, 1, times) == 1 && times[0].time.outcome == mrhi_presentShown &&
              times[0].time.shownNs == Ns(&fixture, fixture.base + 11 * fixture.period),
          "the next read that agrees kept");
}

int main(void)
{
    TestOrdered();
    TestNothingReported();
    TestOutOfOrder();
    TestDisjoint();
    TestFailed();
    TestUnsynced();
    return s_failures == 0 ? 0 : 1;
}
