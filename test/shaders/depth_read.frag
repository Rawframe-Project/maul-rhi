// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The depth_read container's fragment entry "fs": the first texel of the
// first mip a view of a depth texture shows, as red.

#version 450
#extension GL_EXT_samplerless_texture_functions : require

layout(set = 0, binding = 0) uniform texture2D depths;

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(texelFetch(depths, ivec2(0), 0).r, 0.0, 0.0, 1.0);
}
