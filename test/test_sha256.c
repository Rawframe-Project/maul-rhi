// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// SHA-256 against the Secure Hash Standard's examples and the padding's
// edges, with the processor's instructions, where it has them, and
// without.

#include "sha256.h"
#include "test_harness.h"

#include <stdio.h>
#include <string.h>

// Whether the digest of the bytes has the hexadecimal form given.
static bool Hashes(const void* bytes, size_t length, const char* hex)
{
    uint8_t digest[32];
    uint8_t portable[32];
    mrhiSha256(bytes, length, digest);
    mrhiSha256Portable(bytes, length, portable);
    if (memcmp(digest, portable, sizeof(digest)) != 0)
    {
        return false;
    }
    char text[65];
    static const char kDigits[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i)
    {
        text[i * 2] = kDigits[digest[i] >> 4];
        text[i * 2 + 1] = kDigits[digest[i] & 15];
    }
    text[64] = '\0';
    return strcmp(text, hex) == 0;
}

// Many blocks of bytes that differ, from places on no boundary, both ways.
static void TestBothWays(void)
{
    static uint8_t bytes[4096 + 16];
    uint32_t value = 1;
    for (size_t i = 0; i < sizeof(bytes); ++i)
    {
        value = value * 1664525u + 1013904223u;
        bytes[i] = (uint8_t)(value >> 24);
    }
    for (size_t offset = 0; offset < 16; ++offset)
    {
        uint8_t digest[32];
        uint8_t portable[32];
        size_t length = 4096 - offset * 61;
        mrhiSha256(bytes + offset, length, digest);
        mrhiSha256Portable(bytes + offset, length, portable);
        CHECK(memcmp(digest, portable, sizeof(digest)) == 0, "the same both ways");
    }
}

int main(void)
{
    printf("the processor's SHA-256 instructions: %s\n",
           mrhiSha256HasInstructions() ? "used" : "none, the portable code alone");
    TestBothWays();
    CHECK(Hashes(nullptr, 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
          "nothing");
    CHECK(Hashes("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
          "abc");
    const char* twoBlocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(Hashes(twoBlocks, strlen(twoBlocks),
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"),
          "56 bytes, padded into a second block");
    char a[1000];
    memset(a, 'a', sizeof(a));
    CHECK(Hashes(a, 55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"),
          "55 bytes, padded in one block");
    CHECK(Hashes(a, 56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"),
          "56 bytes, the length past the first block");
    CHECK(Hashes(a, 57, "f13b2d724659eb3bf47f2dd6af1accc87b81f09f59f2b75e5c0bed6589dfe8c6"),
          "57 bytes");
    CHECK(Hashes(a, 63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"),
          "a byte short of a block");
    CHECK(Hashes(a, 64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"),
          "one whole block");
    CHECK(Hashes(a, 65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"),
          "a byte past a block");
    CHECK(Hashes(a, 128, "6836cf13bac400e9105071cd6af47084dfacad4e5e302c94bfed24e013afb73e"),
          "two whole blocks");
    CHECK(Hashes(a, 1000, "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3"),
          "a thousand bytes");
    return s_failures == 0 ? 0 : 1;
}
