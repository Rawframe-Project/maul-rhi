// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The choosing benchmark's fragment entry "fs": the group's color, shaded.

#version 450

layout(std140, set = 1, binding = 0) uniform Group
{
    vec4 color;
} group;

layout(location = 0) in vec2 shade;

layout(location = 0) out vec4 outColor;

void main()
{
    outColor = vec4(group.color.rgb * (0.5 + 0.5 * shade.x) + vec3(shade.y), 1.0);
}
