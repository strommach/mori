#include "ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define MORI_IPC_MAX_CLIENTS 16

typedef struct {
    int fd;
    StrBuf in_buf;
    bool subscribed;
} MoriIpcClient;

struct MoriIpc {
    int listen_fd;
    char path[256];
    MoriIpcClient clients[MORI_IPC_MAX_CLIENTS];
};

static void set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static bool write_all_nonblock(int fd, const char *data, size_t len) {
    void (*prev)(int) = signal(SIGPIPE, SIG_IGN);
    size_t off = 0;
    int retries = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w > 0) {
            off += (size_t)w;
            retries = 0;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && retries < 20) {
            retries++;
            usleep(1000);
            continue;
        } else {
            signal(SIGPIPE, prev);
            return false;
        }
    }
    signal(SIGPIPE, prev);
    return true;
}

static void client_close(MoriIpcClient *c) {
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
    sb_free(&c->in_buf);
    c->subscribed = false;
}

MoriIpc *ipc_open(const char *path) {
    char resolved[256];
    if (path && path[0]) {
        snprintf(resolved, sizeof(resolved), "%s", path);
    } else {
        char dir[192];
        snprintf(dir, sizeof(dir), "/tmp/mori-%u", (unsigned)getuid());
        (void)mkdir(dir, 0700);
        snprintf(resolved, sizeof(resolved), "%s/mori-%ld.sock", dir, (long)getpid());
    }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return NULL;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(resolved) >= sizeof(addr.sun_path)) {
        close(fd);
        return NULL;
    }
    memcpy(addr.sun_path, resolved, strlen(resolved) + 1);

    unlink(resolved);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return NULL;
    }
    (void)chmod(resolved, 0600);
    if (listen(fd, 8) < 0) {
        close(fd);
        unlink(resolved);
        return NULL;
    }
    set_nonblock(fd);

    MoriIpc *ipc = mori_xcalloc(1, sizeof(MoriIpc));
    ipc->listen_fd = fd;
    memcpy(ipc->path, resolved, sizeof(ipc->path));
    for (size_t i = 0; i < MORI_IPC_MAX_CLIENTS; i++) {
        ipc->clients[i].fd = -1;
    }

    (void)setenv("MORI_SOCK", ipc->path, 1);
    return ipc;
}

void ipc_close(MoriIpc *ipc) {
    if (!ipc) return;
    for (size_t i = 0; i < MORI_IPC_MAX_CLIENTS; i++) {
        client_close(&ipc->clients[i]);
    }
    if (ipc->listen_fd >= 0) {
        close(ipc->listen_fd);
        ipc->listen_fd = -1;
    }
    if (ipc->path[0]) {
        unlink(ipc->path);
    }
    free(ipc);
}

const char *ipc_socket_path(const MoriIpc *ipc) {
    return ipc ? ipc->path : "";
}

size_t ipc_get_fds(const MoriIpc *ipc, int *out_fds, size_t max_fds) {
    if (!ipc || !out_fds || max_fds == 0) return 0;
    size_t n = 0;
    if (ipc->listen_fd >= 0 && n < max_fds) {
        out_fds[n++] = ipc->listen_fd;
    }
    for (size_t i = 0; i < MORI_IPC_MAX_CLIENTS && n < max_fds; i++) {
        if (ipc->clients[i].fd >= 0 && !ipc->clients[i].subscribed) {
            out_fds[n++] = ipc->clients[i].fd;
        }
    }
    return n;
}

static void send_reply_line(MoriIpcClient *c, const char *fmt, ...) {
    StrBuf resp;
    sb_init(&resp);
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_push_cstr(&resp, tmp);
    sb_push_char(&resp, '\n');
    if (!write_all_nonblock(c->fd, resp.data, resp.len)) {
        client_close(c);
    }
    sb_free(&resp);
}

static void send_reply_blob(MoriIpcClient *c, const char *data, size_t len) {
    StrBuf hdr;
    sb_init(&hdr);
    sb_push_fmt(&hdr, "OK %zu\n", len);
    bool ok = write_all_nonblock(c->fd, hdr.data, hdr.len);
    sb_free(&hdr);
    if (ok && len > 0) {
        ok = write_all_nonblock(c->fd, data, len);
    }
    if (!ok) client_close(c);
}

static void consume_client_bytes(MoriIpcClient *c, size_t n) {
    if (n >= c->in_buf.len) {
        sb_clear(&c->in_buf);
        return;
    }
    memmove(c->in_buf.data, c->in_buf.data + n, c->in_buf.len - n);
    c->in_buf.len -= n;
    c->in_buf.data[c->in_buf.len] = '\0';
}

static bool process_client_request(MoriIpcClient *c, MoriEditor *ed, bool *mutated) {
    if (c->in_buf.len == 0) return false;
    char *nl = memchr(c->in_buf.data, '\n', c->in_buf.len);
    if (!nl) return false;

    size_t line_len = (size_t)(nl - c->in_buf.data);
    size_t hdr_consumed = line_len + 1;
    while (line_len > 0 && c->in_buf.data[line_len - 1] == '\r') line_len--;

    Str8 line = { .data = c->in_buf.data, .len = line_len };
    size_t sp = 0;
    while (sp < line.len && line.data[sp] != ' ' && line.data[sp] != '\t') sp++;
    Str8 cmd = str8_slice(line, 0, sp);
    Str8 arg = str8_slice(line, sp < line.len ? sp + 1 : line.len, line.len);
    while (arg.len > 0 && (arg.data[0] == ' ' || arg.data[0] == '\t')) {
        arg = str8_slice(arg, 1, arg.len);
    }

    if (str8_eq(cmd, STR8_LIT("PING"))) {
        consume_client_bytes(c, hdr_consumed);
        send_reply_line(c, "OK pong");
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("SUBSCRIBE"))) {
        consume_client_bytes(c, hdr_consumed);
        c->subscribed = true;
        send_reply_line(c, "OK subscribed");
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("BUFFERS"))) {
        consume_client_bytes(c, hdr_consumed);
        StrBuf out;
        sb_init(&out);
        MoriWindow *aw = editor_active_window(ed);
        for (size_t i = 0; i < ed->buf_count; i++) {
            const MoriBufferEntry *be = &ed->buffers[i];
            char flags[16];
            size_t fi = 0;
            if (aw && aw->buf_id == be->id) flags[fi++] = '*';
            if (!be->buf.scratch && buf_is_dirty(&be->buf)) flags[fi++] = '+';
            if (be->pinned) flags[fi++] = 'P';
            if (be->buf.readonly) flags[fi++] = 'R';
            if (fi == 0) flags[fi++] = '-';
            flags[fi] = '\0';
            sb_push_fmt(&out, "%u\t%s\t%zu\t%s\n",
                        be->id, flags, buf_line_count(&be->buf),
                        be->name ? be->name : "[unnamed]");
        }
        send_reply_blob(c, out.data ? out.data : "", out.len);
        sb_free(&out);
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("OPEN"))) {
        StrBuf arg_copy;
        sb_init(&arg_copy);
        sb_push_str8(&arg_copy, arg);
        consume_client_bytes(c, hdr_consumed);

        MoriLocation loc;
        if (mori_parse_location(sb_as_str8(&arg_copy), 0, &loc)) {
            if (editor_open_location(ed, loc.path, loc.line, loc.col, false)) {
                MoriBufferEntry *be = editor_active_buffer(ed);
                *mutated = true;
                send_reply_line(c, "OK %u", be ? be->id : 0);
            } else {
                send_reply_line(c, "ERR %s", sb_cstr(&ed->status_msg));
            }
        } else {
            send_reply_line(c, "ERR invalid path");
        }
        sb_free(&arg_copy);
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("EVAL"))) {
        StrBuf cmd_copy;
        sb_init(&cmd_copy);
        sb_push_str8(&cmd_copy, arg);
        consume_client_bytes(c, hdr_consumed);

        sb_clear(&ed->status_msg);
        ed->status_is_err = false;
        editor_exec_command(ed, sb_as_str8(&cmd_copy));
        ed->needs_render = true;
        *mutated = true;
        if (ed->status_is_err) {
            send_reply_line(c, "ERR %s", sb_cstr(&ed->status_msg));
        } else {
            send_reply_line(c, "OK %s", sb_cstr(&ed->status_msg));
        }
        sb_free(&cmd_copy);
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("READ"))) {
        uint32_t bid = arg.len > 0 ? (uint32_t)strtoul(arg.data, NULL, 10) : 0;
        consume_client_bytes(c, hdr_consumed);
        MoriBufferEntry *be = bid ? editor_find_buffer(ed, bid) : editor_active_buffer(ed);
        if (!be) {
            send_reply_line(c, "ERR buffer not found");
            return true;
        }
        StrBuf content;
        sb_init(&content);
        buf_to_strbuf(&be->buf, &content);
        send_reply_blob(c, content.data ? content.data : "", content.len);
        sb_free(&content);
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("READ_SEL"))) {
        consume_client_bytes(c, hdr_consumed);
        MoriWindow *w = editor_active_window(ed);
        MoriBufferEntry *be = editor_active_buffer(ed);
        if (!w || !be) {
            send_reply_line(c, "ERR no active buffer");
            return true;
        }
        MoriSel p = selset_primary(&w->sels);
        StrBuf content;
        sb_init(&content);
        buf_read_range_sb(&be->buf, p.start, p.end - p.start, &content);
        send_reply_blob(c, content.data ? content.data : "", content.len);
        sb_free(&content);
        return true;
    }

    if (str8_eq(cmd, STR8_LIT("WRITE")) || str8_eq(cmd, STR8_LIT("WRITE_SEL"))) {
        bool is_sel = str8_eq(cmd, STR8_LIT("WRITE_SEL"));
        char *endp = NULL;
        size_t payload_len = (size_t)strtoull(arg.data, &endp, 10);
        uint32_t bid = 0;
        if (!is_sel && endp && endp < arg.data + arg.len) {
            bid = (uint32_t)strtoul(endp, NULL, 10);
        }

        if (c->in_buf.len < hdr_consumed + payload_len) {
            return false; /* Wait for complete payload bytes */
        }

        StrBuf payload;
        sb_init(&payload);
        sb_push_bytes(&payload, c->in_buf.data + hdr_consumed, payload_len);
        consume_client_bytes(c, hdr_consumed + payload_len);

        if (is_sel) {
            MoriWindow *w = editor_active_window(ed);
            MoriBufferEntry *be = editor_active_buffer(ed);
            if (!w || !be || be->buf.readonly) {
                send_reply_line(c, "ERR buffer read-only or unavailable");
            } else {
                selset_replace_all(&w->sels, &be->buf,
                                   payload.data ? payload.data : "", payload.len, true);
                ed->needs_render = true;
                *mutated = true;
                send_reply_line(c, "OK");
            }
        } else {
            MoriBufferEntry *be = bid ? editor_find_buffer(ed, bid) : editor_active_buffer(ed);
            if (!be || be->buf.readonly) {
                send_reply_line(c, "ERR buffer read-only or not found");
            } else {
                buf_replace(&be->buf, 0, buf_len(&be->buf),
                            payload.data ? payload.data : "", payload.len);
                buf_commit(&be->buf, NULL, 0);
                for (size_t i = 0; i < ed->win_count; i++) {
                    if (ed->windows[i].buf_id == be->id) {
                        selset_normalize(&ed->windows[i].sels, &be->buf);
                    }
                }
                ed->needs_render = true;
                *mutated = true;
                send_reply_line(c, "OK");
            }
        }
        sb_free(&payload);
        return true;
    }

    consume_client_bytes(c, hdr_consumed);
    send_reply_line(c, "ERR unknown ipc command");
    return true;
}

bool ipc_service(MoriIpc *ipc, MoriEditor *ed) {
    if (!ipc || !ed) return false;
    bool mutated = false;

    /* 1. Accept any waiting connections */
    for (;;) {
        int cfd = accept(ipc->listen_fd, NULL, NULL);
        if (cfd < 0) break;
        set_nonblock(cfd);
        bool placed = false;
        for (size_t i = 0; i < MORI_IPC_MAX_CLIENTS; i++) {
            if (ipc->clients[i].fd < 0) {
                ipc->clients[i].fd = cfd;
                sb_init(&ipc->clients[i].in_buf);
                ipc->clients[i].subscribed = false;
                placed = true;
                break;
            }
        }
        if (!placed) close(cfd);
    }

    /* 2. Read and process client requests */
    char tmp[4096];
    for (size_t i = 0; i < MORI_IPC_MAX_CLIENTS; i++) {
        MoriIpcClient *c = &ipc->clients[i];
        if (c->fd < 0 || c->subscribed) continue;

        for (;;) {
            ssize_t r = read(c->fd, tmp, sizeof(tmp));
            if (r > 0) {
                sb_push_bytes(&c->in_buf, tmp, (size_t)r);
                while (c->fd >= 0 && !c->subscribed && process_client_request(c, ed, &mutated)) {}
                if (c->fd < 0 || c->subscribed) break;
            } else if (r == 0) {
                client_close(c);
                break;
            } else {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                client_close(c);
                break;
            }
        }
    }

    return mutated;
}

void ipc_emit_event(MoriIpc *ipc, const char *kind, uint32_t buf_id, const char *detail) {
    if (!ipc || !kind) return;
    StrBuf line;
    sb_init(&line);
    sb_push_fmt(&line, "EVENT %s %u %s\n", kind, buf_id, detail ? detail : "");

    for (size_t i = 0; i < MORI_IPC_MAX_CLIENTS; i++) {
        MoriIpcClient *c = &ipc->clients[i];
        if (c->fd >= 0 && c->subscribed) {
            if (!write_all_nonblock(c->fd, line.data, line.len)) {
                client_close(c);
            }
        }
    }
    sb_free(&line);
}

void ipc_editor_hook(void *ctx, const char *kind, uint32_t buf_id, const char *detail) {
    ipc_emit_event((MoriIpc *)ctx, kind, buf_id, detail);
}
