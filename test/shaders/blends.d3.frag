// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The blends container's fragment entry "d3" (dualSourceBlending): two
// blend sources at location 0, of three components each.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(location = 0, index = 0) out vec3 first;
layout(location = 0, index = 1) out vec3 second;

void main()
{
    first = vec3(0.0);
    second = vec3(0.0);
}
