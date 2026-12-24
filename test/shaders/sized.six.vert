// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The sized container's vertex entry "six": one triangle over the whole
// target, green where each of six vertex buffers holds its own number,
// else red.

#version 450

layout(location = 0) in float a;
layout(location = 1) in float b;
layout(location = 2) in float c;
layout(location = 3) in float d;
layout(location = 4) in float e;
layout(location = 5) in float f;

layout(location = 0) out vec4 varyingColor;

void main()
{
    bool right = a == 5.0 && b == 1.0 && c == 2.0 && d == 3.0 && e == 4.0 && f == 6.0;
    varyingColor = right ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
    vec2 at = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    gl_Position = vec4(at * 4.0 - 1.0, 0.0, 1.0);
}
