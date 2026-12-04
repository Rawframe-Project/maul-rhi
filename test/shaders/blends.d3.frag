// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The blends container's fragment entry "d3" (dualSourceBlending): two
// blend sources at location 0, of three components each.

#version 450

layout(location = 0, index = 0) out vec3 first;
layout(location = 0, index = 1) out vec3 second;

void main()
{
    first = vec3(0.0);
    second = vec3(0.0);
}
