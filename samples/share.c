// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sirac Ozmen
//
// The shared viewport sample's connection to its consumer (share.h).

#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _GNU_SOURCE
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#include "share.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <bsm/libbsm.h>
#include <crt_externs.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <spawn.h>
#elif !defined(_WIN32)
#include <fcntl.h>
#include <sys/socket.h>
#endif

// How long either side waits for the other's message.
#define MESSAGE_MS 10000

// Whether the program was started as the consumer, with the
// connection's argument after SHARE_CONSUMER.
static bool IsConsumer(int argc, char** argv)
{
    return argc == 3 && strcmp(argv[1], SHARE_CONSUMER) == 0;
}

#ifdef _WIN32

bool ShareStart(ShareChild* child)
{
    *child = (ShareChild){0};
    char path[MAX_PATH];
    DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (length == 0 || length == MAX_PATH)
    {
        return false;
    }
    // The pipe's read end is the consumer's, inherited; its write end
    // stays here.
    SECURITY_ATTRIBUTES inherited = {.nLength = sizeof(inherited), .bInheritHandle = TRUE};
    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &inherited, 0))
    {
        return false;
    }
    if (!SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0))
    {
        CloseHandle(readEnd);
        CloseHandle(writeEnd);
        return false;
    }
    char line[MAX_PATH + 64];
    snprintf(line, sizeof(line), "\"%s\" %s %llu", path, SHARE_CONSUMER,
             (unsigned long long)(uintptr_t)readEnd);
    STARTUPINFOA startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process = {0};
    BOOL started =
        CreateProcessA(path, line, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process);
    CloseHandle(readEnd);
    if (!started)
    {
        CloseHandle(writeEnd);
        return false;
    }
    CloseHandle(process.hThread);
    child->process = (uintptr_t)process.hProcess;
    child->connection = (uintptr_t)writeEnd;
    child->started = true;
    return true;
}

// Copies a handle into the consumer when asked to, and closes this
// side's either way: DUPLICATE_CLOSE_SOURCE closes it whether or not the
// copy succeeds, and a handle never offered to DuplicateHandle is closed
// here. The consumer's handle, or 0.
static uint64_t Move(const ShareChild* child, uint64_t handle, bool copy)
{
    if (!copy)
    {
        CloseHandle((HANDLE)(uintptr_t)handle);
        return 0;
    }
    HANDLE theirs = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), (HANDLE)(uintptr_t)handle,
                         (HANDLE)(uintptr_t)child->process, &theirs, 0, FALSE,
                         DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE))
    {
        return 0;
    }
    return (uintptr_t)theirs;
}

bool ShareSend(ShareChild* child, const mrhiSharedTexture* shared, size_t count)
{
    mrhiSharedTexture moved[SHARE_MAX];
    bool ok = child->started && count <= SHARE_MAX;
    for (size_t i = 0; i < count; ++i)
    {
        uint64_t memory = Move(child, shared[i].memory, ok);
        ok = ok && memory != 0;
        uint64_t timeline = Move(child, shared[i].timeline, ok);
        ok = ok && timeline != 0;
        if (i < SHARE_MAX)
        {
            moved[i] = shared[i];
            moved[i].memory = memory;
            moved[i].timeline = timeline;
        }
    }
    if (!child->started)
    {
        return false;
    }
    HANDLE pipe = (HANDLE)(uintptr_t)child->connection;
    DWORD bytes = (DWORD)(count * sizeof(moved[0]));
    DWORD written = 0;
    ok = ok && WriteFile(pipe, moved, bytes, &written, nullptr) && written == bytes;
    CloseHandle(pipe);
    child->connection = 0;
    return ok;
}

int ShareWait(ShareChild* child, uint32_t seconds)
{
    if (!child->started)
    {
        return -1;
    }
    HANDLE process = (HANDLE)(uintptr_t)child->process;
    if (child->connection != 0)
    {
        CloseHandle((HANDLE)(uintptr_t)child->connection);
        child->connection = 0;
    }
    DWORD status = 0;
    int result = -1;
    if (WaitForSingleObject(process, seconds * 1000) == WAIT_OBJECT_0)
    {
        result = GetExitCodeProcess(process, &status) ? (int)status : -1;
    }
    else
    {
        TerminateProcess(process, 1);
        WaitForSingleObject(process, INFINITE);
    }
    CloseHandle(process);
    child->started = false;
    return result;
}

bool ShareReceive(int argc, char** argv, mrhiSharedTexture* shared, size_t count)
{
    if (!IsConsumer(argc, argv) || count > SHARE_MAX)
    {
        return false;
    }
    HANDLE pipe = (HANDLE)(uintptr_t)strtoull(argv[2], nullptr, 10);
    char* bytes = (char*)shared;
    size_t total = count * sizeof(shared[0]);
    size_t taken = 0;
    while (taken < total)
    {
        DWORD read = 0;
        if (!ReadFile(pipe, bytes + taken, (DWORD)(total - taken), &read, nullptr) || read == 0)
        {
            break;
        }
        taken += read;
    }
    CloseHandle(pipe);
    return taken == total;
}

void ShareClose(const mrhiSharedTexture* shared)
{
    CloseHandle((HANDLE)(uintptr_t)shared->memory);
    CloseHandle((HANDLE)(uintptr_t)shared->timeline);
}

void ShareNap(void)
{
    Sleep(1);
}

uint64_t ShareNow(void)
{
    return GetTickCount64();
}

#else

void ShareNap(void)
{
    const struct timespec nap = {.tv_sec = 0, .tv_nsec = 1000000};
    nanosleep(&nap, nullptr);
}

uint64_t ShareNow(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

int ShareWait(ShareChild* child, uint32_t seconds)
{
    if (!child->started)
    {
        return -1;
    }
#ifdef __APPLE__
    if (child->connection != 0)
    {
        mach_port_mod_refs(mach_task_self(), (mach_port_t)child->connection,
                           MACH_PORT_RIGHT_RECEIVE, -1);
    }
#else
    if (child->connection != 0)
    {
        close((int)child->connection);
    }
#endif
    child->connection = 0;
    child->started = false;
    pid_t pid = (pid_t)child->process;
    uint64_t deadline = ShareNow() + (uint64_t)seconds * 1000;
    int status = 0;
    pid_t waited = 0;
    while ((waited = waitpid(pid, &status, WNOHANG)) == 0 && ShareNow() < deadline)
    {
        ShareNap();
    }
    if (waited == pid)
    {
        return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
    // The consumer this program started, and no other.
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return -1;
}

#ifdef __APPLE__

// Receives with the sender's audit token, which names its process.
#define RECEIVE_AUDITED                                                                            \
    (MACH_RCV_MSG | MACH_RCV_TIMEOUT | MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |          \
     MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT))

// The consumer's request: a send-once right for the reply.
typedef struct Request
{
    mach_msg_header_t header;
} Request;

// The reply: a memory and a timeline port for each description, then
// the descriptions.
typedef struct Reply
{
    mach_msg_header_t header;
    mach_msg_body_t body;
    mach_msg_port_descriptor_t ports[2 * SHARE_MAX];
    uint32_t count;
    mrhiSharedTexture shared[SHARE_MAX];
} Reply;

bool ShareStart(ShareChild* child)
{
    *child = (ShareChild){0};
    char path[PATH_MAX];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) != 0)
    {
        return false;
    }
    char name[64];
    snprintf(name, sizeof(name), "maul-rhi.shared_viewport.%d", (int)getpid());
    mach_port_t server = MACH_PORT_NULL;
    if (bootstrap_check_in(bootstrap_port, name, &server) != KERN_SUCCESS)
    {
        return false;
    }
    char* args[] = {path, (char*)SHARE_CONSUMER, name, nullptr};
    pid_t pid = 0;
    if (posix_spawn(&pid, path, nullptr, nullptr, args, *_NSGetEnviron()) != 0)
    {
        mach_port_mod_refs(mach_task_self(), server, MACH_PORT_RIGHT_RECEIVE, -1);
        return false;
    }
    child->process = (uint64_t)pid;
    child->connection = server;
    child->started = true;
    return true;
}

bool ShareSend(ShareChild* child, const mrhiSharedTexture* shared, size_t count)
{
    bool ok = child->started && count <= SHARE_MAX;
    struct
    {
        Request request;
        mach_msg_audit_trailer_t trailer;
    } asked = {0};
    // Any process of the user may look the name up: only the consumer's
    // request is answered, and another's is dropped.
    bool fromChild = false;
    uint64_t deadline = ShareNow() + MESSAGE_MS;
    while (ok && !fromChild && ShareNow() < deadline)
    {
        memset(&asked, 0, sizeof(asked));
        ok = mach_msg(&asked.request.header, RECEIVE_AUDITED, 0, sizeof(asked),
                      (mach_port_t)child->connection, MESSAGE_MS,
                      MACH_PORT_NULL) == MACH_MSG_SUCCESS;
        fromChild = ok && audit_token_to_pid(asked.trailer.msgh_audit) == (pid_t)child->process;
        if (ok && !fromChild)
        {
            mach_msg_destroy(&asked.request.header);
        }
    }
    ok = ok && fromChild;
    Reply reply = {0};
    reply.header.msgh_bits =
        MACH_MSGH_BITS_SET(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0, 0, MACH_MSGH_BITS_COMPLEX);
    reply.header.msgh_remote_port = asked.request.header.msgh_remote_port;
    reply.header.msgh_size = sizeof(reply);
    reply.body.msgh_descriptor_count = 2 * SHARE_MAX;
    for (size_t i = 0; i < 2 * SHARE_MAX; ++i)
    {
        reply.ports[i].type = MACH_MSG_PORT_DESCRIPTOR;
        reply.ports[i].disposition = MACH_MSG_TYPE_MOVE_SEND;
        reply.ports[i].name = MACH_PORT_NULL;
    }
    for (size_t i = 0; i < count && i < SHARE_MAX; ++i)
    {
        reply.ports[2 * i].name = (mach_port_t)shared[i].memory;
        reply.ports[2 * i + 1].name = (mach_port_t)shared[i].timeline;
        reply.shared[i] = shared[i];
    }
    reply.count = (uint32_t)count;
    // A sent reply moves the send rights to the consumer.
    bool sent = ok && mach_msg(&reply.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(reply), 0,
                               MACH_PORT_NULL, MESSAGE_MS, MACH_PORT_NULL) == MACH_MSG_SUCCESS;
    if (!sent)
    {
        for (size_t i = 0; i < count; ++i)
        {
            mach_port_deallocate(mach_task_self(), (mach_port_t)shared[i].memory);
            mach_port_deallocate(mach_task_self(), (mach_port_t)shared[i].timeline);
        }
        if (fromChild && asked.request.header.msgh_remote_port != MACH_PORT_NULL)
        {
            mach_port_deallocate(mach_task_self(), asked.request.header.msgh_remote_port);
        }
    }
    if (child->connection != 0)
    {
        mach_port_mod_refs(mach_task_self(), (mach_port_t)child->connection,
                           MACH_PORT_RIGHT_RECEIVE, -1);
        child->connection = 0;
    }
    return sent;
}

bool ShareReceive(int argc, char** argv, mrhiSharedTexture* shared, size_t count)
{
    if (!IsConsumer(argc, argv) || count > SHARE_MAX)
    {
        return false;
    }
    mach_port_t server = MACH_PORT_NULL;
    if (bootstrap_look_up(bootstrap_port, argv[2], &server) != KERN_SUCCESS)
    {
        return false;
    }
    mach_port_t answer = MACH_PORT_NULL;
    if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &answer) != KERN_SUCCESS)
    {
        mach_port_deallocate(mach_task_self(), server);
        return false;
    }
    Request request = {0};
    request.header.msgh_bits =
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
    request.header.msgh_remote_port = server;
    request.header.msgh_local_port = answer;
    request.header.msgh_size = sizeof(request);
    struct
    {
        Reply reply;
        mach_msg_audit_trailer_t trailer;
    } got = {0};
    bool ok = mach_msg(&request.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(request), 0,
                       MACH_PORT_NULL, MESSAGE_MS, MACH_PORT_NULL) == MACH_MSG_SUCCESS &&
              mach_msg(&got.reply.header, RECEIVE_AUDITED, 0, sizeof(got), answer, MESSAGE_MS,
                       MACH_PORT_NULL) == MACH_MSG_SUCCESS;
    // Only the producer, this process's parent, answers.
    bool fromParent = ok && audit_token_to_pid(got.trailer.msgh_audit) == getppid();
    if (ok && !fromParent)
    {
        mach_msg_destroy(&got.reply.header);
    }
    ok = fromParent && (got.reply.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) != 0 &&
         got.reply.body.msgh_descriptor_count == 2 * SHARE_MAX && got.reply.count == count;
    for (size_t i = 0; ok && i < count; ++i)
    {
        shared[i] = got.reply.shared[i];
        shared[i].memory = got.reply.ports[2 * i].name;
        shared[i].timeline = got.reply.ports[2 * i + 1].name;
    }
    mach_port_deallocate(mach_task_self(), server);
    mach_port_mod_refs(mach_task_self(), answer, MACH_PORT_RIGHT_RECEIVE, -1);
    return ok;
}

void ShareClose(const mrhiSharedTexture* shared)
{
    mach_port_deallocate(mach_task_self(), (mach_port_t)shared->memory);
    mach_port_deallocate(mach_task_self(), (mach_port_t)shared->timeline);
}

#else

bool ShareStart(ShareChild* child)
{
    *child = (ShareChild){0};
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0)
    {
        return false;
    }
    // Everything the consumer's side runs before exec is formatted first:
    // after fork it calls only what is safe in a child of a threaded
    // process.
    char end[16];
    snprintf(end, sizeof(end), "%d", pair[1]);
    char* args[] = {(char*)"/proc/self/exe", (char*)SHARE_CONSUMER, end, nullptr};
    pid_t pid = fork();
    if (pid == 0)
    {
        int flags = fcntl(pair[1], F_GETFD);
        if (flags < 0 || fcntl(pair[1], F_SETFD, flags & ~FD_CLOEXEC) != 0)
        {
            _exit(127);
        }
        execv("/proc/self/exe", args);
        _exit(127);
    }
    close(pair[1]);
    if (pid < 0)
    {
        close(pair[0]);
        return false;
    }
    child->process = (uint64_t)pid;
    child->connection = (uint64_t)pair[0];
    child->started = true;
    return true;
}

bool ShareSend(ShareChild* child, const mrhiSharedTexture* shared, size_t count)
{
    bool ok = child->started && count <= SHARE_MAX;
    int fds[2 * SHARE_MAX];
    for (size_t i = 0; i < count && i < SHARE_MAX; ++i)
    {
        fds[2 * i] = (int)shared[i].memory;
        fds[2 * i + 1] = (int)shared[i].timeline;
    }
    if (ok)
    {
        union
        {
            char bytes[CMSG_SPACE(sizeof(fds))];
            struct cmsghdr align;
        } control;
        memset(&control, 0, sizeof(control));
        struct iovec data = {.iov_base = (void*)shared, .iov_len = count * sizeof(shared[0])};
        struct msghdr message = {.msg_iov = &data,
                                 .msg_iovlen = 1,
                                 .msg_control = control.bytes,
                                 .msg_controllen = CMSG_SPACE(2 * count * sizeof(int))};
        struct cmsghdr* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(2 * count * sizeof(int));
        memcpy(CMSG_DATA(header), fds, 2 * count * sizeof(int));
        ok = sendmsg((int)child->connection, &message, MSG_NOSIGNAL) == (ssize_t)data.iov_len;
    }
    for (size_t i = 0; i < count; ++i)
    {
        close((int)shared[i].memory);
        close((int)shared[i].timeline);
    }
    if (child->connection != 0)
    {
        close((int)child->connection);
        child->connection = 0;
    }
    return ok;
}

bool ShareReceive(int argc, char** argv, mrhiSharedTexture* shared, size_t count)
{
    if (!IsConsumer(argc, argv) || count > SHARE_MAX)
    {
        return false;
    }
    int end = atoi(argv[2]);
    union
    {
        char bytes[CMSG_SPACE(2 * SHARE_MAX * sizeof(int))];
        struct cmsghdr align;
    } control;
    memset(&control, 0, sizeof(control));
    size_t total = count * sizeof(shared[0]);
    struct iovec data = {.iov_base = shared, .iov_len = total};
    struct msghdr message = {.msg_iov = &data,
                             .msg_iovlen = 1,
                             .msg_control = control.bytes,
                             .msg_controllen = sizeof(control.bytes)};
    ssize_t got = recvmsg(end, &message, MSG_CMSG_CLOEXEC);
    struct cmsghdr* header = got > 0 ? CMSG_FIRSTHDR(&message) : nullptr;
    bool ok = header != nullptr && header->cmsg_level == SOL_SOCKET &&
              header->cmsg_type == SCM_RIGHTS &&
              header->cmsg_len == CMSG_LEN(2 * count * sizeof(int));
    int fds[2 * SHARE_MAX];
    if (ok)
    {
        memcpy(fds, CMSG_DATA(header), 2 * count * sizeof(int));
    }
    // The rest of the descriptions, if the first read stopped short.
    size_t taken = got > 0 ? (size_t)got : 0;
    while (ok && taken < total)
    {
        ssize_t more = read(end, (char*)shared + taken, total - taken);
        if (more <= 0)
        {
            ok = false;
            break;
        }
        taken += (size_t)more;
    }
    for (size_t i = 0; ok && i < count; ++i)
    {
        shared[i].memory = (uint64_t)fds[2 * i];
        shared[i].timeline = (uint64_t)fds[2 * i + 1];
    }
    close(end);
    return ok;
}

void ShareClose(const mrhiSharedTexture* shared)
{
    close((int)shared->memory);
    close((int)shared->timeline);
}

#endif
#endif
