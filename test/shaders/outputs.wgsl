// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The outputs container's WGSL: the entries of outputs.vert and its four
// fragment sources.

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
