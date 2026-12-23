// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Expands indirect draws' records for a D3D12 pipeline that reads its
// first vertex or instance: each record of `words` 32-bit words is
// written after a copy of its last two, the base vertex and first
// instance its command signature sets as root constants. A multi-draw's
// records follow one another from the byte at[0].x (`run` is 1); those of
// single draws lie at a byte each of `at`, at most 56 a dispatch (`run`
// is 0). tools/gen_kernels.py compiles it to src/generated/d3d12_expand.h.

#define EXPAND_ROOT                                                                                \
    "RootConstants(num32BitConstants=60, b0), SRV(t0), UAV(u0)"

cbuffer Shape : register(b0)
{
    uint count;
    uint words;
    uint run;
    uint unused;
    uint4 at[14];
};

ByteAddressBuffer records : register(t0);
RWByteAddressBuffer expanded : register(u0);

[RootSignature(EXPAND_ROOT)]
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint record = id.x;
    if (record >= count)
    {
        return;
    }
    uint from = run != 0 ? at[0].x + record * words * 4 : at[record / 4][record % 4];
    uint to = record * (words + 2) * 4;
    expanded.Store2(to, records.Load2(from + (words - 2) * 4));
    for (uint word = 0; word < words; ++word)
    {
        expanded.Store(to + 8 + word * 4, records.Load(from + word * 4));
    }
}
