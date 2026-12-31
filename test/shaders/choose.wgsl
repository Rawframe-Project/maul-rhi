// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The choosing benchmark's WGSL: the entry of choose.comp.

struct View {
    clip: mat4x4f,
    sides: array<vec4f, 6>,
    eye: vec4f,
    enough: vec4f,
    many: vec4u,
    room: array<vec4f, 3>,
}

struct Model {
    rows: array<vec4f, 3>,
    scale: vec4f,
}

struct Piece {
    sphere: vec4f,
    over: vec4f,
    error: f32,
    over_error: f32,
    first: u32,
    count: u32,
}

@group(0) @binding(0) var<uniform> views: array<View, 6>;
@group(0) @binding(1) var<storage, read> models: array<Model>;
@group(0) @binding(2) var<storage, read> pieces: array<Piece>;
@group(0) @binding(3) var<storage, read> candidates: array<vec4u>;
@group(0) @binding(4) var<storage, read_write> draws: array<u32>;
@group(0) @binding(5) var<storage, read_write> counts: array<atomic<u32>>;

fn is_enough(center: vec3f, radius: f32, error: f32, view: u32) -> bool {
    let away = max(length(center - views[view].eye.xyz) - radius, 0.0);
    return error <= away * views[view].enough.x + views[view].enough.y;
}

fn placed(model: u32, point: vec3f) -> vec3f {
    let at = vec4f(point, 1.0);
    return vec3f(dot(models[model].rows[0], at), dot(models[model].rows[1], at),
                 dot(models[model].rows[2], at));
}

@compute @workgroup_size(64)
fn choose(@builtin(global_invocation_id) id: vec3u) {
    let view = id.y;
    let at = id.x;
    let many = views[view].many;
    if (at >= many.x) {
        return;
    }
    let candidate = candidates[at];
    let piece = pieces[candidate.y];
    let scale = models[candidate.x].scale.x;
    let center = placed(candidate.x, piece.sphere.xyz);
    let radius = piece.sphere.w * scale;
    var taken = is_enough(center, radius, piece.error * scale, view) &&
                !is_enough(placed(candidate.x, piece.over.xyz), piece.over.w * scale,
                           piece.over_error * scale, view);
    for (var i = 0u; i < 6u; i++) {
        taken = taken && dot(views[view].sides[i], vec4f(center, 1.0)) >= -radius;
    }
    var place = at;
    if (many.z != 0u) {
        if (!taken) {
            return;
        }
        place = candidate.w + atomicAdd(&counts[view * many.y + candidate.z], 1u);
    }
    let first = (view * many.x + place) * 5u;
    draws[first] = piece.count;
    draws[first + 1u] = select(0u, 1u, taken);
    draws[first + 2u] = piece.first;
    draws[first + 3u] = 0u;
    draws[first + 4u] = candidate.x;
}
