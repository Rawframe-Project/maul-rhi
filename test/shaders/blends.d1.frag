// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The blends container's fragment entry "d1" (dualSourceBlending): two
// blend sources at location 0, of one component each.

#version 450

layout(location = 0, index = 0) out float first;
layout(location = 0, index = 1) out float second;

void main()
{
    first = float(0.0);
    second = float(0.0);
}
