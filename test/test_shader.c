// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Shader containers: every rule of docs/user/shader-container-format.md broken
// once against a container built here, the shaders a device makes from
// them, and, given a file tools/mrhi_container.py wrote and what it
// should hold, a check that the library reads it the same way.

// fopen is standard C; MSVC's runtime deprecates it for its own.
#define _CRT_SECURE_NO_WARNINGS

#include "capabilities_core.h"
#include "container.h"
#include "spirv_caps.h"
#include "test_container.h"
#include "test_device_setup.h"

#include "maul-rhi/shader.h"

#include <stdlib.h>
#include <string.h>

static void TestDefault(void)
{
    Reset();
    Assemble();
    mrhiContainer container;
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success, "it parses");
    CHECK(memcmp(container.digest, s_container + 16, MRHI_DIGEST_BYTES) == 0, "its digest");
    CHECK(container.rootBlockBytes == 16 && container.entryCount == 3 &&
              container.bindingCount == 6 && container.inputCount == 1 &&
              container.outputCount == 1 && container.variableCount == 2 &&
              container.constantCount == 1 && !container.float16 &&
              container.builtins == mrhi_builtinFrontFacing && container.spirvBytes == 20 &&
              container.wgslBytes == 8 && container.stringBytes == 6,
          "its counts");
    mrhiShaderEntry compute = mrhiContainerEntry(&container, 2);
    CHECK(compute.stage == mrhi_stageCompute && compute.nameOffset == 4 &&
              compute.nameLength == 2 && compute.workgroup[0] == 8 && compute.workgroup[2] == 1 &&
              compute.workgroupStorageBytes == 1024,
          "an entry");
    mrhiShaderEntry vertex = mrhiContainerEntry(&container, 0);
    CHECK(vertex.inputCount == 1 && vertex.outputCount == 0 && vertex.variableCount == 1,
          "the vertex entry's input and output");
    mrhiShaderEntry fragment = mrhiContainerEntry(&container, 1);
    CHECK(fragment.firstVariable == 1 && fragment.variableCount == 1 &&
              fragment.builtins == mrhi_builtinFrontFacing,
          "the fragment entry's input and builtin");
    mrhiShaderBinding uniform = mrhiContainerBinding(&container, 0);
    CHECK(uniform.kind == mrhi_bindingUniformBuffer && uniform.minSize == 64 &&
              uniform.stages == (mrhi_stageVertex | mrhi_stageFragment),
          "a buffer binding");
    mrhiShaderBinding storage = mrhiContainerBinding(&container, 5);
    CHECK(storage.table == 1 && storage.slot == 1 && storage.access == mrhi_storageWriteOnly &&
              storage.format == mrhi_formatRgba8Unorm &&
              storage.viewDimension == mrhi_texture2dArray,
          "a storage texture binding");
    CHECK(mrhiContainerInput(&container, 0).location == 3 &&
              mrhiContainerInput(&container, 0).type == mrhi_scalarFloat32 &&
              mrhiContainerInput(&container, 0).components == 3,
          "the input");
    CHECK(mrhiContainerOutput(&container, 0).components == 4, "the output");
    mrhiShaderVariable variable = mrhiContainerVariable(&container, 1);
    CHECK(variable.type == mrhi_scalarFloat32 && variable.components == 2 &&
              variable.interpolation == mrhi_interpolationPerspective &&
              variable.sampling == mrhi_samplingCenter,
          "an inter-stage variable");
    mrhiShaderConstant constant = mrhiContainerConstant(&container, 0);
    CHECK(constant.id == 7 && constant.type == mrhi_constantFloat32 && constant.bits == 0x3F800000u,
          "the constant");
    uint32_t optional[] = {BINDINGS, INPUTS, OUTPUTS, CONSTANTS, VARIABLES};
    for (size_t i = 0; i < sizeof(optional) / sizeof(optional[0]); ++i)
    {
        Reset();
        // The counts naming records of the section go first.
        Put16(Record(ENTRIES, 0, 48) + 26, optional[i] == INPUTS ? 0 : 1);
        Put16(Record(ENTRIES, 1, 48) + 30, optional[i] == OUTPUTS ? 0 : 1);
        Put16(Record(ENTRIES, 0, 48) + 34, optional[i] == VARIABLES ? 0 : 1);
        Put16(Record(ENTRIES, 1, 48) + 34, optional[i] == VARIABLES ? 0 : 1);
        Put16(Record(ENTRIES, 1, 48) + 32, optional[i] == VARIABLES ? 0 : 1);
        DropSection(optional[i]);
        CHECK(Built() == mrhi_success, "an optional section left out");
    }
    Reset();
    s_sections[META].size = 0;
    mrhiContainer bare;
    Assemble();
    CHECK(mrhiParseContainer(s_container, s_size, &bare) == mrhi_success &&
              bare.rootBlockBytes == 0,
          "the meta left out: an empty root block");
}

// A tag the library does not know is a later version's, wherever it
// lies and whatever else is wrong with the table.
static void TestTags(void)
{
    uint32_t unknown[] = {0, 18, 100, UINT32_MAX};
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); ++i)
    {
        Reset();
        s_sections[s_sectionCount++] = (Section){.type = unknown[i], .size = 3};
        CHECK(Built() == mrhi_errorVersion, "an unknown tag after the known ones");
        Reset();
        s_sections[WGSL].type = unknown[i];
        CHECK(Built() == mrhi_errorVersion, "an unknown tag in a known one's place");
    }
    Reset();
    s_sections[s_sectionCount++] = (Section){.type = 100, .size = 8};
    Assemble();
    Put64(s_container + 64 + (size_t)(s_sectionCount - 1) * 24 + 8, 0);
    Seal();
    CHECK(Parse() == mrhi_errorVersion, "an unknown tag over the header");
}

static void TestHeader(void)
{
    Reset();
    Assemble();
    CHECK(mrhiParseContainer(s_container, 63, &(mrhiContainer){0}) == mrhi_errorFormat,
          "shorter than a header");
    s_container[0] = 'm';
    CHECK(Parse() == mrhi_errorFormat, "another magic");
    Assemble();
    for (uint32_t earlier = 1; earlier < 6; ++earlier)
    {
        Put32(s_container + 4, earlier);
        CHECK(Parse() == mrhi_errorVersion, "an earlier version");
    }
    Put32(s_container + 4, 7);
    CHECK(Parse() == mrhi_errorVersion, "a later version");
    Assemble();
    Put32(s_container + 4, 0);
    CHECK(Parse() == mrhi_errorVersion, "version 0");
    Assemble();
    Put64(s_container + 8, s_size + 8);
    CHECK(Parse() == mrhi_errorFormat, "a size past the bytes");
    Assemble();
    CHECK(mrhiParseContainer(s_container, s_size - 8, &(mrhiContainer){0}) == mrhi_errorFormat,
          "fewer bytes than its size");
    Assemble();
    s_container[s_size - 1] ^= 1;
    CHECK(Parse() == mrhi_errorFormat, "a damaged byte");
    Assemble();
    s_container[20] ^= 0x80;
    CHECK(Parse() == mrhi_errorFormat, "a damaged digest");
    for (size_t at = 52; at < 64; at += 4)
    {
        Assemble();
        s_container[at] = 1;
        Seal();
        CHECK(Parse() == mrhi_errorFormat, "a header zero that is not zero");
    }
    Assemble();
    Put32(s_container + 48, MRHI_MAX_CONTAINER_SECTIONS + 1);
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "too many sections");
    Assemble();
    Put32(s_container + 48, 30);
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "a table past the end");
}

// Sets section index's offset, or size, in the assembled table.
static void Move(uint32_t index, uint64_t offset, uint64_t size)
{
    Put64(s_container + 64 + (size_t)index * 24 + 8, offset);
    Put64(s_container + 64 + (size_t)index * 24 + 16, size);
    Seal();
}

static uint64_t OffsetOf(uint32_t index)
{
    const uint8_t* at = s_container + 64 + (size_t)index * 24 + 8;
    uint64_t value = 0;
    for (int i = 7; i >= 0; --i)
    {
        value = value << 8 | at[i];
    }
    return value;
}

static void TestSections(void)
{
    Reset();
    Assemble();
    Move(WGSL, OffsetOf(WGSL) + 4, 4);
    CHECK(Parse() == mrhi_errorFormat, "a misaligned section");
    Assemble();
    Move(META, 64, 16);
    CHECK(Parse() == mrhi_errorFormat, "a section in the table");
    Reset();
    Assemble();
    Move(WGSL, s_size, 0);
    CHECK(Parse() == mrhi_errorFormat, "an empty section at the end");
    Assemble();
    Move(WGSL, OffsetOf(WGSL), 0 - OffsetOf(WGSL));
    CHECK(Parse() == mrhi_errorFormat, "a section whose end wraps to 0");
    Reset();
    while (s_sectionCount < MRHI_MAX_CONTAINER_SECTIONS + 1)
    {
        s_sections[s_sectionCount++] = (Section){.type = 100, .size = 8};
    }
    CHECK(Built() == mrhi_errorFormat, "one section too many, counted before any tag is read");
    Reset();
    Assemble();
    uint32_t fit = (uint32_t)((s_size - 64) / 24);
    Put32(s_container + 48, fit + 1);
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "a table a record past the end");
    Assemble();
    Move(WGSL, OffsetOf(SPIRV), 8);
    CHECK(Parse() == mrhi_errorFormat, "overlapping sections");
    Assemble();
    Move(WGSL, OffsetOf(WGSL), 9);
    CHECK(Parse() == mrhi_errorFormat, "a section a byte past the end");
    Assemble();
    uint8_t first[24];
    memcpy(first, s_container + 64, 24);
    memmove(s_container + 64, s_container + 88, 24);
    memcpy(s_container + 88, first, 24);
    Seal();
    CHECK(Parse() == mrhi_success, "touching sections listed out of order");
    Assemble();
    Move(WGSL, OffsetOf(WGSL), UINT64_MAX);
    CHECK(Parse() == mrhi_errorFormat, "a size that wraps");
    Assemble();
    s_container[64 + 4] = 1;
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "a table zero that is not zero");
    Reset();
    s_sections[s_sectionCount++] = s_sections[CONSTANTS];
    CHECK(Built() == mrhi_errorFormat, "a known section twice");
    Reset();
    s_sections[s_sectionCount++] = s_sections[WGSL];
    CHECK(Built() == mrhi_errorFormat, "the last known section twice");
    uint32_t required[] = {STRINGS, ENTRIES, SPIRV, WGSL};
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); ++i)
    {
        Reset();
        DropSection(required[i]);
        CHECK(Built() == mrhi_errorFormat, "a required section left out");
    }
    Reset();
    s_sections[ENTRIES].size = 0;
    CHECK(Built() == mrhi_errorFormat, "no entries");
    // The constants laid out last, then emptied where they lie, so that
    // only their size breaks a rule: no entry names them.
    Reset();
    Section constants = s_sections[CONSTANTS];
    s_sections[CONSTANTS] = s_sections[VARIABLES];
    s_sections[VARIABLES] = constants;
    Assemble();
    s_size = OffsetOf(VARIABLES);
    Put64(s_container + 8, s_size);
    Move(VARIABLES, s_size, 0);
    CHECK(Parse() == mrhi_errorFormat, "an empty section, which a writer leaves out");
    s_sections[VARIABLES].size = 0;
    CHECK(Built() == mrhi_success, "the same container without it");
    uint32_t arrays[] = {ENTRIES, BINDINGS, INPUTS, OUTPUTS, CONSTANTS, VARIABLES};
    for (size_t i = 0; i < sizeof(arrays) / sizeof(arrays[0]); ++i)
    {
        Reset();
        s_sections[arrays[i]].size += 4;
        CHECK(Built() == mrhi_errorFormat, "a part of a record");
    }
}

static void TestMeta(void)
{
    Reset();
    s_sections[META].size = 12;
    CHECK(Built() == mrhi_errorFormat, "a short meta");
    Reset();
    Put32(s_sections[META].bytes, 18);
    CHECK(Built() == mrhi_errorFormat, "a root block not a multiple of 4");
    Reset();
    Put32(s_sections[META].bytes, MRHI_MAX_CONTAINER_ROOT_BLOCK_BYTES + 4);
    CHECK(Built() == mrhi_errorFormat, "a root block past the bound");
    Reset();
    Put32(s_sections[META].bytes, MRHI_MAX_CONTAINER_ROOT_BLOCK_BYTES);
    CHECK(Built() == mrhi_success, "a root block of the bound");
    Reset();
    s_sections[META].bytes[15] = 1;
    CHECK(Built() == mrhi_errorFormat, "a meta zero that is not zero");
    Reset();
    Put32(s_sections[META].bytes, 0);
    CHECK(Built() == mrhi_errorFormat, "a meta holding its default, which a writer leaves out");
}

// The math section says that the float math is free. The digest tells the two
// apart, so whatever a program or a driver keeps by it holds each by itself.
static void TestMath(void)
{
    mrhiContainer exact;
    mrhiContainer free;
    Reset();
    Assemble();
    CHECK(mrhiParseContainer(s_container, s_size, &exact) == mrhi_success && !exact.freeMath,
          "exact without the section");
    Reset();
    AddMath();
    Assemble();
    CHECK(mrhiParseContainer(s_container, s_size, &free) == mrhi_success && free.freeMath,
          "free with it");
    CHECK(memcmp(exact.digest, free.digest, MRHI_DIGEST_BYTES) != 0, "another digest");
    static const struct
    {
        size_t at;
        uint8_t byte;
    } kWrong[] = {{0, 0}, {0, 2}, {3, 1}, {4, 1}, {7, 1}};
    for (size_t i = 0; i < sizeof(kWrong) / sizeof(kWrong[0]); ++i)
    {
        Reset();
        AddMath();
        s_sections[s_sectionCount - 1].bytes[kWrong[i].at] = kWrong[i].byte;
        CHECK(Built() == mrhi_errorFormat, "another word than 1");
    }
    static const size_t kSizes[] = {4, 7, 9, 16};
    for (size_t i = 0; i < sizeof(kSizes) / sizeof(kSizes[0]); ++i)
    {
        Reset();
        AddMath();
        s_sections[s_sectionCount - 1].size = kSizes[i];
        CHECK(Built() == mrhi_errorFormat, "another size than 8 bytes");
    }
}

// What a record of sampled pairs may say. The default container's fragment
// entry, 1, has the filtering sampler 3 and the float texture 4.
static void TestPairs(void)
{
    Reset();
    (void)AddPairs();
    CHECK(Built() == mrhi_success, "a float texture through a filtering sampler");
    static const struct
    {
        uint16_t place[4];
        const char* what;
    } kWrong[] = {
        {{3, 4, 3, 0}, "an entry past the entries"},
        {{UINT16_MAX, 4, 3, 0}, "an entry far past them"},
        {{1, 6, 3, 0}, "a texture past the bindings"},
        {{1, UINT16_MAX, 3, 0}, "a texture far past them"},
        {{1, 4, 6, 0}, "a sampler past the bindings"},
        {{1, 4, UINT16_MAX, 0}, "a sampler far past them"},
        {{1, 0, 3, 0}, "a buffer in a texture's place"},
        {{1, 5, 3, 0}, "a storage texture in a texture's place"},
        {{1, 3, 4, 0}, "a texture and a sampler the wrong way round"},
        {{1, 4, 4, 0}, "a texture in a sampler's place"},
        {{0, 4, 3, 0}, "bindings of another stage than the vertex entry's"},
        {{2, 4, 3, 0}, "bindings of another stage than the compute entry's"},
        {{1, 4, 3, 1}, "a zero that is not zero"},
    };
    for (size_t i = 0; i < sizeof(kWrong) / sizeof(kWrong[0]); ++i)
    {
        Reset();
        uint8_t* pair = Record(AddPairs(), 0, 8);
        for (size_t at = 0; at < 4; ++at)
        {
            Put16(pair + at * 2, kWrong[i].place[at]);
        }
        CHECK(Built() == mrhi_errorFormat, kWrong[i].what);
    }
    // One stage more or less for either binding.
    for (uint32_t binding = 3; binding <= 4; ++binding)
    {
        Reset();
        (void)AddPairs();
        Put32(Record(BINDINGS, binding, 24) + 4, mrhi_stageVertex | mrhi_stageFragment);
        CHECK(Built() == mrhi_success, "a binding of the entry's stage and of another");
        Put32(Record(BINDINGS, binding, 24) + 4, mrhi_stageVertex);
        CHECK(Built() == mrhi_errorFormat, "a binding the entry's stage leaves out");
    }
    // WebGPU's rule: a filtering sampler reads float alone, and a comparison
    // sampler depth alone. Without the section the same bindings stand.
    static const mrhiSampleType kTypes[] = {mrhi_sampleFloat, mrhi_sampleUnfilterableFloat,
                                            mrhi_sampleDepth, mrhi_sampleSint, mrhi_sampleUint};
    static const mrhiSamplerBinding kSamplers[] = {mrhi_samplerFiltering, mrhi_samplerNonFiltering,
                                                   mrhi_samplerComparison};
    for (size_t t = 0; t < sizeof(kTypes) / sizeof(kTypes[0]); ++t)
    {
        for (size_t p = 0; p < sizeof(kSamplers) / sizeof(kSamplers[0]); ++p)
        {
            Reset();
            Record(BINDINGS, 4, 24)[9] = (uint8_t)kTypes[t];
            Record(BINDINGS, 3, 24)[8] = (uint8_t)kSamplers[p];
            CHECK(Built() == mrhi_success, "a texture and a sampler side by side");
            (void)AddPairs();
            const bool allowed =
                kSamplers[p] == mrhi_samplerNonFiltering ||
                kTypes[t] ==
                    (kSamplers[p] == mrhi_samplerFiltering ? mrhi_sampleFloat : mrhi_sampleDepth);
            CHECK(Built() == (allowed ? mrhi_success : mrhi_errorFormat),
                  "a texture read through a sampler as WebGPU allows");
        }
    }
}

// The records of sampled pairs rise strictly by entry, texture and sampler, so
// that a container has one encoding; how many there are is bounded by that alone,
// whatever the section's size says.
static void TestPairOrder(void)
{
    // A second texture and a second sampler, which any sample type goes with.
    for (int order = 0; order < 3; ++order)
    {
        Reset();
        Record(BINDINGS, 3, 24)[8] = mrhi_samplerNonFiltering;
        memcpy(Record(BINDINGS, 5, 24), Record(BINDINGS, 4, 24), 24);
        Record(BINDINGS, 5, 24)[2] = 1;
        uint32_t section = AddPairs();
        Put16(Record(section, 1, 8), 1);
        Put16(Record(section, 1, 8) + 2, order == 0 ? 5 : 4);
        Put16(Record(section, 1, 8) + 4, 3);
        if (order == 2)
        {
            Put16(Record(section, 0, 8) + 2, 5);
        }
        CHECK(Built() == (order == 0 ? mrhi_success : mrhi_errorFormat),
              "pairs that rise, not a pair twice and none that falls");
    }
    static const size_t kSizes[] = {1, 4, 7, 9, 12};
    for (size_t i = 0; i < sizeof(kSizes) / sizeof(kSizes[0]); ++i)
    {
        Reset();
        s_sections[AddPairs()].size = kSizes[i];
        CHECK(Built() == mrhi_errorFormat, "a part of a pair");
    }
    Reset();
    uint32_t section = AddPairs();
    for (uint32_t i = 1; i < 32; ++i)
    {
        memcpy(Record(section, i, 8), Record(section, 0, 8), 8);
    }
    CHECK(Built() == mrhi_errorFormat, "more records than there are pairs");
}

// The sections fill the container: each starts where the one before
// ends, padded with zeros to 8 bytes, and the last ends the container.
static void TestLayout(void)
{
    Reset();
    Assemble();
    CHECK(Parse() == mrhi_success, "the default, its 6 bytes of strings padded to 8");
    s_container[OffsetOf(STRINGS) + 7] = 1;
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "padding that is not zero");
    Assemble();
    size_t last = OffsetOf(VARIABLES);
    memmove(s_container + last + 8, s_container + last, s_size - last);
    memset(s_container + last, 0, 8);
    s_size += 8;
    Put64(s_container + 8, s_size);
    Move(VARIABLES, last + 8, 16);
    CHECK(Parse() == mrhi_errorFormat, "a gap of zeros before a section");
    Assemble();
    memset(s_container + s_size, 0, 8);
    s_size += 8;
    Put64(s_container + 8, s_size);
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "zeros past the last section");
}

static void TestEntries(void)
{
    mrhiShaderStages stages[] = {0, mrhi_stageVertex | mrhi_stageFragment, 8};
    for (size_t i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i)
    {
        Reset();
        Put32(Record(ENTRIES, 2, 48), stages[i]);
        CHECK(Built() == mrhi_errorFormat, "not one stage");
    }
    Reset();
    Entry(0, mrhi_stageVertex, 0, 0);
    CHECK(Built() == mrhi_errorFormat, "an empty name");
    Reset();
    Entry(0, mrhi_stageVertex, 5, 2);
    CHECK(Built() == mrhi_errorFormat, "a name past the strings");
    Reset();
    Entry(0, mrhi_stageVertex, UINT32_MAX, 2);
    CHECK(Built() == mrhi_errorFormat, "a name offset that wraps");
    Reset();
    Entry(0, mrhi_stageVertex, 2, 2);
    CHECK(Built() == mrhi_errorFormat, "a repeated name");
    Reset();
    Entry(1, mrhi_stageFragment, 0, 1);
    CHECK(Built() == mrhi_success, "a name that is the start of one before it");
    Reset();
    s_sections[STRINGS].bytes[0] = 0xFF;
    CHECK(Built() == mrhi_errorFormat, "a name that is not UTF-8");
    Reset();
    s_sections[STRINGS].bytes[1] = 0;
    CHECK(Built() == mrhi_errorFormat, "a name with NUL");
    Reset();
    memset(Record(STRINGS, 0, 6 + MRHI_MAX_CONTAINER_NAME_BYTES + 1) + 6, 'a',
           MRHI_MAX_CONTAINER_NAME_BYTES + 1);
    Entry(0, mrhi_stageVertex, 6, MRHI_MAX_CONTAINER_NAME_BYTES + 1);
    CHECK(Built() == mrhi_errorFormat, "a name past the bound");
    Entry(0, mrhi_stageVertex, 6, MRHI_MAX_CONTAINER_NAME_BYTES);
    CHECK(Built() == mrhi_success, "a name of the bound");
    for (uint32_t axis = 0; axis < 3; ++axis)
    {
        Reset();
        Put32(Record(ENTRIES, 2, 48) + 12 + axis * 4, 0);
        CHECK(Built() == mrhi_errorFormat, "a compute entry with no workgroup");
        Reset();
        Put32(Record(ENTRIES, 1, 48) + 12 + axis * 4, 1);
        CHECK(Built() == mrhi_errorFormat, "a fragment entry with a workgroup");
    }
    Reset();
    Put16(Record(ENTRIES, 1, 48) + 26, 1);
    CHECK(Built() == mrhi_errorFormat, "inputs on a fragment entry");
    Reset();
    Put16(Record(ENTRIES, 0, 48) + 30, 1);
    CHECK(Built() == mrhi_errorFormat, "outputs on a vertex entry");
    Reset();
    Put16(Record(ENTRIES, 0, 48) + 24, 1);
    CHECK(Built() == mrhi_errorFormat, "inputs past their section");
    Reset();
    Put16(Record(ENTRIES, 1, 48) + 28, UINT16_MAX);
    CHECK(Built() == mrhi_errorFormat, "outputs far past their section");
}

// Resets, then sets byte at of interface record index in section.
static mrhiResult VariableWith(uint32_t section, uint32_t index, size_t at, uint8_t value)
{
    Reset();
    Record(section, index, 8)[at] = value;
    return Built();
}

static void TestInterfaces(void)
{
    CHECK(VariableWith(INPUTS, 0, 4, mrhi_scalarNone) == mrhi_errorFormat, "an input of no type");
    CHECK(VariableWith(INPUTS, 0, 4, mrhi_scalarUint32 + 1) == mrhi_errorFormat,
          "an input of an unknown type");
    CHECK(VariableWith(INPUTS, 0, 4, mrhi_scalarFloat16) == mrhi_errorFormat,
          "a 16-bit float input");
    CHECK(VariableWith(INPUTS, 0, 4, mrhi_scalarUint32) == mrhi_success, "an unsigned input");
    CHECK(VariableWith(INPUTS, 0, 5, 0) == mrhi_errorFormat, "an input of no components");
    CHECK(VariableWith(INPUTS, 0, 5, 5) == mrhi_errorFormat, "an input of five components");
    CHECK(VariableWith(INPUTS, 0, 5, 4) == mrhi_success, "an input of four components");
    CHECK(VariableWith(INPUTS, 0, 6, 1) == mrhi_errorFormat, "an interpolated input");
    CHECK(VariableWith(INPUTS, 0, 7, 1) == mrhi_errorFormat, "a sampled input");
    CHECK(VariableWith(INPUTS, 1, 4, mrhi_scalarNone) == mrhi_errorFormat,
          "an input no entry names, of no type");
    Reset();
    Variable(INPUTS, 1, 3, mrhi_scalarUint32, 1, 0, 0);
    Put16(Record(ENTRIES, 0, 48) + 26, 2);
    CHECK(Built() == mrhi_errorFormat, "a repeated input location");
    Put32(Record(INPUTS, 1, 8), 4);
    CHECK(Built() == mrhi_success, "two input locations");

    CHECK(VariableWith(OUTPUTS, 0, 4, mrhi_scalarNone) == mrhi_errorFormat, "an output of no type");
    CHECK(VariableWith(OUTPUTS, 0, 5, 5) == mrhi_errorFormat, "an output of five components");
    CHECK(VariableWith(OUTPUTS, 0, 6, 2) == mrhi_errorFormat, "a third blend source");
    CHECK(VariableWith(OUTPUTS, 0, 6, 1) == mrhi_errorFormat, "a second source alone");
    // Dual-source blending: a second source at location 0 beside the
    // first, of one type and component count.
    Reset();
    Variable(OUTPUTS, 1, 0, mrhi_scalarFloat32, 4, 1, 0);
    Put16(Record(ENTRIES, 1, 48) + 30, 2);
    CHECK(Built() == mrhi_success, "two sources at location 0");
    Assemble();
    mrhiContainer pair;
    CHECK(mrhiParseContainer(s_container, s_size, &pair) == mrhi_success &&
              mrhiContainerOutput(&pair, 0).blendSource == 0 &&
              mrhiContainerOutput(&pair, 1).blendSource == 1 &&
              mrhiContainerOutput(&pair, 1).interpolation == 0,
          "each output's blend source");
    Variable(OUTPUTS, 1, 0, mrhi_scalarFloat32, 3, 1, 0);
    CHECK(Built() == mrhi_errorFormat, "a second source of other components");
    Variable(OUTPUTS, 1, 0, mrhi_scalarSint32, 4, 1, 0);
    CHECK(Built() == mrhi_errorFormat, "a second source of another type");
    Variable(OUTPUTS, 1, 0, mrhi_scalarFloat32, 4, 0, 0);
    CHECK(Built() == mrhi_errorFormat, "two first sources at location 0");
    Variable(OUTPUTS, 0, 0, mrhi_scalarFloat32, 4, 1, 0);
    Variable(OUTPUTS, 1, 0, mrhi_scalarFloat32, 4, 1, 0);
    CHECK(Built() == mrhi_errorFormat, "two second sources");
    Variable(OUTPUTS, 0, 1, mrhi_scalarFloat32, 4, 0, 0);
    Variable(OUTPUTS, 1, 1, mrhi_scalarFloat32, 4, 1, 0);
    CHECK(Built() == mrhi_errorFormat, "a second source at location 1");
    CHECK(VariableWith(OUTPUTS, 0, 7, 1) == mrhi_errorFormat, "a sampled output");
    Reset();
    Record(OUTPUTS, 0, 8)[4] = mrhi_scalarFloat16;
    Assemble();
    mrhiContainer container;
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success && container.float16,
          "a 16-bit float output, noted");
    Reset();
    Put32(Record(OUTPUTS, 0, 8), MRHI_MAX_COLOR_TARGETS);
    CHECK(Built() == mrhi_errorFormat, "an output past the color targets");
    Put32(Record(OUTPUTS, 0, 8), MRHI_MAX_COLOR_TARGETS - 1);
    CHECK(Built() == mrhi_success, "the last color target");
    Reset();
    Variable(OUTPUTS, 1, MRHI_MAX_COLOR_TARGETS, mrhi_scalarFloat32, 4, 0, 0);
    CHECK(Built() == mrhi_errorFormat, "an output no entry names, past the targets");
    Reset();
    Variable(OUTPUTS, 1, 0, mrhi_scalarSint32, 4, 0, 0);
    Put16(Record(ENTRIES, 1, 48) + 30, 2);
    CHECK(Built() == mrhi_errorFormat, "a repeated output location");
    Put32(Record(OUTPUTS, 1, 8), 1);
    CHECK(Built() == mrhi_success, "two output locations");
}

// Resets, then gives inter-stage variable 1 a type and interpolation.
static mrhiResult Interpolated(mrhiScalarType type, mrhiInterpolation interpolation,
                               mrhiSampling sampling)
{
    Reset();
    Variable(VARIABLES, 1, 0, type, 1, interpolation, sampling);
    return Built();
}

static void TestVariables(void)
{
    CHECK(Interpolated(mrhi_scalarFloat16, mrhi_interpolationPerspective, mrhi_samplingSample) ==
              mrhi_success,
          "a 16-bit float sampled per sample");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationLinear, mrhi_samplingCentroid) ==
              mrhi_success,
          "linear at the centroid");
    CHECK(Interpolated(mrhi_scalarSint32, mrhi_interpolationFlat, mrhi_samplingFirst) ==
              mrhi_success,
          "a flat integer from the first vertex");
    CHECK(Interpolated(mrhi_scalarUint32, mrhi_interpolationFlat, mrhi_samplingEither) ==
              mrhi_success,
          "a flat integer from either vertex");
    CHECK(Interpolated(mrhi_scalarSint32, mrhi_interpolationPerspective, mrhi_samplingCenter) ==
              mrhi_errorFormat,
          "an interpolated signed integer");
    CHECK(Interpolated(mrhi_scalarUint32, mrhi_interpolationLinear, mrhi_samplingCenter) ==
              mrhi_errorFormat,
          "an interpolated unsigned integer");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationFlat, mrhi_samplingCenter) ==
              mrhi_errorFormat,
          "flat at the center");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationPerspective, mrhi_samplingFirst) ==
              mrhi_errorFormat,
          "perspective from the first vertex");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationLinear, mrhi_samplingNone) ==
              mrhi_errorFormat,
          "linear with no sampling");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationNone, mrhi_samplingCenter) ==
              mrhi_errorFormat,
          "no interpolation");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationFlat + 1, mrhi_samplingFirst) ==
              mrhi_errorFormat,
          "an unknown interpolation");
    CHECK(Interpolated(mrhi_scalarFloat32, mrhi_interpolationFlat, mrhi_samplingEither + 1) ==
              mrhi_errorFormat,
          "an unknown sampling");
    CHECK(VariableWith(VARIABLES, 1, 5, 0) == mrhi_errorFormat, "a variable of no components");
    CHECK(VariableWith(VARIABLES, 1, 4, mrhi_scalarNone) == mrhi_errorFormat,
          "a variable of no type");
    Reset();
    Variable(VARIABLES, 2, 0, mrhi_scalarFloat32, 1, mrhi_interpolationLinear, mrhi_samplingCenter);
    Put16(Record(ENTRIES, 1, 48) + 34, 2);
    CHECK(Built() == mrhi_errorFormat, "a repeated variable location");
    Put32(Record(VARIABLES, 2, 8), 9);
    CHECK(Built() == mrhi_success, "two variable locations");
    Reset();
    Put16(Record(ENTRIES, 1, 48) + 32, 2);
    CHECK(Built() == mrhi_errorFormat, "variables past their section");
    Reset();
    Put16(Record(ENTRIES, 2, 48) + 34, 1);
    CHECK(Built() == mrhi_errorFormat, "variables on a compute entry");
}

// Resets, then sets entry index's u32 at to value.
static mrhiResult EntryWith(uint32_t index, size_t at, uint32_t value)
{
    Reset();
    Put32(Record(ENTRIES, index, 48) + at, value);
    return Built();
}

// Resets, then gives entry index builtins, without the WGSL the view
// index excludes.
static mrhiResult NativeEntryWith(uint32_t index, uint32_t builtins)
{
    Reset();
    Put32(Record(ENTRIES, index, 48) + 36, builtins);
    s_sections[WGSL].size = 0;
    return Built();
}

static void TestBuiltinsAndStorage(void)
{
    uint32_t indices = mrhi_builtinWorkgroupIndex | mrhi_builtinGlobalInvocationIndex;
    uint32_t fragment = mrhiShaderBuiltinsKnown & ~(uint32_t)mrhi_builtinViewIndex & ~indices;
    CHECK(EntryWith(1, 36, fragment) == mrhi_success, "every fragment builtin");
    CHECK(NativeEntryWith(1, fragment | mrhi_builtinViewIndex) == mrhi_success,
          "every fragment builtin and the view index, without WGSL");
    CHECK(EntryWith(2, 36, indices) == mrhi_success, "a compute entry's flattened indices");
    CHECK(EntryWith(1, 36, mrhi_builtinWorkgroupIndex) == mrhi_errorFormat,
          "a fragment entry's workgroup index");
    CHECK(EntryWith(0, 36, mrhi_builtinGlobalInvocationIndex) == mrhi_errorFormat,
          "a vertex entry's global invocation index");
    CHECK(EntryWith(2, 36, mrhi_builtinSubgroupSize) == mrhi_errorFormat,
          "a compute entry's subgroup size, which constrains nothing there");
    CHECK(EntryWith(1, 36, mrhi_builtinViewIndex) == mrhi_errorFormat, "the view index with WGSL");
    CHECK(NativeEntryWith(0, mrhi_builtinViewIndex) == mrhi_success, "a vertex entry's view index");
    CHECK(NativeEntryWith(0, mrhi_builtinViewIndex | mrhi_builtinFrontFacing) == mrhi_errorFormat,
          "but no other vertex builtin");
    CHECK(NativeEntryWith(2, mrhi_builtinViewIndex) == mrhi_errorFormat,
          "a compute entry's view index");
    CHECK(EntryWith(1, 36, mrhiShaderBuiltinsKnown + 1) == mrhi_errorFormat, "an unknown builtin");
    CHECK(EntryWith(0, 36, mrhi_builtinFragDepth) == mrhi_errorFormat, "a vertex builtin");
    CHECK(EntryWith(2, 36, mrhi_builtinSampleIndex) == mrhi_errorFormat, "a compute builtin");
    CHECK(EntryWith(1, 36, 0x80000000u) == mrhi_errorFormat, "the highest unknown builtin");
    CHECK(EntryWith(1, 40, 16) == mrhi_errorFormat, "a fragment entry's workgroup storage");
    CHECK(EntryWith(1, 40, 0x10000u) == mrhi_errorFormat,
          "a fragment entry's workgroup storage past 16 bits");
    CHECK(EntryWith(2, 40, 0) == mrhi_success, "a compute entry without workgroup storage");
    Reset();
    Assemble();
    mrhiContainer container;
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success &&
              container.builtins == mrhi_builtinFrontFacing,
          "the builtins noted");
    Put32(Record(ENTRIES, 1, 48) + 36, mrhi_builtinFragDepth);
    uint8_t* second = Record(ENTRIES, 3, 48);
    Put32(second, mrhi_stageFragment);
    Put32(second + 8, 1);
    Put32(second + 36, mrhi_builtinSampleMaskOut);
    Assemble();
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success &&
              container.builtins == (mrhi_builtinFragDepth | mrhi_builtinSampleMaskOut),
          "the builtins of every entry noted");
}

// Resets, then gives entry index heap uses, without the WGSL they
// exclude.
static void SetHeapUses(uint32_t index, mrhiShaderHeapUses uses)
{
    Reset();
    Put32(Record(ENTRIES, index, 48) + 44, uses);
    s_sections[WGSL].size = 0;
}

static mrhiResult HeapUses(uint32_t index, mrhiShaderHeapUses uses)
{
    SetHeapUses(index, uses);
    return Built();
}

static void TestHeapUses(void)
{
    CHECK(HeapUses(2, mrhiShaderHeapUsesKnown) == mrhi_success, "every heap use");
    CHECK(HeapUses(1, mrhiShaderHeapUsesKnown + 1) == mrhi_errorFormat, "an unknown heap use");
    CHECK(HeapUses(1, 0x80000000u) == mrhi_errorFormat, "the highest unknown heap use");
    CHECK(HeapUses(1, mrhi_heapUseWrites) == mrhi_errorFormat, "writes alone");
    CHECK(HeapUses(1, mrhi_heapUseWrites | mrhi_heapUseSampledTextures | mrhi_heapUseSamplers) ==
              mrhi_errorFormat,
          "writes without a storage kind");
    CHECK(HeapUses(1, mrhi_heapUseWrites | mrhi_heapUseStorageTextures) == mrhi_success &&
              HeapUses(2, mrhi_heapUseWrites | mrhi_heapUseStorageBuffers) == mrhi_success,
          "fragment and compute entries write");
    CHECK(HeapUses(0, mrhi_heapUseWrites | mrhi_heapUseStorageBuffers) == mrhi_errorFormat,
          "a vertex entry does not");
    CHECK(HeapUses(0, mrhi_heapUseStorageBuffers) == mrhi_success, "but reads");
    Reset();
    Put32(Record(ENTRIES, 1, 48) + 44, mrhi_heapUseSampledTextures);
    CHECK(Built() == mrhi_errorFormat, "WGSL beside a heap");
    Reset();
    Put32(Record(ENTRIES, 1, 48) + 44, 0x10000u);
    CHECK(Built() == mrhi_errorFormat, "a heap use past 16 bits, beside WGSL");
    SetHeapUses(0, mrhi_heapUseSampledTextures);
    Put32(Record(ENTRIES, 2, 48) + 44, mrhi_heapUseStorageBuffers | mrhi_heapUseWrites);
    Assemble();
    mrhiContainer container;
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success &&
              container.heapUses ==
                  (mrhi_heapUseSampledTextures | mrhi_heapUseStorageBuffers | mrhi_heapUseWrites) &&
              container.wgsl == nullptr && container.wgslBytes == 0 &&
              mrhiContainerEntry(&container, 2).heapUses ==
                  (mrhi_heapUseStorageBuffers | mrhi_heapUseWrites),
          "the heap uses of every entry noted");
    DropSection(WGSL);
    CHECK(Built() == mrhi_success, "no WGSL section at all");
}

// Resets, then breaks binding index's byte at to value.
static mrhiResult BindingWith(uint32_t index, size_t at, uint8_t value)
{
    Reset();
    Record(BINDINGS, index, 24)[at] = value;
    return Built();
}

static void TestBindings(void)
{
    CHECK(BindingWith(0, 0, 4) == mrhi_errorFormat, "a fifth table");
    CHECK(BindingWith(0, 0, 3) == mrhi_success, "the fourth table");
    CHECK(BindingWith(2, 1, mrhi_bindingNone) == mrhi_errorFormat, "no kind");
    CHECK(BindingWith(2, 1, mrhi_bindingStorageTexture + 1) == mrhi_errorFormat, "an unknown kind");
    CHECK(BindingWith(0, 4, 0) == mrhi_errorFormat, "no stages");
    CHECK(BindingWith(0, 4, 8) == mrhi_errorFormat, "an unknown stage");
    CHECK(BindingWith(1, 4, mrhi_stageVertex) == mrhi_errorFormat,
          "a vertex stage writing a storage buffer");
    CHECK(BindingWith(5, 4, mrhi_stageVertex) == mrhi_errorFormat,
          "a vertex stage writing a storage texture");
    Reset();
    uint8_t* storage = Record(BINDINGS, 5, 24);
    storage[4] = mrhi_stageVertex;
    storage[11] = mrhi_storageReadOnly;
    CHECK(Built() == mrhi_success, "a vertex stage reading a storage texture");
    CHECK(BindingWith(0, 2, 1) == mrhi_errorFormat, "a repeated table and slot");
    CHECK(BindingWith(3, 8, mrhi_samplerNone) == mrhi_errorFormat, "a sampler with no type");
    CHECK(BindingWith(3, 8, mrhi_samplerComparison + 1) == mrhi_errorFormat,
          "an unknown sampler type");
    CHECK(BindingWith(3, 8, mrhi_samplerComparison) == mrhi_success, "a comparison sampler");
    CHECK(BindingWith(0, 8, mrhi_samplerFiltering) == mrhi_errorFormat, "a buffer's sampler type");
    CHECK(BindingWith(4, 9, mrhi_sampleNone) == mrhi_errorFormat, "no sample type");
    CHECK(BindingWith(4, 9, mrhi_sampleUint + 1) == mrhi_errorFormat, "an unknown sample type");
    CHECK(BindingWith(3, 9, mrhi_sampleFloat) == mrhi_errorFormat, "a sampler's sample type");
    CHECK(BindingWith(4, 10, mrhi_texture3d + 1) == mrhi_errorFormat, "an unknown dimension");
    CHECK(BindingWith(0, 10, mrhi_texture2dArray) == mrhi_errorFormat, "a buffer's dimension");
    CHECK(BindingWith(5, 10, mrhi_textureCube) == mrhi_errorFormat, "a storage cube");
    CHECK(BindingWith(5, 10, mrhi_texture3d) == mrhi_success, "a 3D storage texture");
    CHECK(BindingWith(5, 11, mrhi_storageNone) == mrhi_errorFormat, "no access");
    CHECK(BindingWith(5, 11, mrhi_storageReadWrite + 1) == mrhi_errorFormat, "an unknown access");
    CHECK(BindingWith(4, 11, mrhi_storageReadOnly) == mrhi_errorFormat, "a sampled access");
    CHECK(BindingWith(5, 12, 0) == mrhi_errorFormat, "a storage texture with no format");
    CHECK(BindingWith(5, 12, 0xFF) == mrhi_errorFormat, "an unknown format");
    CHECK(BindingWith(4, 12, mrhi_formatRgba8Unorm) == mrhi_errorFormat, "a sampled format");
    // WebGPU reads and writes through one binding only the 32-bit
    // single-channel formats.
    static const mrhiFormat readWrite[] = {mrhi_formatR32Float, mrhi_formatR32Uint,
                                           mrhi_formatR32Sint};
    for (size_t i = 0; i < sizeof(readWrite) / sizeof(readWrite[0]); ++i)
    {
        Reset();
        storage = Record(BINDINGS, 5, 24);
        storage[11] = mrhi_storageReadWrite;
        Put16(storage + 12, (uint16_t)readWrite[i]);
        CHECK(Built() == mrhi_success, "a 32-bit single-channel format read and written");
    }
    Reset();
    Record(BINDINGS, 5, 24)[11] = mrhi_storageReadWrite;
    CHECK(Built() == mrhi_errorFormat, "rgba8unorm read and written");
    Put16(Record(BINDINGS, 5, 24) + 12, mrhi_formatRg32Float);
    CHECK(Built() == mrhi_errorFormat, "rg32float read and written");
    Record(BINDINGS, 5, 24)[11] = mrhi_storageReadOnly;
    CHECK(Built() == mrhi_success, "rg32float read only");
    // WebGPU writes bgra8unorm through a storage texture, never reads it.
    Put16(Record(BINDINGS, 5, 24) + 12, mrhi_formatBgra8Unorm);
    CHECK(Built() == mrhi_errorFormat, "bgra8unorm read only");
    Record(BINDINGS, 5, 24)[11] = mrhi_storageReadWrite;
    CHECK(Built() == mrhi_errorFormat, "bgra8unorm read and written");
    Record(BINDINGS, 5, 24)[11] = mrhi_storageWriteOnly;
    CHECK(Built() == mrhi_success, "bgra8unorm write only");
    CHECK(BindingWith(4, 14, 1) == mrhi_errorFormat, "a filterable multisampled cube");
    Reset();
    uint8_t* sampled = Record(BINDINGS, 4, 24);
    sampled[9] = mrhi_sampleUnfilterableFloat;
    sampled[10] = mrhi_texture2d;
    sampled[14] = 1;
    CHECK(Built() == mrhi_success, "an unfilterable multisampled 2D texture");
    sampled[14] = 2;
    CHECK(Built() == mrhi_errorFormat, "multisampled neither 0 nor 1");
    sampled[14] = 1;
    sampled[10] = mrhi_texture2dArray;
    CHECK(Built() == mrhi_errorFormat, "a multisampled array");
    sampled[10] = mrhi_texture2d;
    sampled[9] = mrhi_sampleFloat;
    CHECK(Built() == mrhi_errorFormat, "a filterable multisampled texture");
    CHECK(BindingWith(0, 14, 1) == mrhi_errorFormat, "a multisampled buffer");
    CHECK(BindingWith(0, 15, 1) == mrhi_errorFormat, "a binding zero that is not zero");
    CHECK(BindingWith(4, 16, 1) == mrhi_errorFormat, "a texture's minimum size");
    CHECK(BindingWith(3, 23, 1) == mrhi_errorFormat, "a sampler's minimum size");
    CHECK(BindingWith(1, 23, 1) == mrhi_success, "a storage buffer's minimum size");
}

static void TestConstantsAndCode(void)
{
    Reset();
    Record(CONSTANTS, 0, 16)[4] = mrhi_constantNone;
    CHECK(Built() == mrhi_errorFormat, "a constant with no type");
    Record(CONSTANTS, 0, 16)[4] = mrhi_constantFloat32 + 1;
    CHECK(Built() == mrhi_errorFormat, "an unknown constant type");
    Reset();
    uint8_t* flag = Record(CONSTANTS, 1, 16);
    flag[4] = mrhi_constantBool;
    Put32(flag, 8);
    Put32(flag + 8, 1);
    CHECK(Built() == mrhi_success, "a true boolean");
    Put32(flag + 8, 2);
    CHECK(Built() == mrhi_errorFormat, "a boolean neither 0 nor 1");
    Put32(flag + 8, 0);
    flag[12] = 1;
    CHECK(Built() == mrhi_success, "a constant with no default");
    Put32(flag + 8, 1);
    CHECK(Built() == mrhi_errorFormat, "a default's bits on one with none");
    Put32(flag + 8, 0);
    flag[12] = 2;
    CHECK(Built() == mrhi_errorFormat, "a required flag neither 0 nor 1");
    flag[12] = 0;
    Put32(flag, 7);
    CHECK(Built() == mrhi_errorFormat, "a repeated constant id");
    size_t zeros[] = {5, 6, 7, 13, 15};
    for (size_t i = 0; i < sizeof(zeros) / sizeof(zeros[0]); ++i)
    {
        Reset();
        Record(CONSTANTS, 0, 16)[zeros[i]] = 1;
        CHECK(Built() == mrhi_errorFormat, "a constant zero that is not zero");
    }
    Reset();
    s_sections[SPIRV].size = 16;
    CHECK(Built() == mrhi_errorFormat, "SPIR-V shorter than its header");
    Reset();
    s_sections[SPIRV].size = 22;
    CHECK(Built() == mrhi_errorFormat, "SPIR-V not in words");
    Reset();
    s_sections[SPIRV].bytes[0] = 0x04;
    CHECK(Built() == mrhi_errorFormat, "SPIR-V without its magic");
    Reset();
    s_sections[WGSL].size = 0;
    CHECK(Built() == mrhi_errorFormat, "empty WGSL");
    Reset();
    s_sections[WGSL].bytes[3] = 0xC0;
    CHECK(Built() == mrhi_errorFormat, "WGSL that is not UTF-8");
    Reset();
    s_sections[WGSL].bytes[7] = 0;
    CHECK(Built() == mrhi_errorFormat, "WGSL with NUL");
}

// Resets and adds every Metal section, then sets byte at of the map.
static mrhiResult MapWith(size_t at, uint8_t value)
{
    Reset();
    AddMetal(true, true);
    s_sections[METAL_MAP].bytes[at] = value;
    return Built();
}

// The offset in the map of entry index's record, and of binding index.
#define MAP_ENTRY(index)   (8 + (index) * 16)
#define MAP_BINDING(index) (56 + (index))

static void TestMetalCode(void)
{
    Reset();
    AddMetal(true, true);
    Assemble();
    mrhiContainer container;
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success, "every Metal part");
    mrhiMetalEntry fragment = mrhiContainerMetalEntry(&container, 1);
    CHECK(container.metalMap != nullptr && container.mslBytes == 56 &&
              container.metallibBytes == 8 && mrhiContainerMetalRoot(&container) == 0 &&
              fragment.mslOffset == 18 && fragment.mslLength == 20 &&
              memcmp(container.msl + 18, "fragment void fs(){}", 20) == 0 &&
              fragment.sizesIndex == MRHI_METAL_NONE &&
              mrhiContainerMetalIndex(&container, 2) == 3 &&
              mrhiContainerMetalIndex(&container, 5) == 1,
          "the map read back");
    Reset();
    AddMetal(true, false);
    CHECK(Built() == mrhi_success, "MSL alone");
    Reset();
    AddMetal(false, true);
    CHECK(Built() == mrhi_success, "a metallib alone");
    // Without MSL the metallib is the last section.
    Section* library = &s_sections[s_sectionCount - 1];
    CHECK(library->type == 13, "the metallib last");
    library->bytes[0] = 'X';
    CHECK(Built() == mrhi_errorFormat, "a metallib without its magic");
    library->bytes[0] = 'M';
    library->size = 3;
    CHECK(Built() == mrhi_errorFormat, "a metallib shorter than its magic");
    Reset();
    AddMetal(false, false);
    CHECK(Built() == mrhi_errorFormat, "a map without code");
    Reset();
    AddMetal(true, true);
    DropSection(METAL_MAP);
    CHECK(Built() == mrhi_errorFormat, "code without a map");
    Reset();
    AddMetal(false, true);
    DropSection(METAL_MAP);
    CHECK(Built() == mrhi_errorFormat, "a metallib without a map");
    Reset();
    AddMetal(true, true);
    s_sections[s_sectionCount++] = (Section){.type = 11, .size = 8};
    CHECK(Built() == mrhi_errorFormat, "a repeated map");
    Reset();
    AddMetal(true, true);
    s_sections[METAL_MAP].size -= 1;
    CHECK(Built() == mrhi_errorFormat, "a map short of a binding");
    s_sections[METAL_MAP].size += 2;
    CHECK(Built() == mrhi_errorFormat, "a map a byte long");
    s_sections[METAL_MAP].size = 0;
    CHECK(Built() == mrhi_errorFormat, "an empty map");
    Reset();
    AddMetal(false, true);
    s_sections[METAL_MAP + 1].bytes[3] = 'C';
    CHECK(Built() == mrhi_errorFormat, "a metallib without its magic");
    s_sections[METAL_MAP + 1].bytes[3] = 'B';
    s_sections[METAL_MAP + 1].size = 3;
    Assemble();
    // The magic's last byte in the padding after it, which nothing checks.
    s_container[OffsetOf(METAL_MAP + 1) + 3] = 'B';
    Seal();
    CHECK(Parse() == mrhi_errorFormat, "a metallib shorter than its magic");
}

// Resets, gives the compute entry heap uses, and adds every Metal section
// with the heaps' buffers.
static mrhiResult HeapMapWith(mrhiShaderHeapUses uses, uint8_t resources, uint8_t samplers)
{
    SetHeapUses(2, uses);
    AddMetal(true, true);
    s_sections[METAL_MAP].bytes[1] = resources;
    s_sections[METAL_MAP].bytes[2] = samplers;
    return Built();
}

static void TestMetalHeaps(void)
{
    mrhiShaderHeapUses buffers = mrhi_heapUseStorageBuffers;
    mrhiShaderHeapUses both = mrhi_heapUseSampledTextures | mrhi_heapUseSamplers;
    CHECK(HeapMapWith(buffers, 4, 255) == mrhi_success, "the resource heap after the bindings");
    mrhiContainer container;
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success &&
              mrhiContainerMetalHeaps(&container).resources == 4 &&
              mrhiContainerMetalHeaps(&container).samplers == MRHI_METAL_NONE,
          "the heaps' buffers read back");
    CHECK(HeapMapWith(buffers, 255, 255) == mrhi_errorFormat, "a heap read without its buffer");
    CHECK(HeapMapWith(buffers, 4, 5) == mrhi_errorFormat, "a buffer for a heap no entry reads");
    CHECK(HeapMapWith(mrhi_heapUseSamplers, 255, 4) == mrhi_success, "the sampler heap alone");
    CHECK(HeapMapWith(mrhi_heapUseSamplers, 4, 255) == mrhi_errorFormat,
          "the sampler heap's reads with the resource heap's buffer");
    CHECK(HeapMapWith(both, 4, 5) == mrhi_success, "both heaps");
    CHECK(HeapMapWith(both, 5, 4) == mrhi_success, "both heaps, the samplers' first");
    CHECK(HeapMapWith(both, 4, 4) == mrhi_errorFormat, "both heaps at one buffer");
    CHECK(HeapMapWith(buffers, 30, 255) == mrhi_success, "a heap at buffer 30");
    CHECK(HeapMapWith(buffers, 31, 255) == mrhi_errorFormat, "a heap past the buffers");
    CHECK(HeapMapWith(buffers, 0, 255) == mrhi_errorFormat, "a heap on the root block");
    CHECK(HeapMapWith(buffers, 3, 255) == mrhi_errorFormat, "a heap on a binding's buffer");
    CHECK(HeapMapWith(both, 4, 2) == mrhi_errorFormat, "the sampler heap on a binding's buffer");
    SetHeapUses(2, buffers);
    AddMetal(true, true);
    s_sections[METAL_MAP].bytes[1] = 4;
    s_sections[METAL_MAP].bytes[MAP_ENTRY(2) + 8] = 4;
    CHECK(Built() == mrhi_errorFormat, "buffer sizes on a heap's buffer");
    s_sections[METAL_MAP].bytes[MAP_ENTRY(2) + 8] = 5;
    CHECK(Built() == mrhi_success, "buffer sizes after the heap");
}

static void TestMetalMap(void)
{
    CHECK(MapWith(1, 4) == mrhi_errorFormat && MapWith(2, 4) == mrhi_errorFormat,
          "a heap's buffer without heaps");
    for (size_t at = 3; at < 8; ++at)
    {
        CHECK(MapWith(at, 1) == mrhi_errorFormat, "a map zero that is not zero");
    }
    CHECK(MapWith(0, 30) == mrhi_success, "the root block at buffer 30");
    CHECK(MapWith(0, 31) == mrhi_errorFormat, "the root block past the buffers");
    CHECK(MapWith(0, 255) == mrhi_errorFormat, "no root block's index for one");
    CHECK(MapWith(0, 1) == mrhi_errorFormat, "the root block on a binding's buffer");
    Reset();
    s_sections[META].size = 0;
    AddMetal(true, true);
    s_sections[METAL_MAP].bytes[0] = 255;
    CHECK(Built() == mrhi_success, "no root block, no index");
    s_sections[METAL_MAP].bytes[0] = 0;
    CHECK(Built() == mrhi_errorFormat, "an index for an empty root block");
    CHECK(MapWith(MAP_BINDING(0), 30) == mrhi_success, "a buffer at 30");
    CHECK(MapWith(MAP_BINDING(0), 31) == mrhi_errorFormat, "a buffer past 30");
    CHECK(MapWith(MAP_BINDING(1), 1) == mrhi_errorFormat, "two buffers at one index");
    CHECK(MapWith(MAP_BINDING(0), 0) == mrhi_errorFormat, "a buffer on the root block");
    CHECK(MapWith(MAP_BINDING(3), 15) == mrhi_success, "a sampler at 15");
    CHECK(MapWith(MAP_BINDING(3), 16) == mrhi_errorFormat, "a sampler past 15");
    CHECK(MapWith(MAP_BINDING(4), 127) == mrhi_success, "a texture at 127");
    CHECK(MapWith(MAP_BINDING(4), 128) == mrhi_errorFormat, "a texture past 127");
    CHECK(MapWith(MAP_BINDING(5), 0) == mrhi_errorFormat, "two textures at one index");
    CHECK(MapWith(MAP_BINDING(3), 1) == mrhi_success, "a sampler on a texture's index");
    CHECK(MapWith(MAP_BINDING(4), 3) == mrhi_success, "a texture on a buffer's index");
    CHECK(MapWith(MAP_ENTRY(2) + 8, 30) == mrhi_success, "buffer sizes at a free index");
    CHECK(MapWith(MAP_ENTRY(2) + 8, 31) == mrhi_errorFormat, "buffer sizes past 30");
    CHECK(MapWith(MAP_ENTRY(2) + 8, 0) == mrhi_errorFormat, "buffer sizes on the root block");
    CHECK(MapWith(MAP_ENTRY(2) + 8, 2) == mrhi_errorFormat, "buffer sizes on a binding");
    CHECK(MapWith(MAP_ENTRY(2) + 8, 4) == mrhi_success &&
              MapWith(MAP_ENTRY(1) + 8, 4) == mrhi_success,
          "buffer sizes on an index a texture or sampler uses");
    for (size_t at = 9; at < 16; ++at)
    {
        CHECK(MapWith(MAP_ENTRY(0) + at, 1) == mrhi_errorFormat,
              "an entry's zero that is not zero");
    }
}

static void TestMetalSources(void)
{
    CHECK(MapWith(MAP_ENTRY(1) + 4, 0) == mrhi_errorFormat, "an entry without MSL");
    CHECK(MapWith(MAP_ENTRY(2) + 4, 19) == mrhi_errorFormat, "MSL a byte past the section");
    CHECK(MapWith(MAP_ENTRY(2) + 4, 17) == mrhi_success, "MSL short of the section's end");
    CHECK(MapWith(MAP_ENTRY(2) + 3, 0xFF) == mrhi_errorFormat, "MSL far past the section");
    CHECK(MapWith(MAP_ENTRY(0) + 4, 38) == mrhi_success, "one MSL range over another");
    Reset();
    AddMetal(true, true);
    Put32(s_sections[METAL_MAP].bytes + MAP_ENTRY(2), 0xFFFFFFF0u);
    Put32(s_sections[METAL_MAP].bytes + MAP_ENTRY(2) + 4, 0x20u);
    CHECK(Built() == mrhi_errorFormat, "an MSL range whose end wraps");
    Reset();
    AddMetal(true, true);
    s_sections[MSL].bytes[40] = 0;
    CHECK(Built() == mrhi_errorFormat, "MSL with NUL");
    s_sections[MSL].bytes[40] = 0xC0;
    CHECK(Built() == mrhi_errorFormat, "MSL that is not UTF-8");
    Reset();
    AddMetal(false, true);
    Put32(s_sections[METAL_MAP].bytes + MAP_ENTRY(0) + 4, 1);
    CHECK(Built() == mrhi_errorFormat, "an MSL range without MSL");
    Put32(s_sections[METAL_MAP].bytes + MAP_ENTRY(0) + 4, 0);
    Put32(s_sections[METAL_MAP].bytes + MAP_ENTRY(0), 1);
    CHECK(Built() == mrhi_errorFormat, "an MSL offset without MSL");
}

// A container whose input section is laid out last and holds count
// records, each valid on its own.
static mrhiResult WithInputs(uint32_t count)
{
    Reset();
    Section inputs = s_sections[INPUTS];
    s_sections[INPUTS] = s_sections[VARIABLES];
    s_sections[VARIABLES] = inputs;
    Assemble();
    size_t offset = OffsetOf(VARIABLES);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint8_t* input = s_container + offset + (size_t)i * 8;
        memset(input, 0, 8);
        input[4] = mrhi_scalarFloat32;
        input[5] = 1;
    }
    s_size = offset + (size_t)count * 8;
    Put64(s_container + 8, s_size);
    Move(VARIABLES, offset, (uint64_t)count * 8);
    return Parse();
}

// The format's bounds, which the published constants name: changing one
// changes the format, and with it the container's version.
static_assert(MRHI_MAX_CONTAINER_SECTIONS == 64 && MRHI_MAX_CONTAINER_RECORDS == 4096 &&
                  MRHI_MAX_CONTAINER_NAME_BYTES == 256 &&
                  MRHI_MAX_CONTAINER_ROOT_BLOCK_BYTES == 256,
              "the container format's bounds");

static void TestRecordLimit(void)
{
    CHECK(WithInputs(MRHI_MAX_CONTAINER_RECORDS) == mrhi_success, "the most records");
    CHECK(WithInputs(MRHI_MAX_CONTAINER_RECORDS + 1) == mrhi_errorFormat, "one record too many");
}

// A container of the most vertex entries, each naming every one of the
// most inputs, at unique locations or with the last input at the
// first's. Comparing each entry's inputs pair by pair would take
// billions of steps; the parse takes about as many as the ranges hold.
static mrhiResult WithSharedRanges(bool repeated)
{
    const uint32_t count = MRHI_MAX_CONTAINER_RECORDS;
    const size_t name = 8;
    const size_t sizes[] = {count * name, (size_t)count * 48, (size_t)count * 8, 20, 8};
    const uint32_t types[] = {2, 3, 5, 8, 9};
    size_t offsets[5];
    size_t size = 64 + 5 * 24;
    for (int i = 0; i < 5; ++i)
    {
        offsets[i] = size;
        size += (sizes[i] + 7) & ~(size_t)7;
    }
    uint8_t* bytes = calloc(size, 1);
    CHECK(bytes != nullptr, "room for the container");
    if (bytes == nullptr)
    {
        return mrhi_errorCapacity;
    }
    memcpy(bytes, "MRSC", 4);
    Reset();
    Put32(bytes + 4, s_version);
    Put64(bytes + 8, size);
    Put32(bytes + 48, 5);
    for (int i = 0; i < 5; ++i)
    {
        uint8_t* record = bytes + 64 + i * 24;
        Put32(record, types[i]);
        Put64(record + 8, offsets[i]);
        Put64(record + 16, sizes[i]);
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        char text[16];
        snprintf(text, sizeof(text), "e%07u", (unsigned)i);
        memcpy(bytes + offsets[0] + i * name, text, name);
        uint8_t* entry = bytes + offsets[1] + (size_t)i * 48;
        Put32(entry, mrhi_stageVertex);
        Put32(entry + 4, (uint32_t)(i * name));
        Put32(entry + 8, (uint32_t)name);
        Put16(entry + 26, (uint16_t)count);
        uint8_t* input = bytes + offsets[2] + (size_t)i * 8;
        Put32(input, repeated && i == count - 1 ? 0 : i);
        input[4] = mrhi_scalarFloat32;
        input[5] = 4;
    }
    Put32(bytes + offsets[3], 0x07230203u);
    Put32(bytes + offsets[3] + 4, 0x00010300u);
    memcpy(bytes + offsets[4], "fn x(){}", 8);
    mrhiSha256(bytes + 48, size - 48, bytes + 16);
    mrhiContainer container;
    mrhiResult status = mrhiParseContainer(bytes, size, &container);
    free(bytes);
    return status;
}

static void TestSharedRanges(void)
{
    CHECK(WithSharedRanges(false) == mrhi_success, "the most entries sharing the most inputs");
    CHECK(WithSharedRanges(true) == mrhi_errorFormat,
          "the last of the most inputs repeating the first's location");
}

// Every single-bit flip of the default container is refused: the digest
// covers every byte past it, and the header's fields before it are all
// checked.
static void TestEveryFlip(void)
{
    Reset();
    Assemble();
    bool refused = true;
    for (size_t at = 0; at < s_size; ++at)
    {
        for (int bit = 0; bit < 8; ++bit)
        {
            s_container[at] ^= (uint8_t)(1u << bit);
            refused = refused && Parse() != mrhi_success;
            s_container[at] ^= (uint8_t)(1u << bit);
        }
    }
    CHECK(refused, "every flipped bit refused");
    CHECK(Parse() == mrhi_success, "restored");
}

// Fails the device's allocations while s_failAllocations is set.
static bool s_failAllocations;

static void* Alloc(size_t size, size_t alignment, void* context)
{
    (void)alignment;
    (void)context;
    return s_failAllocations ? nullptr : malloc(size);
}

static void Free(void* memory, size_t size, size_t alignment, void* context)
{
    (void)size;
    (void)alignment;
    (void)context;
    free(memory);
}

static mrhiDevice* Open(uint32_t shaders, bool ready)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.budgets.shaders = shaders;
    def.allocator = (mrhiAllocator){.alloc = Alloc, .free = Free};
    return OpenWith(def, ready);
}

static mrhiShaderDef Def(void)
{
    mrhiShaderDef def = mrhiDefaultShaderDef();
    def.bytes = s_container;
    def.byteCount = s_size;
    return def;
}

static void TestCreate(void)
{
    Reset();
    Assemble();
    mrhiDevice* device = Open(2, true);
    mrhiShaderDef def = Def();
    def.label = "lit";
    def.labelLength = 3;
    mrhiShaderId a = {0};
    CHECK(mrhiCreateShader(device, &def, &a) == mrhi_success && a.index1 != 0, "a shader");
    memset(s_container, 0, s_size);
    mrhiShaderInfo info = {0};
    CHECK(mrhiShader_GetInfo(device, a, &info) == mrhi_success, "its info");
    Reset();
    Assemble();
    CHECK(memcmp(info.digest, s_container + 16, MRHI_DIGEST_BYTES) == 0 && info.entryCount == 3 &&
              info.bindingCount == 6 && info.rootBlockBytes == 16,
          "kept past the container's bytes");
    mrhiShaderId b = {0};
    CHECK(mrhiCreateShader(device, &def, &b) == mrhi_success, "a second from the same bytes");
    mrhiShaderId c = {0};
    CHECK(mrhiCreateShader(device, &def, &c) == mrhi_errorCapacity, "the limit");
    CHECK(mrhiDestroyShader(device, a) == mrhi_success, "destroyed");
    CHECK(mrhiDestroyShader(device, a) == mrhi_errorStale, "its id has ended");
    CHECK(mrhiShader_GetInfo(device, a, &info) == mrhi_errorStale, "no info for it");
    CHECK(mrhiCreateShader(device, &def, &c) == mrhi_success, "room again");
    CHECK(mrhiDestroyShader(nullptr, b) == mrhi_errorInvalid, "no device");
    CHECK(mrhiShader_GetInfo(nullptr, b, &info) == mrhi_errorInvalid, "no device for info");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
    // b and c are still live: the device frees them.
    Close(device);
}

static void TestRefusals(void)
{
    Reset();
    Assemble();
    mrhiDevice* device = Open(4, true);
    mrhiShaderId shader;
    mrhiShaderDef def = Def();
    CHECK(mrhiCreateShader(nullptr, &def, &shader) == mrhi_errorInvalid, "no device");
    CHECK(mrhiCreateShader(device, nullptr, &shader) == mrhi_errorInvalid, "no def");
    CHECK(mrhiCreateShader(device, &def, nullptr) == mrhi_errorInvalid, "no out");
    CHECK(mrhiShader_GetInfo(device, shader, nullptr) == mrhi_errorInvalid, "no info out");
    def.cookie = 0;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorInvalid, "no cookie");
    def = Def();
    def.label = "\xC0\x80";
    def.labelLength = 2;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorInvalid, "a bad label");
    def = Def();
    def.bytes = nullptr;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorInvalid, "no bytes");
    def = Def();
    memmove(s_container + 4, s_container, s_size);
    def.bytes = s_container + 4;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorInvalid, "misaligned bytes");
    CHECK(mrhiDevice_GetMisuse(device) == 7, "each counted");
    Assemble();
    s_container[s_size - 1] ^= 1;
    def = Def();
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorFormat, "a damaged container");
    Assemble();
    Put32(s_container + 4, 1);
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorVersion, "another version");
    Put32(s_sections[META].bytes, mrhiDefaultLimits().rootBlockBytes + 4);
    Assemble();
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
          "a root block past the device's");
    Put32(s_sections[META].bytes, mrhiDefaultLimits().rootBlockBytes);
    Assemble();
    mrhiChain critical = {.next = nullptr, .type = 0x7000u};
    def.next = &critical;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported, "an extension");
    CHECK(mrhiDevice_GetMisuse(device) == 7, "other refusals are not misuse");
    def.next = nullptr;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "the device's root block");
    Close(device);
}

static void TestFeatures(void)
{
    Reset();
    Record(OUTPUTS, 0, 8)[4] = mrhi_scalarFloat16;
    Assemble();
    mrhiDevice* device = Open(2, true);
    mrhiShaderDef def = Def();
    mrhiShaderId shader;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
          "16-bit floats without the feature");
    Close(device);
    s_adapter.features.shaderF16 = true;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.features.shaderF16 = true;
    device = OpenWith(deviceDef, true);
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "16-bit floats with it");
    Reset();
    Put32(Record(ENTRIES, 1, 48) + 36, mrhi_builtinPrimitiveIndex);
    Assemble();
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported, "the primitive index");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "neither is misuse");
    Close(device);
    // The view index needs multiview.
    Reset();
    Put32(Record(ENTRIES, 0, 48) + 36, mrhi_builtinViewIndex);
    s_sections[WGSL].size = 0;
    Assemble();
    def = Def();
    device = Open(2, true);
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
          "the view index without multiview");
    Close(device);
    s_adapter.features.multiview = true;
    deviceDef = mrhiDefaultDeviceDef();
    deviceDef.features.multiview = true;
    device = OpenWith(deviceDef, true);
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "with it");
    Close(device);
}

// A shader with the default storage texture in a format and access, on
// a device of the test adapter: its creation's result.
static mrhiResult StorageAccessOf(mrhiFormat format, mrhiStorageAccess access)
{
    Reset();
    uint8_t* storage = Record(BINDINGS, 5, 24);
    storage[11] = (uint8_t)access;
    Put16(storage + 12, (uint16_t)format);
    Assemble();
    mrhiDevice* device = Open(2, true);
    mrhiShaderDef def = Def();
    mrhiShaderId shader;
    mrhiResult status = mrhiCreateShader(device, &def, &shader);
    CHECK(mrhiDevice_GetMisuse(device) == 0, "no misuse");
    Close(device);
    return status;
}

// A shader with the default write-only storage texture in a format: its
// creation's result.
static mrhiResult StorageOf(mrhiFormat format)
{
    return StorageAccessOf(format, mrhi_storageWriteOnly);
}

// A storage texture's format is one the device stores, as WebGPU's
// layout requires: never an sRGB format, and not one the adapter does
// not store, whatever WebGPU's floor.
static void TestStorageFormats(void)
{
    CHECK(StorageOf(mrhi_formatRgba8Unorm) == mrhi_success, "rgba8unorm stored");
    CHECK(StorageOf(mrhi_formatRgba8UnormSrgb) == mrhi_errorUnsupported, "an sRGB format");
    CHECK(StorageOf(mrhi_formatDepth32Float) == mrhi_errorUnsupported, "a depth format");
    // Closing a device resets the adapter, so each case limits it anew.
    const mrhiFormatCaps unstored = {
        .sampling = true,
        .filtering = true,
        .rendering = true,
        .blending = true,
        .sampleCounts = mrhi_samples1Bit | mrhi_samples4Bit,
    };
    s_adapter.limitedFormat = mrhi_formatBgra8Unorm;
    s_adapter.limitedCaps = unstored;
    CHECK(StorageOf(mrhi_formatBgra8Unorm) == mrhi_errorUnsupported,
          "bgra8unorm on an adapter that does not store it");
    s_adapter.limitedFormat = mrhi_formatBgra8Unorm;
    s_adapter.limitedCaps = unstored;
    s_adapter.limitedCaps.storage = true;
    CHECK(StorageOf(mrhi_formatBgra8Unorm) == mrhi_success, "bgra8unorm where the adapter does");
    // WebGPU only writes it, even where the adapter stores it.
    s_adapter.limitedFormat = mrhi_formatBgra8Unorm;
    s_adapter.limitedCaps = unstored;
    s_adapter.limitedCaps.storage = true;
    CHECK(StorageAccessOf(mrhi_formatBgra8Unorm, mrhi_storageReadOnly) == mrhi_errorFormat,
          "bgra8unorm read where the adapter stores it");
}

// The SPIR-V instructions after the header, a word each.
static void Instructions(const uint32_t* words, size_t count)
{
    uint8_t* spirv = Record(SPIRV, 0, 20 + count * 4);
    for (size_t i = 0; i < count; ++i)
    {
        Put32(spirv + 20 + i * 4, words[i]);
    }
}

// OpCapability's first word: two words long, opcode 17.
#define CAPABILITY (2u << 16 | 17u)

// The container's features from the capabilities its SPIR-V declares
// first, without WGSL where they hold 64-bit integers.
static mrhiContainer Declaring(const uint32_t* words, size_t count)
{
    Reset();
    Instructions(words, count);
    for (size_t i = 0; i + 1 < count; ++i)
    {
        s_sections[WGSL].size =
            words[i] == CAPABILITY && words[i + 1] == 11 ? 0 : s_sections[WGSL].size;
    }
    Assemble();
    mrhiContainer container = {0};
    CHECK(mrhiParseContainer(s_container, s_size, &container) == mrhi_success, "it parses");
    return container;
}

// The capabilities a container's SPIR-V declares, the features they
// need, and the shaders a device makes of them with and without them.
static void TestCapabilities(void)
{
    static const struct
    {
        uint32_t capability;
        bool float16;
        bool subgroups;
        bool int64;
    } cases[] = {
        {9, true, false, false},     {4433, true, false, false},  {4436, true, false, false},
        {4432, false, false, false}, {4437, false, false, false}, {11, false, false, true},
        {10, false, false, false},   {12, false, false, false},   {61, false, true, false},
        {68, false, true, false},    {60, false, false, false},   {69, false, false, false},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        const uint32_t words[] = {CAPABILITY, 1, CAPABILITY, cases[i].capability, CAPABILITY, 1};
        mrhiContainer container = Declaring(words, 6);
        CHECK(container.float16 == cases[i].float16 && container.subgroups == cases[i].subgroups &&
                  container.int64 == cases[i].int64,
              "a capability among others and the feature it needs");
    }
    // OpExtension with an empty name, two words as OpCapability is.
    const uint32_t after[] = {CAPABILITY, 1, 2u << 16 | 10u, 0, CAPABILITY, 9};
    CHECK(!Declaring(after, 6).float16, "the list ends at the first other instruction");
    const uint32_t empty[] = {17u, 9, CAPABILITY, 9};
    CHECK(!Declaring(empty, 4).float16, "a word count of 0 ends it");
    const uint32_t longer[] = {3u << 16 | 17u, 9, 0, CAPABILITY, 9};
    CHECK(!Declaring(longer, 5).float16, "an OpCapability of another length ends it");
    const uint32_t cut[] = {CAPABILITY};
    CHECK(!Declaring(cut, 1).float16, "a capability cut by the module's end is not read");
    // Its operand lies past the bytes given: no word of it is read.
    uint8_t module[28] = {0};
    Put32(module + 20, CAPABILITY);
    Put32(module + 24, 9);
    bool float16 = false;
    bool subgroups = false;
    bool int64 = false;
    mrhiReadSpirvCapabilities(module, 24, &float16, &subgroups, &int64);
    CHECK(!float16, "no word read past the module");
    mrhiReadSpirvCapabilities(module, 28, &float16, &subgroups, &int64);
    CHECK(float16 && !subgroups && !int64, "the same capability read within it");
    // WGSL has no 64-bit integers: code declaring them has no WGSL, and
    // other code has.
    const uint32_t wide[] = {CAPABILITY, 11};
    Reset();
    Instructions(wide, 2);
    CHECK(Built() == mrhi_errorFormat, "WGSL beside 64-bit integers");
    Reset();
    Instructions(wide, 2);
    s_sections[WGSL].size = 0;
    CHECK(Built() == mrhi_success, "no WGSL with 64-bit integers");
    static const uint32_t needs[3] = {9, 61, 11};
    for (uint32_t i = 0; i < 3; ++i)
    {
        const uint32_t words[] = {CAPABILITY, needs[i]};
        (void)Declaring(words, 2);
        mrhiShaderDef def = Def();
        mrhiShaderId shader;
        mrhiDevice* device = Open(2, true);
        CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
              "code needing a feature the device lacks");
        Close(device);
        mrhiFeatures features = {.shaderF16 = i == 0, .subgroups = i == 1, .shaderInt64 = i == 2};
        s_adapter.features = features;
        mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
        deviceDef.features = features;
        device = OpenWith(deviceDef, true);
        CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "with the feature");
        Close(device);
    }
}

// Subgroup operations over clusters, which a device with every feature
// refuses, while it takes the other subgroup operations.
static void TestClusters(void)
{
    s_adapter.features.subgroups = true;
    mrhiDeviceDef deviceDef = mrhiDefaultDeviceDef();
    deviceDef.features.subgroups = true;
    mrhiDevice* device = OpenWith(deviceDef, true);
    for (uint32_t capability = 61; capability <= 68; ++capability)
    {
        const uint32_t words[] = {CAPABILITY, 61, CAPABILITY, capability};
        (void)Declaring(words, 4);
        mrhiShaderDef def = Def();
        mrhiShaderId shader;
        CHECK(mrhiCreateShader(device, &def, &shader) ==
                  (capability == 67 ? mrhi_errorUnsupported : mrhi_success),
              "the subgroup operations but those over clusters");
    }
    Close(device);
}

// A device granting bindless sampling, and heterogeneous heaps when
// asked.
static mrhiDevice* OpenBindless(bool heterogeneous)
{
    s_adapter.features.bindlessSampling = true;
    s_adapter.features.bindlessHeterogeneous = true;
    s_adapter.limits.heapSize = 4096;
    s_adapter.limits.samplerHeapSize = 64;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.features.bindlessSampling = true;
    def.features.bindlessHeterogeneous = heterogeneous;
    def.limits.heapSize = 1024;
    def.limits.samplerHeapSize = 16;
    return OpenWith(def, true);
}

// Makes a shader of container whose entries use heaps on devices with
// and without the features they need.
static void TestHeapFeatures(void)
{
    SetHeapUses(1, mrhi_heapUseSampledTextures | mrhi_heapUseSamplers);
    Assemble();
    mrhiDevice* device = Open(2, true);
    mrhiShaderDef def = Def();
    mrhiShaderId shader;
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
          "heaps without bindless sampling");
    Close(device);
    device = OpenBindless(false);
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "with it");
    mrhiShaderInfo info;
    CHECK(mrhiShader_GetInfo(device, shader, &info) == mrhi_success &&
              info.heapUses == (mrhi_heapUseSampledTextures | mrhi_heapUseSamplers),
          "its heap uses told");
    SetHeapUses(2, mrhi_heapUseStorageTextures);
    Assemble();
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
          "storage textures without heterogeneous heaps");
    SetHeapUses(2, mrhi_heapUseStorageBuffers);
    Assemble();
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_errorUnsupported,
          "storage buffers without them");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "neither is misuse");
    Close(device);
    device = OpenBindless(true);
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "storage buffers with them");
    SetHeapUses(2, mrhi_heapUseStorageTextures | mrhi_heapUseWrites);
    Assemble();
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "storage textures with them");
    Close(device);
    ResetAdapter();
}

// Appends count bindings of a kind used by stages, in table 2 from slot
// first, with the details the kind needs.
static void AddBindings(mrhiBindingKind kind, uint32_t count, mrhiShaderStages stages,
                        uint32_t first)
{
    uint32_t at = (uint32_t)(s_sections[BINDINGS].size / 24);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint8_t* binding = Binding(at + i, 2, (uint16_t)(first + i), kind, stages);
        binding[8] = kind == mrhi_bindingSampler ? mrhi_samplerFiltering : 0;
        binding[9] = kind == mrhi_bindingSampledTexture ? mrhi_sampleFloat : 0;
        binding[11] = kind == mrhi_bindingStorageTexture ? mrhi_storageWriteOnly : 0;
        Put16(binding + 12, kind == mrhi_bindingStorageTexture ? mrhi_formatRgba8Unorm : 0);
    }
}

// Makes a shader of the sections on a device, destroying it again.
static mrhiResult Made(mrhiDevice* device)
{
    Assemble();
    mrhiShaderDef def = Def();
    mrhiShaderId shader;
    mrhiResult status = mrhiCreateShader(device, &def, &shader);
    if (status == mrhi_success)
    {
        CHECK(mrhiDestroyShader(device, shader) == mrhi_success, "destroyed");
    }
    return status;
}

// Makes a shader with count more bindings of a kind than the default
// container's; the device's limit for them is allowed.
static mrhiResult WithBindings(mrhiDevice* device, mrhiBindingKind kind, uint32_t count,
                               mrhiShaderStages stages)
{
    Reset();
    AddBindings(kind, count, stages, 0);
    return Made(device);
}

// A table of more bindings than a chunk of commands holds with its
// command, on a device whose stage limits allow them.
static void TestTableSize(void)
{
    s_adapter.limits.samplersPerStage = 256;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.limits.samplersPerStage = 256;
    mrhiDevice* device = OpenWith(def, true);
    CHECK(WithBindings(device, mrhi_bindingSampler, MRHI_MAX_TABLE_BINDINGS, mrhi_stageFragment) ==
              mrhi_success,
          "a table of MRHI_MAX_TABLE_BINDINGS");
    CHECK(WithBindings(device, mrhi_bindingSampler, MRHI_MAX_TABLE_BINDINGS + 1,
                       mrhi_stageFragment) == mrhi_errorFormat,
          "a table of more, as bad data");
    Close(device);
}

static void TestLimits(void)
{
    mrhiDevice* device = Open(4, true);
    mrhiLimits limits = mrhiDefaultLimits();
    // The default container binds, in the fragment stage, a uniform buffer,
    // a sampler and a sampled texture; in the compute stage a storage buffer
    // and a storage texture.
    CHECK(WithBindings(device, mrhi_bindingSampledTexture, limits.sampledTexturesPerStage - 1,
                       mrhi_stageFragment) == mrhi_success,
          "as many sampled textures as the limit");
    CHECK(WithBindings(device, mrhi_bindingSampledTexture, limits.sampledTexturesPerStage,
                       mrhi_stageFragment) == mrhi_errorUnsupported,
          "a sampled texture past the limit");
    CHECK(WithBindings(device, mrhi_bindingSampledTexture, limits.sampledTexturesPerStage,
                       mrhi_stageVertex) == mrhi_success,
          "the limit counted per stage");
    CHECK(WithBindings(device, mrhi_bindingSampler, limits.samplersPerStage - 1,
                       mrhi_stageFragment) == mrhi_success,
          "as many samplers as the limit");
    CHECK(WithBindings(device, mrhi_bindingSampler, limits.samplersPerStage, mrhi_stageFragment) ==
              mrhi_errorUnsupported,
          "a sampler past the limit");
    CHECK(WithBindings(device, mrhi_bindingUniformBuffer, limits.uniformBuffersPerStage - 1,
                       mrhi_stageFragment) == mrhi_success,
          "as many uniform buffers as the limit");
    CHECK(WithBindings(device, mrhi_bindingUniformBuffer, limits.uniformBuffersPerStage,
                       mrhi_stageFragment) == mrhi_errorUnsupported,
          "a uniform buffer past the limit");
    CHECK(WithBindings(device, mrhi_bindingReadOnlyStorageBuffer, limits.storageBuffersPerStage - 1,
                       mrhi_stageCompute) == mrhi_success,
          "as many storage buffers as the limit");
    CHECK(WithBindings(device, mrhi_bindingReadOnlyStorageBuffer, limits.storageBuffersPerStage,
                       mrhi_stageCompute) == mrhi_errorUnsupported,
          "a read-only storage buffer past the limit, counted with the others");
    CHECK(WithBindings(device, mrhi_bindingStorageTexture, limits.storageTexturesPerStage - 1,
                       mrhi_stageCompute) == mrhi_success,
          "as many storage textures as the limit");
    CHECK(WithBindings(device, mrhi_bindingStorageTexture, limits.storageTexturesPerStage,
                       mrhi_stageCompute) == mrhi_errorUnsupported,
          "a storage texture past the limit");
    Reset();
    AddBindings(mrhi_bindingSampler, 1, mrhi_stageCompute, limits.bindingsPerTable - 1);
    CHECK(Made(device) == mrhi_success, "the last slot");
    Reset();
    AddBindings(mrhi_bindingSampler, 1, mrhi_stageCompute, limits.bindingsPerTable);
    CHECK(Made(device) == mrhi_errorUnsupported, "a slot past the limit");
    Reset();
    Put64(Record(BINDINGS, 0, 24) + 16, limits.uniformBindingBytes);
    CHECK(Made(device) == mrhi_success, "a uniform buffer as large as the limit");
    Put64(Record(BINDINGS, 0, 24) + 16, limits.uniformBindingBytes + 1);
    CHECK(Made(device) == mrhi_errorUnsupported, "a uniform buffer past the limit");
    Reset();
    Put64(Record(BINDINGS, 1, 24) + 16, limits.storageBindingBytes);
    CHECK(Made(device) == mrhi_success, "a storage buffer as large as the limit");
    Put64(Record(BINDINGS, 1, 24) + 16, limits.storageBindingBytes + 1);
    CHECK(Made(device) == mrhi_errorUnsupported, "a storage buffer past the limit");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "limits are not misuse");
    Close(device);
}

// Makes a shader whose compute entry has a workgroup and its storage.
static mrhiResult WithWorkgroup(mrhiDevice* device, uint32_t x, uint32_t y, uint32_t z,
                                uint32_t storage)
{
    Reset();
    uint8_t* compute = Record(ENTRIES, 2, 48);
    Put32(compute + 12, x);
    Put32(compute + 16, y);
    Put32(compute + 20, z);
    Put32(compute + 40, storage);
    return Made(device);
}

// The newest diagnostic of a device's, the queue drained; 0 for none.
static mrhiDiagnosticCode Refusal(mrhiDevice* device)
{
    mrhiDiagnosticCode code = 0;
    mrhiDiagnostic record;
    while (mrhiDevice_TakeDiagnostic(device, &record) == mrhi_success)
    {
        code = record.code;
    }
    return code;
}

// A container another release's tools cooked is refused with a record that says
// so, as an old one, a later one and one with a section of a later release; a
// damaged one with another. None is misuse.
static void TestOtherReleases(void)
{
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.budgets.diagnostics = 4;
    mrhiDevice* device = OpenWith(def, true);
    for (uint32_t version = 4; version <= 7; ++version)
    {
        Reset();
        s_version = version;
        const bool read = version == 6;
        CHECK(Made(device) == (read ? mrhi_success : mrhi_errorVersion) &&
                  Refusal(device) == (read ? 0 : mrhi_diagnosticShaderContainerVersion),
              "a container of another version, named");
    }
    Reset();
    s_sections[s_sectionCount++] = (Section){.type = 18, .size = 8};
    CHECK(Made(device) == mrhi_errorVersion &&
              Refusal(device) == mrhi_diagnosticShaderContainerVersion,
          "a section of a later release, named");
    Reset();
    Put16(Record(AddPairs(), 0, 8) + 6, 1);
    CHECK(Made(device) == mrhi_errorFormat && Refusal(device) == mrhi_diagnosticShaderContainer,
          "a malformed one, named as that");
    const char* text = mrhiGetDiagnosticText(mrhi_diagnosticShaderContainerVersion);
    CHECK(strstr(text, "version 6") != nullptr && strstr(text, "0.52.0") != nullptr,
          "the text names the format and the release that cooks it");
    Close(device);
}

// A container past the device's limits but within the adapter's is
// capacity, which a device asking for more would take; past one of the
// adapter's it is unsupported. Neither is misuse.
static void TestPastDeviceLimits(void)
{
    mrhiLimits limits = mrhiDefaultLimits();
    s_adapter.limits.rootBlockBytes = 2 * limits.rootBlockBytes;
    s_adapter.limits.uniformBindingBytes = 2 * limits.uniformBindingBytes;
    s_adapter.limits.workgroupSizeX = 2 * limits.workgroupSizeX;
    s_adapter.limits.workgroupInvocations = 2 * limits.workgroupInvocations;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.budgets.diagnostics = 4;
    mrhiDevice* device = OpenWith(def, true);
    Reset();
    Put32(s_sections[META].bytes, limits.rootBlockBytes + 4);
    CHECK(Made(device) == mrhi_errorCapacity &&
              Refusal(device) == mrhi_diagnosticLimitRootBlockBytes,
          "a root block past the device's, named");
    Put32(s_sections[META].bytes, 2 * limits.rootBlockBytes + 4);
    CHECK(Made(device) == mrhi_errorUnsupported &&
              Refusal(device) == mrhi_diagnosticLimitRootBlockBytes,
          "past the adapter's");
    Reset();
    Put64(Record(BINDINGS, 0, 24) + 16, limits.uniformBindingBytes + 1);
    CHECK(Made(device) == mrhi_errorCapacity &&
              Refusal(device) == mrhi_diagnosticLimitUniformBindingBytes,
          "a uniform buffer past the device's");
    Put64(Record(BINDINGS, 0, 24) + 16, 2 * (uint64_t)limits.uniformBindingBytes + 1);
    CHECK(Made(device) == mrhi_errorUnsupported, "past the adapter's");
    CHECK(WithWorkgroup(device, limits.workgroupSizeX + 1, 1, 1, 0) == mrhi_errorCapacity &&
              Refusal(device) == mrhi_diagnosticLimitWorkgroupSizeX,
          "a workgroup past the device's x");
    CHECK(WithWorkgroup(device, 16, 4, 8, 0) == mrhi_errorCapacity &&
              Refusal(device) == mrhi_diagnosticLimitWorkgroupInvocations,
          "past its invocations, within the adapter's, named apart from x");
    CHECK(WithWorkgroup(device, limits.workgroupSizeX + 1, limits.workgroupSizeY + 1, 1, 0) ==
                  mrhi_errorUnsupported &&
              Refusal(device) == mrhi_diagnosticLimitWorkgroupSizeY,
          "past the adapter's y beside the device's x: y named");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "none is misuse");
    Close(device);
    ResetAdapter();
}

static void TestEntryLimits(void)
{
    mrhiDevice* device = Open(4, true);
    mrhiLimits limits = mrhiDefaultLimits();
    CHECK(WithWorkgroup(device, limits.workgroupSizeX, 1, 1, limits.workgroupStorageBytes) ==
              mrhi_success,
          "a workgroup at the limits");
    CHECK(WithWorkgroup(device, limits.workgroupSizeX + 1, 1, 1, 0) == mrhi_errorUnsupported,
          "a workgroup past x");
    CHECK(WithWorkgroup(device, 1, limits.workgroupSizeY, 1, 0) == mrhi_success &&
              WithWorkgroup(device, 1, 1, limits.workgroupSizeZ, 0) == mrhi_success,
          "a workgroup at the y and z limits");
    CHECK(WithWorkgroup(device, 1, limits.workgroupSizeY + 1, 1, 0) == mrhi_errorUnsupported,
          "a workgroup past y");
    CHECK(WithWorkgroup(device, 1, 1, limits.workgroupSizeZ + 1, 0) == mrhi_errorUnsupported,
          "a workgroup past z");
    CHECK(WithWorkgroup(device, 16, 16, 1, 0) == mrhi_success, "256 invocations");
    CHECK(WithWorkgroup(device, 16, 4, 8, 0) == mrhi_errorUnsupported, "512 invocations");
    CHECK(WithWorkgroup(device, 16, 16, 2, 0) == mrhi_errorUnsupported,
          "512 invocations, z counted");
    CHECK(WithWorkgroup(device, 256, 256, 64, 0) == mrhi_errorUnsupported,
          "every size at its limit");
    CHECK(WithWorkgroup(device, 1, 1, 1, limits.workgroupStorageBytes + 1) == mrhi_errorUnsupported,
          "workgroup storage past the limit");

    Reset();
    for (uint32_t i = 0; i < limits.vertexAttributes; ++i)
    {
        Variable(INPUTS, i, i, mrhi_scalarFloat32, 4, 0, 0);
    }
    Put16(Record(ENTRIES, 0, 48) + 26, (uint16_t)limits.vertexAttributes);
    CHECK(Made(device) == mrhi_success, "as many vertex inputs as the limit");
    Put32(Record(INPUTS, 0, 8), limits.vertexAttributes);
    CHECK(Made(device) == mrhi_errorUnsupported, "a vertex input location past the limit");
    Put32(Record(INPUTS, 0, 8), limits.vertexAttributes + 1);
    Variable(INPUTS, limits.vertexAttributes, 0, mrhi_scalarFloat32, 4, 0, 0);
    Put16(Record(ENTRIES, 0, 48) + 26, (uint16_t)(limits.vertexAttributes + 1));
    CHECK(Made(device) == mrhi_errorUnsupported, "a vertex input past the limit");

    Reset();
    uint32_t count = limits.interStageVariables;
    for (uint32_t i = 0; i < count; ++i)
    {
        Variable(VARIABLES, i, i, mrhi_scalarFloat32, 4, mrhi_interpolationPerspective,
                 mrhi_samplingCenter);
    }
    // Both entries read and write every variable; the fragment entry's
    // front_facing makes one too many.
    uint8_t* vertex = Record(ENTRIES, 0, 48);
    uint8_t* fragment = Record(ENTRIES, 1, 48);
    Put16(vertex + 34, (uint16_t)count);
    Put16(fragment + 32, 0);
    Put16(fragment + 34, (uint16_t)count);
    CHECK(Made(device) == mrhi_errorUnsupported, "a fragment builtin past the limit");
    Put32(fragment + 36, 0);
    CHECK(Made(device) == mrhi_success, "as many variables as the limit");
    Put16(fragment + 34, (uint16_t)(count - 1));
    Put32(fragment + 36,
          mrhi_builtinFrontFacing | mrhi_builtinFragDepth | mrhi_builtinSampleMaskOut);
    CHECK(Made(device) == mrhi_success, "outputs are not counted");
    Put32(fragment + 36, mrhi_builtinFrontFacing | mrhi_builtinSampleIndex);
    CHECK(Made(device) == mrhi_errorUnsupported, "two builtins counted");
    Put32(fragment + 36, mrhi_builtinSampleMaskIn);
    Put16(fragment + 34, (uint16_t)count);
    CHECK(Made(device) == mrhi_errorUnsupported, "the sample mask counted");
    Put32(fragment + 36, mrhi_builtinSubgroupInvocationId);
    CHECK(Made(device) == mrhi_errorUnsupported, "the subgroup invocation id counted");
    Put32(fragment + 36, mrhi_builtinSubgroupSize);
    CHECK(Made(device) == mrhi_errorUnsupported, "the subgroup size counted");
    Put32(fragment + 36, 0);
    Put32(Record(VARIABLES, 0, 8), count);
    CHECK(Made(device) == mrhi_errorUnsupported, "a variable location past the limit");
    Put16(fragment + 34, 0);
    CHECK(Made(device) == mrhi_errorUnsupported, "a vertex output location past the limit");
    Variable(VARIABLES, count, 0, mrhi_scalarFloat32, 4, mrhi_interpolationPerspective,
             mrhi_samplingCenter);
    Put16(vertex + 34, (uint16_t)(count + 1));
    CHECK(Made(device) == mrhi_errorUnsupported, "vertex outputs past the limit");
    CHECK(mrhiDevice_GetMisuse(device) == 0, "limits are not misuse");
    Close(device);
    // With more invocations than any one size, each size is checked.
    s_adapter.limits.workgroupInvocations = 1024;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.limits.workgroupInvocations = 1024;
    device = OpenWith(def, true);
    CHECK(WithWorkgroup(device, 256, 4, 1, 0) == mrhi_success, "1024 invocations granted");
    CHECK(WithWorkgroup(device, limits.workgroupSizeX + 1, 1, 1, 0) == mrhi_errorUnsupported,
          "x past its own limit");
    CHECK(WithWorkgroup(device, 1, limits.workgroupSizeY + 1, 1, 0) == mrhi_errorUnsupported,
          "y past its own limit");
    Close(device);
}

static void TestStateAndFailure(void)
{
    Reset();
    Assemble();
    mrhiDevice* device = Open(2, false);
    mrhiShaderDef def = Def();
    mrhiShaderId a;
    mrhiShaderId b;
    CHECK(mrhiCreateShader(device, &def, &a) == mrhi_errorState, "not ready yet");
    mrhiInstanceNotification record;
    CHECK(mrhiInstance_TakeNotification(s_instance, &record) == mrhi_success, "ready");
    s_failAllocations = true;
    CHECK(mrhiCreateShader(device, &def, &a) == mrhi_errorCapacity, "the allocator fails");
    s_failAllocations = false;
    CHECK(mrhiCreateShader(device, &def, &a) == mrhi_success, "one");
    CHECK(mrhiCreateShader(device, &def, &b) == mrhi_success, "no slot was lost");
    Close(device);
    s_adapter.objectsBeforeFailure = 1;
    device = Open(2, true);
    CHECK(mrhiCreateShader(device, &def, &a) == mrhi_success, "the one the driver makes");
    CHECK(mrhiCreateShader(device, &def, &b) == mrhi_errorPlatform, "the driver fails");
    CHECK(mrhiCreateShader(device, &def, &b) == mrhi_errorPlatform, "again, no slot lost");
    CHECK(mrhiDestroyShader(device, a) == mrhi_success, "the made one destroyed");
    Close(device);
}

// A ready device granting every feature a container can need: the
// bindless ones, 16-bit floats, subgroups, 64-bit integers and multiview.
static mrhiDevice* OpenEverything(void)
{
    s_adapter.features.bindlessSampling = true;
    s_adapter.features.bindlessHeterogeneous = true;
    s_adapter.features.shaderF16 = true;
    s_adapter.features.subgroups = true;
    s_adapter.features.shaderInt64 = true;
    s_adapter.features.multiview = true;
    s_adapter.limits.heapSize = 4096;
    s_adapter.limits.samplerHeapSize = 64;
    mrhiDeviceDef def = mrhiDefaultDeviceDef();
    def.features = s_adapter.features;
    def.limits.heapSize = 1024;
    def.limits.samplerHeapSize = 16;
    return OpenWith(def, true);
}

// Reads a written container and checks what it holds: its digest in
// hex, its entry and binding counts, its root block, and its heap uses.
// It is read on a device without features (one granting both bindless
// features for heap uses), or, when an eighth argument says "all", on one
// granting every feature a container can need.
static int CheckFile(char** args, bool all)
{
    FILE* file = fopen(args[0], "rb");
    CHECK(file != nullptr, "the file opens");
    if (file == nullptr)
    {
        return 1;
    }
    s_size = fread(s_container, 1, sizeof(s_container), file);
    fclose(file);
    uint8_t digest[MRHI_DIGEST_BYTES] = {0};
    const char* hex = args[1];
    CHECK(strlen(hex) == 2 * MRHI_DIGEST_BYTES, "a digest in hex");
    for (size_t i = 0; i < 2 * MRHI_DIGEST_BYTES && hex[i] != '\0'; ++i)
    {
        const char* digit = strchr("0123456789abcdef", hex[i]);
        CHECK(digit != nullptr, "a hex digit");
        uint8_t value = digit == nullptr ? 0 : (uint8_t)(digit - "0123456789abcdef");
        digest[i / 2] = (uint8_t)(digest[i / 2] << 4 | value);
    }
    uint32_t heapUses = (uint32_t)atoi(args[5]);
    mrhiDevice* device = all             ? OpenEverything()
                         : heapUses == 0 ? Open(1, true)
                                         : OpenBindless(true);
    mrhiShaderDef def = Def();
    mrhiShaderId shader;
    mrhiShaderInfo info = {0};
    CHECK(mrhiCreateShader(device, &def, &shader) == mrhi_success, "the library reads it");
    CHECK(mrhiShader_GetInfo(device, shader, &info) == mrhi_success, "its info");
    CHECK(memcmp(info.digest, digest, MRHI_DIGEST_BYTES) == 0, "the same digest");
    CHECK(info.entryCount == (uint32_t)atoi(args[2]) &&
              info.bindingCount == (uint32_t)atoi(args[3]) &&
              info.rootBlockBytes == (uint32_t)atoi(args[4]) && info.heapUses == heapUses,
          "the same reflection");
    Close(device);
    return s_failures == 0 ? 0 : 1;
}

// Reads every file a list names, one per line with CheckFile's arguments
// separated by tabs, so that test_container_writer.py reads all it writes
// in one process. After whatever its checks print, each line is answered
// "file N: read" or "file N: refused"; the caller knows which it expects.
static int CheckFiles(const char* list)
{
    FILE* file = fopen(list, "r");
    CHECK(file != nullptr, "the list opens");
    if (file == nullptr)
    {
        return 1;
    }
    char line[4096];
    for (int n = 0; fgets(line, sizeof(line), file) != nullptr; ++n)
    {
        char* args[7] = {nullptr};
        int count = 0;
        for (char* field = line; field != nullptr && count < 7;)
        {
            args[count++] = field;
            char* end = strpbrk(field, "\t\n");
            field = end != nullptr && *end == '\t' ? end + 1 : nullptr;
            if (end != nullptr)
            {
                *end = '\0';
            }
        }
        int before = s_failures;
        ResetAdapter();
        if (count == 6 || (count == 7 && strcmp(args[6], "all") == 0))
        {
            CheckFile(args, count == 7);
        }
        else
        {
            CHECK(false, "a line of six or seven fields");
        }
        printf("file %d: %s\n", n, s_failures == before ? "read" : "refused");
        s_failures = before;
    }
    fclose(file);
    return s_failures == 0 ? 0 : 1;
}

int main(int argc, char** argv)
{
    ResetAdapter();
    if (argc == 7 || (argc == 8 && strcmp(argv[7], "all") == 0))
    {
        return CheckFile(argv + 1, argc == 8);
    }
    if (argc == 3 && strcmp(argv[1], "--files") == 0)
    {
        return CheckFiles(argv[2]);
    }
    TestDefault();
    TestHeader();
    TestTags();
    TestSections();
    TestLayout();
    TestMeta();
    TestMath();
    TestPairs();
    TestPairOrder();
    TestEntries();
    TestInterfaces();
    TestVariables();
    TestBuiltinsAndStorage();
    TestHeapUses();
    TestBindings();
    TestConstantsAndCode();
    TestMetalCode();
    TestMetalMap();
    TestMetalHeaps();
    TestMetalSources();
    TestRecordLimit();
    TestSharedRanges();
    TestEveryFlip();
    TestCreate();
    TestRefusals();
    TestFeatures();
    TestStorageFormats();
    TestCapabilities();
    TestClusters();
    TestHeapFeatures();
    TestLimits();
    TestTableSize();
    TestOtherReleases();
    TestPastDeviceLimits();
    TestEntryLimits();
    TestStateAndFailure();
    return s_failures == 0 ? 0 : 1;
}
