// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The late_loads container's WGSL: the entry of late_loads.comp.

@group(0) @binding(0) var<storage, read_write> outputs: array<u32>;

var<private> own: u32;
var<workgroup> held: u32;
var<workgroup> many: array<u32, 4>;

fn change(by: u32) -> u32 {
    own += by;
    held += by;
    many[by & 3u] += by;
    return 1u;
}

fn privateBefore(by: u32) -> u32 {
    return own * 100u + change(by);
}

fn sharedBefore(by: u32) -> u32 {
    return held * 100u + change(by);
}

fn elementBefore(by: u32) -> u32 {
    return many[by & 3u] * 100u + change(by);
}

fn branchBefore(by: u32) -> u32 {
    let before = own * 100u;
    var changed = 0u;
    if (by > 4u) {
        changed = change(by);
    }
    return before + changed;
}

fn readOwn() -> u32 {
    return own;
}

fn readMany() -> u32 {
    return many[1];
}

fn calledBefore(by: u32) -> u32 {
    return readOwn() * 100u + change(by);
}

@compute @workgroup_size(1)
fn cs(@builtin(workgroup_id) group: vec3u) {
    let zero = group.x;
    own = zero + 3u;
    held = zero + 4u;
    many[1] = zero + 5u;
    outputs[0] = privateBefore(zero + 5u);
    outputs[1] = sharedBefore(zero + 5u);
    outputs[2] = elementBefore(zero + 5u);
    outputs[3] = branchBefore(zero + 5u);
    outputs[4] = own * 100u + change(zero + 5u);
    outputs[5] = held * 100u + change(zero + 5u);
    outputs[6] = calledBefore(zero + 5u);
    outputs[7] = readMany() * 100u + change(zero + 5u);
}
