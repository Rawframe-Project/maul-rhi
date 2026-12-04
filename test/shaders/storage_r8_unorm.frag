// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The storage_r8_unorm container's fragment entry "fs": binds 2D
// r8_unorm read-only, 2D r8_unorm write-only, 3D r8_unorm read-only and
// 3D r8_unorm write-only storage textures and writes one color.

#version 450

layout(set = 0, binding = 0, r8) readonly uniform image2D image0;
layout(set = 0, binding = 1, r8) writeonly uniform image2D image1;
layout(set = 0, binding = 2, r8) readonly uniform image3D image2;
layout(set = 0, binding = 3, r8) writeonly uniform image3D image3;

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(0.0, 1.0, 0.0, 1.0);
    color += imageLoad(image0, ivec2(0)) * 0.0;
    imageStore(image1, ivec2(0), vec4(0.0));
    color += imageLoad(image2, ivec3(0)) * 0.0;
    imageStore(image3, ivec3(0), vec4(0.0));
}
