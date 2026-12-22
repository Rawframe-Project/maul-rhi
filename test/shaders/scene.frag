// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The frame benchmark's fragment entry "fs": everything of table 1, as
// many bindings as rawframe-engine's scene table has: a uniform buffer,
// 7 storage buffers read, 8 samplers and 13 textures.

#version 450

layout(set = 1, binding = 0) uniform Light
{
    vec4 color;
} light;
layout(set = 1, binding = 1, std430) readonly buffer Data0
{
    vec4 value;
} data0;
layout(set = 1, binding = 2, std430) readonly buffer Data1
{
    vec4 value;
} data1;
layout(set = 1, binding = 3, std430) readonly buffer Data2
{
    vec4 value;
} data2;
layout(set = 1, binding = 4, std430) readonly buffer Data3
{
    vec4 value;
} data3;
layout(set = 1, binding = 5, std430) readonly buffer Data4
{
    vec4 value;
} data4;
layout(set = 1, binding = 6, std430) readonly buffer Data5
{
    vec4 value;
} data5;
layout(set = 1, binding = 7, std430) readonly buffer Data6
{
    vec4 value;
} data6;
layout(set = 1, binding = 8) uniform sampler sampler0;
layout(set = 1, binding = 9) uniform sampler sampler1;
layout(set = 1, binding = 10) uniform sampler sampler2;
layout(set = 1, binding = 11) uniform sampler sampler3;
layout(set = 1, binding = 12) uniform sampler sampler4;
layout(set = 1, binding = 13) uniform sampler sampler5;
layout(set = 1, binding = 14) uniform sampler sampler6;
layout(set = 1, binding = 15) uniform sampler sampler7;
layout(set = 1, binding = 16) uniform texture2D image0;
layout(set = 1, binding = 17) uniform texture2D image1;
layout(set = 1, binding = 18) uniform texture2D image2;
layout(set = 1, binding = 19) uniform texture2D image3;
layout(set = 1, binding = 20) uniform texture2D image4;
layout(set = 1, binding = 21) uniform texture2D image5;
layout(set = 1, binding = 22) uniform texture2D image6;
layout(set = 1, binding = 23) uniform texture2D image7;
layout(set = 1, binding = 24) uniform texture2D image8;
layout(set = 1, binding = 25) uniform texture2D image9;
layout(set = 1, binding = 26) uniform texture2D image10;
layout(set = 1, binding = 27) uniform texture2D image11;
layout(set = 1, binding = 28) uniform texture2D image12;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

void main()
{
    vec4 sum = light.color;
    sum += data0.value;
    sum += data1.value;
    sum += data2.value;
    sum += data3.value;
    sum += data4.value;
    sum += data5.value;
    sum += data6.value;
    sum += texture(sampler2D(image0, sampler0), uv);
    sum += texture(sampler2D(image1, sampler1), uv);
    sum += texture(sampler2D(image2, sampler2), uv);
    sum += texture(sampler2D(image3, sampler3), uv);
    sum += texture(sampler2D(image4, sampler4), uv);
    sum += texture(sampler2D(image5, sampler5), uv);
    sum += texture(sampler2D(image6, sampler6), uv);
    sum += texture(sampler2D(image7, sampler7), uv);
    sum += texture(sampler2D(image8, sampler0), uv);
    sum += texture(sampler2D(image9, sampler1), uv);
    sum += texture(sampler2D(image10, sampler2), uv);
    sum += texture(sampler2D(image11, sampler3), uv);
    sum += texture(sampler2D(image12, sampler4), uv);
    outColor = sum;
}
