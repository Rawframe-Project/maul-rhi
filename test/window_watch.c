// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// A window that stays open while a person does to it what no test can: the
// laptop sleeps, a screen is unplugged, the window goes to another screen,
// HDR is turned on. It draws as a game does and prints one line whenever an
// answer changes: what taking an image says, the window's size, the colors
// its screen shows, a wait of more than a tenth of a second, and a lost
// device, which it opens again. docs/operations/windows-by-hand.md says what
// to do and what is right.
//
// usage: window_watch <part of a card's name>: draws on the first card whose
// name has it, never on one by chance, until the window is closed. Exits 0
// then, 1 when something it cannot go on from happened, 2 without a name.

#define WIN32_LEAN_AND_MEAN

#include "maul-rhi/device.h"
#include "maul-rhi/encoder.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/surface.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

// A wait for an image that a player would see.
#define LONG_WAIT_MS 100.0
// How often a lost device is opened again before giving up.
#define MOST_OPENINGS 180
// The least a person can size the window to. Some smaller sizes reset a card
// whose driver has a fault (docs/operations/windows-by-hand.md).
#define LEAST_WIDTH  480
#define LEAST_HEIGHT 320

typedef struct Watch
{
    mrhiInstance* instance;
    const char* card;
    mrhiDevice* device;
    mrhiAdapterId adapter;
    HWND window;
    mrhiSurfaceId surface;
    // Whether the surface is configured on this device, so that images can be
    // asked for, and whether it is to be configured again all the same: a
    // window without area cannot be, and goes on asking.
    bool configured;
    bool outdated;
    // What was told last: of opening a device, mrhi_empty where no card had
    // the name; of configuring the surface, with its size; of its colors; and
    // of an image.
    mrhiResult opened;
    mrhiResult answered;
    uint32_t width;
    uint32_t height;
    uint32_t colors;
    bool hdr;
    mrhiResult acquired;
    uint64_t frames;
} Watch;

static bool s_closed;

static double Milliseconds(void)
{
    LARGE_INTEGER count;
    LARGE_INTEGER frequency;
    (void)QueryPerformanceCounter(&count);
    (void)QueryPerformanceFrequency(&frequency);
    return 1e3 * (double)count.QuadPart / (double)frequency.QuadPart;
}

// A line with the seconds since the start, out at once: what follows may
// take the PC with it.
static void Tell(const char* format, ...)
{
    static double s_start;
    s_start = s_start == 0 ? Milliseconds() : s_start;
    printf("%9.2f  ", (Milliseconds() - s_start) / 1e3);
    va_list arguments;
    va_start(arguments, format);
    (void)vprintf(format, arguments);
    va_end(arguments);
    printf("\n");
    (void)fflush(stdout);
}

static void Step(Watch* watch);

// While a person drags the window, Windows keeps the thread in a loop of its
// own, in which only a timer draws on.
static LRESULT CALLBACK Handle(HWND window, UINT message, WPARAM word, LPARAM value)
{
    switch (message)
    {
    case WM_CLOSE:
        s_closed = true;
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)value)->ptMinTrackSize = (POINT){LEAST_WIDTH, LEAST_HEIGHT};
        return 0;
    case WM_ENTERSIZEMOVE:
        (void)SetTimer(window, 1, USER_TIMER_MINIMUM, nullptr);
        return 0;
    case WM_EXITSIZEMOVE:
        (void)KillTimer(window, 1);
        return 0;
    case WM_TIMER:
        Step((Watch*)GetWindowLongPtrW(window, GWLP_USERDATA));
        return 0;
    default:
        return DefWindowProcW(window, message, word, value);
    }
}

static void Pump(void)
{
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
    {
        (void)TranslateMessage(&message);
        (void)DispatchMessageW(&message);
    }
}

// Finds the card by its name, as a search after a loss must, and opens a
// device on it.
static bool Open(Watch* watch)
{
    mrhiAdapterRequestDef request = mrhiDefaultAdapterRequestDef();
    request.allowSoftware = true;
    mrhiRequestId id;
    mrhiInstanceNotification record;
    mrhiAdapterId adapters[8];
    size_t count = 0;
    if (mrhiInstance_RequestAdapters(watch->instance, &request, &id) != mrhi_success ||
        mrhiInstance_TakeNotification(watch->instance, &record) != mrhi_success ||
        mrhiInstance_GetAdapters(watch->instance, adapters, 8, &count) != mrhi_success)
    {
        return false;
    }
    for (size_t i = 0; i < count && i < 8; ++i)
    {
        mrhiAdapterInfo info;
        if (mrhiAdapter_GetInfo(watch->instance, adapters[i], &info) != mrhi_success)
        {
            continue;
        }
        // The library's name has no NUL at its end.
        char name[MRHI_ADAPTER_NAME_BYTES + 1] = {0};
        memcpy(name, info.name, info.nameLength);
        if (strstr(name, watch->card) == nullptr)
        {
            continue;
        }
        mrhiDeviceDef def = mrhiDefaultDeviceDef();
        def.adapter = adapters[i];
        mrhiResult opened = mrhiCreateDevice(watch->instance, &def, &watch->device, &id);
        if (opened == mrhi_success)
        {
            opened = mrhiInstance_TakeNotification(watch->instance, &record);
            opened = opened == mrhi_success ? record.outcome : opened;
        }
        if (opened == mrhi_success || opened != watch->opened)
        {
            Tell("a device on %s: %s", name, mrhiGetResultName(opened));
        }
        watch->opened = opened;
        watch->adapter = adapters[i];
        watch->configured = false;
        return opened == mrhi_success;
    }
    if (watch->opened != mrhi_empty)
    {
        Tell("no card's name has \"%s\" (%zu found)", watch->card, count);
    }
    watch->opened = mrhi_empty;
    return false;
}

// Opens a device in place of a lost one, asking once a second while the card
// is away.
static bool OpenAgain(Watch* watch)
{
    mrhiDeviceLossReport report = {0};
    (void)mrhiDevice_GetLossReport(watch->device, &report);
    Tell("the device is lost: %.*s", (int)report.messageLength, report.message);
    for (int i = 0; i < MOST_OPENINGS && !s_closed; ++i)
    {
        mrhiDestroyDevice(watch->device);
        watch->device = nullptr;
        if (Open(watch))
        {
            return true;
        }
        Pump();
        Sleep(1000); // hygiene: run by hand, the card is away for a while
    }
    return s_closed;
}

// Configures the surface again when the window's size or the colors its
// screen shows changed. A window without area keeps what it has.
static void Follow(Watch* watch)
{
    RECT area = {0};
    (void)GetClientRect(watch->window, &area);
    mrhiSurfaceCaps caps = {0};
    if (mrhiSurface_GetCaps(watch->instance, watch->surface, watch->adapter, &caps) !=
            mrhi_success ||
        !caps.presentable || area.right <= 0 || area.bottom <= 0)
    {
        return;
    }
    bool hdr = false;
    for (uint32_t i = 0; i < caps.colorCount; ++i)
    {
        hdr = hdr || caps.colors[i].transfer == mrhi_transferPq;
    }
    if (caps.colorCount != watch->colors || hdr != watch->hdr)
    {
        Tell("its screen shows %u kinds of color, %s HDR", caps.colorCount, hdr ? "with" : "no");
        watch->colors = caps.colorCount;
        watch->hdr = hdr;
        watch->outdated = true;
    }
    const bool sized =
        watch->width != (uint32_t)area.right || watch->height != (uint32_t)area.bottom;
    if (watch->configured && !watch->outdated && !sized)
    {
        return;
    }
    mrhiSurfaceConfig config = mrhiDefaultSurfaceConfig();
    config.surface = watch->surface;
    config.color = caps.colors[0];
    config.width = (uint32_t)area.right;
    config.height = (uint32_t)area.bottom;
    mrhiResult answered = mrhiDevice_ConfigureSurface(watch->device, &config);
    if (sized || answered != watch->answered)
    {
        Tell("%ld by %ld: %s", area.right, area.bottom, mrhiGetResultName(answered));
    }
    // A refusal may leave the surface as it was or unconfigured: the next turn
    // asks again, as a game would while a screen comes back.
    watch->configured = answered == mrhi_success;
    watch->outdated = false;
    watch->answered = answered;
    watch->width = config.width;
    watch->height = config.height;
}

// Clears the image to a color that moves, so that a picture that stands is
// seen: the first answer that was not success, or success.
static mrhiResult Clear(const Watch* watch, mrhiResourceId image)
{
    const float shade = (float)(watch->frames % 256) / 255.0f;
    mrhiPassDef def = mrhiDefaultPassDef();
    def.colorTargets[0] = (mrhiColorTarget){
        .resource = image,
        .load = mrhi_loadClear,
        .store = mrhi_storeKeep,
        .clear = {shade, 0.3f, 1.0f - shade, 1.0f},
    };
    def.colorTargetCount = 1;
    mrhiPassId pass;
    mrhiRequestId token;
    mrhiResult result = mrhiAddPass(watch->device, &def, &pass);
    result = result == mrhi_success ? mrhiDevice_CompileFrame(watch->device) : result;
    result = result == mrhi_success ? mrhiPass_Begin(watch->device, pass) : result;
    result = result == mrhi_success ? mrhiPass_End(watch->device, pass) : result;
    return result == mrhi_success ? mrhiDevice_SubmitFrame(watch->device, &token) : result;
}

static void Draw(Watch* watch)
{
    mrhiDeviceNotification record;
    while (mrhiDevice_TakeNotification(watch->device, &record) == mrhi_success)
    {
    }
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiResult begun = mrhiDevice_BeginFrame(watch->device, &frame);
    if (begun == mrhi_errorCapacity)
    {
        const double since = Milliseconds();
        (void)mrhiDevice_WaitNotification(watch->device, 1000000000);
        if (Milliseconds() - since > LONG_WAIT_MS)
        {
            Tell("waited %.0f ms for a frame to end", Milliseconds() - since);
        }
        return;
    }
    if (begun != mrhi_success)
    {
        return;
    }
    mrhiResourceId image = {0};
    const double start = Milliseconds();
    mrhiResult acquired = mrhiAcquireSurfaceImage(watch->device, watch->surface, &image);
    const double waited = Milliseconds() - start;
    if (acquired != watch->acquired)
    {
        Tell("an image: %s, after %llu frames", mrhiGetResultName(acquired), watch->frames);
        watch->acquired = acquired;
    }
    // A second without an image is what occluded promises while a screen is off.
    if (waited > LONG_WAIT_MS && acquired != mrhi_occluded)
    {
        Tell("waited %.0f ms for an image", waited);
    }
    if (image.index1 == 0)
    {
        (void)mrhiDevice_DropFrame(watch->device);
        // An image that no longer fits is configured anew, whatever the size.
        watch->outdated = acquired == mrhi_errorOutOfDate || acquired == mrhi_errorState;
        Sleep(20); // hygiene: run by hand, as a game rests while it is hidden
        return;
    }
    mrhiResult drawn = Clear(watch, image);
    if (drawn != mrhi_success)
    {
        Tell("the frame: %s", mrhiGetResultName(drawn));
        (void)mrhiDevice_DropFrame(watch->device);
    }
    watch->outdated = acquired == mrhi_suboptimal;
    ++watch->frames;
}

// One turn of the loop, unless the device is lost, which the loop itself
// mends.
static void Step(Watch* watch)
{
    if (mrhiDevice_GetState(watch->device) == mrhi_deviceReady)
    {
        Follow(watch);
        if (watch->configured)
        {
            Draw(watch);
        }
        else
        {
            Sleep(50); // hygiene: run by hand, the surface is not configured yet
        }
    }
}

static bool MakeWindow(Watch* watch)
{
    const WNDCLASSW kind = {
        .lpfnWndProc = Handle,
        .hInstance = GetModuleHandleW(nullptr),
        .hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)),
        .lpszClassName = L"mrhiWindowWatch",
    };
    (void)RegisterClassW(&kind);
    watch->window =
        CreateWindowExW(0, kind.lpszClassName, L"window_watch", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                        CW_USEDEFAULT, 960, 600, nullptr, nullptr, kind.hInstance, nullptr);
    const mrhiSurfaceSourceWin32 source = {
        .chain = {.type = mrhi_structSurfaceSourceWin32},
        .hinstance = kind.hInstance,
        .hwnd = watch->window,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    (void)SetWindowLongPtrW(watch->window, GWLP_USERDATA, (LONG_PTR)watch);
    (void)ShowWindow(watch->window, SW_SHOW);
    return watch->window != nullptr &&
           mrhiCreateSurface(watch->instance, &def, &watch->surface) == mrhi_success;
}

int main(int argc, char** argv)
{
    if (argc != 2 || argv[1][0] == '\0')
    {
        printf("usage: window_watch <part of a card's name>\n");
        return 2;
    }
    // Sizes in the screen's own pixels, also on one with another scale.
    (void)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Watch watch = {.card = argv[1], .acquired = mrhi_empty, .answered = mrhi_empty};
    const mrhiInstanceDef def = mrhiDefaultInstanceDef();
    bool going = mrhiCreateInstance(&def, &watch.instance) == mrhi_success && Open(&watch) &&
                 MakeWindow(&watch);
    while (going && !s_closed)
    {
        Pump();
        if (mrhiDevice_GetState(watch.device) == mrhi_deviceLost)
        {
            going = OpenAgain(&watch);
            continue;
        }
        Step(&watch);
    }
    Tell("%s after %llu frames", going ? "closed" : "cannot go on", watch.frames);
    mrhiDestroyDevice(watch.device);
    mrhiDestroyInstance(watch.instance);
    return going ? 0 : 1;
}
