// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The storage_rg11b10_ufloat container's WGSL: the entries of
// storage_rg11b10_ufloat.vert and storage_rg11b10_ufloat.frag, with the
// CTS's use of each texture.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

@group(0) @binding(0) var tex0: texture_storage_2d<rg11b10ufloat, read>;
@group(0) @binding(1) var tex1: texture_storage_2d<rg11b10ufloat, write>;
@group(0) @binding(2) var tex2: texture_storage_3d<rg11b10ufloat, read>;
@group(0) @binding(3) var tex3: texture_storage_3d<rg11b10ufloat, write>;

@vertex
fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}

@fragment
fn fs() -> @location(0) vec4f {
    _ = tex0;
    _ = tex1;
    _ = tex2;
    _ = tex3;
    return vec4f(0.0, 1.0, 0.0, 1.0);
}
