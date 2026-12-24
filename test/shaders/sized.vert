// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The sized container's vertex entry "vs": one triangle over the whole
// target, green where a storage buffer holds as many words as the one
// vertex buffer says, else red. Metal is told the length through a buffer
// of its own, among the vertex buffers' indices.

#version 450

layout(set = 0, binding = 0, std430) readonly buffer Words
{
    uint words[];
};

layout(location = 0) in float count;

layout(location = 0) out vec4 varyingColor;

void main()
{
    bool right = uint(words.length()) == uint(count);
    varyingColor = right ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
    vec2 at = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    gl_Position = vec4(at * 4.0 - 1.0, 0.0, 1.0);
}
