// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The depth_heap container's fragment entry "fs": the first texel of two
// depth textures of the pass's heap, named by index in the root block, as
// red and green.

#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require

layout(push_constant) uniform Root
{
    uint first;
    uint second;
} root;

layout(set = 4, binding = 0) uniform texture2D depths[];

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(texelFetch(depths[root.first], ivec2(0), 0).r,
                 texelFetch(depths[root.second], ivec2(0), 0).r, 0.0, 1.0);
}
