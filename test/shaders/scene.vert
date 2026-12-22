// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The frame benchmark's vertex entry "vs": a position from a vertex
// buffer, moved by a uniform buffer in table 0.

#version 450

layout(set = 0, binding = 0) uniform Placement
{
    vec4 offset;
} placement;

layout(location = 0) in vec3 position;
layout(location = 0) out vec2 uv;

void main()
{
    uv = position.xy;
    gl_Position = vec4(position + placement.offset.xyz, 1.0);
}
