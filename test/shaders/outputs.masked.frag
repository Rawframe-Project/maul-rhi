// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The outputs container's fragment entry "fm": white at location 0, and
// every sample in the sample mask, written so that it is not optimized
// out.

#version 450

layout(location = 0) out vec4 color;

void main()
{
    gl_SampleMask[0] = -1;
    color = vec4(1.0);
}
