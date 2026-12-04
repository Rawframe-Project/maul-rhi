// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The outputs container's fragment entry "f1": black at location 1, with
// nothing at location 0.

#version 450

layout(location = 1) out vec4 color;

void main()
{
    color = vec4(0.0);
}
