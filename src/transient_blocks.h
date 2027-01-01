// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The blocks of memory a frame slot keeps its transients in, for the
// drivers that place them where the core's plan does. The plan gives each
// transient a place in one range of bytes, and a block holds a part of
// that range. A frame that needs more takes a further block for what lies
// past the others, so that nothing they hold is made again. Which blocks
// there are is told here; their memory is the driver's. Included by
// drivers' files only.

#ifndef MAUL_RHI_SRC_TRANSIENT_BLOCKS_H
#define MAUL_RHI_SRC_TRANSIENT_BLOCKS_H

#include "driver.h"

// The blocks a slot has at most, and those it has before the next one is for
// everything and the others are left, bit by bit. A further block is at
// least a quarter of what the slot holds, so eight are there only once a
// frame needs five times what it began with.
#define MRHI_FRAME_BLOCKS 12
#define MRHI_JOIN_BLOCKS  8

// The kept transients that a frame at most makes again to leave a block.
#define MRHI_MOVED_A_FRAME 4

// No block: what holds a transient that lies in none.
#define MRHI_NO_BLOCK UINT32_MAX

// The time a transient or a block goes unused before it is let go, and the
// slot's frames need less than half of what the blocks hold before they are
// left for one of the frames' size: 30 seconds, by the host's clock. A
// player who looks at a wall and back finds everything as it was, at any
// rate of frames, and a view made small for good gives its memory back.
#define MRHI_REST_NS (UINT64_C(30) * 1000000000)

// The time a slot's frames need no more than before and no further block until
// its loading counts as over: blocks that hold more than twice what a frame
// needs are left then, while the program still loads or has just begun, and
// not some time in its use.
#define MRHI_SETTLED_NS (UINT64_C(1) * 1000000000)

// Where a block begins in the plan's range, a multiple of every alignment a
// transient has; its bytes, 0 where there is no block; when a frame last
// used it, by the clock and by its number; and whether it is being left. A
// block being left takes no new transient, and goes once a frame has none
// in it.
typedef struct mrhiFrameBlock
{
    uint64_t base;
    uint64_t bytes;
    uint64_t usedNs;
    uint64_t usedFrame;
    bool leaving;
} mrhiFrameBlock;

// The most bytes a frame of late needed: in the MRHI_REST_NS under way, in
// those before, and when those under way began. Zeros before the first frame.
typedef struct mrhiMostOfLate
{
    uint64_t bytes;
    uint64_t before;
    uint64_t sinceNs;
} mrhiMostOfLate;

// A slot's blocks, zeros before its first frame; the bytes its last frame
// needed, and the most one of late did; since when its frames need
// less than half of what they hold, if they do; when it last grew; the time
// and the number of its last frame; how many more transients that one may
// make again to leave a block; and whether it waits with leaving its blocks,
// as another slot does so now, which the driver sets before it fits a frame.
// Each slot that leaves its blocks holds a frame's more until it has, so they
// do it one after the other.
typedef struct mrhiFrameBlocks
{
    mrhiFrameBlock at[MRHI_FRAME_BLOCKS];
    uint64_t neededBytes;
    mrhiMostOfLate most;
    bool loose;
    uint64_t looseNs;
    uint64_t grownNs;
    uint64_t nowNs;
    uint64_t frame;
    uint32_t moves;
    bool waits;
} mrhiFrameBlocks;

// What a driver does before it places a frame: releases the blocks of a set
// of bits, with every transient in them, and then makes the one named, if
// any, of the bytes its entry has, or of leastBytes where there is no
// memory for so many.
typedef struct mrhiBlockChange
{
    uint32_t released;
    uint32_t made;
    uint64_t leastBytes;
} mrhiBlockChange;

// Fits a slot's blocks to its next frame, at a time of the host's clock, so
// that each transient with a place has a block that holds it whole.
MRHI_NODISCARD mrhiBlockChange mrhiFitBlocks(mrhiFrameBlocks* blocks, const mrhiDriverFrame* frame,
                                             uint64_t nowNs);

// Whether a slot is leaving some of its blocks.
MRHI_NODISCARD bool mrhiLeavesBlocks(const mrhiFrameBlocks* blocks);

// Notes what a frame needed.
void mrhiNoteMost(mrhiMostOfLate* most, uint64_t bytes, uint64_t nowNs);

// The most a frame of the last MRHI_REST_NS at the least has needed: a small
// one, as of a view turned to a wall, is not the largest just as an older one
// goes out.
uint64_t mrhiMostBytes(const mrhiMostOfLate* most);

// Whether something last used at one time has rested long enough at another.
MRHI_NODISCARD bool mrhiHasRested(uint64_t usedNs, uint64_t nowNs);

// Whether a frame's resource has a place in its memory.
MRHI_NODISCARD bool mrhiIsPlaced(const mrhiDriverResource* resource);

// Whether a transient kept in a block stays there for the frame the blocks
// were last fitted to. One that does not is made again in the block
// mrhiFindBlock gives. A kept transient is good in whichever block it lies.
MRHI_NODISCARD bool mrhiStaysInBlock(mrhiFrameBlocks* blocks, uint32_t block);

// Leaves every block, from the next frame fitted on.
void mrhiLeaveBlocks(mrhiFrameBlocks* blocks);

// The first block for a new transient that holds its range of the plan's
// whole, or MRHI_NO_BLOCK.
uint32_t mrhiFindBlock(const mrhiFrameBlocks* blocks, uint64_t offset, uint64_t bytes);

// Adds the blocks to those a device reports for frames, and what the last
// frame needed of them to what frames take.
void mrhiCountBlocks(const mrhiFrameBlocks* blocks, mrhiDeviceMemory* memoryOut);

#endif // MAUL_RHI_SRC_TRANSIENT_BLOCKS_H
