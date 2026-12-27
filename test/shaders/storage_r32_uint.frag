// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The storage_r32_uint container's fragment entry "fs": binds 2D
// r32_uint read-only, 2D r32_uint write-only, 3D r32_uint read-only and
// 3D r32_uint write-only storage textures and writes one color.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(set = 0, binding = 0, r32ui) readonly uniform uimage2D image0;
layout(set = 0, binding = 1, r32ui) writeonly uniform uimage2D image1;
layout(set = 0, binding = 2, r32ui) readonly uniform uimage3D image2;
layout(set = 0, binding = 3, r32ui) writeonly uniform uimage3D image3;

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(0.0, 1.0, 0.0, 1.0);
    color += vec4(imageLoad(image0, ivec2(0))) * 0.0;
    imageStore(image1, ivec2(0), uvec4(0u));
    color += vec4(imageLoad(image2, ivec3(0))) * 0.0;
    imageStore(image3, ivec3(0), uvec4(0u));
}
