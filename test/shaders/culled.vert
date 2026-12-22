// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The culled container's vertex entry "vs": a corner of the cell the
// instance's number lists, placed from a storage buffer, its color
// sampled from a texture and its blue read from a storage texture.

#version 450

layout(std430, set = 0, binding = 0) readonly buffer Visible
{
    uint visible[];
};

layout(std430, set = 0, binding = 1) readonly buffer Places
{
    uvec2 places[];
};

layout(set = 0, binding = 2) uniform texture2D colors;
layout(set = 0, binding = 3) uniform sampler colorSampler;
layout(set = 0, binding = 4, r32ui) uniform readonly uimage2D blues;

layout(location = 0) out vec4 color;

void main()
{
    uvec2 place = places[visible[gl_InstanceIndex]];
    vec2 at = vec2(place) + vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    vec4 sampled =
        textureLod(sampler2D(colors, colorSampler), (vec2(place) + 0.5) / 4.0, 0.0);
    uint blue = imageLoad(blues, ivec2(place)).x;
    color = vec4(sampled.xy, float(blue) / 255.0, 1.0);
    gl_Position = vec4(at.x / 2.0 - 1.0, 1.0 - at.y / 2.0, 0.0, 1.0);
}
