// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The choosing benchmark's vertex entry "vs": a vertex placed by its model's
// rows, which are the instance's, and by the view.

#version 450

layout(std140, set = 0, binding = 0) uniform View
{
    mat4 clip;
} view;

// A position, and a shade.
layout(location = 0) in vec4 point;
layout(location = 1) in vec4 row0;
layout(location = 2) in vec4 row1;
layout(location = 3) in vec4 row2;

layout(location = 0) out vec2 shade;

void main()
{
    vec4 at = vec4(point.xyz, 1.0);
    vec4 placed = vec4(dot(row0, at), dot(row1, at), dot(row2, at), 1.0);
    shade = vec2(point.w, placed.y * 0.05);
    gl_Position = view.clip * placed;
}
