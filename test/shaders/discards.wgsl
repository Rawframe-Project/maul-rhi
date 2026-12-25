// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The discards container's WGSL: the entries of discards.vert and its
// fragment sources.

@vertex
fn vs(@builtin(vertex_index) vertex: u32) -> @builtin(position) vec4f {
    let at = vec2f(f32(vertex & 1u), f32(vertex >> 1u));
    return vec4f(at * 4.0 - 1.0, 0.0, 1.0);
}

@fragment
fn demoted(@builtin(position) at: vec4f) -> @location(0) vec4f {
    if (at.x < 4.0) {
        discard;
    }
    return vec4f(1.0);
}

@fragment
fn ended(@builtin(position) at: vec4f) -> @location(0) vec4f {
    if (at.y < 4.0) {
        discard;
    }
    return vec4f(1.0);
}
