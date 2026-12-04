// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The storage_rw_sint container's fragment entry "fs": binds 2D
// r32_sint read-write and 3D r32_sint read-write storage textures and
// writes one color.

#version 450

layout(set = 0, binding = 0, r32i) uniform iimage2D image0;
layout(set = 0, binding = 1, r32i) uniform iimage3D image1;

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(0.0, 1.0, 0.0, 1.0);
    imageStore(image0, ivec2(0), imageLoad(image0, ivec2(0)));
    imageStore(image1, ivec3(0), imageLoad(image1, ivec3(0)));
}
