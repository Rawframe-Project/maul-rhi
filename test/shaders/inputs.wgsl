// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The inputs container's WGSL: the entries of its vertex sources and
// inputs.frag.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

@vertex
fn vf1(@location(0) value: f32) -> @builtin(position) vec4f {
    return vec4f(f32(value) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vf2(@location(0) value: vec2<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vf3(@location(0) value: vec3<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vf4(@location(0) value: vec4<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vu1(@location(0) value: u32) -> @builtin(position) vec4f {
    return vec4f(f32(value) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vu2(@location(0) value: vec2<u32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vu3(@location(0) value: vec3<u32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vu4(@location(0) value: vec4<u32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vi1(@location(0) value: i32) -> @builtin(position) vec4f {
    return vec4f(f32(value) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vi2(@location(0) value: vec2<i32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vi3(@location(0) value: vec3<i32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vi4(@location(0) value: vec4<i32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vl1(@location(1) value: vec4<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vl4(@location(4) value: vec4<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vl5(@location(5) value: vec4<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@vertex
fn vl15(@location(15) value: vec4<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@fragment
fn fs() -> @location(0) vec4f {
    return vec4f(0.0, 1.0, 0.0, 1.0);
}
