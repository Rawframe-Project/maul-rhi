// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The free container's fragment entry "fs": green.

#version 450

layout(location = 0) in float light;
layout(location = 0) out vec4 color;

void main()
{
    color = vec4(light < -100.0 ? 1.0 : 0.0, 1.0, 0.0, 1.0);
}
