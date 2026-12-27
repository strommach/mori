#include "editor.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Status, Undo & Register Helpers
 * ========================================================================= */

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
    ed->pending_node = NULL;
    ed->pending_charop = MORI_CHAROP_NONE;
    ed->insert_dirty = already_mutated;
    set_status(ed, false, "");
}

static void exit_insert_mode(MoriEditor *ed) {
    size_t blen = buf_len(&ed->buf);
    for (size_t i = 0; i < ed->sels.count; i++) {
        size_t pos = ed->sels.items[i].start;
        if (pos > blen) pos = blen;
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

    /* Fallback: allow invoking any named editor action directly from `:` prompt! */
    if (editor_exec_action(ed, cmd)) {
        return;
    }

    set_status(ed, true, "unknown command: %.*s", (int)cmd.len, cmd.data);
}

/* =========================================================================
 * Named Action Dispatcher (Single Source of Truth for Keymap & Commands)
 * ========================================================================= */

bool editor_exec_action(MoriEditor *ed, Str8 action) {
    bool sticky = (ed->mode == MORI_MODE_SELECT);
    int page_step = ed->view_rows > 4 ? (int)(ed->view_rows - 3) : 10;

    /* Basic & extend motions */
    if (str8_eq(action, STR8_LIT("move-left")))        { selset_move_char(&ed->sels, &ed->buf, -1, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("move-right")))       { selset_move_char(&ed->sels, &ed->buf,  1, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("move-down")))        { selset_move_line(&ed->sels, &ed->buf,  1, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("move-up")))          { selset_move_line(&ed->sels, &ed->buf, -1, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-left")))      { selset_move_char(&ed->sels, &ed->buf, -1, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-right")))     { selset_move_char(&ed->sels, &ed->buf,  1, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-down")))      { selset_move_line(&ed->sels, &ed->buf,  1, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-up")))        { selset_move_line(&ed->sels, &ed->buf, -1, true, ed->tab_width); return true; }

    if (str8_eq(action, STR8_LIT("page-up")))          { selset_move_line(&ed->sels, &ed->buf, -page_step, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("page-down")))        { selset_move_line(&ed->sels, &ed->buf,  page_step, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("half-page-up")))     { selset_move_line(&ed->sels, &ed->buf, -(page_step / 2), sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("half-page-down")))   { selset_move_line(&ed->sels, &ed->buf,  page_step / 2, sticky, ed->tab_width); return true; }

    /* Word & line motions */
    if (str8_eq(action, STR8_LIT("word-next")))        { selset_move_word_next(&ed->sels, &ed->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-word-next"))) { selset_move_word_next(&ed->sels, &ed->buf, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("word-prev")))        { selset_move_word_prev(&ed->sels, &ed->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-word-prev"))) { selset_move_word_prev(&ed->sels, &ed->buf, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("word-end")))         { selset_move_word_end(&ed->sels, &ed->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("extend-word-end")))  { selset_move_word_end(&ed->sels, &ed->buf, true, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("select-line")))      { selset_select_line(&ed->sels, &ed->buf, sticky); return true; }
    if (str8_eq(action, STR8_LIT("extend-line")))      { selset_select_line(&ed->sels, &ed->buf, true); return true; }

    /* Goto & paragraph */
    if (str8_eq(action, STR8_LIT("goto-top"))) {
        selset_goto_line(&ed->sels, &ed->buf, 0, sticky, ed->tab_width);
        return true;
    }
    if (str8_eq(action, STR8_LIT("goto-bottom"))) {
        size_t last = buf_line_count(&ed->buf);
        selset_goto_line(&ed->sels, &ed->buf, last > 0 ? last - 1 : 0, sticky, ed->tab_width);
        return true;
    }
    if (str8_eq(action, STR8_LIT("goto-line-start")))     { selset_goto_line_start(&ed->sels, &ed->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("goto-line-end")))       { selset_goto_line_end(&ed->sels, &ed->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("goto-first-nonblank"))) { selset_goto_first_nonblank(&ed->sels, &ed->buf, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("prev-paragraph")))      { selset_move_paragraph(&ed->sels, &ed->buf, -1, sticky, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("next-paragraph")))      { selset_move_paragraph(&ed->sels, &ed->buf,  1, sticky, ed->tab_width); return true; }

    /* Bracketed blank lines */
    if (str8_eq(action, STR8_LIT("add-blank-above"))) {
        size_t cur = sel_cursor_start(&ed->buf, selset_primary(&ed->sels));
        size_t line = 0;
        buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
        size_t lstart = buf_line_start(&ed->buf, line);
        MoriEditDelta d = buf_insert(&ed->buf, lstart, "\n", 1);
        selset_apply_deltas(&ed->sels, &ed->buf, &d, 1);
        commit_editor_state(ed);
        return true;
    }
    if (str8_eq(action, STR8_LIT("add-blank-below"))) {
        size_t cur = sel_cursor_start(&ed->buf, selset_primary(&ed->sels));
        size_t line = 0;
        buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
        size_t lend = buf_line_end(&ed->buf, line);
        buf_insert(&ed->buf, lend, "\n", 1);
        commit_editor_state(ed);
        return true;
    }

    /* Fast jump-to-char & match/surround (waits for 1 target char) */
    if (str8_eq(action, STR8_LIT("find-char-fwd")))   { ed->pending_charop = MORI_CHAROP_FIND_FWD; set_status(ed, false, "find char:"); return true; }
    if (str8_eq(action, STR8_LIT("till-char-fwd")))   { ed->pending_charop = MORI_CHAROP_TILL_FWD; set_status(ed, false, "till char:"); return true; }
    if (str8_eq(action, STR8_LIT("find-char-bwd")))   { ed->pending_charop = MORI_CHAROP_FIND_BWD; set_status(ed, false, "find char backward:"); return true; }
    if (str8_eq(action, STR8_LIT("till-char-bwd")))   { ed->pending_charop = MORI_CHAROP_TILL_BWD; set_status(ed, false, "till char backward:"); return true; }
    if (str8_eq(action, STR8_LIT("match-bracket")))   {
        if (!selset_match_bracket(&ed->sels, &ed->buf, sticky, ed->tab_width)) {
            set_status(ed, false, "no matching bracket");
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("select-inner")))    { ed->pending_charop = MORI_CHAROP_SEL_INNER; set_status(ed, false, "select inside ( [ { < \" ' ` :"); return true; }
    if (str8_eq(action, STR8_LIT("select-around")))   { ed->pending_charop = MORI_CHAROP_SEL_AROUND; set_status(ed, false, "select around ( [ { < \" ' ` :"); return true; }
    if (str8_eq(action, STR8_LIT("surround-add")))    { ed->pending_charop = MORI_CHAROP_SURROUND_ADD; set_status(ed, false, "surround add ( [ { < \" ' ` :"); return true; }
    if (str8_eq(action, STR8_LIT("surround-delete"))) { ed->pending_charop = MORI_CHAROP_SURROUND_DEL; set_status(ed, false, "surround delete ( [ { < \" ' ` :"); return true; }

    /* Mode & multi-selection management */
    if (str8_eq(action, STR8_LIT("toggle-select"))) {
        ed->mode = (ed->mode == MORI_MODE_SELECT) ? MORI_MODE_NORMAL : MORI_MODE_SELECT;
        return true;
    }
    if (str8_eq(action, STR8_LIT("normal-collapse"))) {
        ed->mode = MORI_MODE_NORMAL;
        selset_collapse(&ed->sels, &ed->buf);
        return true;
    }
    if (str8_eq(action, STR8_LIT("collapse-sel")))    { selset_collapse(&ed->sels, &ed->buf); return true; }
    if (str8_eq(action, STR8_LIT("flip-sel")))        { selset_flip(&ed->sels); return true; }
    if (str8_eq(action, STR8_LIT("keep-primary")))    { selset_keep_primary(&ed->sels); return true; }
    if (str8_eq(action, STR8_LIT("remove-primary")))  { selset_remove_primary(&ed->sels); return true; }
    if (str8_eq(action, STR8_LIT("rotate-sel-next"))) { selset_rotate_primary(&ed->sels,  1); return true; }
    if (str8_eq(action, STR8_LIT("rotate-sel-prev"))) { selset_rotate_primary(&ed->sels, -1); return true; }
    if (str8_eq(action, STR8_LIT("select-all"))) {
        selset_reset_single(&ed->sels, (MoriSel){ .start = 0, .end = buf_len(&ed->buf) });
        return true;
    }
    if (str8_eq(action, STR8_LIT("copy-cursor-down"))) { selset_copy_line(&ed->sels, &ed->buf,  1, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("copy-cursor-up")))   { selset_copy_line(&ed->sels, &ed->buf, -1, ed->tab_width); return true; }
    if (str8_eq(action, STR8_LIT("split-lines")))      { selset_split_lines(&ed->sels, &ed->buf); return true; }

    /* Search & regex selection prompts */
    if (str8_eq(action, STR8_LIT("prompt-command")))    { enter_prompt(ed, MORI_PROMPT_COMMAND); return true; }
    if (str8_eq(action, STR8_LIT("prompt-search-fwd"))) { enter_prompt(ed, MORI_PROMPT_SEARCH_FWD); return true; }
    if (str8_eq(action, STR8_LIT("prompt-search-bwd"))) { enter_prompt(ed, MORI_PROMPT_SEARCH_BWD); return true; }
    if (str8_eq(action, STR8_LIT("prompt-select-re")))  { enter_prompt(ed, MORI_PROMPT_SELECT_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-split-re")))   { enter_prompt(ed, MORI_PROMPT_SPLIT_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-keep-re")))    { enter_prompt(ed, MORI_PROMPT_KEEP_REGEX); return true; }
    if (str8_eq(action, STR8_LIT("prompt-drop-re")))    { enter_prompt(ed, MORI_PROMPT_DROP_REGEX); return true; }

    if (str8_eq(action, STR8_LIT("search-next"))) {
        if (!ed->last_search) {
            set_status(ed, false, "no search pattern");
        } else if (!selset_search_next(&ed->sels, &ed->buf, ed->last_search, true, sticky)) {
            set_status(ed, true, "not found: %s", sb_cstr(&ed->last_search_pat));
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("search-prev"))) {
        if (!ed->last_search) {
            set_status(ed, false, "no search pattern");
        } else if (!selset_search_next(&ed->sels, &ed->buf, ed->last_search, false, sticky)) {
            set_status(ed, true, "not found: %s", sb_cstr(&ed->last_search_pat));
        }
        return true;
    }
    if (str8_eq(action, STR8_LIT("search-selection"))) {
        MoriSel p = selset_primary(&ed->sels);
        StrBuf sel_text;
        sb_init(&sel_text);
        buf_read_range_sb(&ed->buf, p.start, p.end - p.start, &sel_text);
        if (sel_text.len > 0 && set_search_pattern(ed, sb_as_str8(&sel_text), MORI_RE_LITERAL)) {
            set_status(ed, false, "search: %s", sb_cstr(&sel_text));
        }
        sb_free(&sel_text);
        return true;
    }

    /* Insert transitions */
    if (str8_eq(action, STR8_LIT("insert-before"))) { enter_insert_mode(ed, false, false); return true; }
    if (str8_eq(action, STR8_LIT("insert-after")))  { enter_insert_mode(ed, true, false); return true; }
    if (str8_eq(action, STR8_LIT("insert-line-start"))) {
        selset_goto_first_nonblank(&ed->sels, &ed->buf, false, ed->tab_width);
        enter_insert_mode(ed, false, false);
        return true;
    }
    if (str8_eq(action, STR8_LIT("insert-line-end"))) {
        for (size_t i = 0; i < ed->sels.count; i++) {
            size_t cur = sel_cursor_start(&ed->buf, ed->sels.items[i]);
            size_t line = 0;
            buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
            size_t lend = buf_line_end(&ed->buf, line);
            ed->sels.items[i] = (MoriSel){ .start = lend, .end = lend };
        }
        ed->mode = MORI_MODE_INSERT;
        ed->insert_dirty = false;
        return true;
    }
    if (str8_eq(action, STR8_LIT("open-below"))) {
        size_t cur = sel_cursor_start(&ed->buf, selset_primary(&ed->sels));
        size_t line = 0;
        buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
        size_t lend = buf_line_end(&ed->buf, line);
        buf_insert(&ed->buf, lend, "\n", 1);
        selset_reset_single(&ed->sels, (MoriSel){ .start = lend + 1, .end = lend + 1 });
        ed->mode = MORI_MODE_INSERT;
        ed->insert_dirty = true;
        return true;
    }
    if (str8_eq(action, STR8_LIT("open-above"))) {
        size_t cur = sel_cursor_start(&ed->buf, selset_primary(&ed->sels));
        size_t line = 0;
        buf_byte_to_line_col(&ed->buf, cur, &line, NULL);
        size_t lstart = buf_line_start(&ed->buf, line);
        buf_insert(&ed->buf, lstart, "\n", 1);
        selset_reset_single(&ed->sels, (MoriSel){ .start = lstart, .end = lstart });
        ed->mode = MORI_MODE_INSERT;
        ed->insert_dirty = true;
        return true;
    }

    /* Operators */
    if (str8_eq(action, STR8_LIT("yank"))) {
        yank_primary(ed);
        set_status(ed, false, "yanked %zu bytes", ed->yank_reg.len);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("delete"))) {
        yank_primary(ed);
        selset_delete(&ed->sels, &ed->buf, true);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("change"))) {
        yank_primary(ed);
        selset_delete(&ed->sels, &ed->buf, false);
        enter_insert_mode(ed, false, true);
        return true;
    }
    if (str8_eq(action, STR8_LIT("paste-after"))) {
        if (ed->yank_reg.len > 0) {
            selset_insert_after(&ed->sels, &ed->buf, ed->yank_reg.data, ed->yank_reg.len, true);
        }
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("paste-before"))) {
        if (ed->yank_reg.len > 0) {
            selset_insert_before(&ed->sels, &ed->buf, ed->yank_reg.data, ed->yank_reg.len, true);
        }
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }
    if (str8_eq(action, STR8_LIT("replace-yank"))) {
        selset_replace_all(&ed->sels, &ed->buf,
                           ed->yank_reg.data ? ed->yank_reg.data : "",
                           ed->yank_reg.len, true);
        ed->mode = MORI_MODE_NORMAL;
        return true;
    }

    /* Undo / Redo / File */
    if (str8_eq(action, STR8_LIT("undo"))) {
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
        return true;
    }
    if (str8_eq(action, STR8_LIT("redo"))) {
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
        return true;
    }
    if (str8_eq(action, STR8_LIT("save"))) {
        editor_exec_command(ed, STR8_LIT("w"));
        return true;
    }
    if (str8_eq(action, STR8_LIT("quit"))) {
        editor_exec_command(ed, STR8_LIT("q"));
        return true;
    }

    return false;
}

/* =========================================================================
 * Mode Key Handlers (Prompt, Insert, CharOp, Normal/Select via Key Trie)
 * ========================================================================= */

static void execute_prompt_submit(MoriEditor *ed, MoriPromptKind kind, Str8 input) {
    if (kind == MORI_PROMPT_COMMAND) {
        editor_exec_command(ed, input);
        return;
    }

    if (input.len == 0) return;

    if (kind == MORI_PROMPT_SEARCH_FWD || kind == MORI_PROMPT_SEARCH_BWD) {
        if (!set_search_pattern(ed, input, MORI_RE_NONE)) return;
        bool fwd = (kind == MORI_PROMPT_SEARCH_FWD);
        if (!selset_search_next(&ed->sels, &ed->buf, ed->last_search, fwd, false)) {
            set_status(ed, true, "not found: %.*s", (int)input.len, input.data);
        }
        return;
    }

    /* Regex multi-selection prompts (s, S, Alt-k, Alt-K) */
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
        ok = selset_select_regex(&ed->sels, &ed->buf, re);
        set_status(ed, !ok, ok ? "selected %zu matches" : "no matches inside selections", ed->sels.count);
    } else if (kind == MORI_PROMPT_SPLIT_REGEX) {
        ok = selset_split_regex(&ed->sels, &ed->buf, re);
        set_status(ed, !ok, ok ? "split into %zu selections" : "nothing to split", ed->sels.count);
    } else if (kind == MORI_PROMPT_KEEP_REGEX) {
        ok = selset_filter_regex(&ed->sels, &ed->buf, re, true);
        set_status(ed, !ok, ok ? "kept %zu selections" : "no matching selections", ed->sels.count);
    } else if (kind == MORI_PROMPT_DROP_REGEX) {
        ok = selset_filter_regex(&ed->sels, &ed->buf, re, false);
        set_status(ed, !ok, ok ? "kept %zu non-matching selections" : "all selections dropped", ed->sels.count);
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

static void handle_charop_key(MoriEditor *ed, MoriKey k) {
    MoriCharOp op = ed->pending_charop;
    ed->pending_charop = MORI_CHAROP_NONE;
    set_status(ed, false, "");

    if (k.code != MORI_KEY_CHAR || (k.mods & (MORI_MOD_CTRL | MORI_MOD_ALT))) {
        return;
    }

    bool sticky = (ed->mode == MORI_MODE_SELECT);
    char ch = (k.cp < 128) ? (char)k.cp : 0;

    switch (op) {
        case MORI_CHAROP_FIND_FWD:
            selset_find_char(&ed->sels, &ed->buf, k.cp, true, false, sticky, ed->tab_width);
            break;
        case MORI_CHAROP_TILL_FWD:
            selset_find_char(&ed->sels, &ed->buf, k.cp, true, true, sticky, ed->tab_width);
            break;
        case MORI_CHAROP_FIND_BWD:
            selset_find_char(&ed->sels, &ed->buf, k.cp, false, false, sticky, ed->tab_width);
            break;
        case MORI_CHAROP_TILL_BWD:
            selset_find_char(&ed->sels, &ed->buf, k.cp, false, true, sticky, ed->tab_width);
            break;
        case MORI_CHAROP_SEL_INNER:
            if (!ch || !selset_select_delim(&ed->sels, &ed->buf, ch, true)) {
                set_status(ed, false, "no enclosing delimiter '%c'", ch ? ch : '?');
            }
            break;
        case MORI_CHAROP_SEL_AROUND:
            if (!ch || !selset_select_delim(&ed->sels, &ed->buf, ch, false)) {
                set_status(ed, false, "no enclosing delimiter '%c'", ch ? ch : '?');
            }
            break;
        case MORI_CHAROP_SURROUND_ADD:
            if (ch) selset_surround_add(&ed->sels, &ed->buf, ch, true);
            break;
        case MORI_CHAROP_SURROUND_DEL:
            if (!ch || !selset_surround_delete(&ed->sels, &ed->buf, ch, true)) {
                set_status(ed, false, "no surrounding delimiter '%c'", ch ? ch : '?');
            }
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

    /* Escape cancels any pending prefix immediately. */
    if (ed->pending_node && (k.code == MORI_KEY_ESC ||
        (k.code == MORI_KEY_CHAR && (k.mods & MORI_MOD_CTRL) && k.cp == 'c'))) {
        ed->pending_node = NULL;
        return;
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
        return;
    }

    if (next->child_count > 0) {
        /* Prefix node: stay pending so which-key popup renders its children! */
        ed->pending_node = next;
        return;
    }

    ed->pending_node = NULL;
    if (next->action) {
        editor_exec_action(ed, str8_from_cstr(next->action));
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
    keymap_init(&ed->keymap);
    keymap_load_defaults(&ed->keymap);
    ed->mode = MORI_MODE_NORMAL;
    ed->tab_width = 4;
    ed->view_rows = rows ? rows : 24;
    ed->view_cols = cols ? cols : 80;
    sb_init(&ed->prompt_buf);
    sb_init(&ed->last_search_pat);
    sb_init(&ed->yank_reg);
    sb_init(&ed->status_msg);
    ed->running = true;
    ed->needs_render = true;
}

void editor_free(MoriEditor *ed) {
    buf_free(&ed->buf);
    selset_free(&ed->sels);
    keymap_free(&ed->keymap);
    regex_free(ed->last_search);
    sb_free(&ed->prompt_buf);
    sb_free(&ed->last_search_pat);
    sb_free(&ed->yank_reg);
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
    ed->pending_node = NULL;
    ed->pending_charop = MORI_CHAROP_NONE;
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
                } else if (ed->mode == MORI_MODE_PROMPT) {
                    sb_push_str8(&ed->prompt_buf, ev->paste);
                } else {
                    selset_insert_before(&ed->sels, &ed->buf, ev->paste.data, ev->paste.len, true);
                }
                ed->needs_render = true;
            }
            break;
        case MORI_EV_KEY:
            if (ed->mode == MORI_MODE_PROMPT) {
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
 * Rendering (Mori Forest Theme, Multi-Selections, Which-Key Floating Box)
 * ========================================================================= */

static uint16_t gutter_width_for_lines(size_t nlines) {
    uint16_t digits = 1;
    size_t n = nlines;
    while (n >= 10) {
        n /= 10;
        digits++;
    }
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

static void render_which_key(const MoriEditor *ed, MoriGrid *grid) {
    const MoriKeyNode *node = ed->pending_node;
    if (!node || node->child_count == 0) return;

    uint16_t rows = grid->rows;
    uint16_t cols = grid->cols;
    if (rows < 6 || cols < 26) return;

    MoriColor bg_pop    = mori_hex(0x19231E);
    MoriColor fg_border = mori_hex(0x466251);
    MoriColor fg_title  = mori_hex(0xA7C98F);
    MoriColor fg_key    = mori_hex(0x95C27D);
    MoriColor fg_group  = mori_hex(0xD19A66);
    MoriColor fg_desc   = mori_hex(0xDCE2D4);

    MoriStyle st_pop    = { .fg = fg_desc,   .bg = bg_pop, .attr = 0 };
    MoriStyle st_border = { .fg = fg_border, .bg = bg_pop, .attr = 0 };
    MoriStyle st_title  = { .fg = fg_title,  .bg = bg_pop, .attr = MORI_ATTR_BOLD };
    MoriStyle st_key    = { .fg = fg_key,    .bg = bg_pop, .attr = MORI_ATTR_BOLD };
    MoriStyle st_group  = { .fg = fg_group,  .bg = bg_pop, .attr = MORI_ATTR_BOLD };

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

    grid_fill_rect(grid, top, left, box_h, box_w, st_pop);

    /* Rounded UTF-8 box border */
    grid_put_grapheme(grid, top, left, "╭", 3, 1, st_border);
    grid_put_grapheme(grid, top, (uint16_t)(left + box_w - 1), "╮", 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), left, "╰", 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), (uint16_t)(left + box_w - 1), "╯", 3, 1, st_border);

    for (uint16_t x = 1; x + 1 < box_w; x++) {
        grid_put_grapheme(grid, top, (uint16_t)(left + x), "─", 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), (uint16_t)(left + x), "─", 3, 1, st_border);
    }
    for (uint16_t y = 1; y + 1 < box_h; y++) {
        grid_put_grapheme(grid, (uint16_t)(top + y), left, "│", 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + y), (uint16_t)(left + box_w - 1), "│", 3, 1, st_border);
    }

    /* Group title on top border */
    if (node->label) {
        StrBuf title;
        sb_init(&title);
        sb_push_fmt(&title, " %s ", node->label);
        grid_put_str(grid, top, (uint16_t)(left + 2), (uint16_t)(box_w - 4), sb_as_str8(&title), st_title);
        sb_free(&title);
    }

    /* Render key -> description items */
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
        default:                       return ":";
    }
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

    MoriSel primary = selset_primary(&ed->sels);
    size_t pri_byte = (ed->mode == MORI_MODE_INSERT)
                        ? primary.start
                        : sel_cursor_start(&ed->buf, primary);
    size_t pri_line = 0, pri_col_bytes = 0;
    buf_byte_to_line_col(&ed->buf, pri_byte, &pri_line, &pri_col_bytes);
    size_t pri_col = compute_line_display_col(&ed->buf, pri_line, pri_byte, ed->tab_width);

    size_t scrolloff = text_rows > 12 ? 5 : (text_rows / 4);
    if (pri_line < ed->scroll_line + scrolloff) {
        ed->scroll_line = pri_line > scrolloff ? pri_line - scrolloff : 0;
    } else if (pri_line + scrolloff >= ed->scroll_line + text_rows) {
        ed->scroll_line = pri_line + scrolloff + 1 - text_rows;
    }
    if (ed->scroll_line >= nlines) ed->scroll_line = nlines > 0 ? nlines - 1 : 0;

    if (pri_col < ed->scroll_col) {
        ed->scroll_col = pri_col;
    } else if (text_cols > 0 && pri_col >= ed->scroll_col + text_cols) {
        ed->scroll_col = pri_col + 1 - text_cols;
    }

    StrBuf line_sb;
    sb_init(&line_sb);

    for (uint16_t r = 0; r < text_rows; r++) {
        size_t line_idx = ed->scroll_line + r;
        if (line_idx >= nlines) {
            if (gw > 0) grid_put_grapheme(grid, r, 0, "~", 1, 1, st_tilde);
            continue;
        }

        bool is_cur_line = (line_idx == pri_line);
        MoriStyle row_bg = is_cur_line ? st_curline : st_base;
        if (is_cur_line) {
            grid_fill_rect(grid, r, 0, 1, cols, st_curline);
        }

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

    /* Overlay floating which-key popup when a prefix key is pending */
    render_which_key(ed, grid);

    /* Statusline */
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
        } else if (ed->mode == MORI_MODE_PROMPT) {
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
            sb_push_fmt(&left, " [%zu/%zu sels]", ed->sels.primary + 1, ed->sels.count);
        }
        grid_put_str(grid, srow, c, (uint16_t)(cols - c), sb_as_str8(&left), st_status);
        sb_free(&left);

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
