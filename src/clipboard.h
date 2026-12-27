#ifndef MORI_CLIPBOARD_H
#define MORI_CLIPBOARD_H

#include "base.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    MORI_CLIP_NONE = 0,
    MORI_CLIP_PBCOPY,   /* macOS pbcopy / pbpaste */
    MORI_CLIP_WAYLAND,  /* wl-copy / wl-paste */
    MORI_CLIP_XCLIP,    /* xclip */
    MORI_CLIP_XSEL,     /* xsel */
    MORI_CLIP_WSL,      /* clip.exe / powershell.exe */
    MORI_CLIP_OSC52,    /* Terminal OSC 52 fallback (write-only, works over SSH) */
} MoriClipBackend;

/* Detect the best available clipboard backend for this platform/session. */
MoriClipBackend clipboard_detect(void);
const char *clipboard_backend_name(MoriClipBackend backend);

/*
 * Copy `text` to the system clipboard.
 * If no native OS clipboard utility is available (e.g. remote SSH), writes an
 * OSC 52 escape sequence into `osc52_out` (if non-NULL) so the terminal copies it.
 */
bool clipboard_set(Str8 text, StrBuf *osc52_out);

/* Read text from the system clipboard into `out`. Returns false if unavailable/empty. */
bool clipboard_get(StrBuf *out);

/* Pure helpers (unit-testable without touching host clipboard). */
void clipboard_osc52_encode(Str8 text, StrBuf *out);

/* Override backend for headless unit tests (pass NULL to restore auto-detection). */
void clipboard_set_test_buffer(StrBuf *mem_buf);

#endif /* MORI_CLIPBOARD_H */
