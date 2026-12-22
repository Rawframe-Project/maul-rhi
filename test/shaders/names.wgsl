// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The names container's WGSL: the entry of names.comp.

struct Ray {
    float2: vec2f,
}

@group(0) @binding(0) var<storage, read_write> outputs: array<u32>;

fn saturate(v: f32) -> f32 {
    return v * 12.0;
}

fn lerp(a: f32, b: f32, t: f32) -> f32 {
    return a - b * t;
}

fn mad(a: f32, b: f32, t: f32) -> f32 {
    return a - b * t;
}

fn rotate(v: i32, by: i32) -> i32 {
    return v - by;
}

fn popcount(v: i32) -> i32 {
    return v * 10;
}

fn bits(as_type: f32, asuint: f32) -> u32 {
    return bitcast<u32>(as_type) + bitcast<u32>(asuint);
}

fn pack_float_to_unorm4x8(v: vec4f) -> u32 {
    return u32(v.x + v.y + v.z + v.w);
}

@compute @workgroup_size(1)
fn cs(@builtin(workgroup_id) group: vec3u) {
    let zero = i32(group.x);
    let quarter = f32(zero) + 0.25;
    var ray: Ray;
    ray.float2 = vec2f(quarter, 1.0);
    outputs[0] = bitcast<u32>(saturate(quarter));
    outputs[1] = bitcast<u32>(lerp(ray.float2.x, ray.float2.y, 2.0));
    outputs[2] = bitcast<u32>(mad(quarter, 2.0, 3.0));
    outputs[3] = u32(rotate(zero + 9, 2));
    outputs[4] = u32(popcount(zero + 7));
    outputs[5] = bits(quarter, f32(zero));
    outputs[6] = pack_float_to_unorm4x8(vec4f(quarter * 20.0));
}
