// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The inputs_past container's vertex entry "vl16": four floats at
// location 16, the default vertexAttributes limit, which it reads into a
// point at the origin.

#version 450

layout(location = 16) in vec4 value;

void main()
{
    gl_Position = vec4(float(value.x) * 0.0, 0.0, 0.0, 1.0);
}
