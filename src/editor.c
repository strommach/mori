#include "editor.h"
#include "clipboard.h"
#include "pipe.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* =========================================================================
 * Internal Helpers: Buffers, Windows & Status
 * ========================================================================= */

static char *dup_cstr(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = mori_xmalloc(n + 1);
    memcpy(copy, s, n + 1);
    return copy;
}

static void emit_event(MoriEditor *ed, const char *kind, uint32_t buf_id, const char *detail) {
    if (ed->event_hook) {
        ed->event_hook(ed->event_hook_ctx, kind, buf_id, detail);
    }
}

static void set_status(MoriEditor *ed, bool is_err, const char *fmt, ...) {
    sb_clear(&ed->status_msg);
    ed->status_is_err = is_err;
    if (!fmt || fmt[0] == '\0') return;
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_push_cstr(&ed->status_msg, tmp);
}

MoriBufferEntry *editor_find_buffer(MoriEditor *ed, uint32_t id) {
    for (size_t i = 0; i < ed->buf_count; i++) {
        if (ed->buffers[i].id == id) return &ed->buffers[i];
    }
    return NULL;
}

static MoriBufferEntry *find_buffer_by_name(MoriEditor *ed, const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < ed->buf_count; i++) {
        if (ed->buffers[i].name && strcmp(ed->buffers[i].name, name) == 0) {
            return &ed->buffers[i];
        }
        if (ed->buffers[i].buf.path && strcmp(ed->buffers[i].buf.path, name) == 0) {
            return &ed->buffers[i];
        }
    }
    return NULL;
}

MoriWindow *editor_find_window(MoriEditor *ed, uint32_t id) {
    for (size_t i = 0; i < ed->win_count; i++) {
        if (ed->windows[i].id == id) return &ed->windows[i];
    }
    return NULL;
}

MoriWindow *editor_active_window(MoriEditor *ed) {
    MoriWindow *w = editor_find_window(ed, ed->active_win_id);
    if (!w && ed->win_count > 0) w = &ed->windows[0];
    return w;
}

MoriBufferEntry *editor_active_buffer(MoriEditor *ed) {
    MoriWindow *w = editor_active_window(ed);
    if (!w) return NULL;
    MoriBufferEntry *b = editor_find_buffer(ed, w->buf_id);
    if (!b && ed->buf_count > 0) b = &ed->buffers[0];
    return b;
}

static MoriBufferEntry *create_buffer_entry(MoriEditor *ed, const char *name,
                                            bool scratch, bool output_buf) {
    if (ed->buf_count == ed->buf_cap) {
        size_t cap = ed->buf_cap ? ed->buf_cap * 2 : 8;
        ed->buffers = mori_xrealloc(ed->buffers, cap * sizeof(MoriBufferEntry));
        ed->buf_cap = cap;
    }
    MoriBufferEntry *be = &ed->buffers[ed->buf_count++];
    memset(be, 0, sizeof(*be));
    be->id = ++ed->next_buf_id;
    buf_init(&be->buf);
    be->buf.scratch = scratch;
    be->name = dup_cstr(name ? name : "*scratch*");
    be->output_buf = output_buf;
    syntax_cache_init(&be->syn_cache);
    return be;
}

static MoriWindow *create_window(MoriEditor *ed, uint32_t buf_id) {
    if (ed->win_count == ed->win_cap) {
        size_t cap = ed->win_cap ? ed->win_cap * 2 : 4;
        ed->windows = mori_xrealloc(ed->windows, cap * sizeof(MoriWindow));
        ed->win_cap = cap;
    }
    MoriWindow *w = &ed->windows[ed->win_count++];
    memset(w, 0, sizeof(*w));
    w->id = ++ed->next_win_id;
    w->buf_id = buf_id;
    selset_init(&w->sels);
    MoriBufferEntry *be = editor_find_buffer(ed, buf_id);
    if (be) {
        selset_reset_single(&w->sels, sel_single_at(&be->buf, 0));
    }
    return w;
}

static void switch_window_to_buffer(MoriEditor *ed, MoriWindow *w, uint32_t buf_id) {
    MoriBufferEntry *be = editor_find_buffer(ed, buf_id);
    if (!w || !be) return;
    w->buf_id = buf_id;
    selset_reset_single(&w->sels, sel_single_at(&be->buf, 0));
    w->scroll_line = 0;
    w->scroll_col = 0;
}

static void sync_other_windows_for_buf(MoriEditor *ed, uint32_t buf_id, uint32_t skip_win_id) {
    MoriBufferEntry *be = editor_find_buffer(ed, buf_id);
    if (!be) return;
    for (size_t i = 0; i < ed->win_count; i++) {
        if (ed->windows[i].id != skip_win_id && ed->windows[i].buf_id == buf_id) {
            selset_normalize(&ed->windows[i].sels, &be->buf);
        }
    }
}

static bool any_dirty_buffer(const MoriEditor *ed) {
    for (size_t i = 0; i < ed->buf_count; i++) {
        if (!ed->buffers[i].buf.scratch && buf_is_dirty(&ed->buffers[i].buf)) {
            return true;
        }
    }
    return false;
}

static void commit_active_state(MoriEditor *ed) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;
    size_t mlen = 0;
    uint8_t *meta = selset_serialize(&w->sels, &mlen);
    buf_commit(&be->buf, meta, mlen);
    free(meta);
    sync_other_windows_for_buf(ed, be->id, w->id);
}

static void yank_primary(MoriEditor *ed) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;
    MoriSel p = selset_primary(&w->sels);
    sb_clear(&ed->yank_reg);
    buf_read_range_sb(&be->buf, p.start, p.end - p.start, &ed->yank_reg);
    if (ed->config.system_clipboard && ed->yank_reg.len > 0) {
        (void)clipboard_set(sb_as_str8(&ed->yank_reg), &ed->osc52_pending);
    }
}

static Str8 resolve_paste_text(MoriEditor *ed, bool force_clipboard, StrBuf *scratch) {
    sb_clear(scratch);
    if (force_clipboard || ed->config.system_clipboard) {
        if (clipboard_get(scratch) && scratch->len > 0) {
            return sb_as_str8(scratch);
        }
        if (force_clipboard) return STR8_EMPTY;
    }
    return sb_as_str8(&ed->yank_reg);
}

static bool set_search_pattern(MoriEditor *ed, Str8 pat, uint32_t flags) {
    if (pat.len == 0) return false;
    StrBuf err;
    sb_init(&err);
    MoriRegex *re = regex_compile(pat.data, pat.len, flags, &err);
    if (!re) {
        set_status(ed, true, "%s", sb_cstr(&err));
        sb_free(&err);
        return false;
    }
    sb_free(&err);
    regex_free(ed->last_search);
    ed->last_search = re;
    sb_clear(&ed->last_search_pat);
    sb_push_str8(&ed->last_search_pat, pat);
    return true;
}

static void enter_prompt(MoriEditor *ed, MoriPromptKind kind) {
    ed->mode = MORI_MODE_PROMPT;
    ed->prompt_kind = kind;
    ed->pending_node = NULL;
    ed->pending_charop = MORI_CHAROP_NONE;
    sb_clear(&ed->prompt_buf);
}

/* =========================================================================
 * Multi-Buffer & Split Operations
 * ========================================================================= */

static bool split_active_window(MoriEditor *ed, MoriSplitKind dir) {
    MoriWindow *cur = editor_active_window(ed);
    if (!cur) return false;
    uint32_t cur_id = cur->id;
    uint32_t buf_id = cur->buf_id;
    size_t scroll_l = cur->scroll_line;
    MoriSelSet cloned;
    memset(&cloned, 0, sizeof(cloned));
    selset_clone(&cloned, &cur->sels);

    MoriWindow *nw = create_window(ed, buf_id);
    uint32_t nw_id = nw->id;
    selset_free(&nw->sels);
    nw->sels = cloned;
    nw->scroll_line = scroll_l;

    layout_split(ed->layout, cur_id, dir, nw_id);
    ed->active_win_id = nw_id;
    return true;
}

static bool close_active_window(MoriEditor *ed) {
    if (ed->win_count <= 1) {
        set_status(ed, false, "cannot close last window");
        return false;
    }
    uint32_t target = ed->active_win_id;
    uint32_t next_win = 0;
    if (!layout_close(&ed->layout, target, &next_win)) return false;

    for (size_t i = 0; i < ed->win_count; i++) {
        if (ed->windows[i].id == target) {
            selset_free(&ed->windows[i].sels);
            if (i + 1 < ed->win_count) {
                memmove(&ed->windows[i], &ed->windows[i + 1],
                        (ed->win_count - i - 1) * sizeof(MoriWindow));
            }
            ed->win_count--;
            break;
        }
    }
    ed->active_win_id = next_win ? next_win : ed->windows[0].id;
    return true;
}

static void close_other_windows(MoriEditor *ed) {
    if (ed->win_count <= 1) return;
    MoriWindow kept = *editor_active_window(ed);
    for (size_t i = 0; i < ed->win_count; i++) {
        if (ed->windows[i].id != kept.id) {
            selset_free(&ed->windows[i].sels);
        }
    }
    ed->windows[0] = kept;
    ed->win_count = 1;
    layout_free(ed->layout);
    ed->layout = layout_new_leaf(kept.id);
    ed->active_win_id = kept.id;
}

static void cycle_buffer(MoriEditor *ed, int delta) {
    if (ed->buf_count <= 1) return;
    MoriWindow *w = editor_active_window(ed);
    size_t cur_idx = 0;
    for (size_t i = 0; i < ed->buf_count; i++) {
        if (ed->buffers[i].id == w->buf_id) {
            cur_idx = i;
            break;
        }
    }
    long long next = ((long long)cur_idx + delta) % (long long)ed->buf_count;
    if (next < 0) next += (long long)ed->buf_count;
    switch_window_to_buffer(ed, w, ed->buffers[next].id);
    set_status(ed, false, "buffer %zu/%zu: %s", (size_t)next + 1, ed->buf_count,
               ed->buffers[next].name ? ed->buffers[next].name : "[unnamed]");
}

static bool close_active_buffer(MoriEditor *ed, bool force) {
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!be) return false;
    if (!force && be->pinned) {
        set_status(ed, true, "buffer is pinned (Space p to unpin, :bd! to force)");
        return false;
    }
    if (!force && !be->buf.scratch && buf_is_dirty(&be->buf)) {
        set_status(ed, true, "unsaved buffer (use :bd! to discard)");
        return false;
    }

    uint32_t dead_id = be->id;
    size_t dead_idx = (size_t)(be - ed->buffers);
    emit_event(ed, "buf-close", dead_id, be->name ? be->name : "");

    if (ed->buf_count == 1) {
        /* Replace last buffer with a clean empty *scratch* */
        buf_free(&be->buf);
        buf_init(&be->buf);
        be->buf.scratch = true;
        free(be->name);
        be->name = dup_cstr("*scratch*");
        be->pinned = false;
        be->output_buf = false;
        be->syntax = NULL;
        syntax_cache_invalidate(&be->syn_cache);
        for (size_t i = 0; i < ed->win_count; i++) {
            switch_window_to_buffer(ed, &ed->windows[i], be->id);
        }
        set_status(ed, false, "reset to *scratch*");
        return true;
    }

    buf_free(&ed->buffers[dead_idx].buf);
    syntax_cache_free(&ed->buffers[dead_idx].syn_cache);
    free(ed->buffers[dead_idx].name);
    if (dead_idx + 1 < ed->buf_count) {
        memmove(&ed->buffers[dead_idx], &ed->buffers[dead_idx + 1],
                (ed->buf_count - dead_idx - 1) * sizeof(MoriBufferEntry));
    }
    ed->buf_count--;

    size_t fallback_idx = dead_idx < ed->buf_count ? dead_idx : (ed->buf_count - 1);
    uint32_t fallback_id = ed->buffers[fallback_idx].id;
    for (size_t i = 0; i < ed->win_count; i++) {
        if (ed->windows[i].buf_id == dead_id) {
            switch_window_to_buffer(ed, &ed->windows[i], fallback_id);
        }
    }
    set_status(ed, false, "closed buffer (%zu open)", ed->buf_count);
    return true;
}

uint32_t editor_set_output_buffer(MoriEditor *ed, const char *name,
                                  const char *content, size_t len, bool open_in_split) {
    MoriBufferEntry *be = find_buffer_by_name(ed, name);
    if (!be) {
        be = create_buffer_entry(ed, name, true, true);
    }
    uint32_t bid = be->id;
    buf_free(&be->buf);
    buf_init_from_str(&be->buf, content ? content : "", len);
    be->buf.scratch = true;
    be->buf.readonly = true;
    be->output_buf = true;

    ed->last_output_buf_id = bid;
    ed->last_output_line = 0;

    if (open_in_split && ed->win_count == 1) {
        split_active_window(ed, MORI_SPLIT_HORIZONTAL);
    }
    MoriWindow *w = editor_active_window(ed);
    switch_window_to_buffer(ed, w, bid);
    return bid;
}

static void run_shell_to_output(MoriEditor *ed, const char *buf_name, const char *cmd) {
    StrBuf full_cmd;
    sb_init(&full_cmd);
    sb_push_fmt(&full_cmd, "%s 2>&1", cmd);
    FILE *fp = popen(sb_cstr(&full_cmd), "r");
    sb_free(&full_cmd);
    if (!fp) {
        set_status(ed, true, "failed to run command");
        return;
    }

    StrBuf out;
    sb_init(&out);
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        sb_push_bytes(&out, chunk, n);
        if (out.len > 4 * 1024 * 1024) break; /* 4MB safety cap */
    }
    int status = pclose(fp);

    editor_set_output_buffer(ed, buf_name, out.data, out.len, true);
    set_status(ed, false, "%s: %zu lines (exit %d)", buf_name,
               buf_line_count(&editor_active_buffer(ed)->buf), status >> 8);
    sb_free(&out);
}

static bool jump_to_output_line(MoriEditor *ed, MoriBufferEntry *out_be, size_t line_idx, bool prefer_other) {
    if (!out_be) return false;
    size_t nlines = buf_line_count(&out_be->buf);
    if (line_idx >= nlines) return false;

    StrBuf line_sb;
    sb_init(&line_sb);
    buf_get_line(&out_be->buf, line_idx, &line_sb);

    MoriLocation loc;
    bool ok = mori_parse_location(sb_as_str8(&line_sb), 0, &loc);
    sb_free(&line_sb);
    if (!ok) return false;

    struct stat st;
    if (stat(loc.path, &st) != 0 || S_ISDIR(st.st_mode)) {
        return false;
    }

    ed->last_output_buf_id = out_be->id;
    ed->last_output_line = line_idx;
    return editor_open_location(ed, loc.path, loc.line, loc.col, prefer_other);
}

static void step_output_location(MoriEditor *ed, int delta) {
    MoriBufferEntry *out_be = editor_find_buffer(ed, ed->last_output_buf_id);
    if (!out_be) {
        set_status(ed, false, "no active output buffer");
        return;
    }
    size_t nlines = buf_line_count(&out_be->buf);
    if (nlines == 0) return;

    long long line = (long long)ed->last_output_line + delta;
    for (size_t tries = 0; tries < nlines; tries++) {
        if (line < 0) line = (long long)(nlines - 1);
        else if ((size_t)line >= nlines) line = 0;
        if (jump_to_output_line(ed, out_be, (size_t)line, false)) {
            return;
        }
        line += (delta >= 0 ? 1 : -1);
    }
    set_status(ed, false, "no valid file:line locations in %s", out_be->name);
}

/* =========================================================================
 * Picker Open & Input Handler
 * ========================================================================= */

static void open_buffer_picker(MoriEditor *ed) {
    picker_open(&ed->picker, MORI_PICKER_BUFFERS, "buffers");
    MoriWindow *aw = editor_active_window(ed);
    StrBuf badge;
    sb_init(&badge);
    for (size_t i = 0; i < ed->buf_count; i++) {
        const MoriBufferEntry *be = &ed->buffers[i];
        sb_clear(&badge);
        if (aw && be->id == aw->buf_id) sb_push_cstr(&badge, "[*]");
        if (!be->buf.scratch && buf_is_dirty(&be->buf)) sb_push_cstr(&badge, "[+]");
        if (be->pinned) sb_push_cstr(&badge, "[PIN]");
        if (be->buf.readonly) sb_push_cstr(&badge, "[RO]");
        picker_add_item(&ed->picker, be->name ? be->name : "[unnamed]",
                        badge.len ? sb_cstr(&badge) : NULL, be->id);
    }
    sb_free(&badge);
    picker_refilter(&ed->picker);
    ed->mode = MORI_MODE_PICKER;
    ed->pending_node = NULL;
}

static void open_file_picker(MoriEditor *ed) {
    picker_open(&ed->picker, MORI_PICKER_FILES, "files");
    picker_populate_files(&ed->picker, ".", 4096);
    ed->mode = MORI_MODE_PICKER;
    ed->pending_node = NULL;
}

static void handle_picker_key(MoriEditor *ed, MoriKey k) {
    if (k.code == MORI_KEY_ESC ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c')) {
        picker_clear(&ed->picker);
        ed->mode = MORI_MODE_NORMAL;
        return;
    }
    if (k.code == MORI_KEY_DOWN ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && (k.cp == 'n' || k.cp == 'j'))) {
        picker_move(&ed->picker, 1);
        return;
    }
    if (k.code == MORI_KEY_UP ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && (k.cp == 'p' || k.cp == 'k'))) {
        picker_move(&ed->picker, -1);
        return;
    }
    if (k.code == MORI_KEY_ENTER) {
        const MoriPickerItem *it = picker_selected_item(&ed->picker);
        MoriPickerKind kind = ed->picker.kind;
        uint32_t chosen_id = it ? it->id : 0;
        StrBuf chosen_path;
        sb_init(&chosen_path);
        if (it && it->label) sb_push_cstr(&chosen_path, it->label);

        picker_clear(&ed->picker);
        ed->mode = MORI_MODE_NORMAL;

        if (kind == MORI_PICKER_BUFFERS && chosen_id != 0) {
            MoriWindow *w = editor_active_window(ed);
            switch_window_to_buffer(ed, w, chosen_id);
        } else if (kind == MORI_PICKER_FILES && chosen_path.len > 0) {
            editor_open_file(ed, sb_cstr(&chosen_path));
        }
        sb_free(&chosen_path);
        return;
    }
    if (k.code == MORI_KEY_BACKSPACE) {
        if (ed->picker.query.len > 0) {
            size_t prev = mori_utf8_prev_grapheme(ed->picker.query.data,
                                                  ed->picker.query.len,
                                                  ed->picker.query.len);
            ed->picker.query.len = prev;
            ed->picker.query.data[prev] = '\0';
            picker_refilter(&ed->picker);
        }
        return;
    }
    if (k.code == MORI_KEY_CHAR && !(k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        char utf8[4];
        size_t n = mori_utf8_encode(k.cp, utf8);
        sb_push_bytes(&ed->picker.query, utf8, n);
        picker_refilter(&ed->picker);
    }
}

/* =========================================================================
 * Insert Mode Helpers
 * ========================================================================= */

static void enter_insert_mode(MoriEditor *ed, bool at_end, bool already_mutated) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;
    if (be->buf.readonly) {
        set_status(ed, true, "buffer is read-only");
        return;
    }
    selset_normalize(&w->sels, &be->buf);
    for (size_t i = 0; i < w->sels.count; i++) {
        size_t pos = at_end ? w->sels.items[i].end : w->sels.items[i].start;
        w->sels.items[i].start = pos;
        w->sels.items[i].end = pos;
        w->sels.items[i].head_at_start = false;
    }
    ed->mode = MORI_MODE_INSERT;
    ed->pending_node = NULL;
    ed->pending_charop = MORI_CHAROP_NONE;
    ed->insert_dirty = already_mutated;
    set_status(ed, false, "");
}

static void exit_insert_mode(MoriEditor *ed) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;
    size_t blen = buf_len(&be->buf);
    for (size_t i = 0; i < w->sels.count; i++) {
        size_t pos = w->sels.items[i].start;
        if (pos > blen) pos = blen;
        if (pos > 0 && (pos == blen || buf_byte_at(&be->buf, pos) == '\n')) {
            size_t prev = buf_prev_grapheme(&be->buf, pos);
            if (buf_byte_at(&be->buf, prev) != '\n') pos = prev;
        }
        w->sels.items[i] = sel_single_at(&be->buf, pos);
    }
    selset_normalize(&w->sels, &be->buf);
    if (ed->insert_dirty) {
        commit_active_state(ed);
        ed->insert_dirty = false;
    }
    ed->mode = MORI_MODE_NORMAL;
}

static void insert_bytes_at_carets(MoriEditor *ed, const char *data, size_t len) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be || !data || len == 0) return;

    size_t n = w->sels.count;
    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        buf_insert(&be->buf, w->sels.items[idx].start, data, len);
    }
    for (size_t i = 0; i < n; i++) {
        size_t shift = (i + 1) * len;
        w->sels.items[i].start += shift;
        w->sels.items[i].end = w->sels.items[i].start;
    }
    ed->insert_dirty = true;
    sync_other_windows_for_buf(ed, be->id, w->id);
}

static void insert_backspace(MoriEditor *ed) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;

    size_t n = w->sels.count;
    size_t *del_starts = mori_xmalloc(n * sizeof(size_t));
    size_t *del_lens = mori_xmalloc(n * sizeof(size_t));

    for (size_t i = 0; i < n; i++) {
        size_t pos = w->sels.items[i].start;
        if (pos > 0) {
            size_t prev = buf_prev_grapheme(&be->buf, pos);
            del_starts[i] = prev;
            del_lens[i] = pos - prev;
        } else {
            del_starts[i] = 0;
            del_lens[i] = 0;
        }
    }

    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        if (del_lens[idx] > 0) {
            buf_delete(&be->buf, del_starts[idx], del_lens[idx]);
            ed->insert_dirty = true;
        }
    }

    size_t removed = 0;
    for (size_t i = 0; i < n; i++) {
        size_t pos = del_starts[i] - removed;
        w->sels.items[i].start = pos;
        w->sels.items[i].end = pos;
        removed += del_lens[i];
    }

    free(del_starts);
    free(del_lens);
    sync_other_windows_for_buf(ed, be->id, w->id);
}

static void insert_delete_forward(MoriEditor *ed) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;

    size_t n = w->sels.count;
    size_t blen = buf_len(&be->buf);
    size_t *del_starts = mori_xmalloc(n * sizeof(size_t));
    size_t *del_lens = mori_xmalloc(n * sizeof(size_t));

    for (size_t i = 0; i < n; i++) {
        size_t pos = w->sels.items[i].start;
        if (pos < blen) {
            size_t next = buf_next_grapheme(&be->buf, pos);
            del_starts[i] = pos;
            del_lens[i] = next - pos;
        } else {
            del_starts[i] = pos;
            del_lens[i] = 0;
        }
    }

    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        if (del_lens[idx] > 0) {
            buf_delete(&be->buf, del_starts[idx], del_lens[idx]);
            ed->insert_dirty = true;
        }
    }

    size_t removed = 0;
    for (size_t i = 0; i < n; i++) {
        size_t pos = del_starts[i] - removed;
        w->sels.items[i].start = pos;
        w->sels.items[i].end = pos;
        removed += del_lens[i];
    }

    free(del_starts);
    free(del_lens);
    sync_other_windows_for_buf(ed, be->id, w->id);
}

/* =========================================================================
 * Command Mode Execution
 * ========================================================================= */

static Str8 trim_spaces(Str8 s) {
    size_t a = 0;
    while (a < s.len && (s.data[a] == ' ' || s.data[a] == '\t')) a++;
    size_t b = s.len;
    while (b > a && (s.data[b - 1] == ' ' || s.data[b - 1] == '\t')) b--;
    return str8_slice(s, a, b);
}

void editor_exec_command(MoriEditor *ed, Str8 cmdline) {
    Str8 trimmed = trim_spaces(cmdline);
    if (trimmed.len == 0) return;

    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);

    /* :!<shell command> -> run into *cmd* output buffer */
    if (trimmed.data[0] == '!') {
        Str8 sh = trim_spaces(str8_slice(trimmed, 1, trimmed.len));
        if (sh.len > 0) {
            StrBuf sh_sb;
            sb_init(&sh_sb);
            sb_push_str8(&sh_sb, sh);
            run_shell_to_output(ed, "*cmd*", sb_cstr(&sh_sb));
            sb_free(&sh_sb);
        }
        return;
    }

    /* Numeric jump -> 1-based line number */
    bool all_digits = true;
    for (size_t i = 0; i < trimmed.len; i++) {
        if (!isdigit((unsigned char)trimmed.data[i])) {
            all_digits = false;
            break;
        }
    }
    if (all_digits && w && be) {
        size_t line_num = 0;
        for (size_t i = 0; i < trimmed.len; i++) {
            line_num = line_num * 10 + (size_t)(trimmed.data[i] - '0');
        }
        size_t target = line_num > 0 ? line_num - 1 : 0;
        selset_goto_line(&w->sels, &be->buf, target, false, ed->tab_width);
        set_status(ed, false, "line %zu", target + 1);
        return;
    }

    size_t sp = 0;
    while (sp < trimmed.len && trimmed.data[sp] != ' ' && trimmed.data[sp] != '\t') sp++;
    Str8 cmd = str8_slice(trimmed, 0, sp);
    Str8 arg = trim_spaces(str8_slice(trimmed, sp, trimmed.len));

    if (str8_eq(cmd, STR8_LIT("q")) || str8_eq(cmd, STR8_LIT("quit"))) {
        if (ed->win_count > 1) {
            close_active_window(ed);
        } else if (any_dirty_buffer(ed)) {
            set_status(ed, true, "unsaved changes (use :q! to force quit)");
        } else {
            ed->running = false;
        }
        return;
    }
    if (str8_eq(cmd, STR8_LIT("q!")) || str8_eq(cmd, STR8_LIT("qa!")) || str8_eq(cmd, STR8_LIT("quit!"))) {
        ed->running = false;
        return;
    }
    if (str8_eq(cmd, STR8_LIT("qa"))) {
        if (any_dirty_buffer(ed)) {
            set_status(ed, true, "unsaved changes (use :qa! to force quit)");
        } else {
            ed->running = false;
        }
        return;
    }

    if (str8_eq(cmd, STR8_LIT("w")) || str8_eq(cmd, STR8_LIT("write"))) {
        if (!be) return;
        StrBuf path_sb;
        sb_init(&path_sb);
        const char *target = NULL;
        if (arg.len > 0) {
            sb_push_str8(&path_sb, arg);
            target = sb_cstr(&path_sb);
        }
        StrBuf err;
        sb_init(&err);
        if (buf_save_file(&be->buf, target, &err)) {
            be->buf.scratch = false;
            if (be->buf.path) {
                free(be->name);
                be->name = dup_cstr(be->buf.path);
                be->syntax = syntax_detect_for_path(&ed->syntax_reg, be->name);
                syntax_cache_invalidate(&be->syn_cache);
            }
            emit_event(ed, "buf-save", be->id, be->name ? be->name : "");
            set_status(ed, false, "wrote %s (%zu bytes)",
                       be->name ? be->name : "[unnamed]", buf_len(&be->buf));
        } else {
            set_status(ed, true, "%s", sb_cstr(&err));
        }
        sb_free(&err);
        sb_free(&path_sb);
        return;
    }

    if (str8_eq(cmd, STR8_LIT("wq")) || str8_eq(cmd, STR8_LIT("x"))) {
        if (!be) return;
        StrBuf path_sb;
        sb_init(&path_sb);
        const char *target = NULL;
        if (arg.len > 0) {
            sb_push_str8(&path_sb, arg);
            target = sb_cstr(&path_sb);
        }
        StrBuf err;
        sb_init(&err);
        if (buf_save_file(&be->buf, target, &err)) {
            be->buf.scratch = false;
            emit_event(ed, "buf-save", be->id, be->name ? be->name : "");
            if (ed->win_count > 1) close_active_window(ed);
            else ed->running = false;
        } else {
            set_status(ed, true, "%s", sb_cstr(&err));
        }
        sb_free(&err);
        sb_free(&path_sb);
        return;
    }

    if (str8_eq(cmd, STR8_LIT("e")) || str8_eq(cmd, STR8_LIT("edit"))) {
        if (arg.len == 0) {
            set_status(ed, true, "usage: :e <path>");
            return;
        }
        StrBuf path_sb;
        sb_init(&path_sb);
        sb_push_str8(&path_sb, arg);
        editor_open_file(ed, sb_cstr(&path_sb));
        sb_free(&path_sb);
        return;
    }

    if (str8_eq(cmd, STR8_LIT("bn")))  { cycle_buffer(ed,  1); return; }
    if (str8_eq(cmd, STR8_LIT("bp")))  { cycle_buffer(ed, -1); return; }
    if (str8_eq(cmd, STR8_LIT("bd")))  { close_active_buffer(ed, false); return; }
    if (str8_eq(cmd, STR8_LIT("bd!"))) { close_active_buffer(ed, true); return; }
    if (str8_eq(cmd, STR8_LIT("ls")) || str8_eq(cmd, STR8_LIT("buffers"))) {
        open_buffer_picker(ed);
        return;
    }
    if (str8_eq(cmd, STR8_LIT("vs")) || str8_eq(cmd, STR8_LIT("vsplit"))) {
        split_active_window(ed, MORI_SPLIT_VERTICAL);
        if (arg.len > 0) {
            StrBuf p;
            sb_init(&p);
            sb_push_str8(&p, arg);
            editor_open_file(ed, sb_cstr(&p));
            sb_free(&p);
        }
        return;
    }
    if (str8_eq(cmd, STR8_LIT("sp")) || str8_eq(cmd, STR8_LIT("split"))) {
        split_active_window(ed, MORI_SPLIT_HORIZONTAL);
        if (arg.len > 0) {
            StrBuf p;
            sb_init(&p);
            sb_push_str8(&p, arg);
            editor_open_file(ed, sb_cstr(&p));
            sb_free(&p);
        }
        return;
    }
    if (str8_eq(cmd, STR8_LIT("only"))) { close_other_windows(ed); return; }

    if (str8_eq(cmd, STR8_LIT("grep"))) {
        if (arg.len == 0) {
            set_status(ed, true, "usage: :grep <pattern>");
            return;
        }
        StrBuf gcmd;
        sb_init(&gcmd);
        sb_push_fmt(&gcmd, "(rg --vimgrep --no-heading --color=never -- '%.*s' 2>/dev/null || grep -rn -- '%.*s' .)",
                    (int)arg.len, arg.data, (int)arg.len, arg.data);
        run_shell_to_output(ed, "*grep*", sb_cstr(&gcmd));
        sb_free(&gcmd);
        return;
    }

    if (str8_eq(cmd, STR8_LIT("reload"))) {
        if (editor_reload_config(ed)) {
            set_status(ed, false, "reloaded configuration");
        }
        return;
    }

    if (str8_eq(cmd, STR8_LIT("syntax"))) {
        if (!be) return;
        if (arg.len == 0) {
            set_status(ed, false, "syntax: %s", be->syntax ? be->syntax->name : "none");
        } else if (str8_eq(arg, STR8_LIT("off")) || str8_eq(arg, STR8_LIT("none"))) {
            be->syntax = NULL;
            syntax_cache_invalidate(&be->syn_cache);
            set_status(ed, false, "syntax highlighting disabled for buffer");
        } else {
            const MoriSyntaxDef *sd = syntax_find_by_name(&ed->syntax_reg, arg);
            if (sd) {
                be->syntax = sd;
                syntax_cache_invalidate(&be->syn_cache);
                set_status(ed, false, "syntax set to %s", sd->name);
            } else {
                set_status(ed, true, "unknown syntax: %.*s", (int)arg.len, arg.data);
            }
        }
        return;
    }

    if (str8_eq(cmd, STR8_LIT("theme"))) {
        if (arg.len == 0) {
            set_status(ed, false, "theme: %s (presets: %s)",
                       ed->config.theme.name, theme_preset_list());
        } else {
            StrBuf tname;
            sb_init(&tname);
            sb_push_str8(&tname, arg);
            if (theme_init_preset(&ed->config.theme, sb_cstr(&tname))) {
                set_status(ed, false, "theme set to %s", ed->config.theme.name);
            } else {
                set_status(ed, true, "unknown theme '%s' (presets: %s)",
                           sb_cstr(&tname), theme_preset_list());
            }
            sb_free(&tname);
        }
        return;
    }

    if (str8_eq(cmd, STR8_LIT("set"))) {
        size_t sp2 = 0;
        while (sp2 < arg.len && arg.data[sp2] != ' ' && arg.data[sp2] != '\t') sp2++;
        Str8 key = str8_slice(arg, 0, sp2);
        Str8 val = trim_spaces(str8_slice(arg, sp2, arg.len));
        if (str8_eq(key, STR8_LIT("tab_width")) && val.len > 0) {
            long n = strtol(val.data, NULL, 10);
            if (n >= 1 && n <= 16) {
                ed->config.tab_width = (uint32_t)n;
                ed->tab_width = (uint32_t)n;
                set_status(ed, false, "tab_width = %ld", n);
            }
        } else if (str8_eq(key, STR8_LIT("line_numbers"))) {
            ed->config.line_numbers = str8_eq(val, STR8_LIT("on")) || str8_eq(val, STR8_LIT("true")) || str8_eq(val, STR8_LIT("1"));
            set_status(ed, false, "line_numbers = %s", ed->config.line_numbers ? "on" : "off");
        } else if (str8_eq(key, STR8_LIT("relative")) || str8_eq(key, STR8_LIT("relative_line_numbers"))) {
            ed->config.relative_line_numbers = str8_eq(val, STR8_LIT("on")) || str8_eq(val, STR8_LIT("true")) || str8_eq(val, STR8_LIT("1"));
            set_status(ed, false, "relative_line_numbers = %s", ed->config.relative_line_numbers ? "on" : "off");
        } else if (str8_eq(key, STR8_LIT("syntax"))) {
            ed->config.syntax_enabled = str8_eq(val, STR8_LIT("on")) || str8_eq(val, STR8_LIT("true")) || str8_eq(val, STR8_LIT("1"));
            set_status(ed, false, "syntax = %s", ed->config.syntax_enabled ? "on" : "off");
        } else if (str8_eq(key, STR8_LIT("clipboard")) || str8_eq(key, STR8_LIT("system_clipboard"))) {
            ed->config.system_clipboard = str8_eq(val, STR8_LIT("on")) || str8_eq(val, STR8_LIT("true")) || str8_eq(val, STR8_LIT("1"));
            set_status(ed, false, "system_clipboard = %s (%s)",
                       ed->config.system_clipboard ? "on" : "off",
                       clipboard_backend_name(clipboard_detect()));
        } else if (str8_eq(key, STR8_LIT("high_contrast")) || str8_eq(key, STR8_LIT("hc"))) {
            ed->config.high_contrast = str8_eq(val, STR8_LIT("on")) || str8_eq(val, STR8_LIT("true")) || str8_eq(val, STR8_LIT("1"));
            set_status(ed, false, "high_contrast = %s", ed->config.high_contrast ? "on" : "off");
        } else {
            set_status(ed, true, "usage: :set <tab_width|line_numbers|relative|syntax|clipboard|high_contrast> <value>");
        }
        return;
    }

    if (editor_exec_action(ed, cmd)) return;
    set_status(ed, true, "unknown command: %.*s", (int)cmd.len, cmd.data);
}

/* =========================================================================
 * Named Action Dispatcher
 * ========================================================================= */

bool editor_exec_action(MoriEditor *ed, Str8 action) {
    return editor_exec_action_n(ed, action, 1, false);
}

bool editor_exec_action_n(MoriEditor *ed, Str8 action, size_t count, bool has_count) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return false;

    size_t n = (has_count && count > 0) ? count : 1;
    if (n > 100000) n = 100000;
    int ni = (int)n;

    bool sticky = (ed->mode == MORI_MODE_SELECT);
    int page_step = w->rows > 4 ? (int)(w->rows - 2) : 10;

    /* Motions */
    if (str8_eq(action, STR8_LIT("move-left")))        { selset_move_char(&w->sels, &be->buf, -ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("move-right")))       { selset_move_char(&w->sels, &be->buf,  ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("move-down")))        { selset_move_line(&w->sels, &be->buf,  ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("move-up")))          { selset_move_line(&w->sels, &be->buf, -ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-left")))      { selset_move_char(&w->sels, &be->buf, -ni, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-right")))     { selset_move_char(&w->sels, &be->buf,  ni, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-down")))      { selset_move_line(&w->sels, &be->buf,  ni, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-up")))        { selset_move_line(&w->sels, &be->buf, -ni, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("page-up")))          { selset_move_line(&w->sels, &be->buf, -page_step * ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("page-down")))        { selset_move_line(&w->sels, &be->buf,  page_step * ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("half-page-up")))     { selset_move_line(&w->sels, &be->buf, -(page_step / 2) * ni, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("half-page-down")))   { selset_move_line(&w->sels, &be->buf,  (page_step / 2) * ni, sticky, ed->tab_width); return true; }

    if (str8_eq(action, STR8_LIT("word-next")))        { for (size_t i = 0; i < n; i++) selset_move_word_next(&w->sels, &be->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-word-next"))) { for (size_t i = 0; i < n; i++) selset_move_word_next(&w->sels, &be->buf, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("word-prev")))        { for (size_t i = 0; i < n; i++) selset_move_word_prev(&w->sels, &be->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-word-prev"))) { for (size_t i = 0; i < n; i++) selset_move_word_prev(&w->sels, &be->buf, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("word-end")))         { for (size_t i = 0; i < n; i++) selset_move_word_end(&w->sels, &be->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-word-end")))  { for (size_t i = 0; i < n; i++) selset_move_word_end(&w->sels, &be->buf, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("select-line")))      { for (size_t i = 0; i < n; i++) selset_select_line(&w->sels, &be->buf, sticky || i > 0); return true; }
    if (str8_eq(action, STR8_LIT("extend-line")))      { for (size_t i = 0; i < n; i++) selset_select_line(&w->sels, &be->buf, true); return true; }

    if (str8_eq(action, STR8_LIT("goto-top"))) {
        size_t target = has_count ? (count > 0 ? count - 1 : 0) : 0;
        selset_goto_line(&w->sels, &be->buf, target, sticky, ed->tab_width);
        return true;
    }
    if (str8_eq(action, STR8_LIT("goto-bottom"))) {
        size_t last = buf_line_count(&be->buf);
        size_t target = has_count ? (count > 0 ? count - 1 : 0) : (last > 0 ? last - 1 : 0);
        selset_goto_line(&w->sels, &be->buf, target, sticky, ed->tab_width);
        return true;
    }
    if (str8_eq(action, STR8_LIT("goto-line-start")))     { selset_goto_line_start(&w->sels, &be->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("goto-line-end")))       { selset_goto_line_end(&w->sels, &be->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("goto-first-nonblank"))) { selset_goto_first_nonblank(&w->sels, &be->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("prev-paragraph")))      { for (size_t i = 0; i < n; i++) selset_move_paragraph(&w->sels, &be->buf, -1, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("next-paragraph")))      { for (size_t i = 0; i < n; i++) selset_move_paragraph(&w->sels, &be->buf,  1, sticky, ed->tab_width); return true; }

    /* Location jump (`gf` and `Enter` in output buffers) */
    if (str8_eq(action, STR8_LIT("goto-location"))) {
        size_t cur = sel_cursor_start(&be->buf, selset_primary(&w->sels));
        size_t line = 0, col_bytes = 0;
        buf_byte_to_line_col(&be->buf, cur, &line, &col_bytes);
        StrBuf lsb;
        sb_init(&lsb);
        buf_get_line(&be->buf, line, &lsb);
        MoriLocation loc;
        bool parsed = mori_parse_location(sb_as_str8(&lsb), col_bytes, &loc);
        sb_free(&lsb);
        if (parsed) {
            editor_open_location(ed, loc.path, loc.line, loc.col, be->output_buf);
        } else {
            set_status(ed, false, "no file location under cursor");
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("output-jump"))) {
        if (be->output_buf) {
            size_t cur = sel_cursor_start(&be->buf, selset_primary(&w->sels));
            size_t line = 0;
            buf_byte_to_line_col(&be->buf, cur, &line, NULL);
            if (!jump_to_output_line(ed, be, line, true)) {
                set_status(ed, false, "no valid file:line on line %zu", line + 1);
            }
        } else {
            selset_move_line(&w->sels, &be->buf, 1, sticky, ed->tab_width);
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("loc-next"))) { step_output_location(ed,  1); return true; }
    if (str8_eq(action, STR8_LIT("loc-prev"))) { step_output_location(ed, -1); return true; }

    /* Buffers & pickers */
    if (str8_eq(action, STR8_LIT("buffer-next")))    { cycle_buffer(ed,  1); return true; }
    if (str8_eq(action, STR8_LIT("buffer-prev")))    { cycle_buffer(ed, -1); return true; }
    if (str8_eq(action, STR8_LIT("buffer-close")))   { close_active_buffer(ed, false); return true; }
    if (str8_eq(action, STR8_LIT("buffer-pin"))) {
        be->pinned = !be->pinned;
        set_status(ed, false, "%s %s", be->pinned ? "pinned" : "unpinned",
                   be->name ? be->name : "[unnamed]");
        return true;
    }
    if (str8_eq(action, STR8_LIT("picker-buffers"))) { open_buffer_picker(ed); return true; }
    if (str8_eq(action, STR8_LIT("picker-files")))   { open_file_picker(ed); return true; }

    /* Window splits & directional focus */
    if (str8_eq(action, STR8_LIT("split-vertical")))   { split_active_window(ed, MORI_SPLIT_VERTICAL); return true; }
    if (str8_eq(action, STR8_LIT("split-horizontal"))) { split_active_window(ed, MORI_SPLIT_HORIZONTAL); return true; }
    if (str8_eq(action, STR8_LIT("win-close")))        { close_active_window(ed); return true; }
    if (str8_eq(action, STR8_LIT("win-only")))         { close_other_windows(ed); return true; }
    if (str8_eq(action, STR8_LIT("win-left")))  { ed->active_win_id = layout_focus_dir(ed->windows, ed->win_count, ed->active_win_id, -1,  0); return true; }
    if (str8_eq(action, STR8_LIT("win-right"))) { ed->active_win_id = layout_focus_dir(ed->windows, ed->win_count, ed->active_win_id,  1,  0); return true; }
    if (str8_eq(action, STR8_LIT("win-up")))    { ed->active_win_id = layout_focus_dir(ed->windows, ed->win_count, ed->active_win_id,  0, -1); return true; }
    if (str8_eq(action, STR8_LIT("win-down")))  { ed->active_win_id = layout_focus_dir(ed->windows, ed->win_count, ed->active_win_id,  0,  1); return true; }
    if (str8_eq(action, STR8_LIT("win-next"))) {
        if (ed->win_count > 1) {
            size_t idx = 0;
            for (size_t i = 0; i < ed->win_count; i++) {
                if (ed->windows[i].id == ed->active_win_id) { idx = i; break; }
            }
            ed->active_win_id = ed->windows[(idx + 1) % ed->win_count].id;
        }
        return true;
    }

    /* Blank lines */
    if (str8_eq(action, STR8_LIT("add-blank-above"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        size_t cur = sel_cursor_start(&be->buf, selset_primary(&w->sels));
        size_t line = 0;
        buf_byte_to_line_col(&be->buf, cur, &line, NULL);
        size_t lstart = buf_line_start(&be->buf, line);
        MoriEditDelta d = buf_insert(&be->buf, lstart, "\n", 1);
        selset_apply_deltas(&w->sels, &be->buf, &d, 1);
        commit_active_state(ed);
        return true;
    }
    if (str8_eq(action, STR8_LIT("add-blank-below"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        size_t cur = sel_cursor_start(&be->buf, selset_primary(&w->sels));
        size_t line = 0;
        buf_byte_to_line_col(&be->buf, cur, &line, NULL);
        size_t lend = buf_line_end(&be->buf, line);
        buf_insert(&be->buf, lend, "\n", 1);
        commit_active_state(ed);
        return true;
    }

    /* Char-arg ops & match/surround */
    if (str8_eq(action, STR8_LIT("find-char-fwd")))   { ed->pending_charop = MORI_CHAROP_FIND_FWD; ed->pending_charop_count = n; set_status(ed, false, "find char:"); return true; }
    if (str8_eq(action, STR8_LIT("till-char-fwd")))   { ed->pending_charop = MORI_CHAROP_TILL_FWD; ed->pending_charop_count = n; set_status(ed, false, "till char:"); return true; }
    if (str8_eq(action, STR8_LIT("find-char-bwd")))   { ed->pending_charop = MORI_CHAROP_FIND_BWD; ed->pending_charop_count = n; set_status(ed, false, "find char backward:"); return true; }
    if (str8_eq(action, STR8_LIT("till-char-bwd")))   { ed->pending_charop = MORI_CHAROP_TILL_BWD; ed->pending_charop_count = n; set_status(ed, false, "till char backward:"); return true; }
    if (str8_eq(action, STR8_LIT("match-bracket"))) {
        if (!selset_match_bracket(&w->sels, &be->buf, sticky, ed->tab_width)) {
            set_status(ed, false, "no matching bracket");
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("select-inner")))    { ed->pending_charop = MORI_CHAROP_SEL_INNER; set_status(ed, false, "select inside ( [ { < \" ' ` :"); return true; }
    if (str8_eq(action, STR8_LIT("select-around")))   { ed->pending_charop = MORI_CHAROP_SEL_AROUND; set_status(ed, false, "select around ( [ { < \" ' ` :"); return true; }
    if (str8_eq(action, STR8_LIT("surround-add")))    { ed->pending_charop = MORI_CHAROP_SURROUND_ADD; set_status(ed, false, "surround add ( [ { < \" ' ` :"); return true; }
    if (str8_eq(action, STR8_LIT("surround-delete"))) { ed->pending_charop = MORI_CHAROP_SURROUND_DEL; set_status(ed, false, "surround delete ( [ { < \" ' ` :"); return true; }

    /* Mode & selection ops */
    if (str8_eq(action, STR8_LIT("toggle-select"))) {
        ed->mode = (ed->mode == MORI_MODE_SELECT) ? MORI_MODE_NORMAL : MORI_MODE_SELECT;
        return true;
    }
    if (str8_eq(action, STR8_LIT("normal-collapse"))) {
        ed->mode = MORI_MODE_NORMAL;
        selset_collapse(&w->sels, &be->buf);
        return true;
    }
    if (str8_eq(action, STR8_LIT("collapse-sel")))     { selset_collapse(&w->sels, &be->buf); return true; }
    if (str8_eq(action, STR8_LIT("flip-sel")))         { selset_flip(&w->sels); return true; }
    if (str8_eq(action, STR8_LIT("keep-primary")))     { selset_keep_primary(&w->sels); return true; }
    if (str8_eq(action, STR8_LIT("remove-primary")))   { selset_remove_primary(&w->sels); return true; }
    if (str8_eq(action, STR8_LIT("rotate-sel-next")))  { selset_rotate_primary(&w->sels,  ni); return true; }
    if (str8_eq(action, STR8_LIT("rotate-sel-prev")))  { selset_rotate_primary(&w->sels, -ni); return true; }
    if (str8_eq(action, STR8_LIT("select-all"))) {
        selset_reset_single(&w->sels, (MoriSel){ .start = 0, .end = buf_len(&be->buf) });
        return true;
    }
    if (str8_eq(action, STR8_LIT("copy-cursor-down"))) { for (size_t i = 0; i < n; i++) selset_copy_line(&w->sels, &be->buf,  1, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("copy-cursor-up")))   { for (size_t i = 0; i < n; i++) selset_copy_line(&w->sels, &be->buf, -1, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("split-lines")))      { selset_split_lines(&w->sels, &be->buf); return true; }

    /* Prompts & search */
    if (str8_eq(action, STR8_LIT("prompt-command")))    { enter_prompt(ed, MORI_PROMPT_COMMAND); return true; }
    if (str8_eq(action, STR8_LIT("prompt-search-fwd"))) { enter_prompt(ed, MORI_PROMPT_SEARCH_FWD); return true; }
    if (str8_eq(action, STR8_LIT("prompt-search-bwd"))) { enter_prompt(ed, MORI_PROMPT_SEARCH_BWD); return true; }
    if (str8_eq(action, STR8_LIT("prompt-select-re")))  { enter_prompt(ed, MORI_PROMPT_SELECT_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-split-re")))   { enter_prompt(ed, MORI_PROMPT_SPLIT_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-keep-re")))    { enter_prompt(ed, MORI_PROMPT_KEEP_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-drop-re")))    { enter_prompt(ed, MORI_PROMPT_DROP_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-grep")))         { enter_prompt(ed, MORI_PROMPT_GREP); return true; }
    if (str8_eq(action, STR8_LIT("prompt-shell")))        { enter_prompt(ed, MORI_PROMPT_SHELL); return true; }
    if (str8_eq(action, STR8_LIT("prompt-pipe-replace"))) { enter_prompt(ed, MORI_PROMPT_PIPE_REPLACE); return true; }
    if (str8_eq(action, STR8_LIT("prompt-pipe-before")))  { enter_prompt(ed, MORI_PROMPT_PIPE_BEFORE); return true; }
    if (str8_eq(action, STR8_LIT("prompt-pipe-after")))   { enter_prompt(ed, MORI_PROMPT_PIPE_AFTER); return true; }
    if (str8_eq(action, STR8_LIT("prompt-pipe-filter")))  { enter_prompt(ed, MORI_PROMPT_PIPE_FILTER); return true; }

    if (str8_eq(action, STR8_LIT("search-next"))) {
        if (!ed->last_search) set_status(ed, false, "no search pattern");
        else {
            bool ok = true;
            for (size_t i = 0; i < n && ok; i++) ok = selset_search_next(&w->sels, &be->buf, ed->last_search, true, sticky);
            if (!ok) set_status(ed, true, "not found: %s", sb_cstr(&ed->last_search_pat));
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("search-prev"))) {
        if (!ed->last_search) set_status(ed, false, "no search pattern");
        else {
            bool ok = true;
            for (size_t i = 0; i < n && ok; i++) ok = selset_search_next(&w->sels, &be->buf, ed->last_search, false, sticky);
            if (!ok) set_status(ed, true, "not found: %s", sb_cstr(&ed->last_search_pat));
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("search-selection"))) {
        MoriSel p = selset_primary(&w->sels);
        StrBuf sel_text;
        sb_init(&sel_text);
        buf_read_range_sb(&be->buf, p.start, p.end - p.start, &sel_text);
        if (sel_text.len > 0 && set_search_pattern(ed, sb_as_str8(&sel_text), MORI_RE_LITERAL)) {
            set_status(ed, false, "search: %s", sb_cstr(&sel_text));
        }
        sb_free(&sel_text);
        return true;
    }

    /* Insert & operators */
    if (str8_eq(action, STR8_LIT("insert-before"))) { enter_insert_mode(ed, false, false); return true; }
    if (str8_eq(action, STR8_LIT("insert-after")))  { enter_insert_mode(ed, true, false); return true; }
    if (str8_eq(action, STR8_LIT("insert-line-start"))) {
        selset_goto_first_nonblank(&w->sels, &be->buf, false, ed->tab_width);
        enter_insert_mode(ed, false, false);
        return true;
    }
    if (str8_eq(action, STR8_LIT("insert-line-end"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        for (size_t i = 0; i < w->sels.count; i++) {
            size_t cur = sel_cursor_start(&be->buf, w->sels.items[i]);
            size_t line = 0;
            buf_byte_to_line_col(&be->buf, cur, &line, NULL);
            size_t lend = buf_line_end(&be->buf, line);
            w->sels.items[i] = (MoriSel){ .start = lend, .end = lend };
        }
        ed->mode = MORI_MODE_INSERT;
        ed->insert_dirty = false;
        return true;
    }
    if (str8_eq(action, STR8_LIT("open-below"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        size_t cur = sel_cursor_start(&be->buf, selset_primary(&w->sels));
        size_t line = 0;
        buf_byte_to_line_col(&be->buf, cur, &line, NULL);
        size_t lend = buf_line_end(&be->buf, line);
        buf_insert(&be->buf, lend, "\n", 1);
        selset_reset_single(&w->sels, (MoriSel){ .start = lend + 1, .end = lend + 1 });
        ed->mode = MORI_MODE_INSERT;
        ed->insert_dirty = true;
        return true;
    }
    if (str8_eq(action, STR8_LIT("open-above"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        size_t cur = sel_cursor_start(&be->buf, selset_primary(&w->sels));
        size_t line = 0;
        buf_byte_to_line_col(&be->buf, cur, &line, NULL);
        size_t lstart = buf_line_start(&be->buf, line);
        buf_insert(&be->buf, lstart, "\n", 1);
        selset_reset_single(&w->sels, (MoriSel){ .start = lstart, .end = lstart });
        ed->mode = MORI_MODE_INSERT;
        ed->insert_dirty = true;
        return true;
    }

    if (str8_eq(action, STR8_LIT("yank"))) {
        yank_primary(ed);
        set_status(ed, false, ed->config.system_clipboard ? "yanked %zu bytes (+clipboard)" : "yanked %zu bytes",
                   ed->yank_reg.len);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("yank-clipboard"))) {
        MoriSel p = selset_primary(&w->sels);
        sb_clear(&ed->yank_reg);
        buf_read_range_sb(&be->buf, p.start, p.end - p.start, &ed->yank_reg);
        if (ed->yank_reg.len > 0 && clipboard_set(sb_as_str8(&ed->yank_reg), &ed->osc52_pending)) {
            set_status(ed, false, "copied %zu bytes to clipboard", ed->yank_reg.len);
        } else {
            set_status(ed, true, "clipboard copy unavailable");
        }
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("yank-clipboard-all"))) {
        selset_normalize(&w->sels, &be->buf);
        StrBuf joined, tmp;
        sb_init(&joined);
        sb_init(&tmp);
        for (size_t i = 0; i < w->sels.count; i++) {
            if (i > 0) sb_push_char(&joined, '\n');
            MoriSel s = w->sels.items[i];
            buf_read_range_sb(&be->buf, s.start, s.end - s.start, &tmp);
            sb_push_str8(&joined, sb_as_str8(&tmp));
        }
        sb_free(&tmp);
        sb_clear(&ed->yank_reg);
        sb_push_str8(&ed->yank_reg, sb_as_str8(&joined));
        if (joined.len > 0 && clipboard_set(sb_as_str8(&joined), &ed->osc52_pending)) {
            set_status(ed, false, "copied %zu sel(s) (%zu bytes) to clipboard", w->sels.count, joined.len);
        } else {
            set_status(ed, true, "clipboard copy unavailable");
        }
        sb_free(&joined);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("delete"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        yank_primary(ed);
        selset_delete(&w->sels, &be->buf, true);
        sync_other_windows_for_buf(ed, be->id, w->id);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("change"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        yank_primary(ed);
        selset_delete(&w->sels, &be->buf, false);
        enter_insert_mode(ed, false, true);
        return true;
    }
    if (str8_eq(action, STR8_LIT("paste-after")) || str8_eq(action, STR8_LIT("paste-before")) ||
        str8_eq(action, STR8_LIT("paste-clipboard"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        bool force_clip = str8_eq(action, STR8_LIT("paste-clipboard"));
        bool before = str8_eq(action, STR8_LIT("paste-before"));
        StrBuf clip_tmp;
        sb_init(&clip_tmp);
        Str8 text = resolve_paste_text(ed, force_clip, &clip_tmp);
        if (text.len > 0) {
            if (before) selset_insert_before(&w->sels, &be->buf, text.data, text.len, true);
            else        selset_insert_after(&w->sels, &be->buf, text.data, text.len, true);
            sync_other_windows_for_buf(ed, be->id, w->id);
        } else if (force_clip) {
            set_status(ed, false, "system clipboard is empty");
        }
        sb_free(&clip_tmp);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("replace-yank")) || str8_eq(action, STR8_LIT("replace-clipboard"))) {
        if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); return true; }
        bool force_clip = str8_eq(action, STR8_LIT("replace-clipboard"));
        StrBuf clip_tmp;
        sb_init(&clip_tmp);
        Str8 text = resolve_paste_text(ed, force_clip, &clip_tmp);
        selset_replace_all(&w->sels, &be->buf, text.data ? text.data : "", text.len, true);
        sync_other_windows_for_buf(ed, be->id, w->id);
        sb_free(&clip_tmp);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }

    if (str8_eq(action, STR8_LIT("undo"))) {
        size_t done = 0;
        for (size_t i = 0; i < n; i++) {
            const uint8_t *meta = NULL;
            size_t mlen = 0;
            if (!buf_undo(&be->buf, &meta, &mlen)) break;
            if (!selset_deserialize(&w->sels, meta, mlen)) selset_normalize(&w->sels, &be->buf);
            done++;
        }
        if (done > 0) {
            sync_other_windows_for_buf(ed, be->id, w->id);
            set_status(ed, false, done == 1 ? "undid change" : "undid %zu changes", done);
        } else {
            set_status(ed, false, "already at oldest change");
        }
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("redo"))) {
        size_t done = 0;
        for (size_t i = 0; i < n; i++) {
            const uint8_t *meta = NULL;
            size_t mlen = 0;
            if (!buf_redo(&be->buf, &meta, &mlen)) break;
            if (!selset_deserialize(&w->sels, meta, mlen)) selset_normalize(&w->sels, &be->buf);
            done++;
        }
        if (done > 0) {
            sync_other_windows_for_buf(ed, be->id, w->id);
            set_status(ed, false, done == 1 ? "redid change" : "redid %zu changes", done);
        } else {
            set_status(ed, false, "already at newest change");
        }
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("save")))   { editor_exec_command(ed, STR8_LIT("w")); return true; }
    if (str8_eq(action, STR8_LIT("quit")))   { editor_exec_command(ed, STR8_LIT("q")); return true; }
    if (str8_eq(action, STR8_LIT("reload"))) { editor_exec_command(ed, STR8_LIT("reload")); return true; }

    return false;
}

/* =========================================================================
 * Prompt, Insert, CharOp & Normal Key Handlers
 * ========================================================================= */

static void execute_prompt_submit(MoriEditor *ed, MoriPromptKind kind, Str8 input) {
    if (kind == MORI_PROMPT_COMMAND) {
        editor_exec_command(ed, input);
        return;
    }
    if (input.len == 0) return;

    if (kind == MORI_PROMPT_GREP) {
        StrBuf gcmd;
        sb_init(&gcmd);
        sb_push_fmt(&gcmd, "grep %.*s", (int)input.len, input.data);
        editor_exec_command(ed, sb_as_str8(&gcmd));
        sb_free(&gcmd);
        return;
    }
    if (kind == MORI_PROMPT_SHELL) {
        StrBuf scmd;
        sb_init(&scmd);
        sb_push_str8(&scmd, input);
        run_shell_to_output(ed, "*cmd*", sb_cstr(&scmd));
        sb_free(&scmd);
        return;
    }

    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;

    /* Unix selection piping: |, !, Alt-!, $ */
    if (kind == MORI_PROMPT_PIPE_REPLACE || kind == MORI_PROMPT_PIPE_BEFORE ||
        kind == MORI_PROMPT_PIPE_AFTER || kind == MORI_PROMPT_PIPE_FILTER) {
        StrBuf cmd_sb;
        sb_init(&cmd_sb);
        sb_push_str8(&cmd_sb, input);
        const char *sh = sb_cstr(&cmd_sb);

        if (kind == MORI_PROMPT_PIPE_FILTER) {
            selset_normalize(&w->sels, &be->buf);
            MoriSelSet kept;
            memset(&kept, 0, sizeof(kept));
            StrBuf sel_in, out_sb, err_sb;
            sb_init(&sel_in); sb_init(&out_sb); sb_init(&err_sb);
            size_t new_pri = 0;

            for (size_t i = 0; i < w->sels.count; i++) {
                MoriSel s = w->sels.items[i];
                buf_read_range_sb(&be->buf, s.start, s.end - s.start, &sel_in);
                int code = -1;
                if (mori_pipe_run(sh, sb_as_str8(&sel_in), &out_sb, &err_sb, &code) && code == 0) {
                    if (i == w->sels.primary) new_pri = kept.count;
                    selset_push(&kept, s);
                }
            }
            sb_free(&sel_in); sb_free(&out_sb); sb_free(&err_sb);
            sb_free(&cmd_sb);

            if (kept.count > 0) {
                selset_free(&w->sels);
                w->sels = kept;
                w->sels.primary = new_pri < kept.count ? new_pri : 0;
                selset_normalize(&w->sels, &be->buf);
                set_status(ed, false, "kept %zu selections", w->sels.count);
            } else {
                selset_free(&kept);
                set_status(ed, true, "pipe filter matched 0 selections");
            }
            return;
        }

        if (be->buf.readonly) {
            set_status(ed, true, "buffer is read-only");
            sb_free(&cmd_sb);
            return;
        }

        if (kind == MORI_PROMPT_PIPE_BEFORE || kind == MORI_PROMPT_PIPE_AFTER) {
            StrBuf out_sb, err_sb;
            sb_init(&out_sb); sb_init(&err_sb);
            int code = -1;
            bool spawned = mori_pipe_run(sh, STR8_EMPTY, &out_sb, &err_sb, &code);
            if (!spawned || code != 0) {
                set_status(ed, true, "pipe failed (exit %d): %s", code, sb_cstr(&err_sb));
            } else if (out_sb.len > 0) {
                if (kind == MORI_PROMPT_PIPE_BEFORE) {
                    selset_insert_before(&w->sels, &be->buf, out_sb.data, out_sb.len, true);
                } else {
                    selset_insert_after(&w->sels, &be->buf, out_sb.data, out_sb.len, true);
                }
                sync_other_windows_for_buf(ed, be->id, w->id);
                set_status(ed, false, "inserted %zu bytes", out_sb.len);
            }
            sb_free(&out_sb); sb_free(&err_sb);
            sb_free(&cmd_sb);
            return;
        }

        /* MORI_PROMPT_PIPE_REPLACE (`|`): pipe each selection independently and replace atomically */
        selset_normalize(&w->sels, &be->buf);
        size_t n = w->sels.count;
        StrBuf *outputs = mori_xcalloc(n, sizeof(StrBuf));
        Str8 *slices = mori_xcalloc(n, sizeof(Str8));
        StrBuf sel_in, err_sb;
        sb_init(&sel_in); sb_init(&err_sb);

        bool all_ok = true;
        int fail_code = 0;
        for (size_t i = 0; i < n; i++) {
            sb_init(&outputs[i]);
            MoriSel s = w->sels.items[i];
            buf_read_range_sb(&be->buf, s.start, s.end - s.start, &sel_in);
            int code = -1;
            if (!mori_pipe_run(sh, sb_as_str8(&sel_in), &outputs[i], &err_sb, &code) || code != 0) {
                all_ok = false;
                fail_code = code;
                break;
            }
            slices[i] = sb_as_str8(&outputs[i]);
        }

        if (all_ok) {
            selset_replace_each(&w->sels, &be->buf, slices, n, true);
            sync_other_windows_for_buf(ed, be->id, w->id);
            set_status(ed, false, "piped %zu selection(s)", n);
        } else {
            set_status(ed, true, "pipe failed (exit %d): %s", fail_code, sb_cstr(&err_sb));
        }

        for (size_t i = 0; i < n; i++) sb_free(&outputs[i]);
        free(outputs);
        free(slices);
        sb_free(&sel_in);
        sb_free(&err_sb);
        sb_free(&cmd_sb);
        return;
    }

    if (kind == MORI_PROMPT_SEARCH_FWD || kind == MORI_PROMPT_SEARCH_BWD) {
        if (!set_search_pattern(ed, input, MORI_RE_NONE)) return;
        bool fwd = (kind == MORI_PROMPT_SEARCH_FWD);
        if (!selset_search_next(&w->sels, &be->buf, ed->last_search, fwd, false)) {
            set_status(ed, true, "not found: %.*s", (int)input.len, input.data);
        }
        return;
    }

    StrBuf err;
    sb_init(&err);
    MoriRegex *re = regex_compile(input.data, input.len, MORI_RE_NONE, &err);
    if (!re) {
        set_status(ed, true, "%s", sb_cstr(&err));
        sb_free(&err);
        return;
    }
    sb_free(&err);

    bool ok = false;
    if (kind == MORI_PROMPT_SELECT_REGEX) {
        ok = selset_select_regex(&w->sels, &be->buf, re);
        set_status(ed, !ok, ok ? "selected %zu matches" : "no matches inside selections", w->sels.count);
    } else if (kind == MORI_PROMPT_SPLIT_REGEX) {
        ok = selset_split_regex(&w->sels, &be->buf, re);
        set_status(ed, !ok, ok ? "split into %zu selections" : "nothing to split", w->sels.count);
    } else if (kind == MORI_PROMPT_KEEP_REGEX) {
        ok = selset_filter_regex(&w->sels, &be->buf, re, true);
        set_status(ed, !ok, ok ? "kept %zu selections" : "no matching selections", w->sels.count);
    } else if (kind == MORI_PROMPT_DROP_REGEX) {
        ok = selset_filter_regex(&w->sels, &be->buf, re, false);
        set_status(ed, !ok, ok ? "kept %zu non-matching selections" : "all selections dropped", w->sels.count);
    }
    regex_free(re);
}

static void handle_prompt_key(MoriEditor *ed, MoriKey k) {
    if (k.code == MORI_KEY_ESC ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c')) {
        ed->mode = MORI_MODE_NORMAL;
        ed->prompt_kind = MORI_PROMPT_NONE;
        sb_clear(&ed->prompt_buf);
        return;
    }
    if (k.code == MORI_KEY_ENTER) {
        MoriPromptKind kind = ed->prompt_kind;
        StrBuf copy;
        sb_init(&copy);
        sb_push_str8(&copy, sb_as_str8(&ed->prompt_buf));
        sb_clear(&ed->prompt_buf);
        ed->mode = MORI_MODE_NORMAL;
        ed->prompt_kind = MORI_PROMPT_NONE;
        execute_prompt_submit(ed, kind, sb_as_str8(&copy));
        sb_free(&copy);
        return;
    }
    if (k.code == MORI_KEY_BACKSPACE) {
        if (ed->prompt_buf.len == 0) {
            ed->mode = MORI_MODE_NORMAL;
            ed->prompt_kind = MORI_PROMPT_NONE;
            return;
        }
        size_t prev = mori_utf8_prev_grapheme(ed->prompt_buf.data, ed->prompt_buf.len, ed->prompt_buf.len);
        ed->prompt_buf.len = prev;
        ed->prompt_buf.data[prev] = '\0';
        return;
    }
    if (k.code == MORI_KEY_CHAR && !(k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        char utf8[4];
        size_t n = mori_utf8_encode(k.cp, utf8);
        sb_push_bytes(&ed->prompt_buf, utf8, n);
    }
}

static void handle_insert_key(MoriEditor *ed, MoriKey k) {
    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be) return;

    if (k.code == MORI_KEY_ESC ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c')) {
        exit_insert_mode(ed);
        return;
    }
    if (k.code == MORI_KEY_ENTER)     { insert_bytes_at_carets(ed, "\n", 1); return; }
    if (k.code == MORI_KEY_TAB)       { insert_bytes_at_carets(ed, "\t", 1); return; }
    if (k.code == MORI_KEY_BACKSPACE) { insert_backspace(ed); return; }
    if (k.code == MORI_KEY_DELETE)    { insert_delete_forward(ed); return; }
    if (k.code == MORI_KEY_LEFT) {
        for (size_t i = 0; i < w->sels.count; i++) {
            size_t p = buf_prev_grapheme(&be->buf, w->sels.items[i].start);
            w->sels.items[i].start = p;
            w->sels.items[i].end = p;
        }
        return;
    }
    if (k.code == MORI_KEY_RIGHT) {
        for (size_t i = 0; i < w->sels.count; i++) {
            size_t p = buf_next_grapheme(&be->buf, w->sels.items[i].start);
            w->sels.items[i].start = p;
            w->sels.items[i].end = p;
        }
        return;
    }
    if (k.code == MORI_KEY_CHAR && !(k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        char utf8[4];
        size_t n = mori_utf8_encode(k.cp, utf8);
        insert_bytes_at_carets(ed, utf8, n);
    }
}

static void handle_charop_key(MoriEditor *ed, MoriKey k) {
    MoriCharOp op = ed->pending_charop;
    size_t repeat = ed->pending_charop_count > 0 ? ed->pending_charop_count : 1;
    ed->pending_charop = MORI_CHAROP_NONE;
    ed->pending_charop_count = 0;
    set_status(ed, false, "");

    MoriWindow *w = editor_active_window(ed);
    MoriBufferEntry *be = editor_active_buffer(ed);
    if (!w || !be || k.code != MORI_KEY_CHAR || (k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        return;
    }

    bool sticky = (ed->mode == MORI_MODE_SELECT);
    char ch = (k.cp < 128) ? (char)k.cp : 0;

    switch (op) {
        case MORI_CHAROP_FIND_FWD:
            for (size_t i = 0; i < repeat; i++)
                selset_find_char(&w->sels, &be->buf, k.cp, true,  false, sticky || i > 0, ed->tab_width);
            break;
        case MORI_CHAROP_TILL_FWD:
            for (size_t i = 0; i < repeat; i++)
                selset_find_char(&w->sels, &be->buf, k.cp, true,  true,  sticky || i > 0, ed->tab_width);
            break;
        case MORI_CHAROP_FIND_BWD:
            for (size_t i = 0; i < repeat; i++)
                selset_find_char(&w->sels, &be->buf, k.cp, false, false, sticky || i > 0, ed->tab_width);
            break;
        case MORI_CHAROP_TILL_BWD:
            for (size_t i = 0; i < repeat; i++)
                selset_find_char(&w->sels, &be->buf, k.cp, false, true,  sticky || i > 0, ed->tab_width);
            break;
        case MORI_CHAROP_SEL_INNER:
            if (!ch || !selset_select_delim(&w->sels, &be->buf, ch, true))
                set_status(ed, false, "no enclosing delimiter '%c'", ch ? ch : '?');
            break;
        case MORI_CHAROP_SEL_AROUND:
            if (!ch || !selset_select_delim(&w->sels, &be->buf, ch, false))
                set_status(ed, false, "no enclosing delimiter '%c'", ch ? ch : '?');
            break;
        case MORI_CHAROP_SURROUND_ADD:
            if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); break; }
            if (ch) {
                selset_surround_add(&w->sels, &be->buf, ch, true);
                sync_other_windows_for_buf(ed, be->id, w->id);
            }
            break;
        case MORI_CHAROP_SURROUND_DEL:
            if (be->buf.readonly) { set_status(ed, true, "buffer is read-only"); break; }
            if (!ch || !selset_surround_delete(&w->sels, &be->buf, ch, true))
                set_status(ed, false, "no surrounding delimiter '%c'", ch ? ch : '?');
            else
                sync_other_windows_for_buf(ed, be->id, w->id);
            break;
        default:
            break;
    }
}

static void handle_normal_or_select_key(MoriEditor *ed, MoriKey k) {
    if (ed->pending_charop != MORI_CHAROP_NONE) {
        handle_charop_key(ed, k);
        return;
    }
    set_status(ed, false, "");

    /* Escape cancels any pending prefix or numeric count immediately. */
    if ((ed->pending_node || ed->count_prefix > 0) &&
        (k.code == MORI_KEY_ESC ||
         (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c'))) {
        ed->pending_node = NULL;
        ed->count_prefix = 0;
        return;
    }

    /* Numeric count prefix accumulation (e.g. 20j, 15k, 3w, 4x, 20gg, 2f,) */
    if (!ed->pending_node && k.code == MORI_KEY_CHAR &&
        !(k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT | MORI_MOD_SUPER))) {
        if ((k.cp >= '1' && k.cp <= '9') || (k.cp == '0' && ed->count_prefix > 0)) {
            size_t digit = (size_t)(k.cp - '0');
            if (ed->count_prefix < 100000) {
                ed->count_prefix = ed->count_prefix * 10 + digit;
            }
            return;
        }
    }

    const MoriKeyNode *cur = ed->pending_node ? ed->pending_node : ed->keymap.root;
    const MoriKeyNode *next = keymap_step(cur, k);

    if (!next) {
        if (ed->pending_node) {
            StrBuf kfmt;
            sb_init(&kfmt);
            keymap_format_key(k, &kfmt);
            set_status(ed, false, "unmapped: %s %s",
                       ed->pending_node->label ? ed->pending_node->label : "",
                       sb_cstr(&kfmt));
            sb_free(&kfmt);
            ed->pending_node = NULL;
        }
        ed->count_prefix = 0;
        return;
    }

    if (next->child_count > 0) {
        /* Preserve count_prefix across prefix keys (e.g. 20gg, 3]p). */
        ed->pending_node = next;
        return;
    }

    size_t cnt = ed->count_prefix;
    bool has_cnt = (cnt > 0);
    ed->pending_node = NULL;
    ed->count_prefix = 0;
    if (next->action) {
        editor_exec_action_n(ed, str8_from_cstr(next->action), cnt, has_cnt);
    }
}

/* =========================================================================
 * Public Lifecycle, File Open & Event Dispatch
 * ========================================================================= */

bool editor_reload_config(MoriEditor *ed) {
    config_init_defaults(&ed->config);
    keymap_free(&ed->keymap);
    keymap_init(&ed->keymap);
    keymap_load_defaults(&ed->keymap);
    ed->pending_node = NULL;

    syntax_registry_free(&ed->syntax_reg);
    syntax_registry_init(&ed->syntax_reg);
    syntax_registry_load_builtins(&ed->syntax_reg);

    StrBuf err;
    sb_init(&err);
    (void)config_load_user(&ed->config, &ed->keymap, &ed->syntax_reg, &err);
    ed->tab_width = ed->config.tab_width;

    for (size_t i = 0; i < ed->buf_count; i++) {
        MoriBufferEntry *be = &ed->buffers[i];
        be->syntax = be->buf.scratch ? NULL : syntax_detect_for_path(&ed->syntax_reg, be->name);
        syntax_cache_invalidate(&be->syn_cache);
    }

    bool ok = (err.len == 0);
    if (!ok) {
        set_status(ed, true, "%s", sb_cstr(&err));
    }
    sb_free(&err);
    ed->needs_render = true;
    return ok;
}

void editor_init(MoriEditor *ed, uint16_t rows, uint16_t cols) {
    memset(ed, 0, sizeof(*ed));
    config_init_defaults(&ed->config);
    syntax_registry_init(&ed->syntax_reg);
    syntax_registry_load_builtins(&ed->syntax_reg);
    keymap_init(&ed->keymap);
    keymap_load_defaults(&ed->keymap);
    picker_init(&ed->picker);
    ed->mode = MORI_MODE_NORMAL;
    ed->tab_width = ed->config.tab_width;
    ed->view_rows = rows ? rows : 24;
    ed->view_cols = cols ? cols : 80;
    sb_init(&ed->prompt_buf);
    sb_init(&ed->last_search_pat);
    sb_init(&ed->yank_reg);
    sb_init(&ed->osc52_pending);
    sb_init(&ed->status_msg);

    MoriBufferEntry *scratch = create_buffer_entry(ed, "*scratch*", true, false);
    MoriWindow *win = create_window(ed, scratch->id);
    ed->layout = layout_new_leaf(win->id);
    ed->active_win_id = win->id;

    (void)editor_reload_config(ed);
    ed->running = true;
    ed->needs_render = true;
}

void editor_free(MoriEditor *ed) {
    for (size_t i = 0; i < ed->buf_count; i++) {
        buf_free(&ed->buffers[i].buf);
        syntax_cache_free(&ed->buffers[i].syn_cache);
        free(ed->buffers[i].name);
    }
    free(ed->buffers);
    for (size_t i = 0; i < ed->win_count; i++) {
        selset_free(&ed->windows[i].sels);
    }
    free(ed->windows);
    layout_free(ed->layout);
    keymap_free(&ed->keymap);
    syntax_registry_free(&ed->syntax_reg);
    picker_free(&ed->picker);
    regex_free(ed->last_search);
    sb_free(&ed->prompt_buf);
    sb_free(&ed->last_search_pat);
    sb_free(&ed->yank_reg);
    sb_free(&ed->osc52_pending);
    sb_free(&ed->status_msg);
    memset(ed, 0, sizeof(*ed));
}

bool editor_open_file(MoriEditor *ed, const char *path) {
    return editor_open_location(ed, path, 0, 0, false);
}

bool editor_open_location(MoriEditor *ed, const char *path, size_t line_1based,
                          size_t col_1based, bool prefer_other_window) {
    if (!path || !path[0]) return false;

    /* Pick target window */
    if (prefer_other_window) {
        uint32_t other = layout_other_window(ed->windows, ed->win_count, ed->active_win_id);
        if (other != 0) {
            ed->active_win_id = other;
        } else {
            split_active_window(ed, MORI_SPLIT_VERTICAL);
        }
    }

    MoriBufferEntry *existing = find_buffer_by_name(ed, path);
    MoriBufferEntry *target = existing;

    if (!target) {
        /* Reuse the initial untouched empty *scratch* buffer if it's the only buffer. */
        if (ed->buf_count == 1 && ed->buffers[0].buf.scratch &&
            !ed->buffers[0].output_buf && buf_len(&ed->buffers[0].buf) == 0 &&
            !buf_is_dirty(&ed->buffers[0].buf)) {
            target = &ed->buffers[0];
        } else {
            target = create_buffer_entry(ed, path, false, false);
        }

        StrBuf err;
        sb_init(&err);
        bool ok = buf_load_file(&target->buf, path, &err);
        if (!ok) {
            set_status(ed, true, "%s", sb_cstr(&err));
            sb_free(&err);
            return false;
        }
        sb_free(&err);
        target->buf.scratch = false;
        target->output_buf = false;
        free(target->name);
        target->name = dup_cstr(path);
        target->syntax = syntax_detect_for_path(&ed->syntax_reg, path);
        syntax_cache_invalidate(&target->syn_cache);
    }

    uint32_t bid = target->id;
    MoriWindow *w = editor_active_window(ed);
    switch_window_to_buffer(ed, w, bid);

    if (line_1based > 0) {
        MoriBufferEntry *be = editor_find_buffer(ed, bid);
        size_t lidx = line_1based - 1;
        selset_goto_line(&w->sels, &be->buf, lidx, false, ed->tab_width);
        if (col_1based > 1) {
            selset_move_char(&w->sels, &be->buf, (int)(col_1based - 1), false, ed->tab_width);
        }
    }

    ed->mode = MORI_MODE_NORMAL;
    ed->pending_node = NULL;
    ed->pending_charop = MORI_CHAROP_NONE;
    ed->needs_render = true;
    MoriBufferEntry *be = editor_find_buffer(ed, bid);
    emit_event(ed, "buf-open", bid, be && be->name ? be->name : path);
    set_status(ed, false, "opened %s (%zu lines)", path, buf_line_count(&be->buf));
    return true;
}

void editor_handle_event(MoriEditor *ed, const MoriEvent *ev) {
    if (!ev) return;
    switch (ev->kind) {
        case MORI_EV_RESIZE:
            ed->view_rows = ev->rows ? ev->rows : 24;
            ed->view_cols = ev->cols ? ev->cols : 80;
            ed->needs_render = true;
            break;
        case MORI_EV_EOF:
            ed->running = false;
            break;
        case MORI_EV_PASTE:
            if (ev->paste.len > 0) {
                if (ed->mode == MORI_MODE_INSERT) {
                    insert_bytes_at_carets(ed, ev->paste.data, ev->paste.len);
                } else if (ed->mode == MORI_MODE_PROMPT) {
                    sb_push_str8(&ed->prompt_buf, ev->paste);
                } else if (ed->mode == MORI_MODE_PICKER) {
                    sb_push_str8(&ed->picker.query, ev->paste);
                    picker_refilter(&ed->picker);
                } else {
                    MoriWindow *w = editor_active_window(ed);
                    MoriBufferEntry *be = editor_active_buffer(ed);
                    if (w && be && !be->buf.readonly) {
                        selset_insert_before(&w->sels, &be->buf, ev->paste.data, ev->paste.len, true);
                        sync_other_windows_for_buf(ed, be->id, w->id);
                    }
                }
                ed->needs_render = true;
            }
            break;
        case MORI_EV_KEY:
            if (ed->mode == MORI_MODE_PICKER) {
                handle_picker_key(ed, ev->key);
            } else if (ed->mode == MORI_MODE_PROMPT) {
                handle_prompt_key(ed, ev->key);
            } else if (ed->mode == MORI_MODE_INSERT) {
                handle_insert_key(ed, ev->key);
            } else {
                handle_normal_or_select_key(ed, ev->key);
            }
            ed->needs_render = true;
            break;
        default:
            break;
    }
}

/* =========================================================================
 * Multi-Window Rendering, Which-Key Popup & Picker Overlay
 * ========================================================================= */

static uint16_t gutter_width_for_lines(size_t nlines) {
    uint16_t digits = 1;
    size_t n = nlines;
    while (n >= 10) { n /= 10; digits++; }
    if (digits < 3) digits = 3;
    return (uint16_t)(digits + 2);
}

static size_t compute_line_display_col(MoriBuf *buf, size_t line, size_t byte_off, uint32_t tab_width) {
    size_t lstart = buf_line_start(buf, line);
    if (byte_off <= lstart) return 0;
    StrBuf prefix;
    sb_init(&prefix);
    buf_read_range_sb(buf, lstart, byte_off - lstart, &prefix);
    uint32_t col = 0;
    size_t pos = 0;
    while (pos < prefix.len) {
        size_t next = mori_utf8_next_grapheme(prefix.data, prefix.len, pos);
        col += mori_utf8_grapheme_width(prefix.data + pos, next - pos, tab_width, col);
        pos = next;
    }
    sb_free(&prefix);
    return (size_t)col;
}

static bool byte_in_win_selection(const MoriWindow *w, const MoriBuf *buf, bool is_insert,
                                  size_t byte_off, bool *is_primary_cursor, bool *is_secondary_cursor) {
    *is_primary_cursor = false;
    *is_secondary_cursor = false;
    bool in_sel = false;

    for (size_t i = 0; i < w->sels.count; i++) {
        MoriSel s = w->sels.items[i];
        if (is_insert) {
            if (byte_off == s.start) {
                if (i == w->sels.primary) *is_primary_cursor = true;
                else *is_secondary_cursor = true;
            }
            continue;
        }
        size_t cs = sel_cursor_start(buf, s);
        size_t ce = sel_cursor_end(buf, s);
        if ((cs == ce && byte_off == cs) || (byte_off >= cs && byte_off < ce)) {
            if (i == w->sels.primary) *is_primary_cursor = true;
            else *is_secondary_cursor = true;
            in_sel = true;
        } else if (byte_off >= s.start && byte_off < s.end) {
            in_sel = true;
        }
    }
    return in_sel;
}

static void render_which_key(const MoriEditor *ed, MoriGrid *grid) {
    const MoriKeyNode *node = ed->pending_node;
    if (!node || node->child_count == 0) return;

    uint16_t rows = grid->rows;
    uint16_t cols = grid->cols;
    if (rows < 6 || cols < 26) return;

    const MoriTheme *th = &ed->config.theme;
    bool hc = ed->config.high_contrast;

    MoriStyle st_pop    = { .fg = th->popup_fg,     .bg = th->popup_bg, .attr = 0 };
    MoriStyle st_border = { .fg = th->popup_border, .bg = th->popup_bg, .attr = hc ? MORI_ATTR_BOLD : 0 };
    MoriStyle st_title  = { .fg = th->popup_title,  .bg = th->popup_bg, .attr = MORI_ATTR_BOLD };
    MoriStyle st_key    = { .fg = th->popup_key,    .bg = th->popup_bg, .attr = MORI_ATTR_BOLD };
    MoriStyle st_group  = { .fg = th->popup_group,  .bg = th->popup_bg, .attr = MORI_ATTR_BOLD };

    size_t count = node->child_count;
    size_t num_cols = (count > 5 && cols >= 56) ? 2 : 1;
    size_t entry_rows = (count + num_cols - 1) / num_cols;
    uint16_t max_entry_rows = rows > 6 ? (uint16_t)(rows - 5) : 2;
    if (entry_rows > max_entry_rows) entry_rows = max_entry_rows;

    uint16_t col_w = 24;
    uint16_t box_w = (uint16_t)(num_cols * col_w + 4);
    if (box_w > cols - 2) box_w = (uint16_t)(cols - 2);
    uint16_t box_h = (uint16_t)(entry_rows + 2);

    uint16_t top = (uint16_t)(rows - 2 - box_h);
    uint16_t left = (uint16_t)(cols - box_w - 1);

    const char *tl = hc ? "┏" : "╭";
    const char *tr = hc ? "┓" : "╮";
    const char *bl = hc ? "┗" : "╰";
    const char *br = hc ? "┛" : "╯";
    const char *hz = hc ? "━" : "─";
    const char *vt = hc ? "┃" : "│";

    grid_fill_rect(grid, top, left, box_h, box_w, st_pop);
    grid_put_grapheme(grid, top, left, tl, 3, 1, st_border);
    grid_put_grapheme(grid, top, (uint16_t)(left + box_w - 1), tr, 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), left, bl, 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), (uint16_t)(left + box_w - 1), br, 3, 1, st_border);

    for (uint16_t x = 1; x + 1 < box_w; x++) {
        grid_put_grapheme(grid, top, (uint16_t)(left + x), hz, 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), (uint16_t)(left + x), hz, 3, 1, st_border);
    }
    for (uint16_t y = 1; y + 1 < box_h; y++) {
        grid_put_grapheme(grid, (uint16_t)(top + y), left, vt, 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + y), (uint16_t)(left + box_w - 1), vt, 3, 1, st_border);
    }

    if (node->label) {
        StrBuf title;
        sb_init(&title);
        sb_push_fmt(&title, " %s ", node->label);
        grid_put_str(grid, top, (uint16_t)(left + 2), (uint16_t)(box_w - 4), sb_as_str8(&title), st_title);
        sb_free(&title);
    }

    StrBuf kfmt;
    sb_init(&kfmt);
    for (size_t i = 0; i < count; i++) {
        size_t r = i % entry_rows;
        size_t c = i / entry_rows;
        if (c >= num_cols) break;

        const MoriKeyNode *ch = node->children[i];
        sb_clear(&kfmt);
        keymap_format_key(ch->key, &kfmt);

        uint16_t x = (uint16_t)(left + 2 + c * col_w);
        uint16_t y = (uint16_t)(top + 1 + r);
        grid_put_str(grid, y, x, 6, sb_as_str8(&kfmt), st_key);

        const char *desc = ch->label ? ch->label : (ch->action ? ch->action : "");
        if (ch->child_count > 0) {
            StrBuf grp;
            sb_init(&grp);
            sb_push_fmt(&grp, "+%s", desc);
            grid_put_str(grid, y, (uint16_t)(x + 6), (uint16_t)(col_w - 7), sb_as_str8(&grp), st_group);
            sb_free(&grp);
        } else {
            grid_put_str(grid, y, (uint16_t)(x + 6), (uint16_t)(col_w - 7), str8_from_cstr(desc), st_pop);
        }
    }
    sb_free(&kfmt);
}

static const char *prompt_prefix(MoriPromptKind kind) {
    switch (kind) {
        case MORI_PROMPT_COMMAND:      return ":";
        case MORI_PROMPT_SEARCH_FWD:   return "/";
        case MORI_PROMPT_SEARCH_BWD:   return "?";
        case MORI_PROMPT_SELECT_REGEX: return "select: ";
        case MORI_PROMPT_SPLIT_REGEX:  return "split: ";
        case MORI_PROMPT_KEEP_REGEX:   return "keep: ";
        case MORI_PROMPT_DROP_REGEX:   return "drop: ";
        case MORI_PROMPT_GREP:         return "grep: ";
        case MORI_PROMPT_SHELL:        return "! ";
        case MORI_PROMPT_PIPE_REPLACE: return "| ";
        case MORI_PROMPT_PIPE_BEFORE:  return "! ";
        case MORI_PROMPT_PIPE_AFTER:   return "A-! ";
        case MORI_PROMPT_PIPE_FILTER:  return "$ ";
        default:                       return ":";
    }
}

static void render_window(MoriEditor *ed, MoriWindow *w, MoriGrid *grid,
                          bool is_active, bool show_mini_status,
                          uint16_t *out_cur_r, uint16_t *out_cur_c) {
    MoriBufferEntry *be = editor_find_buffer(ed, w->buf_id);
    if (!be || w->rows == 0 || w->cols == 0) return;

    const MoriTheme *th = &ed->config.theme;
    bool hc = ed->config.high_contrast;
    MoriColor bg_main     = th->bg;
    MoriColor bg_curline  = th->bg_curline;
    MoriColor fg_main     = th->fg;
    MoriColor fg_muted    = th->gutter;
    MoriColor fg_cur_num  = th->gutter_cur;
    MoriColor bg_sel      = th->sel_bg;
    MoriColor bg_cur_pri  = is_active ? th->cursor_pri : th->cursor_inactive;
    MoriColor bg_cur_sec  = th->cursor_sec;

    MoriStyle st_base    = { .fg = fg_main,       .bg = bg_main,    .attr = 0 };
    MoriStyle st_curline = { .fg = fg_main,       .bg = bg_curline, .attr = 0 };
    MoriStyle st_gutter  = { .fg = fg_muted,      .bg = bg_main,    .attr = 0 };
    MoriStyle st_gut_cur = { .fg = fg_cur_num,    .bg = bg_curline, .attr = MORI_ATTR_BOLD };
    MoriStyle st_tilde   = { .fg = fg_muted,      .bg = bg_main,    .attr = hc ? 0 : MORI_ATTR_DIM };
    MoriStyle st_sel     = { .fg = th->sel_fg.kind == MORI_COLOR_RGB ? th->sel_fg : fg_main,
                             .bg = bg_sel,        .attr = hc ? MORI_ATTR_BOLD : 0 };
    MoriStyle st_cur_pri = { .fg = th->cursor_fg, .bg = bg_cur_pri, .attr = MORI_ATTR_BOLD };
    MoriStyle st_cur_sec = { .fg = th->cursor_fg, .bg = bg_cur_sec, .attr = hc ? MORI_ATTR_BOLD : 0 };

    uint16_t text_rows = (show_mini_status && w->rows > 1) ? (uint16_t)(w->rows - 1) : w->rows;
    size_t nlines = buf_line_count(&be->buf);
    uint16_t gw = ed->config.line_numbers ? gutter_width_for_lines(nlines) : 0;
    if (gw + 4 >= w->cols) gw = 0;
    uint16_t text_cols = (uint16_t)(w->cols - gw);

    bool win_insert = is_active && (ed->mode == MORI_MODE_INSERT);
    MoriSel primary = selset_primary(&w->sels);
    size_t pri_byte = win_insert ? primary.start : sel_cursor_start(&be->buf, primary);
    size_t pri_line = 0;
    buf_byte_to_line_col(&be->buf, pri_byte, &pri_line, NULL);
    size_t pri_col = compute_line_display_col(&be->buf, pri_line, pri_byte, ed->tab_width);

    size_t scrolloff = ed->config.scrolloff;
    if (scrolloff * 2 >= text_rows) scrolloff = text_rows / 4;
    if (pri_line < w->scroll_line + scrolloff) {
        w->scroll_line = pri_line > scrolloff ? pri_line - scrolloff : 0;
    } else if (pri_line + scrolloff >= w->scroll_line + text_rows) {
        w->scroll_line = pri_line + scrolloff + 1 - text_rows;
    }
    if (w->scroll_line >= nlines) w->scroll_line = nlines > 0 ? nlines - 1 : 0;

    if (pri_col < w->scroll_col) w->scroll_col = pri_col;
    else if (text_cols > 0 && pri_col >= w->scroll_col + text_cols) w->scroll_col = pri_col + 1 - text_cols;

    StrBuf line_sb;
    sb_init(&line_sb);

    const MoriSyntaxDef *syn = ed->config.syntax_enabled ? be->syntax : NULL;
    uint8_t lex_state = syn ? syntax_state_for_line(&be->syn_cache, &be->buf, syn, w->scroll_line) : MORI_LEX_NORMAL;
    uint8_t *tok_buf = NULL;
    size_t tok_cap = 0;

    for (uint16_t r = 0; r < text_rows; r++) {
        uint16_t sr = (uint16_t)(w->row + r);
        size_t line_idx = w->scroll_line + r;
        if (line_idx >= nlines) {
            if (gw > 0) grid_put_grapheme(grid, sr, w->col, "~", 1, 1, st_tilde);
            continue;
        }

        bool is_cur_line = is_active && (line_idx == pri_line);
        MoriStyle row_bg = is_cur_line ? st_curline : st_base;
        if (is_cur_line) {
            grid_fill_rect(grid, sr, w->col, 1, w->cols, st_curline);
        }

        if (gw > 0) {
            char numbuf[32];
            int digits = (int)gw - 2;
            size_t display_num = line_idx + 1;
            if (ed->config.relative_line_numbers && !is_cur_line) {
                display_num = (line_idx > pri_line) ? (line_idx - pri_line) : (pri_line - line_idx);
            }
            snprintf(numbuf, sizeof(numbuf), "%*zu ", digits, display_num);
            grid_put_str(grid, sr, w->col, gw, str8_from_cstr(numbuf),
                         is_cur_line ? st_gut_cur : st_gutter);
        }

        size_t lstart = buf_line_start(&be->buf, line_idx);
        size_t lend = buf_line_end(&be->buf, line_idx);
        buf_read_range_sb(&be->buf, lstart, lend - lstart, &line_sb);

        if (syn && line_sb.len > 0) {
            if (line_sb.len > tok_cap) {
                tok_cap = line_sb.len + 128;
                tok_buf = mori_xrealloc(tok_buf, tok_cap);
            }
            lex_state = syntax_tokenize_line(syn, sb_as_str8(&line_sb), lex_state, tok_buf);
        } else if (syn) {
            lex_state = syntax_tokenize_line(syn, STR8_EMPTY, lex_state, NULL);
        }

        size_t pos = 0;
        size_t vcol = 0;
        while (pos < line_sb.len) {
            size_t next = mori_utf8_next_grapheme(line_sb.data, line_sb.len, pos);
            uint32_t gw_ch = mori_utf8_grapheme_width(line_sb.data + pos, next - pos,
                                                      ed->tab_width, (uint32_t)vcol);

            bool is_pri = false, is_sec = false;
            bool in_sel = byte_in_win_selection(w, &be->buf, win_insert, lstart + pos, &is_pri, &is_sec);
            MoriStyle cell_st = row_bg;
            if (syn && tok_buf) {
                uint8_t tk = tok_buf[pos];
                if (tk < MORI_TOK_COUNT) {
                    cell_st.fg = th->tok_fg[tk];
                    cell_st.attr = th->tok_attr[tk];
                }
            }
            if (is_pri && !win_insert) cell_st = st_cur_pri;
            else if (is_sec) cell_st = st_cur_sec;
            else if (in_sel) {
                cell_st.bg = st_sel.bg;
                if (th->sel_fg.kind == MORI_COLOR_RGB) cell_st.fg = th->sel_fg;
                if (hc) cell_st.attr |= MORI_ATTR_BOLD;
            }

            if (vcol + gw_ch > w->scroll_col && vcol < w->scroll_col + text_cols) {
                uint16_t sc = (uint16_t)(w->col + gw + (vcol > w->scroll_col ? vcol - w->scroll_col : 0));
                if (line_sb.data[pos] == '\t') {
                    for (uint32_t t = 0; t < gw_ch; t++) {
                        size_t tc = vcol + t;
                        if (tc >= w->scroll_col && tc < w->scroll_col + text_cols) {
                            grid_put_grapheme(grid, sr, (uint16_t)(w->col + gw + (tc - w->scroll_col)),
                                              " ", 1, 1, cell_st);
                        }
                    }
                } else if (vcol >= w->scroll_col && sc + gw_ch <= w->col + w->cols) {
                    grid_put_grapheme(grid, sr, sc, line_sb.data + pos, next - pos, (uint8_t)gw_ch, cell_st);
                }
            }
            vcol += gw_ch;
            pos = next;
        }

        if (vcol >= w->scroll_col && vcol < w->scroll_col + text_cols) {
            bool is_pri = false, is_sec = false;
            bool in_sel = byte_in_win_selection(w, &be->buf, win_insert, lend, &is_pri, &is_sec);
            if (in_sel || is_pri || is_sec) {
                MoriStyle eol_st = row_bg;
                if (is_pri && !win_insert) eol_st = st_cur_pri;
                else if (is_sec) eol_st = st_cur_sec;
                else if (in_sel) eol_st = st_sel;
                grid_put_grapheme(grid, sr, (uint16_t)(w->col + gw + (vcol - w->scroll_col)),
                                  " ", 1, 1, eol_st);
            }
        }
    }
    free(tok_buf);
    sb_free(&line_sb);

    /* Per-pane mini status bar when split */
    if (show_mini_status && w->rows > 1) {
        uint16_t mrow = (uint16_t)(w->row + w->rows - 1);
        MoriStyle st_mini = {
            .fg = is_active ? th->mini_active_fg : th->mini_fg,
            .bg = is_active ? th->mini_active_bg : th->mini_bg,
            .attr = (is_active || hc) ? MORI_ATTR_BOLD : 0,
        };
        grid_fill_rect(grid, mrow, w->col, 1, w->cols, st_mini);
        StrBuf bar;
        sb_init(&bar);
        sb_push_fmt(&bar, " %s%s%s%s",
                    be->name ? be->name : "[scratch]",
                    (!be->buf.scratch && buf_is_dirty(&be->buf)) ? " [+]" : "",
                    be->pinned ? " [PIN]" : "",
                    be->buf.readonly ? " [RO]" : "");
        grid_put_str(grid, mrow, w->col, w->cols, sb_as_str8(&bar), st_mini);
        sb_free(&bar);
    }

    if (is_active) {
        *out_cur_r = (uint16_t)(w->row + (pri_line - w->scroll_line));
        *out_cur_c = (uint16_t)(w->col + gw + (pri_col - w->scroll_col));
    }
}

void editor_render(MoriEditor *ed, MoriGrid *grid) {
    uint16_t rows = grid->rows;
    uint16_t cols = grid->cols;
    ed->view_rows = rows;
    ed->view_cols = cols;

    const MoriTheme *th = &ed->config.theme;
    MoriColor bg_main   = th->bg;
    MoriColor fg_main   = th->fg;
    MoriColor bg_status = th->status_bg;
    MoriColor fg_status = th->status_fg;
    MoriColor fg_err    = th->err;

    MoriStyle st_base   = { .fg = fg_main,   .bg = bg_main,   .attr = 0 };
    MoriStyle st_status = { .fg = fg_status, .bg = bg_status, .attr = 0 };

    grid_clear(grid, st_base);

    uint16_t work_rows = rows > 2 ? (uint16_t)(rows - 2) : 1;
    MoriDivider divs[32];
    size_t div_count = 0;
    layout_compute(ed->layout, 0, 0, work_rows, cols,
                   ed->windows, ed->win_count, divs, &div_count, 32);

    layout_render_dividers(divs, div_count, grid, th, ed->config.high_contrast);

    uint16_t cur_r = 0, cur_c = 0;
    bool show_mini = (ed->win_count > 1);
    for (size_t i = 0; i < ed->win_count; i++) {
        bool is_act = (ed->windows[i].id == ed->active_win_id);
        render_window(ed, &ed->windows[i], grid, is_act, show_mini, &cur_r, &cur_c);
    }

    /* Global statusline (row = rows - 2) */
    MoriWindow *aw = editor_active_window(ed);
    MoriBufferEntry *abe = editor_active_buffer(ed);
    if (rows >= 2 && aw && abe) {
        uint16_t srow = (uint16_t)(rows - 2);
        grid_fill_rect(grid, srow, 0, 1, cols, st_status);

        const char *mode_label = " NOR ";
        MoriColor mode_bg = th->mode_normal;
        if (ed->mode == MORI_MODE_INSERT)      { mode_label = " INS "; mode_bg = th->mode_insert; }
        else if (ed->mode == MORI_MODE_SELECT) { mode_label = " SEL "; mode_bg = th->mode_select; }
        else if (ed->mode == MORI_MODE_PROMPT) { mode_label = " CMD "; mode_bg = th->mode_command; }
        else if (ed->mode == MORI_MODE_PICKER) { mode_label = " PCK "; mode_bg = th->mode_picker; }

        MoriStyle st_pill = { .fg = th->mode_fg, .bg = mode_bg, .attr = MORI_ATTR_BOLD };
        uint16_t c = grid_put_str(grid, srow, 0, cols, str8_from_cstr(mode_label), st_pill);

        size_t buf_idx = 1;
        for (size_t i = 0; i < ed->buf_count; i++) {
            if (ed->buffers[i].id == abe->id) { buf_idx = i + 1; break; }
        }

        StrBuf left;
        sb_init(&left);
        sb_push_fmt(&left, " %s%s%s%s",
                    abe->name ? abe->name : "[scratch]",
                    (!abe->buf.scratch && buf_is_dirty(&abe->buf)) ? " [+]" : "",
                    abe->pinned ? " [PIN]" : "",
                    abe->buf.readonly ? " [RO]" : "");
        if (ed->buf_count > 1) {
            sb_push_fmt(&left, "  buf %zu/%zu", buf_idx, ed->buf_count);
        }
        if (aw->sels.count > 1) {
            sb_push_fmt(&left, "  [%zu/%zu sels]", aw->sels.primary + 1, aw->sels.count);
        }
        grid_put_str(grid, srow, c, (uint16_t)(cols - c), sb_as_str8(&left), st_status);
        sb_free(&left);

        /* Right-aligned coordinates */
        MoriSel pri = selset_primary(&aw->sels);
        size_t pbyte = (ed->mode == MORI_MODE_INSERT) ? pri.start : sel_cursor_start(&abe->buf, pri);
        size_t pline = 0;
        buf_byte_to_line_col(&abe->buf, pbyte, &pline, NULL);
        size_t pcol = compute_line_display_col(&abe->buf, pline, pbyte, ed->tab_width);
        size_t nlines = buf_line_count(&abe->buf);
        unsigned pct = nlines > 1 ? (unsigned)((pline * 100) / (nlines - 1)) : 100;

        StrBuf right;
        sb_init(&right);
        if (abe->syntax) {
            sb_push_fmt(&right, "%s  ", abe->syntax->name);
        }
        sb_push_fmt(&right, "Ln %zu, Col %zu  %3u%% ", pline + 1, pcol + 1, pct);
        if (right.len < cols) {
            grid_put_str(grid, srow, (uint16_t)(cols - right.len), (uint16_t)right.len,
                         sb_as_str8(&right), st_status);
        }
        sb_free(&right);
    }

    /* Floating overlays: which-key popup or fuzzy picker */
    render_which_key(ed, grid);
    if (ed->mode == MORI_MODE_PICKER) {
        picker_render(&ed->picker, grid, th, ed->config.high_contrast);
    }

    /* Bottom prompt / message line */
    uint16_t brow = (uint16_t)(rows - 1);
    if (ed->mode == MORI_MODE_PROMPT) {
        StrBuf prompt;
        sb_init(&prompt);
        sb_push_cstr(&prompt, prompt_prefix(ed->prompt_kind));
        sb_push_str8(&prompt, sb_as_str8(&ed->prompt_buf));
        uint16_t drawn = grid_put_str(grid, brow, 0, cols, sb_as_str8(&prompt), st_base);
        sb_free(&prompt);
        grid_set_cursor(grid, brow, drawn < cols ? drawn : (uint16_t)(cols - 1),
                        true, MORI_CURSOR_BAR);
    } else if (ed->mode != MORI_MODE_PICKER) {
        if (ed->status_msg.len > 0) {
            MoriStyle st_msg = st_base;
            if (ed->status_is_err) { st_msg.fg = fg_err; st_msg.attr = MORI_ATTR_BOLD; }
            grid_put_str(grid, brow, 0, cols, sb_as_str8(&ed->status_msg), st_msg);
        }
        if (ed->count_prefix > 0) {
            char cbuf[32];
            int clen = snprintf(cbuf, sizeof(cbuf), "%zu ", ed->count_prefix);
            if (clen > 0 && (uint16_t)clen < cols) {
                MoriStyle st_cnt = { .fg = th->gutter_cur, .bg = bg_main, .attr = MORI_ATTR_BOLD };
                grid_put_str(grid, brow, (uint16_t)(cols - (uint16_t)clen), (uint16_t)clen,
                             (Str8){ .data = cbuf, .len = (size_t)clen }, st_cnt);
            }
        }
        MoriCursorStyle cstyle = MORI_CURSOR_BLOCK;
        if (ed->mode == MORI_MODE_INSERT) cstyle = MORI_CURSOR_BAR;
        else if (ed->mode == MORI_MODE_SELECT) cstyle = MORI_CURSOR_UNDERLINE;
        grid_set_cursor(grid, cur_r, cur_c, true, cstyle);
    }

    ed->needs_render = false;
}
