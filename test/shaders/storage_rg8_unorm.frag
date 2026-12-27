// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The storage_rg8_unorm container's fragment entry "fs": binds 2D
// rg8_unorm read-only, 2D rg8_unorm write-only, 3D rg8_unorm read-only
// and 3D rg8_unorm write-only storage textures and writes one color.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

#version 450

layout(set = 0, binding = 0, rg8) readonly uniform image2D image0;
layout(set = 0, binding = 1, rg8) writeonly uniform image2D image1;
layout(set = 0, binding = 2, rg8) readonly uniform image3D image2;
layout(set = 0, binding = 3, rg8) writeonly uniform image3D image3;

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(0.0, 1.0, 0.0, 1.0);
    color += imageLoad(image0, ivec2(0)) * 0.0;
    imageStore(image1, ivec2(0), vec4(0.0));
    color += imageLoad(image2, ivec3(0)) * 0.0;
    imageStore(image3, ivec3(0), vec4(0.0));
}
