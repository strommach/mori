#include "version.h"

#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static void print_usage(void) {
    printf(
        "mori-ctl %s — external IPC controller for mori\n"
        "\n"
        "Usage:\n"
        "  mori-ctl [--sock <path>] <command> [args...]\n"
        "\n"
        "Commands:\n"
        "  ping                        Check connection to running mori instance\n"
        "  buffers                     List open buffers (id, flags, lines, name)\n"
        "  open <file>[:line[:col]]    Open a file/location in mori\n"
        "  read [--sel] [buf_id]       Print buffer (or active selection) to stdout\n"
        "  write [--sel] [buf_id]      Replace buffer (or active selections) from stdin\n"
        "  eval <command...>           Execute a ':' command or named action\n"
        "  events                      Stream live editor events until exit\n",
        MORI_VERSION);
}

static bool write_all(int fd, const char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        off += (size_t)w;
    }
    return true;
}

static bool read_exact(int fd, char *out, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t r = read(fd, out + got, len - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) return false;
        got += (size_t)r;
    }
    return true;
}

static bool read_line(int fd, char *buf, size_t cap) {
    size_t n = 0;
    while (n + 1 < cap) {
        char c = 0;
        ssize_t r = read(fd, &c, 1);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) break;
        if (c == '\n') break;
        buf[n++] = c;
    }
    buf[n] = '\0';
    return n > 0;
}

static bool discover_socket(char *out, size_t cap) {
    const char *env = getenv("MORI_SOCK");
    if (env && env[0]) {
        snprintf(out, cap, "%s", env);
        return true;
    }

    char dir_path[192];
    snprintf(dir_path, sizeof(dir_path), "/tmp/mori-%u", (unsigned)getuid());
    DIR *d = opendir(dir_path);
    if (!d) return false;

    time_t newest_mtime = 0;
    bool found = false;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "mori-", 5) != 0) continue;
        char full[256];
        snprintf(full, sizeof(full), "%s/%s", dir_path, ent->d_name);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISSOCK(st.st_mode)) {
            if (!found || st.st_mtime >= newest_mtime) {
                newest_mtime = st.st_mtime;
                snprintf(out, cap, "%s", full);
                found = true;
            }
        }
    }
    closedir(d);
    return found;
}

static int connect_sock(const char *path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    memcpy(addr.sun_path, path, strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static char *read_stdin_all(size_t *out_len) {
    size_t cap = 4096;
    size_t len = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;

    for (;;) {
        if (len + 4096 > cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        ssize_t r = read(STDIN_FILENO, buf + len, 4096);
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            return NULL;
        }
        if (r == 0) break;
        len += (size_t)r;
    }
    *out_len = len;
    return buf;
}

static int expect_blob_reply(int fd) {
    char hdr[256];
    if (!read_line(fd, hdr, sizeof(hdr))) {
        fprintf(stderr, "mori-ctl: connection closed\n");
        return 1;
    }
    if (strncmp(hdr, "ERR", 3) == 0) {
        fprintf(stderr, "mori-ctl: %s\n", hdr);
        return 1;
    }
    if (strncmp(hdr, "OK ", 3) != 0) {
        fprintf(stderr, "mori-ctl: unexpected response: %s\n", hdr);
        return 1;
    }
    size_t n = (size_t)strtoull(hdr + 3, NULL, 10);
    if (n == 0) return 0;
    char *blob = malloc(n);
    if (!blob) return 1;
    bool ok = read_exact(fd, blob, n);
    if (ok) (void)write_all(STDOUT_FILENO, blob, n);
    free(blob);
    return ok ? 0 : 1;
}

static int expect_line_reply(int fd, bool print_payload) {
    char hdr[512];
    if (!read_line(fd, hdr, sizeof(hdr))) {
        fprintf(stderr, "mori-ctl: connection closed\n");
        return 1;
    }
    if (strncmp(hdr, "ERR", 3) == 0) {
        fprintf(stderr, "mori-ctl: %s\n", hdr);
        return 1;
    }
    if (print_payload && strncmp(hdr, "OK ", 3) == 0 && hdr[3] != '\0') {
        printf("%s\n", hdr + 3);
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *explicit_sock = NULL;
    int argi = 1;

    while (argi < argc) {
        if (strcmp(argv[argi], "-v") == 0 || strcmp(argv[argi], "--version") == 0) {
            printf("mori-ctl %s\n", MORI_VERSION);
            return 0;
        }
        if (strcmp(argv[argi], "-h") == 0 || strcmp(argv[argi], "--help") == 0) {
            print_usage();
            return 0;
        }
        if (strcmp(argv[argi], "--sock") == 0 && argi + 1 < argc) {
            explicit_sock = argv[argi + 1];
            argi += 2;
            continue;
        }
        break;
    }

    if (argi >= argc) {
        print_usage();
        return 1;
    }

    char sock_path[256];
    if (explicit_sock) {
        snprintf(sock_path, sizeof(sock_path), "%s", explicit_sock);
    } else if (!discover_socket(sock_path, sizeof(sock_path))) {
        fprintf(stderr, "mori-ctl: no running mori instance found (set $MORI_SOCK or --sock)\n");
        return 1;
    }

    int fd = connect_sock(sock_path);
    if (fd < 0) {
        fprintf(stderr, "mori-ctl: cannot connect to '%s': %s\n", sock_path, strerror(errno));
        return 1;
    }

    const char *cmd = argv[argi++];
    int rc = 0;

    if (strcmp(cmd, "ping") == 0) {
        write_all(fd, "PING\n", 5);
        rc = expect_line_reply(fd, true);
    } else if (strcmp(cmd, "buffers") == 0) {
        write_all(fd, "BUFFERS\n", 8);
        rc = expect_blob_reply(fd);
    } else if (strcmp(cmd, "open") == 0) {
        if (argi >= argc) {
            fprintf(stderr, "usage: mori-ctl open <file>[:line[:col]]\n");
            close(fd);
            return 1;
        }
        char req[1024];
        int n = snprintf(req, sizeof(req), "OPEN %s\n", argv[argi]);
        write_all(fd, req, (size_t)n);
        rc = expect_line_reply(fd, true);
    } else if (strcmp(cmd, "eval") == 0) {
        if (argi >= argc) {
            fprintf(stderr, "usage: mori-ctl eval <command...>\n");
            close(fd);
            return 1;
        }
        char req[2048];
        size_t pos = (size_t)snprintf(req, sizeof(req), "EVAL ");
        for (int i = argi; i < argc && pos + 2 < sizeof(req); i++) {
            if (i > argi) req[pos++] = ' ';
            size_t al = strlen(argv[i]);
            if (pos + al + 2 >= sizeof(req)) al = sizeof(req) - pos - 2;
            memcpy(req + pos, argv[i], al);
            pos += al;
        }
        req[pos++] = '\n';
        write_all(fd, req, pos);
        rc = expect_line_reply(fd, true);
    } else if (strcmp(cmd, "read") == 0) {
        bool sel = false;
        const char *bid = NULL;
        while (argi < argc) {
            if (strcmp(argv[argi], "--sel") == 0) sel = true;
            else bid = argv[argi];
            argi++;
        }
        char req[128];
        int n = sel ? snprintf(req, sizeof(req), "READ_SEL\n")
                    : (bid ? snprintf(req, sizeof(req), "READ %s\n", bid)
                           : snprintf(req, sizeof(req), "READ\n"));
        write_all(fd, req, (size_t)n);
        rc = expect_blob_reply(fd);
    } else if (strcmp(cmd, "write") == 0) {
        bool sel = false;
        const char *bid = NULL;
        while (argi < argc) {
            if (strcmp(argv[argi], "--sel") == 0) sel = true;
            else bid = argv[argi];
            argi++;
        }
        size_t plen = 0;
        char *payload = read_stdin_all(&plen);
        if (!payload) {
            fprintf(stderr, "mori-ctl: failed reading stdin\n");
            close(fd);
            return 1;
        }
        char hdr[128];
        int n = sel ? snprintf(hdr, sizeof(hdr), "WRITE_SEL %zu\n", plen)
                    : (bid ? snprintf(hdr, sizeof(hdr), "WRITE %zu %s\n", plen, bid)
                           : snprintf(hdr, sizeof(hdr), "WRITE %zu\n", plen));
        write_all(fd, hdr, (size_t)n);
        if (plen > 0) write_all(fd, payload, plen);
        free(payload);
        rc = expect_line_reply(fd, false);
    } else if (strcmp(cmd, "events") == 0) {
        write_all(fd, "SUBSCRIBE\n", 10);
        char line[1024];
        if (!read_line(fd, line, sizeof(line)) || strncmp(line, "OK", 2) != 0) {
            fprintf(stderr, "mori-ctl: subscribe failed: %s\n", line);
            close(fd);
            return 1;
        }
        while (read_line(fd, line, sizeof(line))) {
            printf("%s\n", line);
            fflush(stdout);
        }
        rc = 0;
    } else {
        fprintf(stderr, "mori-ctl: unknown command '%s'\n", cmd);
        rc = 1;
    }

    close(fd);
    return rc;
}
