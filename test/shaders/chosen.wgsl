// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The choosing benchmark's WGSL: the entries of chosen.vert and chosen.frag.

struct View {
    clip: mat4x4f,
}

struct Group {
    color: vec4f,
}

struct Varying {
    @builtin(position) position: vec4f,
    @location(0) shade: vec2f,
}

@group(0) @binding(0) var<uniform> view: View;
@group(1) @binding(0) var<uniform> material: Group;

@vertex
fn vs(@location(0) point: vec4f, @location(1) row0: vec4f, @location(2) row1: vec4f,
      @location(3) row2: vec4f) -> Varying {
    let at = vec4f(point.xyz, 1.0);
    let placed = vec4f(dot(row0, at), dot(row1, at), dot(row2, at), 1.0);
    return Varying(view.clip * placed, vec2f(point.w, placed.y * 0.05));
}

@fragment
fn fs(input: Varying) -> @location(0) vec4f {
    return vec4f(material.color.rgb * (0.5 + 0.5 * input.shade.x) + vec3f(input.shade.y), 1.0);
}
