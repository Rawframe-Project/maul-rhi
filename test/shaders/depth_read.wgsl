// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The depth_read container's WGSL: the entries of depth_read.vert and
// depth_read.frag.

@group(0) @binding(0) var depths: texture_depth_2d;

@vertex
fn vs(@builtin(vertex_index) vertex: u32) -> @builtin(position) vec4f {
    let at = vec2f(f32(vertex & 1u), f32(vertex >> 1u));
    return vec4f(at * 4.0 - 1.0, 0.0, 1.0);
}

@fragment
fn fs() -> @location(0) vec4f {
    return vec4f(textureLoad(depths, vec2i(0), 0), 0.0, 0.0, 1.0);
}
