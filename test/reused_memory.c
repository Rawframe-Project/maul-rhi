// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// Memory for a build with MAUL_RHI_REUSE_MEMORY (reused_memory.h): a freed
// block goes, as it is, to the next request for as many bytes, the block
// freed last first. A block with no freed one to take holds a pattern.

#include "reused_memory.h"

#undef malloc
#undef free

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// The freed blocks kept at once; one freed past them goes back to the C
// library.
#define KEPT 4096

// A block's size, before its bytes.
typedef union Block
{
    size_t size;
    max_align_t aligned;
} Block;

static Block* s_kept[KEPT];
static size_t s_count;
static atomic_flag s_lock = ATOMIC_FLAG_INIT;

static void Lock(void)
{
    while (atomic_flag_test_and_set_explicit(&s_lock, memory_order_acquire))
    {
    }
}

static void Unlock(void)
{
    atomic_flag_clear_explicit(&s_lock, memory_order_release);
}

// Takes the block of a size freed last out of the kept ones, or NULL.
static Block* Take(size_t size)
{
    Block* found = NULL;
    Lock();
    for (size_t i = s_count; i > 0 && found == NULL; --i)
    {
        if (s_kept[i - 1]->size == size)
        {
            found = s_kept[i - 1];
            --s_count;
            memmove(&s_kept[i - 1], &s_kept[i], (s_count - (i - 1)) * sizeof(s_kept[0]));
        }
    }
    Unlock();
    return found;
}

void* mrhiReusedAlloc(size_t size)
{
    Block* block = Take(size);
    if (block == NULL && size <= SIZE_MAX - sizeof(Block))
    {
        block = malloc(sizeof(Block) + size);
        if (block != NULL)
        {
            block->size = size;
            memset(block + 1, 0xA5, size);
        }
    }
    return block == NULL ? NULL : block + 1;
}

void mrhiReusedFree(void* memory)
{
    if (memory == NULL)
    {
        return;
    }
    Block* block = (Block*)memory - 1;
    Lock();
    bool kept = s_count < KEPT;
    if (kept)
    {
        s_kept[s_count++] = block;
    }
    Unlock();
    if (!kept)
    {
        free(block);
    }
}
