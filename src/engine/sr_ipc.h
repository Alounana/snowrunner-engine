#ifndef SR_IPC_H
#define SR_IPC_H

/*
 * SR_Engine Local Named Pipe IPC Server (v1)
 * Single-threaded overlapped server integrated into eng_watch_loop.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#define SR_IPC_PROTOCOL_VERSION 1u
#define SR_IPC_MAX_REQ_BYTES 1024u
#define SR_IPC_MAX_RESP_BYTES 6144u

enum {
    SR_IPC_CMD_INVALID = 0,
    SR_IPC_CMD_STATUS = 1,
    SR_IPC_CMD_RELOAD = 2,
    SR_IPC_CMD_CAPTURE = 3,
    SR_IPC_CMD_RESCUE_SYNC = 4
};

typedef struct SrIpcServer {
    HANDLE pipe;
    HANDLE connect_evt;
    OVERLAPPED ov;
    int state; /* 0 = closed, 1 = connecting, 2 = connected */
    uint32_t seq;
} SrIpcServer;

/* Handler fills out_json with a single-line JSON object terminated by '\n' and '\0'.
 * Returns number of bytes written (excluding '\0'), or 0 on error. */
typedef unsigned (*SrIpcCommandFn)(void *ctx, int cmd, uint32_t seq, char *out_json, unsigned out_cap);

void sr_ipc_pipe_name(DWORD pid, char *out, unsigned cap);
int sr_ipc_open(SrIpcServer *srv, const char *pipe_name_override);
HANDLE sr_ipc_wait_handle(const SrIpcServer *srv);
int sr_ipc_poll(SrIpcServer *srv, SrIpcCommandFn on_command, void *ctx);
void sr_ipc_close(SrIpcServer *srv);

/* Safe JSON string writer (appends escaped contents without surrounding quotes). */
char *sr_ipc_json_escape(char *p, char *end, const char *s);

#endif /* SR_IPC_H */
