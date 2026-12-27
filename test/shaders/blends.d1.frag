// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The blends container's fragment entry "d1" (dualSourceBlending): two
// blend sources at location 0, of one component each.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(location = 0, index = 0) out float first;
layout(location = 0, index = 1) out float second;

void main()
{
    first = float(0.0);
    second = float(0.0);
}
