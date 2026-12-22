// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The culled container's fragment entry "fs": the vertex stage's color.

#version 450

layout(location = 0) in vec4 color;

layout(location = 0) out vec4 target;

void main()
{
    target = color;
}
