// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The inputs container's vertex entry "vl1": four floats at location 1,
// which it reads into a point at the origin.

#version 450

layout(location = 1) in vec4 value;

void main()
{
    gl_Position = vec4(float(value.x) * 0.0, 0.0, 0.0, 1.0);
}
