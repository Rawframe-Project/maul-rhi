// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The samplers container's WGSL: the entry of samplers.comp.

struct Root {
    word: u32,
}

var<immediate> root: Root;
@group(0) @binding(0) var<storage, read_write> outputs: array<u32>;
@group(0) @binding(1) var texels: texture_2d<f32>;
@group(1) @binding(0) var first: sampler;
@group(1) @binding(1) var second: sampler;
@group(1) @binding(2) var third: sampler;
@group(1) @binding(3) var fourth: sampler;

@compute @workgroup_size(1)
fn cs() {
    let at = vec2<f32>(1.25, 0.5);
    var seen = select(0u, 1u, textureSampleLevel(texels, first, at, 0.0).r > 0.5);
    seen |= select(0u, 2u, textureSampleLevel(texels, second, at, 0.0).r > 0.5);
    seen |= select(0u, 4u, textureSampleLevel(texels, third, at, 0.0).r > 0.5);
    seen |= select(0u, 8u, textureSampleLevel(texels, fourth, at, 0.0).r > 0.5);
    outputs[root.word] = seen;
}
