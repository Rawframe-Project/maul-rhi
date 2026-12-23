// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The C library's memory as the library sees it in a build with
// MAUL_RHI_REUSE_MEMORY, which puts this header before src/allocator.c:
// reused_memory.c hands out blocks that hold what they held when they were
// freed. Such a block looks right to code that trusts what it never wrote,
// as a new one of zeros or of a sanitizer's pattern does not.

#ifndef MAUL_RHI_TEST_REUSED_MEMORY_H
#define MAUL_RHI_TEST_REUSED_MEMORY_H

#include <stdlib.h>

void* mrhiReusedAlloc(size_t size);
void mrhiReusedFree(void* memory);

// Names, not calls: mrhiAllocator has a member of the second.
#define malloc mrhiReusedAlloc
#define free   mrhiReusedFree

#endif // MAUL_RHI_TEST_REUSED_MEMORY_H
