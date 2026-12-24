// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The sized container's WGSL: the entries of sized.vert, sized.six.vert
// and sized.frag.

@group(0) @binding(0) var<storage, read> words: array<u32>;

struct Varying {
    @builtin(position) position: vec4f,
    @location(0) color: vec4f,
}

fn shown(vertex: u32, right: bool) -> Varying {
    let at = vec2f(f32(vertex & 1u), f32(vertex >> 1u));
    return Varying(vec4f(at * 4.0 - 1.0, 0.0, 1.0),
                   select(vec4f(1.0, 0.0, 0.0, 1.0), vec4f(0.0, 1.0, 0.0, 1.0), right));
}

@vertex
fn vs(@builtin(vertex_index) vertex: u32, @location(0) count: f32) -> Varying {
    return shown(vertex, arrayLength(&words) == u32(count));
}

@vertex
fn six(@builtin(vertex_index) vertex: u32, @location(0) a: f32, @location(1) b: f32,
       @location(2) c: f32, @location(3) d: f32, @location(4) e: f32,
       @location(5) f: f32) -> Varying {
    return shown(vertex, a == 5.0 && b == 1.0 && c == 2.0 && d == 3.0 && e == 4.0 && f == 6.0);
}

@fragment
fn fs(@location(0) color: vec4f) -> @location(0) vec4f {
    return color;
}
