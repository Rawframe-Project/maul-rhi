// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The discards container's fragment entry "ended": white, but nothing in the
// four rows at the top, whose fragments end.

#version 450

layout(location = 0) out vec4 color;

void main()
{
    if (gl_FragCoord.y < 4.0)
    {
        discard;
    }
    color = vec4(1.0);
}
