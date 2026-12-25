// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The discards container's fragment entry "demoted": white, but nothing in
// the four columns on the left, whose fragments go on as helpers.

#version 450
#extension GL_EXT_demote_to_helper_invocation : require

layout(location = 0) out vec4 color;

void main()
{
    if (gl_FragCoord.x < 4.0)
    {
        demote;
    }
    color = vec4(1.0);
}
