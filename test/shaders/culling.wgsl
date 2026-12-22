// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The culling container's WGSL: the entry of culling.comp.

@group(0) @binding(0) var<storage, read> alive: array<u32>;
@group(0) @binding(1) var<storage, read_write> listed: array<u32>;
@group(0) @binding(2) var<storage, read_write> arguments: array<atomic<u32>, 5>;

@compute @workgroup_size(4)
fn cs(@builtin(global_invocation_id) id: vec3u) {
    if (alive[id.x] != 0u) {
        let at = atomicAdd(&arguments[1], 1u);
        listed[at] = id.x;
    }
}
