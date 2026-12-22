// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The frame benchmark's WGSL: the entries of scene.vert and .frag.

struct Placement {
    offset: vec4f,
}

@group(0) @binding(0) var<uniform> placement: Placement;
@group(1) @binding(0) var<uniform> light: vec4f;
@group(1) @binding(1) var<storage, read> data0: vec4f;
@group(1) @binding(2) var<storage, read> data1: vec4f;
@group(1) @binding(3) var<storage, read> data2: vec4f;
@group(1) @binding(4) var<storage, read> data3: vec4f;
@group(1) @binding(5) var<storage, read> data4: vec4f;
@group(1) @binding(6) var<storage, read> data5: vec4f;
@group(1) @binding(7) var<storage, read> data6: vec4f;
@group(1) @binding(8) var sampler0: sampler;
@group(1) @binding(9) var sampler1: sampler;
@group(1) @binding(10) var sampler2: sampler;
@group(1) @binding(11) var sampler3: sampler;
@group(1) @binding(12) var sampler4: sampler;
@group(1) @binding(13) var sampler5: sampler;
@group(1) @binding(14) var sampler6: sampler;
@group(1) @binding(15) var sampler7: sampler;
@group(1) @binding(16) var image0: texture_2d<f32>;
@group(1) @binding(17) var image1: texture_2d<f32>;
@group(1) @binding(18) var image2: texture_2d<f32>;
@group(1) @binding(19) var image3: texture_2d<f32>;
@group(1) @binding(20) var image4: texture_2d<f32>;
@group(1) @binding(21) var image5: texture_2d<f32>;
@group(1) @binding(22) var image6: texture_2d<f32>;
@group(1) @binding(23) var image7: texture_2d<f32>;
@group(1) @binding(24) var image8: texture_2d<f32>;
@group(1) @binding(25) var image9: texture_2d<f32>;
@group(1) @binding(26) var image10: texture_2d<f32>;
@group(1) @binding(27) var image11: texture_2d<f32>;
@group(1) @binding(28) var image12: texture_2d<f32>;

struct Varyings {
    @builtin(position) position: vec4f,
    @location(0) uv: vec2f,
}

@vertex
fn vs(@location(0) position: vec3f) -> Varyings {
    var out: Varyings;
    out.uv = position.xy;
    out.position = vec4f(position + placement.offset.xyz, 1.0);
    return out;
}

@fragment
fn fs(@location(0) uv: vec2f) -> @location(0) vec4f {
    var sum = light;
    sum += data0;
    sum += data1;
    sum += data2;
    sum += data3;
    sum += data4;
    sum += data5;
    sum += data6;
    sum += textureSample(image0, sampler0, uv);
    sum += textureSample(image1, sampler1, uv);
    sum += textureSample(image2, sampler2, uv);
    sum += textureSample(image3, sampler3, uv);
    sum += textureSample(image4, sampler4, uv);
    sum += textureSample(image5, sampler5, uv);
    sum += textureSample(image6, sampler6, uv);
    sum += textureSample(image7, sampler7, uv);
    sum += textureSample(image8, sampler0, uv);
    sum += textureSample(image9, sampler1, uv);
    sum += textureSample(image10, sampler2, uv);
    sum += textureSample(image11, sampler3, uv);
    sum += textureSample(image12, sampler4, uv);
    return sum;
}
