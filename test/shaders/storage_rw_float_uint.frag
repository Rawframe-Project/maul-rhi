// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The storage_rw_float_uint container's fragment entry "fs": binds 2D
// r32_float read-write, 3D r32_float read-write, 2D r32_uint read-write
// and 3D r32_uint read-write storage textures and writes one color.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(set = 0, binding = 0, r32f) uniform image2D image0;
layout(set = 0, binding = 1, r32f) uniform image3D image1;
layout(set = 0, binding = 2, r32ui) uniform uimage2D image2;
layout(set = 0, binding = 3, r32ui) uniform uimage3D image3;

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(0.0, 1.0, 0.0, 1.0);
    imageStore(image0, ivec2(0), imageLoad(image0, ivec2(0)));
    imageStore(image1, ivec3(0), imageLoad(image1, ivec3(0)));
    imageStore(image2, ivec2(0), imageLoad(image2, ivec2(0)));
    imageStore(image3, ivec3(0), imageLoad(image3, ivec3(0)));
}
