// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The relay container's WGSL: the entries of relay.comp and relay.in.comp.

@group(0) @binding(0) var<storage, read> inputs: array<u32>;
@group(0) @binding(1) var<storage, read_write> outputs: array<u32>;
@group(0) @binding(2) var<storage, read> steps: array<u32>;

@compute @workgroup_size(64)
fn cs(@builtin(global_invocation_id) id: vec3u, @builtin(workgroup_id) group: vec3u) {
    let value = inputs[id.x];
    var work = value + 1u;
    for (var n = 0u; n < steps[0] * (group.x % 4u + 1u); n++) {
        work = work * 1664525u + 1013904223u;
    }
    outputs[4095u - id.x] = select(value + 1u, 0u, work == 0u && value > 1000u);
}

@compute @workgroup_size(64)
fn in_place(@builtin(global_invocation_id) id: vec3u, @builtin(workgroup_id) group: vec3u) {
    let value = outputs[id.x];
    var work = value + 1u;
    for (var n = 0u; n < steps[0] * (group.x % 4u + 1u); n++) {
        work = work * 1664525u + 1013904223u;
    }
    outputs[id.x] = select(value + 1u, 0u, work == 0u && value > 1000u);
}
