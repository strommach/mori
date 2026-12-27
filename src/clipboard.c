#include "clipboard.h"
#include "pipe.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool g_backend_probed = false;
static MoriClipBackend g_backend = MORI_CLIP_NONE;
static StrBuf *g_test_buf = NULL;

void clipboard_set_test_buffer(StrBuf *mem_buf) {
    g_test_buf = mem_buf;
}

static bool has_exe_in_path(const char *name) {
    const char *path = getenv("PATH");
    if (!path || !name || !name[0]) return false;

    StrBuf candidate;
    sb_init(&candidate);
    const char *p = path;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
        sb_clear(&candidate);
        if (dlen > 0) {
            sb_push_bytes(&candidate, p, dlen);
            sb_push_char(&candidate, '/');
        }
        sb_push_cstr(&candidate, name);
        if (access(sb_cstr(&candidate), X_OK) == 0) {
            sb_free(&candidate);
            return true;
        }
        if (!colon) break;
        p = colon + 1;
    }
    sb_free(&candidate);
    return false;
}

MoriClipBackend clipboard_detect(void) {
    if (g_backend_probed) return g_backend;
    g_backend_probed = true;

    const char *override = getenv("MORI_CLIPBOARD");
    if (override) {
        if (strcmp(override, "none") == 0) { g_backend = MORI_CLIP_NONE; return g_backend; }
        if (strcmp(override, "osc52") == 0) { g_backend = MORI_CLIP_OSC52; return g_backend; }
    }

    /* Remote SSH session without X11/Wayland forwarding -> prefer OSC 52 */
    const char *ssh = getenv("SSH_TTY");
    const char *disp = getenv("DISPLAY");
    const char *wayland = getenv("WAYLAND_DISPLAY");

#if defined(__APPLE__)
    if (!ssh && has_exe_in_path("pbcopy") && has_exe_in_path("pbpaste")) {
        g_backend = MORI_CLIP_PBCOPY;
        return g_backend;
    }
#endif

    if (wayland && wayland[0] && has_exe_in_path("wl-copy") && has_exe_in_path("wl-paste")) {
        g_backend = MORI_CLIP_WAYLAND;
        return g_backend;
    }
    if (disp && disp[0]) {
        if (has_exe_in_path("xclip")) {
            g_backend = MORI_CLIP_XCLIP;
            return g_backend;
        }
        if (has_exe_in_path("xsel")) {
            g_backend = MORI_CLIP_XSEL;
            return g_backend;
        }
    }
    if (getenv("WSL_DISTRO_NAME") && has_exe_in_path("clip.exe")) {
        g_backend = MORI_CLIP_WSL;
        return g_backend;
    }
    if (!ssh && has_exe_in_path("pbcopy") && has_exe_in_path("pbpaste")) {
        g_backend = MORI_CLIP_PBCOPY;
        return g_backend;
    }

    g_backend = MORI_CLIP_OSC52;
    return g_backend;
}

const char *clipboard_backend_name(MoriClipBackend backend) {
    switch (backend) {
        case MORI_CLIP_PBCOPY:  return "pbcopy";
        case MORI_CLIP_WAYLAND: return "wl-copy";
        case MORI_CLIP_XCLIP:   return "xclip";
        case MORI_CLIP_XSEL:    return "xsel";
        case MORI_CLIP_WSL:     return "wsl";
        case MORI_CLIP_OSC52:   return "osc52";
        default:                return "none";
    }
}

void clipboard_osc52_encode(Str8 text, StrBuf *out) {
    static const char b64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    /* Cap OSC 52 payload at 100 KB (standard terminal limit). */
    size_t len = text.len > 100000 ? 100000 : text.len;
    sb_reserve(out, 16 + ((len + 2) / 3) * 4);
    sb_push_cstr(out, "\x1b]52;c;");

    const uint8_t *src = (const uint8_t *)text.data;
    size_t i = 0;
    while (i + 3 <= len) {
        uint32_t v = ((uint32_t)src[i] << 16) | ((uint32_t)src[i + 1] << 8) | (uint32_t)src[i + 2];
        char block[4] = {
            b64[(v >> 18) & 63],
            b64[(v >> 12) & 63],
            b64[(v >> 6)  & 63],
            b64[v & 63],
        };
        sb_push_bytes(out, block, 4);
        i += 3;
    }

    size_t rem = len - i;
    if (rem == 1) {
        uint32_t v = (uint32_t)src[i] << 16;
        char block[4] = { b64[(v >> 18) & 63], b64[(v >> 12) & 63], '=', '=' };
        sb_push_bytes(out, block, 4);
    } else if (rem == 2) {
        uint32_t v = ((uint32_t)src[i] << 16) | ((uint32_t)src[i + 1] << 8);
        char block[4] = { b64[(v >> 18) & 63], b64[(v >> 12) & 63], b64[(v >> 6) & 63], '=' };
        sb_push_bytes(out, block, 4);
    }

    sb_push_char(out, '\x07');
}

bool clipboard_set(Str8 text, StrBuf *osc52_out) {
    if (g_test_buf) {
        sb_clear(g_test_buf);
        sb_push_str8(g_test_buf, text);
        return true;
    }

    MoriClipBackend b = clipboard_detect();
    if (b == MORI_CLIP_NONE) return false;

    const char *cmd = NULL;
    switch (b) {
        case MORI_CLIP_PBCOPY:  cmd = "pbcopy"; break;
        case MORI_CLIP_WAYLAND: cmd = "wl-copy >/dev/null 2>&1"; break;
        case MORI_CLIP_XCLIP:   cmd = "xclip -selection clipboard >/dev/null 2>&1"; break;
        case MORI_CLIP_XSEL:    cmd = "xsel --clipboard --input >/dev/null 2>&1"; break;
        case MORI_CLIP_WSL:     cmd = "clip.exe"; break;
        case MORI_CLIP_OSC52:
            if (osc52_out) {
                clipboard_osc52_encode(text, osc52_out);
                return true;
            }
            return false;
        default:
            return false;
    }

    int code = -1;
    bool ok = mori_pipe_run(cmd, text, NULL, NULL, &code) && code == 0;
    if (!ok && osc52_out) {
        clipboard_osc52_encode(text, osc52_out);
        return true;
    }
    return ok;
}

bool clipboard_get(StrBuf *out) {
    if (!out) return false;
    sb_clear(out);

    if (g_test_buf) {
        sb_push_str8(out, sb_as_str8(g_test_buf));
        return out->len > 0;
    }

    MoriClipBackend b = clipboard_detect();
    const char *cmd = NULL;
    switch (b) {
        case MORI_CLIP_PBCOPY:  cmd = "pbpaste"; break;
        case MORI_CLIP_WAYLAND: cmd = "wl-paste -n 2>/dev/null"; break;
        case MORI_CLIP_XCLIP:   cmd = "xclip -selection clipboard -o 2>/dev/null"; break;
        case MORI_CLIP_XSEL:    cmd = "xsel --clipboard --output 2>/dev/null"; break;
        case MORI_CLIP_WSL:     cmd = "powershell.exe -NoProfile -Command Get-Clipboard 2>/dev/null"; break;
        default:                return false;
    }

    int code = -1;
    if (!mori_pipe_run(cmd, STR8_EMPTY, out, NULL, &code) || code != 0) {
        sb_clear(out);
        return false;
    }
    return out->len > 0;
}
