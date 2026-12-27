// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The blends container's WGSL: the entries of blends.vert and its three
// fragment sources.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

enable dual_source_blending;

@vertex
fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}

struct Sources1 {
    @location(0) @blend_src(0) first: f32,
    @location(0) @blend_src(1) second: f32,
}

@fragment
fn d1() -> Sources1 {
    return Sources1(f32(), f32());
}

struct Sources2 {
    @location(0) @blend_src(0) first: vec2f,
    @location(0) @blend_src(1) second: vec2f,
}

@fragment
fn d2() -> Sources2 {
    return Sources2(vec2f(), vec2f());
}

struct Sources3 {
    @location(0) @blend_src(0) first: vec3f,
    @location(0) @blend_src(1) second: vec3f,
}

@fragment
fn d3() -> Sources3 {
    return Sources3(vec3f(), vec3f());
}
