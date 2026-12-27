// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2026 Sirac Ozmen
// Copyright 2019 WebGPU CTS Contributors
//
// The linear container's WGSL: the entries of linear.comp and
// linear.gi.comp, each reading one flattened index as the CTS's
// dispatch,linear_indexing_range shader does.
// Written after the WebGPU CTS's shaders, whose license is in
// LICENSES/BSD-3-Clause-webgpu-cts.txt.

requires linear_indexing;

@compute @workgroup_size(1, 1, 1)
fn wi(@builtin(workgroup_index) index: u32) {
    _ = index;
}

@compute @workgroup_size(2, 1, 1)
fn gi(@builtin(global_invocation_index) index: u32) {
    _ = index;
}
