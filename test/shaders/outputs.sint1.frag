// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The outputs container's fragment entry "oi1": one signed integer
// component at location 0.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(location = 0) out int color;

void main()
{
    color = int(0);
}
