// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The D3D12 debug layer for the suites that run the D3D12 driver:
// turned on, with GPU-based validation, when MAUL_RHI_D3D12_DEBUG is
// set and not empty, before the library opens a device. D3D12 keeps one
// device per adapter, so watching each adapter's device first watches
// the library's too.

#ifndef MAUL_RHI_TEST_D3D12_DEBUG_H
#define MAUL_RHI_TEST_D3D12_DEBUG_H

#include <stdbool.h>
#include <stdint.h>

// Turns the debug layer on where asked and watches every adapter's
// device, printing each error it reports. synchronizedQueues keeps the
// layer's synchronized command queue validation, which holds a queue's
// later calls until the fences it waits for are met: a suite that holds
// a queue behind a fence it signals from the CPU turns it off, since
// the layer may never let that queue go.
void mrhiTestWatchD3d12(bool synchronizedQueues);

// Whether the debug layer was turned on. A suite that counts a list's calls
// through the runtime's tables needs it: without it a graphics card's lists
// may have tables of their own, and the suite counts none.
bool mrhiTestD3d12Layer(void);

// The errors the debug layer has reported so far.
uint32_t mrhiTestD3d12Errors(void);

#endif // MAUL_RHI_TEST_D3D12_DEBUG_H
