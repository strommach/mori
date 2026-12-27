#ifndef MORI_TTY_H
#define MORI_TTY_H

#include "base.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_KEY_NONE = 0,
    MORI_KEY_CHAR,
    MORI_KEY_ESC,
    MORI_KEY_ENTER,
    MORI_KEY_TAB,
    MORI_KEY_BACKSPACE,
    MORI_KEY_DELETE,
    MORI_KEY_UP,
    MORI_KEY_DOWN,
    MORI_KEY_LEFT,
    MORI_KEY_RIGHT,
    MORI_KEY_HOME,
    MORI_KEY_END,
    MORI_KEY_PAGE_UP,
    MORI_KEY_PAGE_DOWN,
    MORI_KEY_INSERT,
    MORI_KEY_F1,
    MORI_KEY_F2,
    MORI_KEY_F3,
    MORI_KEY_F4,
    MORI_KEY_F5,
    MORI_KEY_F6,
    MORI_KEY_F7,
    MORI_KEY_F8,
    MORI_KEY_F9,
    MORI_KEY_F10,
    MORI_KEY_F11,
    MORI_KEY_F12,
} MoriKeyCode;

typedef enum {
    MORI_MOD_NONE  = 0,
    MORI_MOD_SHIFT = 1u << 0,
    MORI_MOD_ALT   = 1u << 1,
    MORI_MOD_CTRL  = 1u << 2,
    MORI_MOD_SUPER = 1u << 3,
} MoriKeyMod;

typedef struct {
    MoriKeyCode code;
    uint32_t mods;
    int32_t cp; /* Valid when code == MORI_KEY_CHAR */
} MoriKey;

typedef enum {
    MORI_EV_NONE = 0,
    MORI_EV_KEY,
    MORI_EV_PASTE,
    MORI_EV_RESIZE,
    MORI_EV_EOF,
    MORI_EV_EXTRA_FD,
} MoriEventKind;

typedef struct {
    MoriEventKind kind;
    MoriKey key;
    uint16_t rows;
    uint16_t cols;
    Str8 paste; /* Slice valid until next tty_poll_event call */
} MoriEvent;

typedef struct MoriTty MoriTty;

/* Terminal lifecycle */
MoriTty *tty_open(void);
void tty_close(MoriTty *tty);
bool tty_get_size(const MoriTty *tty, uint16_t *out_rows, uint16_t *out_cols);
bool tty_write_all(const MoriTty *tty, const char *data, size_t len);

/*
 * Wait up to `timeout_ms` (-1 = infinite, 0 = non-blocking) for the next event.
 * Returns true if an event was produced, false on timeout.
 */
bool tty_poll_event(MoriTty *tty, int timeout_ms, MoriEvent *out_ev);

/* Same as tty_poll_event(), but also monitors `extra_fds[0..extra_count)` for POLLIN. */
bool tty_poll_event_ex(MoriTty *tty, int timeout_ms,
                       const int *extra_fds, size_t extra_count,
                       MoriEvent *out_ev);

/*
 * Pure headless input decoder (unit-testable without a TTY).
 * Parses one event from `buf[0..len)`.
 * Sets `*consumed` to bytes consumed (0 if incomplete escape sequence and !flush_esc).
 * When `flush_esc == true`, a lone trailing 0x1B is emitted as MORI_KEY_ESC.
 */
bool tty_parse_input(const char *buf, size_t len, bool flush_esc,
                     MoriEvent *out_ev, size_t *consumed);

#endif /* MORI_TTY_H */
