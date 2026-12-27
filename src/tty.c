#include "tty.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

/* =========================================================================
 * Signal Self-Pipe & Crash-Safe Terminal Restoration
 * ========================================================================= */

static volatile sig_atomic_t g_winch_pipe_w = -1;
static int g_active_tty_fd = -1;
static struct termios g_saved_termios;
static bool g_raw_active = false;

static void handle_sigwinch(int sig) {
    (void)sig;
    int fd = (int)g_winch_pipe_w;
    if (fd >= 0) {
        char b = 1;
        ssize_t r = write(fd, &b, 1);
        (void)r;
    }
}

static void write_raw_best_effort(int fd, const char *s, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, s + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
        off += (size_t)w;
    }
}

static void restore_terminal_global(void) {
    if (!g_raw_active || g_active_tty_fd < 0) return;
    /* Pop Kitty keyboard protocol, reset cursor style, disable bracketed paste,
       show cursor, leave alternate screen. */
    const char *leave_seq =
        "\x1b[<u"
        "\x1b[0 q"
        "\x1b[?2004l"
        "\x1b[?25h"
        "\x1b[?1049l";
    write_raw_best_effort(g_active_tty_fd, leave_seq, strlen(leave_seq));
    (void)tcsetattr(g_active_tty_fd, TCSAFLUSH, &g_saved_termios);
    g_raw_active = false;
}

/* =========================================================================
 * Pure Headless Input Parser (Kitty Keyboard Protocol + VT/xterm + Paste)
 * ========================================================================= */

static uint32_t decode_csi_mods(unsigned int param) {
    if (param <= 1) return MORI_MOD_NONE;
    unsigned int bits = param - 1;
    uint32_t mods = MORI_MOD_NONE;
    if (bits & 1u) mods |= MORI_MOD_SHIFT;
    if (bits & 2u) mods |= MORI_MOD_ALT;
    if (bits & 4u) mods |= MORI_MOD_CTRL;
    if (bits & 8u) mods |= MORI_MOD_SUPER;
    return mods;
}

static MoriKey kitty_codepoint_to_key(unsigned int cp, uint32_t mods) {
    MoriKey k = { .code = MORI_KEY_NONE, .mods = mods, .cp = 0 };
    switch (cp) {
        case 27:    k.code = MORI_KEY_ESC; return k;
        case 13:    k.code = MORI_KEY_ENTER; return k;
        case 9:     k.code = MORI_KEY_TAB; return k;
        case 127:
        case 8:     k.code = MORI_KEY_BACKSPACE; return k;
        case 57358: k.code = MORI_KEY_NONE; return k; /* CapsLock */
        default: break;
    }
    /* Normalize shifted ASCII letters when Kitty reports base lowercase + SHIFT. */
    if ((mods & MORI_MOD_SHIFT) && !(mods & (MORI_MOD_CTRL | MORI_MOD_ALT | MORI_MOD_SUPER)) &&
        cp >= 'a' && cp <= 'z') {
        cp = cp - 'a' + 'A';
    }
    k.code = MORI_KEY_CHAR;
    k.cp = (int32_t)cp;
    return k;
}

static MoriKey decode_csi_sequence(const char *seq, size_t seq_len) {
    MoriKey k = { .code = MORI_KEY_NONE, .mods = MORI_MOD_NONE, .cp = 0 };
    if (seq_len == 0) return k;

    char final_ch = seq[seq_len - 1];
    /* Parse up to 4 numeric parameters separated by ';' (ignoring subparams after ':'). */
    unsigned int params[4] = { 0, 0, 0, 0 };
    size_t pcount = 0;
    bool in_subparam = false;
    bool have_digit = false;

    for (size_t i = 0; i + 1 < seq_len; i++) {
        char c = seq[i];
        if (c >= '0' && c <= '9') {
            if (!in_subparam && pcount < 4) {
                params[pcount] = params[pcount] * 10u + (unsigned int)(c - '0');
                have_digit = true;
            }
        } else if (c == ':') {
            in_subparam = true;
        } else if (c == ';') {
            if (pcount < 4) pcount++;
            in_subparam = false;
            have_digit = false;
        }
    }
    if (have_digit && pcount < 4) pcount++;

    /* Kitty Keyboard Protocol: CSI <codepoint> [; <modifiers>] u */
    if (final_ch == 'u') {
        unsigned int cp = pcount >= 1 ? params[0] : 0;
        uint32_t mods = pcount >= 2 ? decode_csi_mods(params[1]) : MORI_MOD_NONE;
        return kitty_codepoint_to_key(cp, mods);
    }

    uint32_t mods = pcount >= 2 ? decode_csi_mods(params[1]) : MORI_MOD_NONE;

    switch (final_ch) {
        case 'A': k.code = MORI_KEY_UP;    k.mods = mods; return k;
        case 'B': k.code = MORI_KEY_DOWN;  k.mods = mods; return k;
        case 'C': k.code = MORI_KEY_RIGHT; k.mods = mods; return k;
        case 'D': k.code = MORI_KEY_LEFT;  k.mods = mods; return k;
        case 'H': k.code = MORI_KEY_HOME;  k.mods = mods; return k;
        case 'F': k.code = MORI_KEY_END;   k.mods = mods; return k;
        case 'Z': k.code = MORI_KEY_TAB;   k.mods = mods | MORI_MOD_SHIFT; return k;
        case 'P': k.code = MORI_KEY_F1;    k.mods = mods; return k;
        case 'Q': k.code = MORI_KEY_F2;    k.mods = mods; return k;
        case 'R': k.code = MORI_KEY_F3;    k.mods = mods; return k;
        case 'S': k.code = MORI_KEY_F4;    k.mods = mods; return k;
        case '~': {
            unsigned int code = pcount >= 1 ? params[0] : 0;
            k.mods = mods;
            switch (code) {
                case 1: case 7:  k.code = MORI_KEY_HOME; return k;
                case 2:          k.code = MORI_KEY_INSERT; return k;
                case 3:          k.code = MORI_KEY_DELETE; return k;
                case 4: case 8:  k.code = MORI_KEY_END; return k;
                case 5:          k.code = MORI_KEY_PAGE_UP; return k;
                case 6:          k.code = MORI_KEY_PAGE_DOWN; return k;
                case 11:         k.code = MORI_KEY_F1; return k;
                case 12:         k.code = MORI_KEY_F2; return k;
                case 13:         k.code = MORI_KEY_F3; return k;
                case 14:         k.code = MORI_KEY_F4; return k;
                case 15:         k.code = MORI_KEY_F5; return k;
                case 17:         k.code = MORI_KEY_F6; return k;
                case 18:         k.code = MORI_KEY_F7; return k;
                case 19:         k.code = MORI_KEY_F8; return k;
                case 20:         k.code = MORI_KEY_F9; return k;
                case 21:         k.code = MORI_KEY_F10; return k;
                case 23:         k.code = MORI_KEY_F11; return k;
                case 24:         k.code = MORI_KEY_F12; return k;
                default: return k;
            }
        }
        default:
            return k;
    }
}

static MoriKey decode_byte_key(unsigned char b, uint32_t extra_mods) {
    MoriKey k = { .code = MORI_KEY_NONE, .mods = extra_mods, .cp = 0 };
    if (b == 0x1B) {
        k.code = MORI_KEY_ESC;
        return k;
    }
    if (b == '\r' || b == '\n') {
        k.code = MORI_KEY_ENTER;
        return k;
    }
    if (b == '\t') {
        k.code = MORI_KEY_TAB;
        return k;
    }
    if (b == 0x7F || b == 0x08) {
        k.code = MORI_KEY_BACKSPACE;
        return k;
    }
    if (b >= 1 && b <= 26) {
        k.code = MORI_KEY_CHAR;
        k.mods |= MORI_MOD_CTRL;
        k.cp = 'a' + (b - 1);
        return k;
    }
    if (b == 0) {
        k.code = MORI_KEY_CHAR;
        k.mods |= MORI_MOD_CTRL;
        k.cp = ' ';
        return k;
    }
    k.code = MORI_KEY_CHAR;
    k.cp = (int32_t)b;
    if (b >= 'A' && b <= 'Z') {
        k.mods |= MORI_MOD_SHIFT;
    }
    return k;
}

bool tty_parse_input(const char *buf, size_t len, bool flush_esc,
                     MoriEvent *out_ev, size_t *consumed) {
    *consumed = 0;
    memset(out_ev, 0, sizeof(*out_ev));
    if (len == 0) return false;

    unsigned char b0 = (unsigned char)buf[0];

    /* Escape sequences */
    if (b0 == 0x1B) {
        if (len == 1) {
            if (!flush_esc) return false;
            out_ev->kind = MORI_EV_KEY;
            out_ev->key = (MoriKey){ .code = MORI_KEY_ESC, .mods = MORI_MOD_NONE, .cp = 0 };
            *consumed = 1;
            return true;
        }

        unsigned char b1 = (unsigned char)buf[1];

        /* CSI sequence: ESC [ ... <0x40..0x7E> */
        if (b1 == '[') {
            /* Check for bracketed paste start: ESC [ 2 0 0 ~ */
            const char *paste_start = "\x1b[200~";
            const char *paste_end   = "\x1b[201~";
            if (len < 6 && memcmp(buf, paste_start, len) == 0) {
                return false;
            }
            if (len >= 6 && memcmp(buf, paste_start, 6) == 0) {
                /* Scan for ESC [ 2 0 1 ~ */
                for (size_t i = 6; i + 6 <= len; i++) {
                    if (memcmp(buf + i, paste_end, 6) == 0) {
                        out_ev->kind = MORI_EV_PASTE;
                        out_ev->paste = (Str8){ .data = buf + 6, .len = i - 6 };
                        *consumed = i + 6;
                        return true;
                    }
                }
                return false; /* Wait for end of bracketed paste */
            }

            /* Scan CSI parameters + final byte */
            size_t i = 2;
            while (i < len && !((unsigned char)buf[i] >= 0x40 && (unsigned char)buf[i] <= 0x7E)) {
                i++;
            }
            if (i >= len) {
                if (!flush_esc) return false;
                /* Malformed/incomplete CSI flushed on timeout: emit ESC */
                out_ev->kind = MORI_EV_KEY;
                out_ev->key.code = MORI_KEY_ESC;
                *consumed = 1;
                return true;
            }
            size_t seq_total = i + 1;
            MoriKey k = decode_csi_sequence(buf + 2, seq_total - 2);
            *consumed = seq_total;
            if (k.code == MORI_KEY_NONE) {
                /* Unknown/ignored CSI (e.g. focus/mouse event): consume silently */
                out_ev->kind = MORI_EV_NONE;
                return true;
            }
            out_ev->kind = MORI_EV_KEY;
            out_ev->key = k;
            return true;
        }

        /* SS3 sequence: ESC O <final> */
        if (b1 == 'O') {
            if (len < 3) {
                if (!flush_esc) return false;
                out_ev->kind = MORI_EV_KEY;
                out_ev->key.code = MORI_KEY_ESC;
                *consumed = 1;
                return true;
            }
            MoriKey k = { .code = MORI_KEY_NONE, .mods = MORI_MOD_NONE, .cp = 0 };
            switch (buf[2]) {
                case 'A': k.code = MORI_KEY_UP; break;
                case 'B': k.code = MORI_KEY_DOWN; break;
                case 'C': k.code = MORI_KEY_RIGHT; break;
                case 'D': k.code = MORI_KEY_LEFT; break;
                case 'H': k.code = MORI_KEY_HOME; break;
                case 'F': k.code = MORI_KEY_END; break;
                case 'P': k.code = MORI_KEY_F1; break;
                case 'Q': k.code = MORI_KEY_F2; break;
                case 'R': k.code = MORI_KEY_F3; break;
                case 'S': k.code = MORI_KEY_F4; break;
                default: break;
            }
            *consumed = 3;
            out_ev->kind = k.code != MORI_KEY_NONE ? MORI_EV_KEY : MORI_EV_NONE;
            out_ev->key = k;
            return true;
        }

        /* Alt + UTF-8 char or Alt + ASCII/Ctrl key */
        if (b1 >= 0x80) {
            int32_t cp = 0;
            size_t n = mori_utf8_decode(buf + 1, len - 1, &cp);
            if (cp == 0xFFFD && len - 1 < 4 && !flush_esc) return false;
            out_ev->kind = MORI_EV_KEY;
            out_ev->key = (MoriKey){ .code = MORI_KEY_CHAR, .mods = MORI_MOD_ALT, .cp = cp };
            *consumed = 1 + n;
            return true;
        }

        out_ev->kind = MORI_EV_KEY;
        out_ev->key = decode_byte_key(b1, MORI_MOD_ALT);
        *consumed = 2;
        return true;
    }

    /* Multibyte UTF-8 character */
    if (b0 >= 0x80) {
        size_t expected = 1;
        if ((b0 & 0xE0) == 0xC0) expected = 2;
        else if ((b0 & 0xF0) == 0xE0) expected = 3;
        else if ((b0 & 0xF8) == 0xF0) expected = 4;
        if (len < expected && !flush_esc) return false;

        int32_t cp = 0;
        size_t n = mori_utf8_decode(buf, len, &cp);
        out_ev->kind = MORI_EV_KEY;
        out_ev->key = (MoriKey){ .code = MORI_KEY_CHAR, .mods = MORI_MOD_NONE, .cp = cp };
        *consumed = n;
        return true;
    }

    /* Single ASCII / control byte */
    out_ev->kind = MORI_EV_KEY;
    out_ev->key = decode_byte_key(b0, MORI_MOD_NONE);
    *consumed = 1;
    return true;
}

/* =========================================================================
 * Live POSIX TTY Session
 * ========================================================================= */

struct MoriTty {
    int in_fd;
    int out_fd;
    bool owns_fd;
    int winch_pipe[2];
    StrBuf in_buf;
    StrBuf paste_hold;
};

MoriTty *tty_open(void) {
    int in_fd = STDIN_FILENO;
    int out_fd = STDOUT_FILENO;
    bool owns_fd = false;

    if (!isatty(in_fd) || !isatty(out_fd)) {
        int fd = open("/dev/tty", O_RDWR);
        if (fd < 0) return NULL;
        in_fd = fd;
        out_fd = fd;
        owns_fd = true;
    }

    struct termios orig;
    if (tcgetattr(in_fd, &orig) < 0) {
        if (owns_fd) close(in_fd);
        return NULL;
    }

    int wpipe[2] = { -1, -1 };
    if (pipe(wpipe) < 0) {
        if (owns_fd) close(in_fd);
        return NULL;
    }
    (void)fcntl(wpipe[0], F_SETFL, O_NONBLOCK);
    (void)fcntl(wpipe[1], F_SETFL, O_NONBLOCK);

    struct termios raw = orig;
    raw.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= ~(tcflag_t)(OPOST);
    raw.c_cflag |= (tcflag_t)(CS8);
    raw.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(in_fd, TCSAFLUSH, &raw) < 0) {
        close(wpipe[0]);
        close(wpipe[1]);
        if (owns_fd) close(in_fd);
        return NULL;
    }

    g_saved_termios = orig;
    g_active_tty_fd = in_fd;
    g_raw_active = true;
    g_winch_pipe_w = wpipe[1];

    atexit(restore_terminal_global);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigwinch;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    (void)sigaction(SIGWINCH, &sa, NULL);

    /* Enter alt screen, enable bracketed paste, request Kitty keyboard protocol (flags=1). */
    const char *enter_seq =
        "\x1b[?1049h"
        "\x1b[?2004h"
        "\x1b[>1u";
    write_raw_best_effort(out_fd, enter_seq, strlen(enter_seq));

    MoriTty *tty = mori_xcalloc(1, sizeof(MoriTty));
    tty->in_fd = in_fd;
    tty->out_fd = out_fd;
    tty->owns_fd = owns_fd;
    tty->winch_pipe[0] = wpipe[0];
    tty->winch_pipe[1] = wpipe[1];
    sb_init(&tty->in_buf);
    sb_init(&tty->paste_hold);
    return tty;
}

void tty_close(MoriTty *tty) {
    if (!tty) return;
    g_winch_pipe_w = -1;
    restore_terminal_global();
    close(tty->winch_pipe[0]);
    close(tty->winch_pipe[1]);
    if (tty->owns_fd) close(tty->in_fd);
    sb_free(&tty->in_buf);
    sb_free(&tty->paste_hold);
    free(tty);
}

bool tty_get_size(const MoriTty *tty, uint16_t *out_rows, uint16_t *out_cols) {
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    if (ioctl(tty->out_fd, TIOCGWINSZ, &ws) < 0 || ws.ws_row == 0 || ws.ws_col == 0) {
        if (out_rows) *out_rows = 24;
        if (out_cols) *out_cols = 80;
        return false;
    }
    if (out_rows) *out_rows = ws.ws_row;
    if (out_cols) *out_cols = ws.ws_col;
    return true;
}

bool tty_write_all(const MoriTty *tty, const char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(tty->out_fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        off += (size_t)w;
    }
    return true;
}

static void consume_in_buf(MoriTty *tty, size_t n) {
    if (n == 0) return;
    if (n >= tty->in_buf.len) {
        sb_clear(&tty->in_buf);
        return;
    }
    memmove(tty->in_buf.data, tty->in_buf.data + n, tty->in_buf.len - n);
    tty->in_buf.len -= n;
    tty->in_buf.data[tty->in_buf.len] = '\0';
}

bool tty_poll_event(MoriTty *tty, int timeout_ms, MoriEvent *out_ev) {
    return tty_poll_event_ex(tty, timeout_ms, NULL, 0, out_ev);
}

bool tty_poll_event_ex(MoriTty *tty, int timeout_ms,
                       const int *extra_fds, size_t extra_count,
                       MoriEvent *out_ev) {
    memset(out_ev, 0, sizeof(*out_ev));
    if (extra_count > 32) extra_count = 32;

    for (;;) {
        /* 1. Try parsing already-buffered bytes first. */
        if (tty->in_buf.len > 0) {
            size_t consumed = 0;
            if (tty_parse_input(tty->in_buf.data, tty->in_buf.len, false, out_ev, &consumed)) {
                if (out_ev->kind == MORI_EV_PASTE) {
                    sb_clear(&tty->paste_hold);
                    sb_push_str8(&tty->paste_hold, out_ev->paste);
                    out_ev->paste = sb_as_str8(&tty->paste_hold);
                }
                consume_in_buf(tty, consumed);
                if (out_ev->kind == MORI_EV_NONE) continue;
                return true;
            }
        }

        /* 2. Wait on stdin + SIGWINCH self-pipe + optional extra fds (IPC). */
        if (timeout_ms == 0 && tty->in_buf.len > 0) {
            return false;
        }
        int wait_ms = (tty->in_buf.len > 0) ? 25 : timeout_ms;
        struct pollfd fds[34];
        fds[0].fd = tty->in_fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = tty->winch_pipe[0];
        fds[1].events = POLLIN;
        fds[1].revents = 0;
        for (size_t i = 0; i < extra_count; i++) {
            fds[2 + i].fd = extra_fds[i];
            fds[2 + i].events = POLLIN;
            fds[2 + i].revents = 0;
        }

        int rc = poll(fds, (nfds_t)(2 + extra_count), wait_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return false;
        }

        if (rc == 0) {
            if (tty->in_buf.len > 0 && timeout_ms != 0) {
                size_t consumed = 0;
                if (tty_parse_input(tty->in_buf.data, tty->in_buf.len, true, out_ev, &consumed)) {
                    consume_in_buf(tty, consumed);
                    if (out_ev->kind == MORI_EV_NONE) continue;
                    return true;
                }
            }
            return false;
        }

        if (fds[1].revents & POLLIN) {
            char drain[64];
            while (read(tty->winch_pipe[0], drain, sizeof(drain)) > 0) {}
            out_ev->kind = MORI_EV_RESIZE;
            tty_get_size(tty, &out_ev->rows, &out_ev->cols);
            return true;
        }

        for (size_t i = 0; i < extra_count; i++) {
            if (fds[2 + i].revents & (POLLIN | POLLHUP | POLLERR)) {
                out_ev->kind = MORI_EV_EXTRA_FD;
                return true;
            }
        }

        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            char tmp[1024];
            ssize_t r = read(tty->in_fd, tmp, sizeof(tmp));
            if (r > 0) {
                sb_push_bytes(&tty->in_buf, tmp, (size_t)r);
            } else if (r == 0) {
                out_ev->kind = MORI_EV_EOF;
                return true;
            } else if (errno != EINTR && errno != EAGAIN) {
                out_ev->kind = MORI_EV_EOF;
                return true;
            }
        }
    }
}
