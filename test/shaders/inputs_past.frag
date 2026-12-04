// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The inputs_past container's fragment entry "fs": green, as the CTS's
// vertex_state pipelines draw.

#version 450

layout(location = 0) out vec4 color;

void main()
{
    color = vec4(0.0, 1.0, 0.0, 1.0);
}
