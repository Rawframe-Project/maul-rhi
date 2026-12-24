// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The depth_heap container's vertex entry "vs": one triangle over the
// whole target.

#version 450

void main()
{
    vec2 at = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    gl_Position = vec4(at * 4.0 - 1.0, 0.0, 1.0);
}
