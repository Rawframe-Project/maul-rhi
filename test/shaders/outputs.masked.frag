// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The outputs container's fragment entry "fm": white at location 0, and
// every sample in the sample mask, written so that it is not optimized
// out.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(location = 0) out vec4 color;

void main()
{
    gl_SampleMask[0] = -1;
    color = vec4(1.0);
}
