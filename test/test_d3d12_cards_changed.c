// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The cards and screens after they changed under a running program, as a
// driver's update changes them: DXGI's factory from before is no longer
// current and names cards that are gone. The suite makes any factory such a
// one by wrapping DXGI's own calls in this process, and puts them back at the
// end. A search, a device's opening and a surface's capabilities each see the
// cards there are now, and a device open meanwhile goes on. Skipped where
// there is no D3D12 adapter, unless MAUL_RHI_REQUIRE_D3D12 is set.

// getenv is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include "test_harness.h"

#include "maul-rhi/device.h"
#include "maul-rhi/frame.h"
#include "maul-rhi/instance.h"
#include "maul-rhi/surface.h"

#include <dxgi1_6.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

// DXGI's own calls. A factory's later interfaces share the object and its
// table with the earlier ones.
static IDXGIFactory6Vtbl s_own;
// The factory last asked for a card, and the one from before the change with
// the times it was asked since.
static IDXGIFactory6* s_asked;
static IDXGIFactory6* s_before;
static uint32_t s_beforeAsked;

static BOOL STDMETHODCALLTYPE IsCurrent(IDXGIFactory6* factory)
{
    return factory != s_before && s_own.IsCurrent(factory);
}

// Whether a factory asked for a card is one from before the change.
static bool IsBefore(IDXGIFactory6* factory)
{
    s_asked = factory;
    s_beforeAsked += factory == s_before ? 1 : 0;
    return factory == s_before;
}

static HRESULT STDMETHODCALLTYPE EnumAdapters1(IDXGIFactory6* factory, UINT place,
                                               IDXGIAdapter1** adapterOut)
{
    return IsBefore(factory) ? DXGI_ERROR_NOT_FOUND
                             : s_own.EnumAdapters1(factory, place, adapterOut);
}

static HRESULT STDMETHODCALLTYPE EnumByPreference(IDXGIFactory6* factory, UINT place,
                                                  DXGI_GPU_PREFERENCE preference, REFIID id,
                                                  void** adapterOut)
{
    return IsBefore(factory)
               ? DXGI_ERROR_NOT_FOUND
               : s_own.EnumAdapterByGpuPreference(factory, place, preference, id, adapterOut);
}

static void Write(void* table, const void* value, size_t size)
{
    DWORD old = 0;
    CHECK(VirtualProtect(table, size, PAGE_READWRITE, &old) != 0, "the table writable");
    memcpy(table, value, size);
    CHECK(VirtualProtect(table, size, old, &old) != 0, "the table as before");
}

// Makes the factory the library asks one from before a change.
static void Change(void)
{
    s_before = s_asked;
    s_beforeAsked = 0;
}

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
    return count;
}

static mrhiDevice* Open(mrhiInstance* instance, mrhiAdapterId adapter)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.adapter = adapter;
    mrhiRequestId opened = {0};
    mrhiInstanceNotification record;
    mrhiDevice* device = nullptr;
    CHECK(mrhiCreateDevice(instance, &def, &device, &opened) == mrhi_success &&
              mrhiInstance_TakeNotification(instance, &record) == mrhi_success &&
              record.outcome == mrhi_success,
          "a device");
    return device;
}

// Whether a surface of the window presents on the adapter.
static bool Presents(mrhiInstance* instance, mrhiAdapterId adapter, HWND window)
{
    const mrhiSurfaceSourceWin32 source = {
        .chain = {.type = mrhi_structSurfaceSourceWin32},
        .hinstance = GetModuleHandleW(nullptr),
        .hwnd = window,
    };
    mrhiSurfaceDef def = mrhiDefaultSurfaceDef();
    def.next = &source.chain;
    mrhiSurfaceId surface = {0};
    mrhiSurfaceCaps caps = {0};
    CHECK(mrhiCreateSurface(instance, &def, &surface) == mrhi_success &&
              mrhiSurface_GetCaps(instance, surface, adapter, &caps) == mrhi_success,
          "a surface's capabilities");
    CHECK(mrhiDestroySurface(instance, surface) == mrhi_success, "the surface gone");
    return caps.presentable;
}

static void CheckChanges(mrhiInstance* instance, const mrhiAdapterId* adapters, size_t count)
{
    mrhiAdapterId after[8];
    Change();
    CHECK(Search(instance, after) == count && s_beforeAsked == 0, "a search after a change");
    CHECK(memcmp(after, adapters, count * sizeof(after[0])) == 0, "the cards still there");
    Change();
    mrhiDevice* device = Open(instance, adapters[count - 1]);
    CHECK(device != nullptr && s_beforeAsked == 0, "a device opened after a change");
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0,
                                  0, 64, 48, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    Change();
    CHECK(Presents(instance, adapters[count - 1], window) && s_beforeAsked == 0,
          "a surface asked after a change");
    (void)DestroyWindow(window);
    const mrhiFrameDef frame = mrhiDefaultFrameDef();
    mrhiRequestId token = {0};
    CHECK(mrhiDevice_BeginFrame(device, &frame) == mrhi_success &&
              mrhiDevice_CompileFrame(device) == mrhi_success &&
              mrhiDevice_SubmitFrame(device, &token) == mrhi_success,
          "a frame of the device open through a change");
    mrhiDestroyDevice(device);
}

int main(void)
{
    IDXGIFactory6* factory = nullptr;
    CHECK(SUCCEEDED(CreateDXGIFactory2(0, &IID_IDXGIFactory6, (void**)&factory)), "DXGI");
    if (factory == nullptr)
    {
        return 1;
    }
    IDXGIFactory6Vtbl* table = factory->lpVtbl;
    s_own = *table;
    IDXGIFactory6Vtbl wrapped = s_own;
    wrapped.IsCurrent = IsCurrent;
    wrapped.EnumAdapters1 = EnumAdapters1;
    wrapped.EnumAdapterByGpuPreference = EnumByPreference;
    Write(table, &wrapped, sizeof(wrapped));
    const mrhiInstanceDef def = mrhiDefaultInstanceDef();
    mrhiInstance* instance = nullptr;
    CHECK(mrhiCreateInstance(&def, &instance) == mrhi_success, "an instance");
    mrhiAdapterId adapters[8];
    size_t count = Search(instance, adapters);
    if (count > 0)
    {
        CHECK(s_asked != nullptr, "the library's factory seen");
        CheckChanges(instance, adapters, count);
    }
    else
    {
        const char* required = getenv("MAUL_RHI_REQUIRE_D3D12");
        CHECK(required == nullptr || required[0] == '\0', "D3D12 where required");
        printf("skip: no D3D12 adapter\n");
    }
    mrhiDestroyInstance(instance);
    Write(table, &s_own, sizeof(s_own));
    IDXGIFactory6_Release(factory);
    return s_failures == 0 ? 0 : 1;
}
