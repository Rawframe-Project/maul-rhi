// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The inputs container's vertex entry "vu3": three unsigned integer components at location 0,
// which it reads into a point at the origin.

#version 450

layout(location = 0) in uvec3 value;

void main()
{
    gl_Position = vec4(float(value.x) * 0.0, 0.0, 0.0, 1.0);
}
