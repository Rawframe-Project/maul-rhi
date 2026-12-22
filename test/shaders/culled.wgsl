// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The culled container's WGSL: the entries of culled.vert and
// culled.frag.

@group(0) @binding(0) var<storage, read> visible: array<u32>;
@group(0) @binding(1) var<storage, read> places: array<vec2u>;
@group(0) @binding(2) var colors: texture_2d<f32>;
@group(0) @binding(3) var colorSampler: sampler;
@group(0) @binding(4) var blues: texture_storage_2d<r32uint, read>;

struct Varying {
    @builtin(position) position: vec4f,
    @location(0) color: vec4f,
}

@vertex
fn vs(@builtin(vertex_index) vertex: u32, @builtin(instance_index) instance: u32) -> Varying {
    let place = places[visible[instance]];
    let at = vec2f(place) + vec2f(f32(vertex & 1u), f32(vertex >> 1u));
    let sampled = textureSampleLevel(colors, colorSampler, (vec2f(place) + 0.5) / 4.0, 0.0);
    let blue = textureLoad(blues, place).x;
    return Varying(vec4f(at.x / 2.0 - 1.0, 1.0 - at.y / 2.0, 0.0, 1.0),
                   vec4f(sampled.xy, f32(blue) / 255.0, 1.0));
}

@fragment
fn fs(@location(0) color: vec4f) -> @location(0) vec4f {
    return color;
}
