// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The inputs container's vertex entry "vu3": three unsigned integer components at location 0,
// which it reads into a point at the origin.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(location = 0) in uvec3 value;

void main()
{
    gl_Position = vec4(float(value.x) * 0.0, 0.0, 0.0, 1.0);
}
