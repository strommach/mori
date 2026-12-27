#include "editor.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Status & Undo Helpers
 * ========================================================================= */

static void set_status(MoriEditor *ed, bool is_err, const char *fmt, ...) {
    sb_clear(&ed->status_msg);
    ed->status_is_err = is_err;
    if (!fmt || fmt[0] == '\0') return;
    /* Simple formatting via vsnprintf into stack buffer */
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_push_cstr(&ed->status_msg, tmp);
}

static void commit_editor_state(MoriEditor *ed) {
    size_t mlen = 0;
    uint8_t *meta = selset_serialize(&ed->sels, &mlen);
    buf_commit(&ed->buf, meta, mlen);
    free(meta);
}

static void yank_primary(MoriEditor *ed) {
    MoriSel p = selset_primary(&ed->sels);
    sb_clear(&ed->yank_reg);
    buf_read_range_sb(&ed->buf, p.start, p.end - p.start, &ed->yank_reg);
}

/* =========================================================================
 * Insert Mode Helpers (Zero-Width Carets Across All Selections)
 * ========================================================================= */

static void enter_insert_mode(MoriEditor *ed, bool at_end, bool already_mutated) {
    selset_normalize(&ed->sels, &ed->buf);
    for (size_t i = 0; i < ed->sels.count; i++) {
        size_t pos = at_end ? ed->sels.items[i].end : ed->sels.items[i].start;
        ed->sels.items[i].start = pos;
        ed->sels.items[i].end = pos;
        ed->sels.items[i].head_at_start = false;
    }
    ed->mode = MORI_MODE_INSERT;
    ed->pending_prefix = 0;
    ed->insert_dirty = already_mutated;
    set_status(ed, false, "");
}

static void exit_insert_mode(MoriEditor *ed) {
    size_t blen = buf_len(&ed->buf);
    for (size_t i = 0; i < ed->sels.count; i++) {
        size_t pos = ed->sels.items[i].start;
        if (pos > blen) pos = blen;
        /* Keep cursor inside current line if caret sat at EOL after typing. */
        if (pos > 0 && (pos == blen || buf_byte_at(&ed->buf, pos) == '\n')) {
            size_t prev = buf_prev_grapheme(&ed->buf, pos);
            if (buf_byte_at(&ed->buf, prev) != '\n') {
                pos = prev;
            }
        }
        ed->sels.items[i] = sel_single_at(&ed->buf, pos);
    }
    selset_normalize(&ed->sels, &ed->buf);
    if (ed->insert_dirty) {
        commit_editor_state(ed);
        ed->insert_dirty = false;
    }
    ed->mode = MORI_MODE_NORMAL;
}

static void insert_bytes_at_carets(MoriEditor *ed, const char *data, size_t len) {
    if (!data || len == 0) return;
    size_t n = ed->sels.count;
    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        buf_insert(&ed->buf, ed->sels.items[idx].start, data, len);
    }
    for (size_t i = 0; i < n; i++) {
        size_t shift = (i + 1) * len;
        ed->sels.items[i].start += shift;
        ed->sels.items[i].end = ed->sels.items[i].start;
    }
    ed->insert_dirty = true;
}

static void insert_backspace(MoriEditor *ed) {
    size_t n = ed->sels.count;
    size_t *del_starts = mori_xmalloc(n * sizeof(size_t));
    size_t *del_lens = mori_xmalloc(n * sizeof(size_t));

    for (size_t i = 0; i < n; i++) {
        size_t pos = ed->sels.items[i].start;
        if (pos > 0) {
            size_t prev = buf_prev_grapheme(&ed->buf, pos);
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
            buf_delete(&ed->buf, del_starts[idx], del_lens[idx]);
            ed->insert_dirty = true;
        }
    }

    size_t removed = 0;
    for (size_t i = 0; i < n; i++) {
        size_t pos = del_starts[i] - removed;
        ed->sels.items[i].start = pos;
        ed->sels.items[i].end = pos;
        removed += del_lens[i];
    }

    free(del_starts);
    free(del_lens);
}

static void insert_delete_forward(MoriEditor *ed) {
    size_t n = ed->sels.count;
    size_t blen = buf_len(&ed->buf);
    size_t *del_starts = mori_xmalloc(n * sizeof(size_t));
    size_t *del_lens = mori_xmalloc(n * sizeof(size_t));

    for (size_t i = 0; i < n; i++) {
        size_t pos = ed->sels.items[i].start;
        if (pos < blen) {
            size_t next = buf_next_grapheme(&ed->buf, pos);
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
            buf_delete(&ed->buf, del_starts[idx], del_lens[idx]);
            ed->insert_dirty = true;
        }
    }

    size_t removed = 0;
    for (size_t i = 0; i < n; i++) {
        size_t pos = del_starts[i] - removed;
        ed->sels.items[i].start = pos;
        ed->sels.items[i].end = pos;
        removed += del_lens[i];
    }

    free(del_starts);
    free(del_lens);
}

/* =========================================================================
 * Command Mode Execution (:w, :q, :wq, :e, :<line>)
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

    /* Numeric command -> jump to 1-based line number */
    bool all_digits = true;
    for (size_t i = 0; i < trimmed.len; i++) {
        if (!isdigit((unsigned char)trimmed.data[i])) {
            all_digits = false;
            break;
        }
    }
    if (all_digits) {
        size_t line_num = 0;
        for (size_t i = 0; i < trimmed.len; i++) {
            line_num = line_num * 10 + (size_t)(trimmed.data[i] - '0');
        }
        size_t target = line_num > 0 ? line_num - 1 : 0;
        selset_goto_line(&ed->sels, &ed->buf, target, false, ed->tab_width);
        set_status(ed, false, "line %zu", target + 1);
        return;
    }

    /* Split command name and optional argument */
    size_t sp = 0;
    while (sp < trimmed.len && trimmed.data[sp] != ' ' && trimmed.data[sp] != '\t') sp++;
    Str8 cmd = str8_slice(trimmed, 0, sp);
    Str8 arg = trim_spaces(str8_slice(trimmed, sp, trimmed.len));

    if (str8_eq(cmd, STR8_LIT("q")) || str8_eq(cmd, STR8_LIT("quit"))) {
        if (buf_is_dirty(&ed->buf)) {
            set_status(ed, true, "unsaved changes (use :q! to force quit)");
        } else {
            ed->running = false;
        }
        return;
    }

    if (str8_eq(cmd, STR8_LIT("q!")) || str8_eq(cmd, STR8_LIT("quit!"))) {
        ed->running = false;
        return;
    }

    if (str8_eq(cmd, STR8_LIT("w")) || str8_eq(cmd, STR8_LIT("write"))) {
        StrBuf path_sb;
        sb_init(&path_sb);
        const char *target = NULL;
        if (arg.len > 0) {
            sb_push_str8(&path_sb, arg);
            target = sb_cstr(&path_sb);
        }
        StrBuf err;
        sb_init(&err);
        if (buf_save_file(&ed->buf, target, &err)) {
            set_status(ed, false, "wrote %s (%zu bytes)",
                       ed->buf.path ? ed->buf.path : "[unnamed]", buf_len(&ed->buf));
        } else {
            set_status(ed, true, "%s", sb_cstr(&err));
        }
        sb_free(&err);
        sb_free(&path_sb);
        return;
    }

    if (str8_eq(cmd, STR8_LIT("wq")) || str8_eq(cmd, STR8_LIT("x"))) {
        StrBuf path_sb;
        sb_init(&path_sb);
        const char *target = NULL;
        if (arg.len > 0) {
            sb_push_str8(&path_sb, arg);
            target = sb_cstr(&path_sb);
        }
        StrBuf err;
        sb_init(&err);
        if (buf_save_file(&ed->buf, target, &err)) {
            ed->running = false;
        } else {
            set_status(ed, true, "%s", sb_cstr(&err));
        }
        sb_free(&err);
        sb_free(&path_sb);
        return;
    }

    if (str8_eq(cmd, STR8_LIT("e")) || str8_eq(cmd, STR8_LIT("e!")) ||
        str8_eq(cmd, STR8_LIT("edit")) || str8_eq(cmd, STR8_LIT("edit!"))) {
        bool force = (cmd.len > 0 && cmd.data[cmd.len - 1] == '!');
        if (!force && buf_is_dirty(&ed->buf)) {
            set_status(ed, true, "unsaved changes (use :e! to discard)");
            return;
        }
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

    set_status(ed, true, "unknown command: %.*s", (int)cmd.len, cmd.data);
}

/* =========================================================================
 * Mode Key Handlers
 * ========================================================================= */

static void handle_command_key(MoriEditor *ed, MoriKey k) {
    if (k.code == MORI_KEY_ESC ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c')) {
        ed->mode = MORI_MODE_NORMAL;
        sb_clear(&ed->cmd_buf);
        return;
    }
    if (k.code == MORI_KEY_ENTER) {
        StrBuf copy;
        sb_init(&copy);
        sb_push_str8(&copy, sb_as_str8(&ed->cmd_buf));
        sb_clear(&ed->cmd_buf);
        ed->mode = MORI_MODE_NORMAL;
        editor_exec_command(ed, sb_as_str8(&copy));
        sb_free(&copy);
        return;
    }
    if (k.code == MORI_KEY_BACKSPACE) {
        if (ed->cmd_buf.len == 0) {
            ed->mode = MORI_MODE_NORMAL;
            return;
        }
        size_t prev = mori_utf8_prev_grapheme(ed->cmd_buf.data, ed->cmd_buf.len, ed->cmd_buf.len);
        ed->cmd_buf.len = prev;
        ed->cmd_buf.data[prev] = '\0';
        return;
    }
    if (k.code == MORI_KEY_CHAR && !(k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        char utf8[4];
        size_t n = mori_utf8_encode(k.cp, utf8);
        sb_push_bytes(&ed->cmd_buf, utf8, n);
    }
}

static void handle_insert_key(MoriEditor *ed, MoriKey k) {
    if (k.code == MORI_KEY_ESC ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c')) {
        exit_insert_mode(ed);
        return;
    }
    if (k.code == MORI_KEY_ENTER) {
        insert_bytes_at_carets(ed, "\n", 1);
        return;
    }
    if (k.code == MORI_KEY_TAB) {
        insert_bytes_at_carets(ed, "\t", 1);
        return;
    }
    if (k.code == MORI_KEY_BACKSPACE) {
        insert_backspace(ed);
        return;
    }
    if (k.code == MORI_KEY_DELETE) {
        insert_delete_forward(ed);
        return;
    }
    if (k.code == MORI_KEY_LEFT) {
        for (size_t i = 0; i < ed->sels.count; i++) {
            size_t p = buf_prev_grapheme(&ed->buf, ed->sels.items[i].start);
            ed->sels.items[i].start = p;
            ed->sels.items[i].end = p;
        }
        return;
    }
    if (k.code == MORI_KEY_RIGHT) {
        for (size_t i = 0; i < ed->sels.count; i++) {
            size_t p = buf_next_grapheme(&ed->buf, ed->sels.items[i].start);
            ed->sels.items[i].start = p;
            ed->sels.items[i].end = p;
        }
        return;
    }
    if (k.code == MORI_KEY_CHAR && !(k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        char utf8[4];
        size_t n = mori_utf8_encode(k.cp, utf8);
        insert_bytes_at_carets(ed, utf8, n);
    }
}

static void handle_goto_prefix(MoriEditor *ed, MoriKey k, bool extend) {
    ed->pending_prefix = 0;
    if (k.code != MORI_KEY_CHAR || (k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) return;

    switch (k.cp) {
        case 'g':
            selset_goto_line(&ed->sels, &ed->buf, 0, extend, ed->tab_width);
            break;
        case 'e': {
            size_t last = buf_line_count(&ed->buf);
            selset_goto_line(&ed->sels, &ed->buf, last > 0 ? last - 1 : 0, extend, ed->tab_width);
            break;
        }
        case 'h':
            selset_goto_line_start(&ed->sels, &ed->buf, extend, ed->tab_width);
            break;
        case 'l':
            selset_goto_line_end(&ed->sels, &ed->buf, extend, ed->tab_width);
            break;
        case 's':
            selset_goto_first_nonblank(&ed->sels, &ed->buf, extend, ed->tab_width);
            break;
        default:
            set_status(ed, false, "unmapped: g %c", (char)k.cp);
            break;
    }
}

static void handle_normal_or_select_key(MoriEditor *ed, MoriKey k) {
    bool sticky_extend = (ed->mode == MORI_MODE_SELECT);

    if (ed->pending_prefix == 'g') {
        handle_goto_prefix(ed, k, sticky_extend);
        return;
    }

    /* Clear transient status message on next keypress */
    set_status(ed, false, "");

    /* Escape: exit Select mode / collapse selections */
    if (k.code == MORI_KEY_ESC) {
        ed->mode = MORI_MODE_NORMAL;
        selset_collapse(&ed->sels, &ed->buf);
        return;
    }

    /* Special navigation keys */
    int page_step = ed->view_rows > 4 ? (int)(ed->view_rows - 3) : 10;
    bool shift_ext = sticky_extend || ((k.mods & MORI_MOD_SHIFT) != 0);
    switch (k.code) {
        case MORI_KEY_LEFT:      selset_move_char(&ed->sels, &ed->buf, -1, shift_ext, ed->tab_width); return;
        case MORI_KEY_RIGHT:     selset_move_char(&ed->sels, &ed->buf,  1, shift_ext, ed->tab_width); return;
        case MORI_KEY_UP:        selset_move_line(&ed->sels, &ed->buf, -1, shift_ext, ed->tab_width); return;
        case MORI_KEY_DOWN:      selset_move_line(&ed->sels, &ed->buf,  1, shift_ext, ed->tab_width); return;
        case MORI_KEY_HOME:      selset_goto_line_start(&ed->sels, &ed->buf, shift_ext, ed->tab_width); return;
        case MORI_KEY_END:       selset_goto_line_end(&ed->sels, &ed->buf, shift_ext, ed->tab_width); return;
        case MORI_KEY_PAGE_UP:   selset_move_line(&ed->sels, &ed->buf, -page_step, shift_ext, ed->tab_width); return;
        case MORI_KEY_PAGE_DOWN: selset_move_line(&ed->sels, &ed->buf,  page_step, shift_ext, ed->tab_width); return;
        case MORI_KEY_DELETE:    yank_primary(ed); selset_delete(&ed->sels, &ed->buf, true); return;
        default: break;
    }

    if (k.code != MORI_KEY_CHAR) return;

    /* Ctrl chords */
    if (k.mods & MORI_MOD_CTRL) {
        switch (k.cp) {
            case 'q':
                if (buf_is_dirty(&ed->buf)) {
                    set_status(ed, true, "unsaved changes (use :q! to force quit)");
                } else {
                    ed->running = false;
                }
                return;
            case 'd':
                selset_move_line(&ed->sels, &ed->buf, page_step / 2, sticky_extend, ed->tab_width);
                return;
            case 'u':
                selset_move_line(&ed->sels, &ed->buf, -(page_step / 2), sticky_extend, ed->tab_width);
                return;
            case 'r': {
                const uint8_t *meta = NULL;
                size_t mlen = 0;
                if (buf_redo(&ed->buf, &meta, &mlen)) {
                    if (!selset_deserialize(&ed->sels, meta, mlen)) {
                        selset_normalize(&ed->sels, &ed->buf);
                    }
                    set_status(ed, false, "redid change");
                } else {
                    set_status(ed, false, "already at newest change");
                }
                return;
            }
            case 'c':
                ed->mode = MORI_MODE_NORMAL;
                selset_collapse(&ed->sels, &ed->buf);
                return;
            default:
                return;
        }
    }

    /* Alt chords */
    if (k.mods & MORI_MOD_ALT) {
        if (k.cp == ';') {
            selset_flip(&ed->sels);
        } else if (k.cp == ',') {
            selset_remove_primary(&ed->sels);
        }
        return;
    }

    /* Plain & Shifted Normal/Select commands */
    switch (k.cp) {
        /* Basic motions (lowercase = normal/sticky, UPPERCASE = Kakoune Shift-extend) */
        case 'h': selset_move_char(&ed->sels, &ed->buf, -1, sticky_extend, ed->tab_width); break;
        case 'l': selset_move_char(&ed->sels, &ed->buf,  1, sticky_extend, ed->tab_width); break;
        case 'j': selset_move_line(&ed->sels, &ed->buf,  1, sticky_extend, ed->tab_width); break;
        case 'k': selset_move_line(&ed->sels, &ed->buf, -1, sticky_extend, ed->tab_width); break;

        case 'H': selset_move_char(&ed->sels, &ed->buf, -1, true, ed->tab_width); break;
        case 'L': selset_move_char(&ed->sels, &ed->buf,  1, true, ed->tab_width); break;
        case 'J': selset_move_line(&ed->sels, &ed->buf,  1, true, ed->tab_width); break;
        case 'K': selset_move_line(&ed->sels, &ed->buf, -1, true, ed->tab_width); break;

        /* Word motions */
        case 'w': selset_move_word_next(&ed->sels, &ed->buf, sticky_extend, ed->tab_width); break;
        case 'W': selset_move_word_next(&ed->sels, &ed->buf, true, ed->tab_width); break;
        case 'b': selset_move_word_prev(&ed->sels, &ed->buf, sticky_extend, ed->tab_width); break;
        case 'B': selset_move_word_prev(&ed->sels, &ed->buf, true, ed->tab_width); break;
        case 'e': selset_move_word_end(&ed->sels, &ed->buf, sticky_extend, ed->tab_width); break;
        case 'E': selset_move_word_end(&ed->sels, &ed->buf, true, ed->tab_width); break;

        /* Line selection */
        case 'x': selset_select_line(&ed->sels, &ed->buf, sticky_extend); break;
        case 'X': selset_select_line(&ed->sels, &ed->buf, true); break;

        /* Select / Extend mode toggle (Helix) */
        case 'v':
            ed->mode = (ed->mode == MORI_MODE_SELECT) ? MORI_MODE_NORMAL : MORI_MODE_SELECT;
            break;

        /* Selection manipulation */
        case ';': selset_collapse(&ed->sels, &ed->buf); break;
        case ',': selset_keep_primary(&ed->sels); break;
        case ')': selset_rotate_primary(&ed->sels,  1); break;
        case '(': selset_rotate_primary(&ed->sels, -1); break;
        case '%':
            selset_reset_single(&ed->sels, (MoriSel){ .start = 0, .end = buf_len(&ed->buf) });
            break;

        /* Goto prefix */
        case 'g':
            ed->pending_prefix = 'g';
            set_status(ed, false, "g: [g]top [e]bottom [h]start [l]end [s]non-blank");
            break;

        /* Insert transitions */
        case 'i': enter_insert_mode(ed, false, false); break;
        case 'a': enter_insert_mode(ed, true, false); break;
        case 'I':
            selset_goto_first_nonblank(&ed->sels, &ed->buf, false, ed->tab_width);
            enter_insert_mode(ed, false, false);
            break;
        case 'A': {
            for (size_t i = 0; i < ed->sels.count; i++) {
                size_t cur = sel_cursor_start(&ed->buf, ed->sels.items[i]);
                size_t line = 0;
                buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
                size_t lend = buf_line_end(&ed->buf, line);
                ed->sels.items[i] = (MoriSel){ .start = lend, .end = lend };
            }
            ed->mode = MORI_MODE_INSERT;
            ed->insert_dirty = false;
            break;
        }
        case 'o': {
            size_t cur = sel_cursor_start(&ed->buf, selset_primary(&ed->sels));
            size_t line = 0;
            buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
            size_t lend = buf_line_end(&ed->buf, line);
            buf_insert(&ed->buf, lend, "\n", 1);
            selset_reset_single(&ed->sels, (MoriSel){ .start = lend + 1, .end = lend + 1 });
            ed->mode = MORI_MODE_INSERT;
            ed->insert_dirty = true;
            break;
        }
        case 'O': {
            size_t cur = sel_cursor_start(&ed->buf, selset_primary(&ed->sels));
            size_t line = 0;
            buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
            size_t lstart = buf_line_start(&ed->buf, line);
            buf_insert(&ed->buf, lstart, "\n", 1);
            selset_reset_single(&ed->sels, (MoriSel){ .start = lstart, .end = lstart });
            ed->mode = MORI_MODE_INSERT;
            ed->insert_dirty = true;
            break;
        }

        /* Operators (selection -> action!) */
        case 'y':
            yank_primary(ed);
            set_status(ed, false, "yanked %zu bytes", ed->yank_reg.len);
            ed->mode = MORI_MODE_NORMAL;
            break;
        case 'd':
            yank_primary(ed);
            selset_delete(&ed->sels, &ed->buf, true);
            ed->mode = MORI_MODE_NORMAL;
            break;
        case 'c': {
            yank_primary(ed);
            selset_delete(&ed->sels, &ed->buf, false);
            enter_insert_mode(ed, false, true);
            break;
        }
        case 'p':
            if (ed->yank_reg.len > 0) {
                selset_insert_after(&ed->sels, &ed->buf, ed->yank_reg.data, ed->yank_reg.len, true);
            }
            ed->mode = MORI_MODE_NORMAL;
            break;
        case 'P':
            if (ed->yank_reg.len > 0) {
                selset_insert_before(&ed->sels, &ed->buf, ed->yank_reg.data, ed->yank_reg.len, true);
            }
            ed->mode = MORI_MODE_NORMAL;
            break;
        case 'R':
            selset_replace_all(&ed->sels, &ed->buf,
                               ed->yank_reg.data ? ed->yank_reg.data : "",
                               ed->yank_reg.len, true);
            ed->mode = MORI_MODE_NORMAL;
            break;

        /* Undo / Redo */
        case 'u': {
            const uint8_t *meta = NULL;
            size_t mlen = 0;
            if (buf_undo(&ed->buf, &meta, &mlen)) {
                if (!selset_deserialize(&ed->sels, meta, mlen)) {
                    selset_normalize(&ed->sels, &ed->buf);
                }
                set_status(ed, false, "undid change");
            } else {
                set_status(ed, false, "already at oldest change");
            }
            ed->mode = MORI_MODE_NORMAL;
            break;
        }
        case 'U': {
            const uint8_t *meta = NULL;
            size_t mlen = 0;
            if (buf_redo(&ed->buf, &meta, &mlen)) {
                if (!selset_deserialize(&ed->sels, meta, mlen)) {
                    selset_normalize(&ed->sels, &ed->buf);
                }
                set_status(ed, false, "redid change");
            } else {
                set_status(ed, false, "already at newest change");
            }
            ed->mode = MORI_MODE_NORMAL;
            break;
        }

        /* Command mode */
        case ':':
            ed->mode = MORI_MODE_COMMAND;
            sb_clear(&ed->cmd_buf);
            break;

        default:
            break;
    }
}

/* =========================================================================
 * Public Lifecycle & Event Dispatch
 * ========================================================================= */

void editor_init(MoriEditor *ed, uint16_t rows, uint16_t cols) {
    memset(ed, 0, sizeof(*ed));
    buf_init(&ed->buf);
    selset_init(&ed->sels);
    selset_reset_single(&ed->sels, sel_single_at(&ed->buf, 0));
    ed->mode = MORI_MODE_NORMAL;
    ed->tab_width = 4;
    ed->view_rows = rows ? rows : 24;
    ed->view_cols = cols ? cols : 80;
    sb_init(&ed->yank_reg);
    sb_init(&ed->cmd_buf);
    sb_init(&ed->status_msg);
    ed->running = true;
    ed->needs_render = true;
}

void editor_free(MoriEditor *ed) {
    buf_free(&ed->buf);
    selset_free(&ed->sels);
    sb_free(&ed->yank_reg);
    sb_free(&ed->cmd_buf);
    sb_free(&ed->status_msg);
    memset(ed, 0, sizeof(*ed));
}

bool editor_open_file(MoriEditor *ed, const char *path) {
    StrBuf err;
    sb_init(&err);
    bool ok = buf_load_file(&ed->buf, path, &err);
    selset_reset_single(&ed->sels, sel_single_at(&ed->buf, 0));
    ed->scroll_line = 0;
    ed->scroll_col = 0;
    ed->mode = MORI_MODE_NORMAL;
    ed->needs_render = true;
    if (ok) {
        set_status(ed, false, "opened %s (%zu lines)", path, buf_line_count(&ed->buf));
    } else {
        set_status(ed, true, "%s", sb_cstr(&err));
    }
    sb_free(&err);
    return ok;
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
                } else if (ed->mode == MORI_MODE_COMMAND) {
                    sb_push_str8(&ed->cmd_buf, ev->paste);
                } else {
                    selset_insert_before(&ed->sels, &ed->buf, ev->paste.data, ev->paste.len, true);
                }
                ed->needs_render = true;
            }
            break;
        case MORI_EV_KEY:
            if (ed->mode == MORI_MODE_COMMAND) {
                handle_command_key(ed, ev->key);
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
 * Rendering (Mori Forest Theme, Gutter, Multi-Selections, Statusline)
 * ========================================================================= */

static uint16_t gutter_width_for_lines(size_t nlines) {
    uint16_t digits = 1;
    size_t n = nlines;
    while (n >= 10) {
        n /= 10;
        digits++;
    }
    if (digits < 3) digits = 3;
    return (uint16_t)(digits + 2); /* " 123 " */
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

static bool byte_in_any_selection(const MoriEditor *ed, size_t byte_off,
                                  bool *is_primary_cursor, bool *is_secondary_cursor) {
    *is_primary_cursor = false;
    *is_secondary_cursor = false;
    bool in_sel = false;

    for (size_t i = 0; i < ed->sels.count; i++) {
        MoriSel s = ed->sels.items[i];
        if (ed->mode == MORI_MODE_INSERT) {
            if (byte_off == s.start) {
                if (i == ed->sels.primary) *is_primary_cursor = true;
                else *is_secondary_cursor = true;
            }
            continue;
        }
        size_t cs = sel_cursor_start(&ed->buf, s);
        size_t ce = sel_cursor_end(&ed->buf, s);
        if ((cs == ce && byte_off == cs) || (byte_off >= cs && byte_off < ce)) {
            if (i == ed->sels.primary) *is_primary_cursor = true;
            else *is_secondary_cursor = true;
            in_sel = true;
        } else if (byte_off >= s.start && byte_off < s.end) {
            in_sel = true;
        }
    }
    return in_sel;
}

void editor_render(MoriEditor *ed, MoriGrid *grid) {
    uint16_t rows = grid->rows;
    uint16_t cols = grid->cols;
    ed->view_rows = rows;
    ed->view_cols = cols;

    /* Mori Forest dark palette */
    MoriColor bg_main     = mori_hex(0x141A17);
    MoriColor bg_curline  = mori_hex(0x1B231F);
    MoriColor fg_main     = mori_hex(0xDCE2D4);
    MoriColor fg_muted    = mori_hex(0x55665B);
    MoriColor fg_cur_num  = mori_hex(0xA7C98F);
    MoriColor bg_sel      = mori_hex(0x2B4438);
    MoriColor bg_cur_pri  = mori_hex(0x95C27D);
    MoriColor bg_cur_sec  = mori_hex(0x6C9683);
    MoriColor bg_status   = mori_hex(0x1E2823);
    MoriColor fg_status   = mori_hex(0xC6D0BE);
    MoriColor fg_err      = mori_hex(0xE06C75);

    MoriStyle st_base    = { .fg = fg_main,    .bg = bg_main,    .attr = 0 };
    MoriStyle st_curline = { .fg = fg_main,    .bg = bg_curline, .attr = 0 };
    MoriStyle st_gutter  = { .fg = fg_muted,   .bg = bg_main,    .attr = 0 };
    MoriStyle st_gut_cur = { .fg = fg_cur_num, .bg = bg_curline, .attr = MORI_ATTR_BOLD };
    MoriStyle st_tilde   = { .fg = fg_muted,   .bg = bg_main,    .attr = MORI_ATTR_DIM };
    MoriStyle st_sel     = { .fg = fg_main,    .bg = bg_sel,     .attr = 0 };
    MoriStyle st_cur_pri = { .fg = bg_main,    .bg = bg_cur_pri, .attr = MORI_ATTR_BOLD };
    MoriStyle st_cur_sec = { .fg = bg_main,    .bg = bg_cur_sec, .attr = 0 };
    MoriStyle st_status  = { .fg = fg_status,  .bg = bg_status,  .attr = 0 };

    grid_clear(grid, st_base);

    uint16_t text_rows = rows > 2 ? (uint16_t)(rows - 2) : 1;
    size_t nlines = buf_line_count(&ed->buf);
    uint16_t gw = gutter_width_for_lines(nlines);
    if (gw + 4 >= cols) gw = 0;
    uint16_t text_cols = (uint16_t)(cols - gw);

    /* Primary cursor line & display column */
    MoriSel primary = selset_primary(&ed->sels);
    size_t pri_byte = (ed->mode == MORI_MODE_INSERT)
                        ? primary.start
                        : sel_cursor_start(&ed->buf, primary);
    size_t pri_line = 0, pri_col_bytes = 0;
    buf_byte_to_line_col(&ed->buf, pri_byte, &pri_line, &pri_col_bytes);
    size_t pri_col = compute_line_display_col(&ed->buf, pri_line, pri_byte, ed->tab_width);

    /* Smooth vertical scrolloff */
    size_t scrolloff = text_rows > 12 ? 5 : (text_rows / 4);
    if (pri_line < ed->scroll_line + scrolloff) {
        ed->scroll_line = pri_line > scrolloff ? pri_line - scrolloff : 0;
    } else if (pri_line + scrolloff >= ed->scroll_line + text_rows) {
        ed->scroll_line = pri_line + scrolloff + 1 - text_rows;
    }
    if (ed->scroll_line >= nlines) ed->scroll_line = nlines > 0 ? nlines - 1 : 0;

    /* Horizontal scroll */
    if (pri_col < ed->scroll_col) {
        ed->scroll_col = pri_col;
    } else if (text_cols > 0 && pri_col >= ed->scroll_col + text_cols) {
        ed->scroll_col = pri_col + 1 - text_cols;
    }

    StrBuf line_sb;
    sb_init(&line_sb);

    /* Draw text viewport */
    for (uint16_t r = 0; r < text_rows; r++) {
        size_t line_idx = ed->scroll_line + r;
        if (line_idx >= nlines) {
            if (gw > 0) {
                grid_put_grapheme(grid, r, 0, "~", 1, 1, st_tilde);
            }
            continue;
        }

        bool is_cur_line = (line_idx == pri_line);
        MoriStyle row_bg = is_cur_line ? st_curline : st_base;
        if (is_cur_line) {
            grid_fill_rect(grid, r, 0, 1, cols, st_curline);
        }

        /* Line number gutter */
        if (gw > 0) {
            char numbuf[32];
            int digits = (int)gw - 2;
            snprintf(numbuf, sizeof(numbuf), "%*zu ", digits, line_idx + 1);
            grid_put_str(grid, r, 0, gw, str8_from_cstr(numbuf), is_cur_line ? st_gut_cur : st_gutter);
        }

        size_t lstart = buf_line_start(&ed->buf, line_idx);
        size_t lend = buf_line_end(&ed->buf, line_idx);
        buf_read_range_sb(&ed->buf, lstart, lend - lstart, &line_sb);

        size_t pos = 0;
        size_t vcol = 0;
        while (pos < line_sb.len) {
            size_t next = mori_utf8_next_grapheme(line_sb.data, line_sb.len, pos);
            uint32_t w = mori_utf8_grapheme_width(line_sb.data + pos, next - pos,
                                                  ed->tab_width, (uint32_t)vcol);

            bool is_pri = false, is_sec = false;
            bool in_sel = byte_in_any_selection(ed, lstart + pos, &is_pri, &is_sec);
            MoriStyle cell_st = row_bg;
            if (is_pri && ed->mode != MORI_MODE_INSERT) cell_st = st_cur_pri;
            else if (is_sec) cell_st = st_cur_sec;
            else if (in_sel) cell_st = st_sel;

            if (vcol + w > ed->scroll_col && vcol < ed->scroll_col + text_cols) {
                uint16_t screen_c = (uint16_t)(gw + (vcol > ed->scroll_col ? vcol - ed->scroll_col : 0));
                if (line_sb.data[pos] == '\t') {
                    for (uint32_t t = 0; t < w; t++) {
                        size_t tc = vcol + t;
                        if (tc >= ed->scroll_col && tc < ed->scroll_col + text_cols) {
                            grid_put_grapheme(grid, r, (uint16_t)(gw + (tc - ed->scroll_col)),
                                              " ", 1, 1, cell_st);
                        }
                    }
                } else if (vcol >= ed->scroll_col && screen_c + w <= cols) {
                    grid_put_grapheme(grid, r, screen_c, line_sb.data + pos,
                                      next - pos, (uint8_t)w, cell_st);
                }
            }
            vcol += w;
            pos = next;
        }

        /* Highlight EOL / newline position if selected or cursor sits at EOL */
        if (vcol >= ed->scroll_col && vcol < ed->scroll_col + text_cols) {
            bool is_pri = false, is_sec = false;
            bool in_sel = byte_in_any_selection(ed, lend, &is_pri, &is_sec);
            if (in_sel || is_pri || is_sec) {
                MoriStyle eol_st = row_bg;
                if (is_pri && ed->mode != MORI_MODE_INSERT) eol_st = st_cur_pri;
                else if (is_sec) eol_st = st_cur_sec;
                else if (in_sel) eol_st = st_sel;
                grid_put_grapheme(grid, r, (uint16_t)(gw + (vcol - ed->scroll_col)),
                                  " ", 1, 1, eol_st);
            }
        }
    }
    sb_free(&line_sb);

    /* Statusline (row = rows - 2) */
    if (rows >= 2) {
        uint16_t srow = (uint16_t)(rows - 2);
        grid_fill_rect(grid, srow, 0, 1, cols, st_status);

        const char *mode_label = " NOR ";
        MoriColor mode_bg = mori_hex(0x7DA869);
        if (ed->mode == MORI_MODE_INSERT) {
            mode_label = " INS ";
            mode_bg = mori_hex(0x6B9EC4);
        } else if (ed->mode == MORI_MODE_SELECT) {
            mode_label = " SEL ";
            mode_bg = mori_hex(0xD19A66);
        } else if (ed->mode == MORI_MODE_COMMAND) {
            mode_label = " CMD ";
            mode_bg = mori_hex(0xB48EAD);
        }

        MoriStyle st_pill = { .fg = bg_main, .bg = mode_bg, .attr = MORI_ATTR_BOLD };
        uint16_t c = grid_put_str(grid, srow, 0, cols, str8_from_cstr(mode_label), st_pill);

        StrBuf left;
        sb_init(&left);
        sb_push_fmt(&left, " %s%s%s",
                    ed->buf.path ? ed->buf.path : "[scratch]",
                    buf_is_dirty(&ed->buf) ? " [+]" : "",
                    ed->buf.readonly ? " [RO]" : "");
        if (ed->sels.count > 1) {
            sb_push_fmt(&left, " (%zu sels)", ed->sels.count);
        }
        grid_put_str(grid, srow, c, (uint16_t)(cols - c), sb_as_str8(&left), st_status);
        sb_free(&left);

        /* Right-aligned cursor coordinates & percentage */
        StrBuf right;
        sb_init(&right);
        unsigned pct = nlines > 1 ? (unsigned)((pri_line * 100) / (nlines - 1)) : 100;
        sb_push_fmt(&right, "Ln %zu, Col %zu  %3u%% ", pri_line + 1, pri_col + 1, pct);
        if (right.len < cols) {
            uint16_t rc = (uint16_t)(cols - right.len);
            grid_put_str(grid, srow, rc, (uint16_t)right.len, sb_as_str8(&right), st_status);
        }
        sb_free(&right);
    }

    /* Bottom command / message line (row = rows - 1) */
    uint16_t brow = (uint16_t)(rows - 1);
    if (ed->mode == MORI_MODE_COMMAND) {
        StrBuf prompt;
        sb_init(&prompt);
        sb_push_char(&prompt, ':');
        sb_push_str8(&prompt, sb_as_str8(&ed->cmd_buf));
        uint16_t drawn = grid_put_str(grid, brow, 0, cols, sb_as_str8(&prompt), st_base);
        sb_free(&prompt);
        grid_set_cursor(grid, brow, drawn < cols ? drawn : (uint16_t)(cols - 1),
                        true, MORI_CURSOR_BAR);
    } else {
        if (ed->status_msg.len > 0) {
            MoriStyle st_msg = st_base;
            if (ed->status_is_err) {
                st_msg.fg = fg_err;
                st_msg.attr = MORI_ATTR_BOLD;
            }
            grid_put_str(grid, brow, 0, cols, sb_as_str8(&ed->status_msg), st_msg);
        }
        uint16_t cur_r = (uint16_t)(pri_line - ed->scroll_line);
        uint16_t cur_c = (uint16_t)(gw + (pri_col - ed->scroll_col));
        MoriCursorStyle cstyle = MORI_CURSOR_BLOCK;
        if (ed->mode == MORI_MODE_INSERT) cstyle = MORI_CURSOR_BAR;
        else if (ed->mode == MORI_MODE_SELECT) cstyle = MORI_CURSOR_UNDERLINE;
        grid_set_cursor(grid, cur_r, cur_c, true, cstyle);
    }

    ed->needs_render = false;
}
