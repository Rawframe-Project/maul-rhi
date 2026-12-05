// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// How the shared viewport sample moves shared textures into a process of
// its own: it starts itself again as the consumer and moves each
// description's handles by the platform's means. On Windows the handles
// are NT handles, which DuplicateHandle copies into the consumer and an
// inherited pipe carries the descriptions. On Apple systems they are
// mach port send rights, which a mach message moves to the consumer
// through a bootstrap name of the producer's. Any process of the same
// user can look that name up, or check it in first: the producer
// answers only its own child's request and the consumer takes rights
// only from its parent, by the messages' audit tokens, so another
// process can make the sample fail but never take or give its textures.
// Elsewhere they are file descriptors, which SCM_RIGHTS moves over an
// inherited Unix socket.

#ifndef MAUL_RHI_SAMPLES_SHARE_H
#define MAUL_RHI_SAMPLES_SHARE_H

#include "maul-rhi/resources.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The argument the consumer is started with, first after the program's.
#define SHARE_CONSUMER "--consumer"

// The producer's end of the connection to its consumer.
typedef struct ShareChild
{
    // The consumer process: a HANDLE on Windows, a pid elsewhere.
    uint64_t process;
    // The connection: the pipe's write end on Windows, the receive right
    // of the bootstrap name on Apple systems, the socket elsewhere.
    uint64_t connection;
    bool started;
} ShareChild;

// The most descriptions one connection carries.
#define SHARE_MAX 4

// Starts this program again as the consumer: whether it started.
bool ShareStart(ShareChild* child);

// Moves the descriptions' handles into the consumer and sends it the
// descriptions, at most SHARE_MAX, which name its handles there; this
// side's handles are closed whatever the outcome. Whether the consumer
// has them.
bool ShareSend(ShareChild* child, const mrhiSharedTexture* shared, size_t count);

// Waits up to the seconds given for the consumer to exit: its exit
// status, or -1 after killing it when it has not exited.
int ShareWait(ShareChild* child, uint32_t seconds);

// In the consumer, started with SHARE_CONSUMER and its arguments: takes
// the descriptions the producer sent, which name handles of this
// process. Whether all of them arrived.
bool ShareReceive(int argc, char** argv, mrhiSharedTexture* shared, size_t count);

// Closes the handles a description names in this process, once the
// texture is open.
void ShareClose(const mrhiSharedTexture* shared);

// Sleeps for about a millisecond.
void ShareNap(void);

// A monotonic clock's milliseconds.
uint64_t ShareNow(void);

#endif // MAUL_RHI_SAMPLES_SHARE_H
