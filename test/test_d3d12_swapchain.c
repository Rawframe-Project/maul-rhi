// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// D3D12 swapchains' acquired images, from a fake DXGI swapchain that
// answers only its back buffer's index: the image handed out is the
// index plus one, and an index past the swapchain's images loses the
// device instead of naming an image it does not have. A window without
// area, or a minimized one, is occluded, and so is one DXGI takes no
// present of in a second.

#include "d3d12_swapchain.h"
#include "test_harness.h"

static UINT s_backBuffer;

static UINT STDMETHODCALLTYPE BackBuffer(IDXGISwapChain3* self)
{
    (void)self;
    return s_backBuffer;
}

static void TestAcquired(void)
{
    IDXGISwapChain3Vtbl table = {.GetCurrentBackBufferIndex = BackBuffer};
    IDXGISwapChain3 fake = {.lpVtbl = &table};
    // No window, which is never minimized, and a wait already spent, so
    // the acquire reads the index at once.
    mrhiD3d12Swapchain swapchain = {.swapchain = &fake, .waited = true};
    uint32_t next[1];
    mrhiD3d12Swapchains swapchains = {.swapchains = &swapchain};
    (void)mrhiD3d12InitSlots(&swapchains.slots, next, 1);
    uint64_t handle = mrhiD3d12TakeSlot(&swapchains.slots);
    s_backBuffer = MRHI_D3D12_IMAGES - 1;
    uint64_t image = 0;
    mrhiResult status = mrhiD3d12Acquire(&swapchains, handle, &image);
    CHECK((status == mrhi_success || status == mrhi_suboptimal) && image == MRHI_D3D12_IMAGES,
          "the last image");
    s_backBuffer = MRHI_D3D12_IMAGES;
    image = 1;
    CHECK(mrhiD3d12Acquire(&swapchains, handle, &image) == mrhi_errorDeviceLost && image == 0,
          "an index past the images");
}

// The answers for a window as it loses its area and gets it back.
static void TestEmpty(void)
{
    HINSTANCE program = GetModuleHandleW(nullptr);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0,
                                  0, 64, 48, nullptr, nullptr, program, nullptr);
    HANDLE room = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(window != nullptr && room != nullptr, "a window and an event");
    IDXGISwapChain3Vtbl table = {.GetCurrentBackBufferIndex = BackBuffer};
    IDXGISwapChain3 fake = {.lpVtbl = &table};
    mrhiD3d12Swapchain swapchain = {
        .swapchain = &fake, .window = window, .waitable = room, .width = 64, .height = 48};
    uint32_t next[1];
    mrhiD3d12Swapchains swapchains = {.swapchains = &swapchain};
    (void)mrhiD3d12InitSlots(&swapchains.slots, next, 1);
    uint64_t handle = mrhiD3d12TakeSlot(&swapchains.slots);
    s_backBuffer = 0;
    uint64_t image = 1;
    CHECK(mrhiD3d12Acquire(&swapchains, handle, &image) == mrhi_occluded && image == 0,
          "no present taken in a second");
    (void)SetEvent(room);
    CHECK(mrhiD3d12Acquire(&swapchains, handle, &image) == mrhi_success && image == 1,
          "a window that fits");
    static const int kEmpty[][2] = {{0, 0}, {64, 0}, {0, 48}};
    for (size_t i = 0; i < sizeof(kEmpty) / sizeof(kEmpty[0]); ++i)
    {
        (void)SetWindowPos(window, nullptr, 0, 0, kEmpty[i][0], kEmpty[i][1],
                           SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        CHECK(mrhiD3d12Acquire(&swapchains, handle, &image) == mrhi_occluded && image == 0,
              "a window without area");
    }
    (void)SetWindowPos(window, nullptr, 0, 0, 32, 48, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(mrhiD3d12Acquire(&swapchains, handle, &image) == mrhi_suboptimal && image == 1,
          "another size");
    (void)ShowWindow(window, SW_SHOWMINNOACTIVE);
    CHECK(mrhiD3d12Acquire(&swapchains, handle, &image) == mrhi_occluded, "a minimized window");
    (void)DestroyWindow(window);
    (void)CloseHandle(room);
}

int main(void)
{
    TestAcquired();
    TestEmpty();
    return s_failures == 0 ? 0 : 1;
}
