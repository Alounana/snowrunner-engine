/*
 * SR_Engine Local Named Pipe IPC Server (v1)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sr_ipc.h"
#include <stdio.h>
#include <string.h>

#ifndef PIPE_REJECT_REMOTE_CLIENTS
#define PIPE_REJECT_REMOTE_CLIENTS 0x00000008
#endif

typedef BOOL(WINAPI *SrConvertSddlFn)(LPCSTR, DWORD, PSECURITY_DESCRIPTOR *, PULONG);

void sr_ipc_pipe_name(DWORD pid, char *out, unsigned cap)
{
    static const char prefix[] = "\\\\.\\pipe\\SR_Engine.IPC.v1.";
    static const char hex[] = "0123456789ABCDEF";
    unsigned pos = (unsigned)(sizeof(prefix) - 1u);
    if (!out || cap < pos + 9u) {
        if (out && cap) out[0] = 0;
        return;
    }
    memcpy(out, prefix, pos);
    for (unsigned i = 0u; i < 8u; ++i)
        out[pos++] = hex[(pid >> (28u - 4u * i)) & 15u];
    out[pos] = 0;
}

char *sr_ipc_json_escape(char *p, char *end, const char *s)
{
    if (!s || !p || p >= end) return p;
    for (; *s && p < end; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            if (end - p < 2) break;
            *p++ = '\\';
            *p++ = (char)c;
        } else if (c == '\n') {
            if (end - p < 2) break;
            *p++ = '\\';
            *p++ = 'n';
        } else if (c == '\r') {
            if (end - p < 2) break;
            *p++ = '\\';
            *p++ = 'r';
        } else if (c == '\t') {
            if (end - p < 2) break;
            *p++ = '\\';
            *p++ = 't';
        } else if (c < 32u) {
            if (end - p < 6) break;
            static const char hx[] = "0123456789abcdef";
            *p++ = '\\';
            *p++ = 'u';
            *p++ = '0';
            *p++ = '0';
            *p++ = hx[(c >> 4) & 15u];
            *p++ = hx[c & 15u];
        } else {
            *p++ = (char)c;
        }
    }
    return p;
}

static HANDLE ipc_create_pipe(const char *name)
{
    static const char *const sddls[] = {
        /* Owner full + Authenticated Users RW + Low Integrity label so standard SRConfig
         * can communicate with an elevated or Steam-launched game in the same machine.
         * PIPE_REJECT_REMOTE_CLIENTS blocks all non-local connections. */
        "D:(A;;GA;;;OW)(A;;GRGW;;;AU)S:(ML;;NW;;;LW)",
        "D:(A;;GA;;;OW)(A;;GRGW;;;WD)S:(ML;;NW;;;LW)",
        "D:(A;;GA;;;OW)(A;;GRGW;;;AU)",
    };
    DWORD open_mode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
    DWORD pipe_mode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
    HANDLE h = INVALID_HANDLE_VALUE;
    HMODULE adv = GetModuleHandleA("advapi32.dll");
    if (!adv) adv = LoadLibraryA("advapi32.dll");
    if (adv) {
        SrConvertSddlFn conv =
            (SrConvertSddlFn)(void *)GetProcAddress(adv, "ConvertStringSecurityDescriptorToSecurityDescriptorA");
        if (conv) {
            for (unsigned i = 0u; i < 3u && h == INVALID_HANDLE_VALUE; ++i) {
                PSECURITY_DESCRIPTOR sd = NULL;
                if (conv(sddls[i], 1u, &sd, NULL) && sd) {
                    SECURITY_ATTRIBUTES sa;
                    sa.nLength = sizeof(sa);
                    sa.lpSecurityDescriptor = sd;
                    sa.bInheritHandle = FALSE;
                    h = CreateNamedPipeA(name, open_mode, pipe_mode, 1u, SR_IPC_MAX_RESP_BYTES, SR_IPC_MAX_REQ_BYTES,
                                         1000u, &sa);
                    LocalFree(sd);
                    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED) {
                        /* Existing instance or hard collision: do not hijack. */
                        return INVALID_HANDLE_VALUE;
                    }
                }
            }
        }
    }
    if (h == INVALID_HANDLE_VALUE) {
        h = CreateNamedPipeA(name, open_mode, pipe_mode, 1u, SR_IPC_MAX_RESP_BYTES, SR_IPC_MAX_REQ_BYTES, 1000u, NULL);
    }
    return h;
}

static int ipc_arm_connect(SrIpcServer *srv)
{
    if (!srv || srv->pipe == INVALID_HANDLE_VALUE || !srv->connect_evt) return 0;
    memset(&srv->ov, 0, sizeof(srv->ov));
    srv->ov.hEvent = srv->connect_evt;
    ResetEvent(srv->connect_evt);
    if (ConnectNamedPipe(srv->pipe, &srv->ov)) {
        srv->state = 2;
        SetEvent(srv->connect_evt);
        return 1;
    }
    DWORD err = GetLastError();
    if (err == ERROR_IO_PENDING) {
        srv->state = 1;
        return 1;
    }
    if (err == ERROR_PIPE_CONNECTED) {
        srv->state = 2;
        SetEvent(srv->connect_evt);
        return 1;
    }
    srv->state = 0;
    return 0;
}

int sr_ipc_open(SrIpcServer *srv, const char *pipe_name_override)
{
    char name[96];
    if (!srv) return 0;
    memset(srv, 0, sizeof(*srv));
    srv->pipe = INVALID_HANDLE_VALUE;
    if (pipe_name_override && pipe_name_override[0]) {
        if (strlen(pipe_name_override) >= sizeof(name)) return 0;
        strcpy(name, pipe_name_override);
    } else {
        sr_ipc_pipe_name(GetCurrentProcessId(), name, sizeof(name));
    }
    srv->pipe = ipc_create_pipe(name);
    if (srv->pipe == INVALID_HANDLE_VALUE) return 0;
    srv->connect_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!srv->connect_evt) {
        CloseHandle(srv->pipe);
        srv->pipe = INVALID_HANDLE_VALUE;
        return 0;
    }
    if (!ipc_arm_connect(srv)) {
        sr_ipc_close(srv);
        return 0;
    }
    return 1;
}

HANDLE sr_ipc_wait_handle(const SrIpcServer *srv)
{
    if (!srv || srv->pipe == INVALID_HANDLE_VALUE) return NULL;
    return srv->connect_evt;
}

static int ipc_read_line(HANDLE pipe, HANDLE io_evt, char *buf, unsigned cap, DWORD timeout_ms)
{
    unsigned total = 0u;
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (total + 1u < cap) {
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) return 0;
        DWORD wait_ms = (DWORD)(deadline - now);
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = io_evt;
        ResetEvent(io_evt);
        DWORD got = 0;
        BOOL ok = ReadFile(pipe, buf + total, cap - 1u - total, &got, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                DWORD wr = WaitForSingleObject(io_evt, wait_ms);
                if (wr != WAIT_OBJECT_0) {
                    CancelIo(pipe);
                    WaitForSingleObject(io_evt, 50u);
                    return 0;
                }
                if (!GetOverlappedResult(pipe, &ov, &got, FALSE)) return 0;
            } else {
                return 0;
            }
        }
        if (got == 0u) return 0;
        for (unsigned i = 0u; i < got; ++i) {
            if (buf[total + i] == '\n') {
                buf[total + i] = 0;
                if (total + i > 0u && buf[total + i - 1u] == '\r') buf[total + i - 1u] = 0;
                return 1;
            }
        }
        total += got;
    }
    return 0;
}

static int ipc_write_all(HANDLE pipe, HANDLE io_evt, const char *data, unsigned len, DWORD timeout_ms)
{
    unsigned sent = 0u;
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (sent < len) {
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) return 0;
        DWORD wait_ms = (DWORD)(deadline - now);
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = io_evt;
        ResetEvent(io_evt);
        DWORD wrote = 0;
        BOOL ok = WriteFile(pipe, data + sent, len - sent, &wrote, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                DWORD wr = WaitForSingleObject(io_evt, wait_ms);
                if (wr != WAIT_OBJECT_0) {
                    CancelIo(pipe);
                    WaitForSingleObject(io_evt, 50u);
                    return 0;
                }
                if (!GetOverlappedResult(pipe, &ov, &wrote, FALSE)) return 0;
            } else {
                return 0;
            }
        }
        if (wrote == 0u) return 0;
        sent += wrote;
    }
    return 1;
}

static int ipc_parse_cmd(const char *line)
{
    const char *p = line;
    while (*p == ' ' || *p == '\t')
        ++p;
    if (*p != '{') return SR_IPC_CMD_INVALID;
    const char *key = strstr(p, "\"cmd\"");
    if (!key) return SR_IPC_CMD_INVALID;
    p = key + 5;
    while (*p == ' ' || *p == '\t')
        ++p;
    if (*p != ':') return SR_IPC_CMD_INVALID;
    ++p;
    while (*p == ' ' || *p == '\t')
        ++p;
    if (*p != '"') return SR_IPC_CMD_INVALID;
    ++p;
    const char *start = p;
    while (*p && *p != '"') {
        if (*p == '\\') return SR_IPC_CMD_INVALID;
        ++p;
    }
    if (*p != '"') return SR_IPC_CMD_INVALID;
    size_t len = (size_t)(p - start);
    if (len == 6u && memcmp(start, "status", 6u) == 0) return SR_IPC_CMD_STATUS;
    if (len == 6u && memcmp(start, "reload", 6u) == 0) return SR_IPC_CMD_RELOAD;
    if (len == 7u && memcmp(start, "capture", 7u) == 0) return SR_IPC_CMD_CAPTURE;
    if (len == 11u && memcmp(start, "rescue_sync", 11u) == 0) return SR_IPC_CMD_RESCUE_SYNC;
    return SR_IPC_CMD_INVALID;
}

int sr_ipc_poll(SrIpcServer *srv, SrIpcCommandFn on_command, void *ctx)
{
    if (!srv || srv->pipe == INVALID_HANDLE_VALUE || !srv->connect_evt) return 0;
    if (srv->state == 1) {
        if (WaitForSingleObject(srv->connect_evt, 0) != WAIT_OBJECT_0) return 0;
        DWORD nb = 0;
        if (!GetOverlappedResult(srv->pipe, &srv->ov, &nb, FALSE)) {
            DisconnectNamedPipe(srv->pipe);
            ipc_arm_connect(srv);
            return 0;
        }
        srv->state = 2;
    }
    if (srv->state != 2) return 0;

    char req[SR_IPC_MAX_REQ_BYTES];
    char resp[SR_IPC_MAX_RESP_BYTES];
    int handled = 0;

    if (ipc_read_line(srv->pipe, srv->connect_evt, req, sizeof(req), 250u)) {
        int cmd = ipc_parse_cmd(req);
        unsigned n = 0u;
        uint32_t seq = ++srv->seq;
        if (cmd == SR_IPC_CMD_INVALID || !on_command) {
            int wn = snprintf(resp, sizeof(resp), "{\"v\":%u,\"ok\":false,\"seq\":%u,\"error\":\"bad_request\"}\n",
                              SR_IPC_PROTOCOL_VERSION, (unsigned)seq);
            if (wn > 0 && (unsigned)wn < sizeof(resp)) n = (unsigned)wn;
        } else {
            n = on_command(ctx, cmd, seq, resp, (unsigned)sizeof(resp));
            if (n == 0u || n >= sizeof(resp)) {
                int wn = snprintf(resp, sizeof(resp), "{\"v\":%u,\"ok\":false,\"seq\":%u,\"error\":\"internal\"}\n",
                                  SR_IPC_PROTOCOL_VERSION, (unsigned)seq);
                n = (wn > 0 && (unsigned)wn < sizeof(resp)) ? (unsigned)wn : 0u;
            }
        }
        if (n > 0u) {
            if (ipc_write_all(srv->pipe, srv->connect_evt, resp, n, 250u)) {
                /* Wait briefly for the client to finish reading and close its end
                 * without ever risking an unbounded FlushFileBuffers block. */
                char drain[16];
                OVERLAPPED ov;
                memset(&ov, 0, sizeof(ov));
                ov.hEvent = srv->connect_evt;
                ResetEvent(srv->connect_evt);
                DWORD dummy = 0;
                if (!ReadFile(srv->pipe, drain, sizeof(drain), &dummy, &ov) && GetLastError() == ERROR_IO_PENDING) {
                    if (WaitForSingleObject(srv->connect_evt, 250u) != WAIT_OBJECT_0) {
                        CancelIo(srv->pipe);
                        WaitForSingleObject(srv->connect_evt, 50u);
                    }
                }
            }
            handled = 1;
        }
    }

    DisconnectNamedPipe(srv->pipe);
    ipc_arm_connect(srv);
    return handled;
}

void sr_ipc_close(SrIpcServer *srv)
{
    if (!srv) return;
    if (srv->pipe != INVALID_HANDLE_VALUE) {
        CancelIo(srv->pipe);
        if (srv->connect_evt && srv->state == 1) WaitForSingleObject(srv->connect_evt, 100u);
        DisconnectNamedPipe(srv->pipe);
        CloseHandle(srv->pipe);
        srv->pipe = INVALID_HANDLE_VALUE;
    }
    if (srv->connect_evt) {
        CloseHandle(srv->connect_evt);
        srv->connect_evt = NULL;
    }
    srv->state = 0;
}
