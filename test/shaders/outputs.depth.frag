// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The outputs container's fragment entry "fd": white at location 0, and
// a depth of 0.5.

#version 450

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(1.0);
    gl_FragDepth = 0.5;
}
