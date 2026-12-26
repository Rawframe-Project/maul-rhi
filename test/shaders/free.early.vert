// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The free container's vertex entry "early": 16 by 16 cells of two triangles,
// turned by the root block, as a pass that writes depth alone draws them. Its
// position is marked invariant, and "late" computes the same one.

#version 450

layout(push_constant) uniform Root
{
    vec4 turn;
    vec4 slope;
};

invariant gl_Position;

vec4 place(uint vertex)
{
    const vec2 kCorners[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0),
                                    vec2(1, 1));
    uint cell = vertex / 6u;
    vec2 at = (vec2(float(cell % 16u), float(cell / 16u)) + kCorners[vertex % 6u]) / 8.0 - 1.0;
    vec2 turned =
        vec2(at.x * turn.x - at.y * turn.y, at.x * turn.y + at.y * turn.x) * turn.z + turn.w;
    float depth =
        turned.x * slope.x + turned.y * slope.y + turned.x * turned.y * slope.z + slope.w;
    return vec4(turned, depth, 1.0 + turned.y * slope.z);
}

void main()
{
    gl_Position = place(uint(gl_VertexIndex));
}
