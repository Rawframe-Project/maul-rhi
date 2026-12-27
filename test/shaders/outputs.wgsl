// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The outputs container's WGSL: the entries of outputs.vert and its
// fragment sources.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

@vertex
fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}

@fragment
fn f1() -> @location(1) vec4f {
    return vec4f();
}

struct Masked {
    @builtin(sample_mask) mask: u32,
    @location(0) color: vec4f,
}

@fragment
fn fm() -> Masked {
    var o: Masked;
    o.mask = 0xFFFFFFFFu;
    o.color = vec4f(1.0);
    return o;
}

@fragment
fn fu() -> @location(0) vec4u {
    return vec4u();
}

@fragment
fn fi() -> @location(0) vec4i {
    return vec4i();
}

@fragment
fn on() {
}

@fragment
fn of1() -> @location(0) f32 {
    return f32();
}

@fragment
fn of2() -> @location(0) vec2f {
    return vec2f();
}

@fragment
fn of3() -> @location(0) vec3f {
    return vec3f();
}

@fragment
fn ou1() -> @location(0) u32 {
    return u32();
}

@fragment
fn ou2() -> @location(0) vec2u {
    return vec2u();
}

@fragment
fn ou3() -> @location(0) vec3u {
    return vec3u();
}

@fragment
fn oi1() -> @location(0) i32 {
    return i32();
}

@fragment
fn oi2() -> @location(0) vec2i {
    return vec2i();
}

@fragment
fn oi3() -> @location(0) vec3i {
    return vec3i();
}

struct Deep {
    @builtin(frag_depth) depth: f32,
    @location(0) color: vec4f,
}

@fragment
fn fd() -> Deep {
    return Deep(0.5, vec4f(1.0));
}
