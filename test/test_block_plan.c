// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// What a reservation gives back, makes and keeps, over every state two
// kinds of a few blocks can be in and every request, table and budget
// beside it, each answer held to what the header promises.

#include "block_plan.h"
#include "test_harness.h"

#include <stdio.h>

#define MOST 5
// More than two kinds of MOST blocks need.
#define ENDLESS 100

static uint32_t s_broken;

static uint32_t Greater(uint32_t a, uint32_t b)
{
    return a > b ? a : b;
}

static uint32_t Lesser(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

// Tells the first few states that break a promise, and counts them all.
static void Hold(bool holds, const char* promise, const mrhiBlockCount counts[2], uint32_t table,
                 const int64_t room[2], bool apart)
{
    if (holds)
    {
        return;
    }
    if (s_broken++ < 5)
    {
        printf("%s: held %u %u used %u %u kept %u %u asked %u %u table %u room %d %d apart %d\n",
               promise, counts[0].held, counts[1].held, counts[0].used, counts[1].used,
               counts[0].kept, counts[1].kept, counts[0].asked, counts[1].asked, table,
               (int)room[0], (int)room[1], apart);
    }
}

static void CheckPlan(const mrhiBlockCount counts[2], uint32_t table, const int64_t room[2],
                      bool apart)
{
#define HOLD(holds, promise) Hold(holds, promise, counts, table, room, apart)
    mrhiBlockStep steps[2];
    mrhiPlanBlocks(counts, table, room, apart, steps);
    mrhiBlockCount next[2];
    int64_t left[2] = {room[0], room[1]};
    for (uint32_t i = 0; i < 2; ++i)
    {
        const mrhiBlockCount* count = &counts[i];
        HOLD(steps[i].give <= count->held - count->used, "what is in use stays");
        next[i] = *count;
        next[i].held = count->held - steps[i].give + steps[i].make;
        next[i].kept = steps[i].keep;
        left[apart ? i : 0] += (int64_t)steps[i].give - steps[i].make;
        HOLD(steps[i].keep <= count->asked && steps[i].keep <= next[i].held,
             "no more kept than asked for or there");
        HOLD(steps[i].give == 0 || steps[i].make == 0, "none given back to be made again");
        HOLD(steps[i].make == 0 || next[i].held <= count->asked, "none made past what is asked");
        uint32_t stay = Greater(count->used, steps[i].keep);
        HOLD(next[i].held <= stay + 1, "at most one spare");
        HOLD(count->asked >= count->kept || next[i].held == stay, "asked for less, all go");
        HOLD(steps[i].keep >= Lesser(count->asked, count->kept),
             "what was promised and is asked for stays");
    }
    HOLD(steps[0].keep + steps[1].keep <= table, "never past the table");
    for (uint32_t i = 0; i < 2; ++i)
    {
        HOLD(steps[i].keep == Lesser(counts[i].asked, next[i].held) ||
                 steps[0].keep + steps[1].keep == table,
             "what is there counts");
    }
    for (uint32_t i = 0; i < 2; ++i)
    {
        bool made = steps[i].make > 0 || (!apart && steps[1 - i].make > 0);
        HOLD(!made || left[apart ? i : 0] >= 0, "never made past the budget");
        HOLD(counts[i].asked < counts[i].kept || steps[i].give == 0 ||
                 (steps[i].give == 1 && steps[1 - i].make > 0 && !apart && left[0] == 0),
             "a spare goes only for the other's last block");
        uint32_t loose = next[1 - i].held - Greater(next[1 - i].used, next[1 - i].kept);
        bool fits = left[apart ? i : 0] + (apart ? 0 : (int64_t)loose) > 0;
        HOLD(steps[i].keep == counts[i].asked || steps[0].keep + steps[1].keep == table || !fits,
             "what fits is reached");
    }
    HOLD(steps[0].keep == counts[0].asked || steps[1].make == 0 || apart, "buffers come first");
    mrhiBlockStep again[2];
    mrhiPlanBlocks(next, table, left, apart, again);
    HOLD(again[0].give == 0 && again[1].give == 0 && again[0].make == 0 && again[1].make == 0 &&
             again[0].keep == steps[0].keep && again[1].keep == steps[1].keep,
         "asking twice changes nothing");
#undef HOLD
}

// Every request, table and budget for one state.
static uint32_t CheckState(mrhiBlockCount counts[2])
{
    uint32_t plans = 0;
    for (uint32_t asked = 0; asked < (MOST + 1) * (MOST + 1); ++asked)
    {
        counts[0].asked = asked % (MOST + 1);
        counts[1].asked = asked / (MOST + 1);
        for (uint32_t table = counts[0].kept + counts[1].kept; table <= 2 * MOST; ++table)
        {
            for (int64_t room = -2; room <= MOST; ++room)
            {
                const int64_t shared[2] = {room, ENDLESS};
                CheckPlan(counts, table, shared, false);
                const int64_t rooms[2] = {room, MOST - 2 - room};
                CheckPlan(counts, table, rooms, true);
                plans += 2;
            }
        }
    }
    return plans;
}

// A kind's state by number: whether there is one.
static bool StateOf(uint32_t number, mrhiBlockCount* countOut)
{
    const uint32_t each = MOST + 1;
    *countOut = (mrhiBlockCount){
        .held = number % each,
        .used = number / each % each,
        .kept = number / each / each,
    };
    return countOut->used <= countOut->held && countOut->kept <= countOut->held &&
           countOut->held <= Greater(countOut->used, countOut->kept) + 1;
}

static void TestAll(void)
{
    const uint32_t states = (MOST + 1) * (MOST + 1) * (MOST + 1);
    uint32_t plans = 0;
    for (uint32_t i = 0; i < states * states; ++i)
    {
        mrhiBlockCount counts[2];
        if (StateOf(i % states, &counts[0]) && StateOf(i / states, &counts[1]))
        {
            plans += CheckState(counts);
        }
    }
    CHECK(plans > 1000000, "every state and request");
    CHECK(s_broken == 0, "each promise kept");
}

static void TestRoom(void)
{
    CHECK(mrhiBlocksOf(0, 64) == 0 && mrhiBlocksOf(1, 64) == 1 && mrhiBlocksOf(64, 64) == 1 &&
              mrhiBlocksOf(65, 64) == 2 && mrhiBlocksOf(UINT64_MAX, 64) == UINT32_MAX,
          "whole blocks for the bytes");
    CHECK(mrhiBlockRoom(0, 1000, 64) > UINT32_MAX, "no budget, no bound");
    CHECK(mrhiBlockRoom(640, 0, 64) == 10 && mrhiBlockRoom(640, 1, 64) == 9 &&
              mrhiBlockRoom(640, 640, 64) == 0,
          "whole blocks up to it");
    CHECK(mrhiBlockRoom(640, 641, 64) == -1 && mrhiBlockRoom(640, 704, 64) == -1 &&
              mrhiBlockRoom(640, 705, 64) == -2,
          "and those past it");
    CHECK(mrhiBlockRoom(UINT64_MAX, 0, 1) > 0 && mrhiBlockRoom(1, UINT64_MAX, 1) < 0,
          "any numbers");
}

int main(void)
{
    TestAll();
    TestRoom();
    return s_failures == 0 ? 0 : 1;
}
