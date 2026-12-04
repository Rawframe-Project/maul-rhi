// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The blends container's fragment entry "d2" (dualSourceBlending): two
// blend sources at location 0, of two components each.

#version 450

layout(location = 0, index = 0) out vec2 first;
layout(location = 0, index = 1) out vec2 second;

void main()
{
    first = vec2(0.0);
    second = vec2(0.0);
}
