// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The storage_bgra8_unorm container's WGSL: the entries of
// storage_bgra8_unorm.vert and storage_bgra8_unorm.frag, with the CTS's
// use of each texture.

@group(0) @binding(0) var tex0: texture_storage_2d<bgra8unorm, write>;
@group(0) @binding(1) var tex1: texture_storage_3d<bgra8unorm, write>;

@vertex
fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}

@fragment
fn fs() -> @location(0) vec4f {
    _ = tex0;
    _ = tex1;
    return vec4f(0.0, 1.0, 0.0, 1.0);
}
