// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The inputs container's vertex entry "vi1": one signed integer component at location 0,
// which it reads into a point at the origin.

#version 450

layout(location = 0) in int value;

void main()
{
    gl_Position = vec4(float(value) * 0.0, 0.0, 0.0, 1.0);
}
