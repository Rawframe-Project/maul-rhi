// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Present times on a test driver device: requesting one for a surface
// image and the refusals, the image handed to the driver timed, the
// answer once after the frame's, late answers, the outcomes as the
// program reads them, a dropped frame, a frame that failed, a lost
// device, a swapchain configured again, the budget, a display that
// never reports once the program stops presenting, and target times:
// their refusals, the display honoring them, and the bound counted from
// a target.

#include "test_device_setup.h"

// The host's monotonic clock, which the bound on an answer is measured
// in: QueryPerformanceCounter on Windows, mach_absolute_time on Apple
// systems, CLOCK_MONOTONIC elsewhere.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach_time.h>
#else
#include <time.h>
#endif

static mrhiTestFrameLog s_log;
static mrhiPresentTime s_time;
static bool s_lose;
static mrhiDevice* s_device;
static mrhiSurfaceId s_surfaces[2];

// A test surface presenting on the first adapter in BGRA8.
static mrhiSurfaceId MakeSurface(void)
{
    mrhiSurfaceSourceTest source = {
        .chain = {.next = nullptr, .type = mrhi_structSurfaceSourceTest},
        .caps =
            {
                .colors = {{.format = mrhi_formatBgra8Unorm}},
                .colorCount = 1,
            },
        .presentingAdapters = 1,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    mrhiSurfaceId surface = {0};
    CHECK(mrhiCreateSurface(s_instance, &def, &surface) == mrhi_success, "a surface");
    return surface;
}

static void Configure(mrhiSurfaceId surface)
{
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    config.surface = surface;
    config.color = (mrhiSurfaceColor){.format = mrhi_formatBgra8Unorm};
    config.width = 640;
    config.height = 360;
    CHECK(mrhiDevice_ConfigureSurface(s_device, &config) == mrhi_success, "configured");
}

// Opens a device asking for present timing and target times, on an
// adapter that grants both when granted is set, with two configured
// surfaces; its displays answer s_time, delay frames late.
static void OpenTimed(bool granted, mrhiDeviceBudgets budgets, uint32_t delay)
{
    s_log = (mrhiTestFrameLog){0};
    s_time = (mrhiPresentTime){.outcome = mrhi_presentShown, .shownNs = 1000, .refreshNs = 4166};
    s_lose = false;
    s_adapter.features.presentTiming = granted;
    s_adapter.features.presentTimingTarget = granted;
    s_adapter.frameLog = &s_log;
    s_adapter.presentTime = &s_time;
    s_adapter.presentTimeDelay = delay;
    s_adapter.loseDevice = &s_lose;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.features.presentTiming = granted;
    def.features.presentTimingTarget = granted;
    def.budgets = budgets;
    s_device = OpenWith(def, true);
    for (int i = 0; i < 2; ++i)
    {
        s_surfaces[i] = MakeSurface();
        Configure(s_surfaces[i]);
    }
}

static void CloseDevice(void)
{
    for (int i = 0; i < 2; ++i)
    {
        CHECK(mrhiDestroySurface(s_instance, s_surfaces[i]) == mrhi_success, "destroyed");
    }
    Close(s_device);
}

static void BeginFrame(void)
{
    mrhiFrameDef def = mrhiDefaultFrameDef();
    CHECK(mrhiDevice_BeginFrame(s_device, &def) == mrhi_success, "begun");
}

// Acquires a surface's image and draws into it.
static mrhiResourceId DrawImage(mrhiSurfaceId surface)
{
    mrhiResourceId image = {0};
    CHECK(mrhiAcquireSurfaceImage(s_device, surface, &image) == mrhi_success, "an image");
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){.resource = image, .load = mrhi_loadClear};
    def.colorTargetCount = 1;
    mrhiPassId pass = {0};
    CHECK(mrhiAddPass(s_device, &def, &pass) == mrhi_success, "a pass drawing it");
    return image;
}

static mrhiRequestId Submit(void)
{
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_SubmitFrame(s_device, &token) == mrhi_success, "submitted");
    return token;
}

// Submits a frame presenting the first surface, its time requested when
// timed is set: the request, or the null id.
static mrhiRequestId Present(bool timed, mrhiRequestId* tokenOut)
{
    BeginFrame();
    mrhiResourceId image = DrawImage(s_surfaces[0]);
    mrhiRequestId request = {0};
    if (timed)
    {
        CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_success,
              "requested");
    }
    mrhiRequestId token = Submit();
    if (tokenOut != nullptr)
    {
        *tokenOut = token;
    }
    return request;
}

// Takes the queue's next record, which must be of a kind and request.
static mrhiResult Expect(mrhiDeviceNotificationKind kind, mrhiRequestId request, const char* what)
{
    mrhiDeviceNotification record = {0};
    CHECK(mrhiDevice_TakeNotification(s_device, &record) == mrhi_success && record.kind == kind &&
              record.request.index1 == request.index1 &&
              record.request.generation == request.generation,
          what);
    return record.outcome;
}

static bool QueueEmpty(void)
{
    mrhiDeviceNotification record;
    return mrhiDevice_TakeNotification(s_device, &record) == mrhi_empty;
}

// The newest diagnostic's code; 0 for none.
static mrhiDiagnosticCode Refusal(void)
{
    mrhiDiagnosticCode code = 0;
    mrhiDiagnostic record;
    while (mrhiDevice_TakeDiagnostic(s_device, &record) == mrhi_success)
    {
        code = record.code;
    }
    return code;
}

// The host's monotonic clock in nanoseconds.
static uint64_t HostNs(void)
{
#if defined(__APPLE__)
    mach_timebase_info_data_t timebase;
    (void)mach_timebase_info(&timebase);
    return mach_absolute_time() * timebase.numer / timebase.denom;
#elif defined(_WIN32)
    LARGE_INTEGER count;
    LARGE_INTEGER frequency;
    (void)QueryPerformanceCounter(&count);
    (void)QueryPerformanceFrequency(&frequency);
    uint64_t ticks = (uint64_t)count.QuadPart;
    uint64_t perSecond = (uint64_t)frequency.QuadPart;
    return ticks / perSecond * UINT64_C(1000000000) +
           ticks % perSecond * UINT64_C(1000000000) / perSecond;
#else
    struct timespec now;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
#endif
}

// Takes the device's next record, polling it until one comes or
// seconds pass: whether one came, and when, in the host's nanoseconds.
static bool Await(mrhiDeviceNotification* recordOut, uint64_t seconds, uint64_t* atOut)
{
    uint64_t start = HostNs();
    mrhiResult taken = mrhi_empty;
    while (taken == mrhi_empty && HostNs() - start < seconds * UINT64_C(1000000000))
    {
        taken = mrhiDevice_TakeNotification(s_device, recordOut);
    }
    *atOut = HostNs();
    return taken == mrhi_success;
}

static mrhiDeviceBudgets Budgets(void)
{
    mrhiDeviceBudgets budgets = mrhiDefaultDeviceDef().budgets;
    budgets.diagnostics = 8;
    return budgets;
}

static void TestRefusals(void)
{
    OpenTimed(false, Budgets(), 0);
    BeginFrame();
    mrhiResourceId image = DrawImage(s_surfaces[0]);
    mrhiRequestId request = {7, 1};
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_errorUnsupported &&
              request.index1 == 0,
          "not granted");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CloseDevice();

    OpenTimed(true, Budgets(), 0);
    CHECK(mrhiResource_RequestPresentTime(s_device, (mrhiResourceId){1, 1}, &request) ==
              mrhi_errorState,
          "no frame");
    BeginFrame();
    image = DrawImage(s_surfaces[0]);
    CHECK(mrhiResource_RequestPresentTime(nullptr, image, &request) == mrhi_errorInvalid,
          "no device");
    CHECK(mrhiResource_RequestPresentTime(s_device, image, nullptr) == mrhi_errorInvalid &&
              Refusal() == mrhi_diagnosticNullArgument,
          "no out");
    mrhiResourceId stale = {image.index1 + 5, image.generation};
    CHECK(mrhiResource_RequestPresentTime(s_device, stale, &request) == mrhi_errorStale,
          "not of the frame");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDeclareBuffer(s_device, &bufferDef, &buffer) == mrhi_success, "a buffer");
    CHECK(mrhiResource_RequestPresentTime(s_device, buffer, &request) == mrhi_errorInvalid &&
              Refusal() == mrhi_diagnosticPresentTimeRequest && request.index1 == 0,
          "not a surface image");
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_success &&
              request.index1 != 0 && request.generation == 1,
          "a request");
    mrhiRequestId again = {0};
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &again) == mrhi_errorInvalid &&
              Refusal() == mrhi_diagnosticPresentTimeRequest,
          "the image's time asked once");
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success, "compiled");
    mrhiResourceId other = {0};
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &again) == mrhi_errorState &&
              mrhiAcquireSurfaceImage(s_device, s_surfaces[1], &other) == mrhi_errorState,
          "nothing once compiled");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CloseDevice();
}

// The driver is handed the timed image, and answers it once, after the
// frame; the time is taken once.
static void TestAnswer(void)
{
    OpenTimed(true, Budgets(), 0);
    BeginFrame();
    mrhiResourceId first = DrawImage(s_surfaces[0]);
    (void)DrawImage(s_surfaces[1]);
    mrhiRequestId request = {0};
    CHECK(mrhiResource_RequestPresentTime(s_device, first, &request) == mrhi_success, "requested");
    mrhiPresentTime time = {.outcome = 9, .shownNs = 9};
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_errorState &&
              time.outcome == 0 && time.shownNs == 0,
          "not answered while the frame records");
    mrhiRequestId token = Submit();
    CHECK(s_log.presented == 2 && s_log.timed == 1, "one of two images timed for the driver");
    CHECK(Expect(mrhi_deviceFrameDone, token, "the frame first") == mrhi_success &&
              Expect(mrhi_devicePresentTimed, request, "then its time") == mrhi_success &&
              QueueEmpty(),
          "answered once");
    CHECK(mrhiRequest_TakePresentTime(s_device, request, nullptr) == mrhi_errorInvalid, "no out");
    CHECK(mrhiRequest_TakePresentTime(nullptr, request, &time) == mrhi_errorInvalid, "no device");
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentShown && time.shownNs == 1000 && time.refreshNs == 4166,
          "the display's time");
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_errorStale &&
              time.outcome == 0 && time.shownNs == 0 && time.refreshNs == 0,
          "taken once");
    CHECK(mrhiRequest_TakePresentTime(s_device, token, &time) == mrhi_errorStale,
          "a frame's token is no present time");
    CloseDevice();
}

// A display that reports two frames late: the time follows the frames
// submitted after its own.
static void TestLate(void)
{
    OpenTimed(true, Budgets(), 2);
    mrhiRequestId token = {0};
    mrhiRequestId request = Present(true, &token);
    CHECK(Expect(mrhi_deviceFrameDone, token, "the frame") == mrhi_success && QueueEmpty(),
          "no time yet");
    CHECK(mrhiDevice_WaitNotification(s_device, 0) == mrhi_timeout,
          "a time still owed, which no wait covers");
    mrhiPresentTime time;
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_errorState,
          "not answered yet");
    mrhiRequestId next = {0};
    (void)Present(false, &next);
    CHECK(Expect(mrhi_deviceFrameDone, next, "the next frame") == mrhi_success && QueueEmpty(),
          "still no time");
    (void)Present(false, &next);
    CHECK(Expect(mrhi_deviceFrameDone, next, "the one after") == mrhi_success &&
              Expect(mrhi_devicePresentTimed, request, "the time, late") == mrhi_success,
          "answered two frames later");
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentShown,
          "taken");
    CHECK(mrhiDevice_WaitNotification(s_device, 0) == mrhi_empty, "nothing owed");
    CloseDevice();
}

// What the program reads of each outcome: times only for an image shown,
// and an outcome the contract does not name read as unknown.
static void TestOutcomes(void)
{
    OpenTimed(true, Budgets(), 0);
    const mrhiPresentTime reported[] = {
        {.outcome = mrhi_presentSkipped, .shownNs = 5, .refreshNs = 6},
        {.outcome = mrhi_presentUnknown, .shownNs = 5, .refreshNs = 6},
        {.outcome = 7, .shownNs = 5, .refreshNs = 6},
    };
    const mrhiPresentOutcome read[] = {mrhi_presentSkipped, mrhi_presentUnknown,
                                       mrhi_presentUnknown};
    for (size_t i = 0; i < sizeof(read) / sizeof(read[0]); ++i)
    {
        s_time = reported[i];
        mrhiRequestId token = {0};
        mrhiRequestId request = Present(true, &token);
        (void)Expect(mrhi_deviceFrameDone, token, "the frame");
        (void)Expect(mrhi_devicePresentTimed, request, "its time");
        mrhiPresentTime time;
        CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
                  time.outcome == read[i] && time.shownNs == 0 && time.refreshNs == 0,
              "no time for an image not shown");
    }
    CloseDevice();
}

// A dropped frame's request ends unanswered, and frees its room.
static void TestDropped(void)
{
    mrhiDeviceBudgets budgets = Budgets();
    budgets.presentTimings = 1;
    OpenTimed(true, budgets, 0);
    BeginFrame();
    mrhiResourceId image = DrawImage(s_surfaces[0]);
    mrhiRequestId request = {0};
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_success, "requested");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    mrhiPresentTime time;
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_errorStale && QueueEmpty(),
          "never answered");
    mrhiRequestId token = {0};
    request = Present(true, &token);
    CHECK(request.index1 != 0 && s_log.timed == 1, "its room free again");
    CloseDevice();
}

// A frame that failed answers its times with its error, which taking
// them returns.
static void TestFailed(void)
{
    s_adapter.frameOutcome = mrhi_errorPlatform;
    OpenTimed(true, Budgets(), 0);
    mrhiRequestId token = {0};
    mrhiRequestId request = Present(true, &token);
    CHECK(Expect(mrhi_deviceFrameDone, token, "the frame") == mrhi_errorPlatform &&
              Expect(mrhi_devicePresentTimed, request, "its time") == mrhi_errorPlatform,
          "answered with the frame's error");
    mrhiPresentTime time = {.outcome = 9};
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_errorPlatform &&
              time.outcome == 0,
          "the error, taken");
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_errorStale, "freed");
    CloseDevice();
}

// A lost device answers every time owed, of frames running and of
// frames finished alike.
static void TestLoss(void)
{
    OpenTimed(true, Budgets(), 5);
    mrhiRequestId token = {0};
    mrhiRequestId finished = Present(true, &token);
    (void)Expect(mrhi_deviceFrameDone, token, "the frame");
    s_lose = true;
    CHECK(Expect(mrhi_deviceLostNotice, (mrhiRequestId){0}, "the loss") == mrhi_errorDeviceLost &&
              Expect(mrhi_devicePresentTimed, finished, "the time owed") == mrhi_errorDeviceLost &&
              QueueEmpty(),
          "answered as lost");
    mrhiPresentTime time;
    CHECK(mrhiRequest_TakePresentTime(s_device, finished, &time) == mrhi_errorDeviceLost,
          "taken as lost");
    CloseDevice();
}

// An image whose swapchain is configured again before the display
// reports it is unknown.
static void TestReconfigured(void)
{
    OpenTimed(true, Budgets(), 1);
    mrhiRequestId token = {0};
    mrhiRequestId request = Present(true, &token);
    (void)Expect(mrhi_deviceFrameDone, token, "the frame");
    Configure(s_surfaces[0]);
    mrhiRequestId next = {0};
    (void)Present(false, &next);
    (void)Expect(mrhi_deviceFrameDone, next, "the next frame");
    (void)Expect(mrhi_devicePresentTimed, request, "the time");
    mrhiPresentTime time;
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentUnknown && time.shownNs == 0,
          "unknown");
    CloseDevice();
}

// The budget holds times requested and not yet taken; the queue's room
// holds their answers.
static void TestBudget(void)
{
    mrhiDeviceBudgets budgets = Budgets();
    budgets.presentTimings = 1;
    OpenTimed(true, budgets, 0);
    BeginFrame();
    mrhiResourceId images[2] = {DrawImage(s_surfaces[0]), DrawImage(s_surfaces[1])};
    mrhiRequestId requests[2] = {0};
    CHECK(mrhiResource_RequestPresentTime(s_device, images[0], &requests[0]) == mrhi_success,
          "the first");
    CHECK(mrhiResource_RequestPresentTime(s_device, images[1], &requests[1]) ==
                  mrhi_errorCapacity &&
              Refusal() == mrhi_diagnosticPresentTimings && requests[1].index1 == 0,
          "past the budget");
    mrhiRequestId token = Submit();
    (void)Expect(mrhi_deviceFrameDone, token, "the frame");
    (void)Expect(mrhi_devicePresentTimed, requests[0], "its time");
    BeginFrame();
    images[0] = DrawImage(s_surfaces[0]);
    CHECK(mrhiResource_RequestPresentTime(s_device, images[0], &requests[1]) == mrhi_errorCapacity,
          "an answer not taken holds its room");
    mrhiPresentTime time;
    CHECK(mrhiRequest_TakePresentTime(s_device, requests[0], &time) == mrhi_success &&
              mrhiResource_RequestPresentTime(s_device, images[0], &requests[1]) == mrhi_success,
          "taken, the room is free");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CloseDevice();

    // Two records: the frame's answer and the time's.
    budgets = Budgets();
    budgets.notifications = 3;
    OpenTimed(true, budgets, 0);
    BeginFrame();
    images[0] = DrawImage(s_surfaces[0]);
    images[1] = DrawImage(s_surfaces[1]);
    CHECK(mrhiResource_RequestPresentTime(s_device, images[0], &requests[0]) == mrhi_success,
          "room for one time and the frame");
    CHECK(mrhiResource_RequestPresentTime(s_device, images[1], &requests[1]) ==
                  mrhi_errorCapacity &&
              Refusal() == mrhi_diagnosticNotifications,
          "no room for another answer");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CloseDevice();
}

// A display that never reports, and a program that presents once and
// then stops: the time is answered unknown within the second the
// contract bounds an answer by, and its room is free again.
static void TestIdle(void)
{
    mrhiDeviceBudgets budgets = Budgets();
    budgets.presentTimings = 1;
    OpenTimed(true, budgets, UINT32_MAX);
    mrhiRequestId token = {0};
    mrhiRequestId request = Present(true, &token);
    (void)Expect(mrhi_deviceFrameDone, token, "the frame");
    uint64_t done = HostNs();
    mrhiDeviceNotification record = {0};
    mrhiResult taken = mrhi_empty;
    while (taken == mrhi_empty && HostNs() - done < UINT64_C(3000000000))
    {
        taken = mrhiDevice_TakeNotification(s_device, &record);
    }
    uint64_t waited = HostNs() - done;
    CHECK(taken == mrhi_success && record.kind == mrhi_devicePresentTimed &&
              record.request.index1 == request.index1 && record.outcome == mrhi_success,
          "answered though nothing else is presented");
    CHECK(waited < UINT64_C(2000000000), "within the bound, with room for a slow host");
    mrhiPresentTime time = {.outcome = 9};
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentUnknown && time.shownNs == 0,
          "unknown");
    mrhiRequestId next = Present(true, &token);
    CHECK(next.index1 != 0, "its room free again");
    CloseDevice();
}

// A target time is refused without its feature, outside an open frame,
// for a resource not of the frame and for one that is not a surface
// image; it may be set again, and cleared.
static void TestTargetRefusals(void)
{
    OpenTimed(false, Budgets(), 0);
    BeginFrame();
    mrhiResourceId image = DrawImage(s_surfaces[0]);
    CHECK(mrhiResource_SetTargetTime(s_device, image, 5) == mrhi_errorUnsupported, "not granted");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CloseDevice();

    OpenTimed(true, Budgets(), 0);
    CHECK(mrhiResource_SetTargetTime(s_device, (mrhiResourceId){1, 1}, 5) == mrhi_errorState,
          "no frame");
    BeginFrame();
    image = DrawImage(s_surfaces[0]);
    CHECK(mrhiResource_SetTargetTime(nullptr, image, 5) == mrhi_errorInvalid, "no device");
    mrhiResourceId stale = {image.index1 + 5, image.generation};
    CHECK(mrhiResource_SetTargetTime(s_device, stale, 5) == mrhi_errorStale, "not of the frame");
    mrhiBufferDef bufferDef = mrhiDefaultBufferDef();
    bufferDef.size = 16;
    mrhiResourceId buffer = {0};
    CHECK(mrhiDeclareBuffer(s_device, &bufferDef, &buffer) == mrhi_success, "a buffer");
    CHECK(mrhiResource_SetTargetTime(s_device, buffer, 5) == mrhi_errorInvalid &&
              Refusal() == mrhi_diagnosticPresentTarget,
          "not a surface image");
    CHECK(mrhiResource_SetTargetTime(s_device, image, 5) == mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, 9) == mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, 0) == mrhi_success,
          "set, set again and cleared");
    // The horizon: a second past the clock read before the call is
    // within it; a quarter second more, far past any call's own time, is
    // not, and neither is a time of another clock.
    CHECK(mrhiResource_SetTargetTime(s_device, image, HostNs() + UINT64_C(1000000000)) ==
              mrhi_success,
          "a second ahead");
    CHECK(mrhiResource_SetTargetTime(s_device, image, HostNs() + UINT64_C(1250000000)) ==
                  mrhi_errorInvalid &&
              Refusal() == mrhi_diagnosticPresentTargetHorizon,
          "past the horizon");
    CHECK(mrhiResource_SetTargetTime(s_device, image, UINT64_MAX) == mrhi_errorInvalid &&
              Refusal() == mrhi_diagnosticPresentTargetHorizon,
          "a time of another clock");
    CHECK(mrhiDevice_CompileFrame(s_device) == mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, 5) == mrhi_errorState,
          "nothing once compiled");
    CHECK(mrhiDevice_DropFrame(s_device) == mrhi_success, "dropped");
    CloseDevice();
}

// The display honors a target: the image is reported only once its
// target has passed, shown no earlier than it, though the display's own
// time is earlier; a target cleared leaves the display's time.
static void TestTarget(void)
{
    OpenTimed(true, Budgets(), 0);
    BeginFrame();
    mrhiResourceId image = DrawImage(s_surfaces[0]);
    mrhiRequestId request = {0};
    uint64_t target = HostNs() + UINT64_C(50000000);
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, target) == mrhi_success,
          "a time asked, with a target");
    mrhiRequestId token = Submit();
    mrhiDeviceNotification record = {0};
    uint64_t at = 0;
    CHECK(Await(&record, 3, &at) && record.kind == mrhi_deviceFrameDone &&
              record.request.index1 == token.index1,
          "the frame");
    CHECK(Await(&record, 3, &at) && record.kind == mrhi_devicePresentTimed &&
              record.request.index1 == request.index1 && at >= target,
          "answered once the target passed");
    mrhiPresentTime time = {0};
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentShown && time.shownNs == target,
          "shown at the target, not before");

    BeginFrame();
    image = DrawImage(s_surfaces[0]);
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, HostNs() + UINT64_C(900000000)) ==
                  mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, 0) == mrhi_success,
          "a target set and cleared");
    token = Submit();
    CHECK(Expect(mrhi_deviceFrameDone, token, "the frame") == mrhi_success &&
              Expect(mrhi_devicePresentTimed, request, "its time at once") == mrhi_success,
          "answered without waiting");
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentShown && time.shownNs == s_time.shownNs,
          "the display's own time");
    CloseDevice();
}

// A display that never reports an image with a target: the answer comes
// a second after the target, which is later than the frame's end, and is
// unknown.
static void TestTargetBound(void)
{
    OpenTimed(true, Budgets(), UINT32_MAX);
    BeginFrame();
    mrhiResourceId image = DrawImage(s_surfaces[0]);
    mrhiRequestId request = {0};
    uint64_t target = HostNs() + UINT64_C(300000000);
    CHECK(mrhiResource_RequestPresentTime(s_device, image, &request) == mrhi_success &&
              mrhiResource_SetTargetTime(s_device, image, target) == mrhi_success,
          "a time asked, with a target");
    mrhiRequestId token = Submit();
    (void)Expect(mrhi_deviceFrameDone, token, "the frame");
    mrhiDeviceNotification record = {0};
    uint64_t at = 0;
    CHECK(Await(&record, 4, &at) && record.kind == mrhi_devicePresentTimed &&
              record.request.index1 == request.index1,
          "answered though never reported");
    CHECK(at >= target + UINT64_C(1000000000) && at < target + UINT64_C(2000000000),
          "a second after the target, with room for a slow host");
    mrhiPresentTime time = {.outcome = 9};
    CHECK(mrhiRequest_TakePresentTime(s_device, request, &time) == mrhi_success &&
              time.outcome == mrhi_presentUnknown,
          "unknown");
    CloseDevice();
}

int main(void)
{
    ResetAdapter();
    TestRefusals();
    TestAnswer();
    TestLate();
    TestOutcomes();
    TestDropped();
    TestFailed();
    TestLoss();
    TestReconfigured();
    TestBudget();
    TestIdle();
    TestTargetRefusals();
    TestTarget();
    TestTargetBound();
    return s_failures == 0 ? 0 : 1;
}
