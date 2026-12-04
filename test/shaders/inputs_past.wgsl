// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The inputs_past container's WGSL: the entries of inputs_past.vert
// and inputs_past.frag.

@vertex
fn vl16(@location(16) value: vec4<f32>) -> @builtin(position) vec4f {
    return vec4f(f32(value.x) * 0.0, 0.0, 0.0, 1.0);
}

@fragment
fn fs() -> @location(0) vec4f {
    return vec4f(0.0, 1.0, 0.0, 1.0);
}
