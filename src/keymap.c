#include "keymap.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_cstr(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = mori_xmalloc(n + 1);
    memcpy(copy, s, n + 1);
    return copy;
}

static bool ascii_ieq(Str8 a, const char *lit) {
    size_t len = strlen(lit);
    if (a.len != len) return false;
    for (size_t i = 0; i < len; i++) {
        if (tolower((unsigned char)a.data[i]) != tolower((unsigned char)lit[i])) {
            return false;
        }
    }
    return true;
}

bool keymap_key_eq(MoriKey a, MoriKey b) {
    if (a.code != b.code) return false;
    if (a.code == MORI_KEY_CHAR) {
        /* For printable ASCII letters without Ctrl/Alt, case already encodes Shift. */
        uint32_t am = a.mods;
        uint32_t bm = b.mods;
        if (!(am & (MORI_MOD_CTRL | MORI_MOD_ALT | MORI_MOD_SUPER)) &&
            !(bm & (MORI_MOD_CTRL | MORI_MOD_ALT | MORI_MOD_SUPER))) {
            am &= ~(uint32_t)MORI_MOD_SHIFT;
            bm &= ~(uint32_t)MORI_MOD_SHIFT;
        }
        return a.cp == b.cp && am == bm;
    }
    return a.mods == b.mods;
}

bool keymap_parse_key(Str8 spec, MoriKey *out_key) {
    memset(out_key, 0, sizeof(*out_key));
    if (spec.len == 0) return false;

    /* Single literal character (including multibyte UTF-8) */
    if (!(spec.len >= 3 && spec.data[0] == '<' && spec.data[spec.len - 1] == '>')) {
        int32_t cp = 0;
        size_t n = mori_utf8_decode(spec.data, spec.len, &cp);
        if (n != spec.len) return false;
        out_key->code = MORI_KEY_CHAR;
        out_key->cp = cp;
        if (cp >= 'A' && cp <= 'Z') out_key->mods |= MORI_MOD_SHIFT;
        return true;
    }

    /* Bracketed spec: <space>, <C-r>, <A-k>, <A-S-k>, <S-tab>, <ret>, ... */
    Str8 inner = str8_slice(spec, 1, spec.len - 1);
    uint32_t mods = MORI_MOD_NONE;

    while (inner.len >= 2 && inner.data[1] == '-') {
        char m = (char)toupper((unsigned char)inner.data[0]);
        if (m == 'C')      mods |= MORI_MOD_CTRL;
        else if (m == 'A' || m == 'M') mods |= MORI_MOD_ALT;
        else if (m == 'S') mods |= MORI_MOD_SHIFT;
        else break;
        inner = str8_slice(inner, 2, inner.len);
    }

    out_key->mods = mods;

    if (ascii_ieq(inner, "space") || ascii_ieq(inner, "spc")) {
        out_key->code = MORI_KEY_CHAR;
        out_key->cp = ' ';
        return true;
    }
    if (ascii_ieq(inner, "esc"))       { out_key->code = MORI_KEY_ESC; return true; }
    if (ascii_ieq(inner, "ret") || ascii_ieq(inner, "enter") || ascii_ieq(inner, "cr")) {
        out_key->code = MORI_KEY_ENTER;
        return true;
    }
    if (ascii_ieq(inner, "tab"))       { out_key->code = MORI_KEY_TAB; return true; }
    if (ascii_ieq(inner, "bs") || ascii_ieq(inner, "backspace")) {
        out_key->code = MORI_KEY_BACKSPACE;
        return true;
    }
    if (ascii_ieq(inner, "del") || ascii_ieq(inner, "delete")) {
        out_key->code = MORI_KEY_DELETE;
        return true;
    }
    if (ascii_ieq(inner, "up"))        { out_key->code = MORI_KEY_UP; return true; }
    if (ascii_ieq(inner, "down"))      { out_key->code = MORI_KEY_DOWN; return true; }
    if (ascii_ieq(inner, "left"))      { out_key->code = MORI_KEY_LEFT; return true; }
    if (ascii_ieq(inner, "right"))     { out_key->code = MORI_KEY_RIGHT; return true; }
    if (ascii_ieq(inner, "home"))      { out_key->code = MORI_KEY_HOME; return true; }
    if (ascii_ieq(inner, "end"))       { out_key->code = MORI_KEY_END; return true; }
    if (ascii_ieq(inner, "pgup"))      { out_key->code = MORI_KEY_PAGE_UP; return true; }
    if (ascii_ieq(inner, "pgdn"))      { out_key->code = MORI_KEY_PAGE_DOWN; return true; }
    if (ascii_ieq(inner, "lt"))        { out_key->code = MORI_KEY_CHAR; out_key->cp = '<'; return true; }
    if (ascii_ieq(inner, "gt"))        { out_key->code = MORI_KEY_CHAR; out_key->cp = '>'; return true; }

    int32_t cp = 0;
    size_t n = mori_utf8_decode(inner.data, inner.len, &cp);
    if (n == inner.len) {
        out_key->code = MORI_KEY_CHAR;
        out_key->cp = cp;
        if (cp >= 'A' && cp <= 'Z') out_key->mods |= MORI_MOD_SHIFT;
        return true;
    }
    return false;
}

void keymap_format_key(MoriKey key, StrBuf *out) {
    if (key.mods & MORI_MOD_CTRL)  sb_push_cstr(out, "C-");
    if (key.mods & MORI_MOD_ALT)   sb_push_cstr(out, "A-");
    if ((key.mods & MORI_MOD_SHIFT) && key.code != MORI_KEY_CHAR) {
        sb_push_cstr(out, "S-");
    }
    switch (key.code) {
        case MORI_KEY_CHAR:
            if (key.cp == ' ') {
                sb_push_cstr(out, "Space");
            } else {
                char u[4];
                size_t n = mori_utf8_encode(key.cp, u);
                sb_push_bytes(out, u, n);
            }
            break;
        case MORI_KEY_ESC:       sb_push_cstr(out, "Esc"); break;
        case MORI_KEY_ENTER:     sb_push_cstr(out, "Ret"); break;
        case MORI_KEY_TAB:       sb_push_cstr(out, "Tab"); break;
        case MORI_KEY_BACKSPACE: sb_push_cstr(out, "BS"); break;
        case MORI_KEY_DELETE:    sb_push_cstr(out, "Del"); break;
        case MORI_KEY_UP:        sb_push_cstr(out, "Up"); break;
        case MORI_KEY_DOWN:      sb_push_cstr(out, "Down"); break;
        case MORI_KEY_LEFT:      sb_push_cstr(out, "Left"); break;
        case MORI_KEY_RIGHT:     sb_push_cstr(out, "Right"); break;
        case MORI_KEY_HOME:      sb_push_cstr(out, "Home"); break;
        case MORI_KEY_END:       sb_push_cstr(out, "End"); break;
        case MORI_KEY_PAGE_UP:   sb_push_cstr(out, "PgUp"); break;
        case MORI_KEY_PAGE_DOWN: sb_push_cstr(out, "PgDn"); break;
        default:                 sb_push_cstr(out, "?"); break;
    }
}

static MoriKeyNode *node_new(MoriKey key) {
    MoriKeyNode *n = mori_xcalloc(1, sizeof(MoriKeyNode));
    n->key = key;
    return n;
}

static void node_free(MoriKeyNode *n) {
    if (!n) return;
    free(n->label);
    free(n->action);
    for (size_t i = 0; i < n->child_count; i++) {
        node_free(n->children[i]);
    }
    free(n->children);
    free(n);
}

static MoriKeyNode *node_find_or_add(MoriKeyNode *parent, MoriKey key) {
    for (size_t i = 0; i < parent->child_count; i++) {
        if (keymap_key_eq(parent->children[i]->key, key)) {
            return parent->children[i];
        }
    }
    if (parent->child_count == parent->child_cap) {
        size_t cap = parent->child_cap ? parent->child_cap * 2 : 8;
        parent->children = mori_xrealloc(parent->children, cap * sizeof(MoriKeyNode *));
        parent->child_cap = cap;
    }
    MoriKeyNode *child = node_new(key);
    parent->children[parent->child_count++] = child;
    return child;
}

void keymap_init(MoriKeymap *km) {
    km->root = node_new((MoriKey){ 0 });
}

void keymap_free(MoriKeymap *km) {
    node_free(km->root);
    km->root = NULL;
}

static MoriKeyNode *walk_or_create_seq(MoriKeymap *km, const char *seq) {
    if (!km->root || !seq) return NULL;
    MoriKeyNode *cur = km->root;
    const char *p = seq;
    size_t count = 0;

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        Str8 tok = { .data = start, .len = (size_t)(p - start) };

        MoriKey k;
        if (!keymap_parse_key(tok, &k)) return NULL;
        cur = node_find_or_add(cur, k);
        count++;
    }
    return count > 0 ? cur : NULL;
}

bool keymap_bind(MoriKeymap *km, const char *seq, const char *action, const char *label) {
    MoriKeyNode *node = walk_or_create_seq(km, seq);
    if (!node) return false;
    free(node->action);
    free(node->label);
    node->action = dup_cstr(action);
    node->label = dup_cstr(label ? label : action);
    return true;
}

bool keymap_set_group(MoriKeymap *km, const char *seq, const char *label) {
    MoriKeyNode *node = walk_or_create_seq(km, seq);
    if (!node) return false;
    free(node->label);
    node->label = dup_cstr(label);
    return true;
}

const MoriKeyNode *keymap_step(const MoriKeyNode *node, MoriKey key) {
    if (!node) return NULL;
    for (size_t i = 0; i < node->child_count; i++) {
        if (keymap_key_eq(node->children[i]->key, key)) {
            return node->children[i];
        }
    }
    return NULL;
}

void keymap_load_defaults(MoriKeymap *km) {
    /* Core motions (Normal / Select) */
    keymap_bind(km, "h",       "move-left",          "move left");
    keymap_bind(km, "j",       "move-down",          "move down");
    keymap_bind(km, "k",       "move-up",            "move up");
    keymap_bind(km, "l",       "move-right",         "move right");
    keymap_bind(km, "<left>",  "move-left",          "move left");
    keymap_bind(km, "<down>",  "move-down",          "move down");
    keymap_bind(km, "<up>",    "move-up",            "move up");
    keymap_bind(km, "<right>", "move-right",         "move right");
    keymap_bind(km, "<home>",  "goto-line-start",    "line start");
    keymap_bind(km, "<end>",   "goto-line-end",      "line end");
    keymap_bind(km, "<pgup>",  "page-up",            "page up");
    keymap_bind(km, "<pgdn>",  "page-down",          "page down");
    keymap_bind(km, "<C-u>",   "half-page-up",       "half page up");
    keymap_bind(km, "<C-d>",   "half-page-down",     "half page down");

    /* Kakoune Shift-extend motions */
    keymap_bind(km, "H",       "extend-left",        "extend left");
    keymap_bind(km, "J",       "extend-down",        "extend down");
    keymap_bind(km, "K",       "extend-up",          "extend up");
    keymap_bind(km, "L",       "extend-right",       "extend right");

    /* Word & line motions */
    keymap_bind(km, "w",       "word-next",          "next word");
    keymap_bind(km, "W",       "extend-word-next",   "extend next word");
    keymap_bind(km, "b",       "word-prev",          "prev word");
    keymap_bind(km, "B",       "extend-word-prev",   "extend prev word");
    keymap_bind(km, "e",       "word-end",           "word end");
    keymap_bind(km, "E",       "extend-word-end",    "extend word end");
    keymap_bind(km, "x",       "select-line",        "select line");
    keymap_bind(km, "X",       "extend-line",        "extend line");

    /* Fast jump-to-char (f / t / F / T) */
    keymap_bind(km, "f",       "find-char-fwd",      "find char");
    keymap_bind(km, "t",       "till-char-fwd",      "till char");
    keymap_bind(km, "F",       "find-char-bwd",      "find char back");
    keymap_bind(km, "T",       "till-char-bwd",      "till char back");

    /* Mode & selection manipulation */
    keymap_bind(km, "v",       "toggle-select",      "select mode");
    keymap_bind(km, "<esc>",   "normal-collapse",    "collapse");
    keymap_bind(km, "<C-c>",   "normal-collapse",    "collapse");
    keymap_bind(km, ";",       "collapse-sel",       "collapse selection");
    keymap_bind(km, "<A-;>",   "flip-sel",           "flip anchor/head");
    keymap_bind(km, ",",       "keep-primary",       "keep primary sel");
    keymap_bind(km, "<A-,>",   "remove-primary",     "remove primary sel");
    keymap_bind(km, ")",       "rotate-sel-next",    "next selection");
    keymap_bind(km, "(",       "rotate-sel-prev",    "prev selection");
    keymap_bind(km, "%",       "select-all",         "select buffer");
    keymap_bind(km, "C",       "copy-cursor-down",   "cursor below");
    keymap_bind(km, "<A-C>",   "copy-cursor-up",     "cursor above");
    keymap_bind(km, "<A-s>",   "split-lines",        "split on lines");

    /* Search & regex multi-selection */
    keymap_bind(km, "/",       "prompt-search-fwd",  "search forward");
    keymap_bind(km, "?",       "prompt-search-bwd",  "search backward");
    keymap_bind(km, "n",       "search-next",        "next match");
    keymap_bind(km, "N",       "search-prev",        "prev match");
    keymap_bind(km, "*",       "search-selection",   "search selection");
    keymap_bind(km, "s",       "prompt-select-re",   "select regex");
    keymap_bind(km, "S",       "prompt-split-re",    "split regex");
    keymap_bind(km, "<A-k>",   "prompt-keep-re",     "keep matching");
    keymap_bind(km, "<A-K>",   "prompt-drop-re",     "drop matching");

    /* Unix selection pipes (|, !, Alt-!, $) */
    keymap_bind(km, "|",       "prompt-pipe-replace","pipe replace");
    keymap_bind(km, "!",       "prompt-pipe-before", "pipe insert before");
    keymap_bind(km, "<A-!>",   "prompt-pipe-after",  "pipe insert after");
    keymap_bind(km, "$",       "prompt-pipe-filter", "filter sel by exit");

    /* Insert & operators */
    keymap_bind(km, "i",       "insert-before",      "insert");
    keymap_bind(km, "a",       "insert-after",       "append");
    keymap_bind(km, "I",       "insert-line-start",  "insert line start");
    keymap_bind(km, "A",       "insert-line-end",    "append line end");
    keymap_bind(km, "o",       "open-below",         "open line below");
    keymap_bind(km, "O",       "open-above",         "open line above");
    keymap_bind(km, "y",       "yank",               "yank");
    keymap_bind(km, "d",       "delete",             "delete");
    keymap_bind(km, "<del>",   "delete",             "delete");
    keymap_bind(km, "c",       "change",             "change");
    keymap_bind(km, "p",       "paste-after",        "paste after");
    keymap_bind(km, "P",       "paste-before",       "paste before");
    keymap_bind(km, "R",       "replace-yank",       "replace with yank");
    keymap_bind(km, "u",       "undo",               "undo");
    keymap_bind(km, "U",       "redo",               "redo");
    keymap_bind(km, "<C-r>",   "redo",               "redo");
    keymap_bind(km, ":",       "prompt-command",     "command");
    keymap_bind(km, "<C-q>",   "quit",               "quit");

    /* Goto menu (`g`) */
    keymap_set_group(km, "g",  "goto");
    keymap_bind(km, "g g",     "goto-top",           "file start / line N");
    keymap_bind(km, "g e",     "goto-bottom",        "file end / line N");
    keymap_bind(km, "G",       "goto-bottom",        "file end / line N");
    keymap_bind(km, "g h",     "goto-line-start",    "line start");
    keymap_bind(km, "g l",     "goto-line-end",      "line end");
    keymap_bind(km, "g s",     "goto-first-nonblank","first non-blank");
    keymap_bind(km, "g f",     "goto-location",      "file:line:col");
    keymap_bind(km, "g n",     "buffer-next",        "next buffer");
    keymap_bind(km, "g p",     "buffer-prev",        "prev buffer");

    /* Output buffer jump on Enter */
    keymap_bind(km, "<ret>",   "output-jump",        "jump / next line");

    /* Match & surround menu (`m`) */
    keymap_set_group(km, "m",  "match");
    keymap_bind(km, "m m",     "match-bracket",      "matching bracket");
    keymap_bind(km, "m i",     "select-inner",       "select inside");
    keymap_bind(km, "m a",     "select-around",      "select around");
    keymap_bind(km, "m s",     "surround-add",       "surround add");
    keymap_bind(km, "m d",     "surround-delete",    "surround delete");

    /* Bracketed navigation (`[` and `]`) */
    keymap_set_group(km, "[",  "prev");
    keymap_bind(km, "[ p",     "prev-paragraph",     "prev paragraph");
    keymap_bind(km, "[ s",     "search-prev",        "prev search match");
    keymap_bind(km, "[ b",     "buffer-prev",        "prev buffer");
    keymap_bind(km, "[ q",     "loc-prev",           "prev location");
    keymap_bind(km, "[ <space>","add-blank-above",   "blank line above");

    keymap_set_group(km, "]",  "next");
    keymap_bind(km, "] p",     "next-paragraph",     "next paragraph");
    keymap_bind(km, "] s",     "search-next",        "next search match");
    keymap_bind(km, "] b",     "buffer-next",        "next buffer");
    keymap_bind(km, "] q",     "loc-next",           "next location");
    keymap_bind(km, "] <space>","add-blank-below",   "blank line below");

    /* Space leader menu (`<space>`) */
    keymap_set_group(km, "<space>",   "space");
    keymap_bind(km, "<space> f",      "picker-files",     "file picker");
    keymap_bind(km, "<space> b",      "picker-buffers",   "buffer picker");
    keymap_bind(km, "<space> /",      "prompt-grep",      "project grep");
    keymap_bind(km, "<space> !",      "prompt-shell",     "shell -> *cmd*");
    keymap_bind(km, "<space> s",      "prompt-select-re", "select regex");
    keymap_bind(km, "<space> d",      "buffer-close",     "close buffer");
    keymap_bind(km, "<space> p",      "buffer-pin",       "pin buffer");
    keymap_bind(km, "<space> y",      "yank-clipboard",   "yank clipboard");
    keymap_bind(km, "<space> Y",      "yank-clipboard-all","yank all clip");
    keymap_bind(km, "<space> P",      "paste-clipboard",  "paste clipboard");
    keymap_bind(km, "<space> R",      "replace-clipboard","replace clip");
    keymap_bind(km, "<space> a",      "select-all",       "select buffer");
    keymap_bind(km, "<space> q",      "quit",             "quit");

    /* Window split sub-menu (`<space> w`) */
    keymap_set_group(km, "<space> w", "window");
    keymap_bind(km, "<space> w v",    "split-vertical",   "vertical split");
    keymap_bind(km, "<space> w s",    "split-horizontal", "horizontal split");
    keymap_bind(km, "<space> w h",    "win-left",         "focus left");
    keymap_bind(km, "<space> w j",    "win-down",         "focus down");
    keymap_bind(km, "<space> w k",    "win-up",           "focus up");
    keymap_bind(km, "<space> w l",    "win-right",        "focus right");
    keymap_bind(km, "<space> w w",    "win-next",         "cycle window");
    keymap_bind(km, "<space> w q",    "win-close",        "close window");
    keymap_bind(km, "<space> w o",    "win-only",         "close other wins");
    keymap_bind(km, "<space> w S",    "save",             "save buffer");
}
