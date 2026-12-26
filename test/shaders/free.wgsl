// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The free container's WGSL: the entries of free.early.vert, free.late.vert
// and free.frag.

struct Root {
    turn: vec4f,
    slope: vec4f,
}

struct Late {
    @builtin(position) @invariant at: vec4f,
    @location(0) light: f32,
}

var<immediate> root: Root;

fn place(vertex: u32) -> vec4f {
    var corners = array<vec2f, 6>(vec2f(0, 0), vec2f(1, 0), vec2f(0, 1), vec2f(0, 1),
                                  vec2f(1, 0), vec2f(1, 1));
    let cell = vertex / 6u;
    let at = (vec2f(f32(cell % 16u), f32(cell / 16u)) + corners[vertex % 6u]) / 8.0 - 1.0;
    let turned = vec2f(at.x * root.turn.x - at.y * root.turn.y,
                       at.x * root.turn.y + at.y * root.turn.x) * root.turn.z + root.turn.w;
    let depth = turned.x * root.slope.x + turned.y * root.slope.y +
                turned.x * turned.y * root.slope.z + root.slope.w;
    return vec4f(turned, depth, 1.0 + turned.y * root.slope.z);
}

@vertex
fn early(@builtin(vertex_index) vertex: u32) -> @builtin(position) @invariant vec4f {
    return place(vertex);
}

@vertex
fn late(@builtin(vertex_index) vertex: u32) -> Late {
    let at = place(vertex);
    let light = at.x * root.slope.x + at.y * root.slope.y + at.x * at.y * root.slope.z + at.z * at.w;
    return Late(at, light);
}

@fragment
fn fs(@location(0) light: f32) -> @location(0) vec4f {
    return vec4f(select(0.0, 1.0, light < -100.0), 1.0, 0.0, 1.0);
}
