// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The free_kernel container's WGSL: the entry of free_kernel.comp. WGSL has no
// isnan and lets a browser assume that there is neither a NaN nor an infinity,
// so the kernel looks at the bits.

struct Values {
    given: array<f32, 6>,
    nans: u32,
    infinities: u32,
    sum: f32,
    made: u32,
    spare: array<u32, 2>,
}

@group(0) @binding(0) var<storage, read_write> values: Values;

@compute @workgroup_size(1)
fn cs() {
    var nan = 0u;
    var infinite = 0u;
    for (var i = 0u; i < 6u; i++) {
        let bits = bitcast<u32>(values.given[i]) & 0x7fffffffu;
        nan |= select(0u, 257u << i, bits > 0x7f800000u);
        infinite |= select(0u, 257u << i, bits == 0x7f800000u);
    }
    values.nans = nan;
    values.infinities = infinite;
    values.sum = (values.given[2] + values.given[3]) - values.given[3];
    let product = bitcast<u32>(values.given[1] * values.given[4]) & 0x7fffffffu;
    let large = bitcast<u32>(values.given[1] * values.given[2]) & 0x7fffffffu;
    values.made = select(0u, 15u, product > 0x7f800000u) | select(0u, 48u, large == 0x7f800000u);
}
