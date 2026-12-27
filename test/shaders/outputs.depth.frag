// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The outputs container's fragment entry "fd": white at location 0, and
// a depth of 0.5.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(1.0);
    gl_FragDepth = 0.5;
}
