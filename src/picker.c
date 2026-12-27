#include "picker.h"

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = mori_xmalloc(n + 1);
    memcpy(copy, s, n + 1);
    return copy;
}

static bool is_boundary_char(char c) {
    return c == '/' || c == '\\' || c == '_' || c == '-' || c == '.' || c == ' ';
}

bool fuzzy_match(Str8 query, Str8 text, int32_t *out_score,
                 size_t *out_positions, size_t max_pos, size_t *out_pos_count) {
    if (out_pos_count) *out_pos_count = 0;
    if (query.len == 0) {
        if (out_score) *out_score = -(int32_t)text.len;
        return true;
    }
    if (query.len > text.len) {
        if (out_score) *out_score = INT32_MIN;
        return false;
    }

    /* Find last path separator so basename matches score higher. */
    size_t basename_start = 0;
    for (size_t i = 0; i < text.len; i++) {
        if (text.data[i] == '/' || text.data[i] == '\\') {
            basename_start = i + 1;
        }
    }

    /* First verify subsequence match and record greedy-best positions. */
    size_t qi = 0;
    int32_t score = 0;
    size_t prev_match = SIZE_MAX;
    size_t pos_count = 0;

    for (size_t ti = 0; ti < text.len && qi < query.len; ti++) {
        unsigned char qc = (unsigned char)query.data[qi];
        unsigned char tc = (unsigned char)text.data[ti];
        if (tolower(qc) == tolower(tc)) {
            int32_t bonus = 10;
            if (qc == tc) bonus += 4; /* exact case match */
            if (ti == 0 || ti == basename_start) bonus += 24;
            else if (is_boundary_char(text.data[ti - 1])) bonus += 20;
            else if (isupper(tc) && islower((unsigned char)text.data[ti - 1])) bonus += 16; /* camelCase */

            if (prev_match != SIZE_MAX) {
                if (ti == prev_match + 1) {
                    bonus += 18; /* consecutive run */
                } else {
                    int32_t gap = (int32_t)(ti - prev_match - 1);
                    bonus -= MORI_MIN(gap, 12);
                }
            }
            if (ti >= basename_start) bonus += 6;

            score += bonus;
            if (out_positions && pos_count < max_pos) {
                out_positions[pos_count++] = ti;
            }
            prev_match = ti;
            qi++;
        }
    }

    if (qi < query.len) {
        if (out_score) *out_score = INT32_MIN;
        if (out_pos_count) *out_pos_count = 0;
        return false;
    }

    /* Mild penalty for longer candidate strings so concise matches win ties. */
    score -= (int32_t)(text.len / 2);
    if (out_score) *out_score = score;
    if (out_pos_count) *out_pos_count = pos_count;
    return true;
}

/* =========================================================================
 * Picker State & Filtering
 * ========================================================================= */

void picker_init(MoriPicker *p) {
    memset(p, 0, sizeof(*p));
    sb_init(&p->query);
}

void picker_clear(MoriPicker *p) {
    for (size_t i = 0; i < p->item_count; i++) {
        free(p->items[i].label);
        free(p->items[i].badge);
    }
    p->item_count = 0;
    p->match_count = 0;
    p->selected = 0;
    p->scroll = 0;
    sb_clear(&p->query);
    free(p->title);
    p->title = NULL;
    p->kind = MORI_PICKER_NONE;
}

void picker_free(MoriPicker *p) {
    picker_clear(p);
    free(p->items);
    free(p->matches);
    sb_free(&p->query);
    memset(p, 0, sizeof(*p));
}

void picker_open(MoriPicker *p, MoriPickerKind kind, const char *title) {
    picker_clear(p);
    p->kind = kind;
    p->title = dup_str(title ? title : "picker");
}

void picker_add_item(MoriPicker *p, const char *label, const char *badge, uint32_t id) {
    if (p->item_count == p->item_cap) {
        size_t cap = p->item_cap ? p->item_cap * 2 : 32;
        p->items = mori_xrealloc(p->items, cap * sizeof(MoriPickerItem));
        p->item_cap = cap;
    }
    p->items[p->item_count++] = (MoriPickerItem){
        .label = dup_str(label ? label : ""),
        .badge = badge && badge[0] ? dup_str(badge) : NULL,
        .id = id,
    };
}

static int cmp_picker_match(const void *a, const void *b) {
    const MoriPickerMatch *ma = (const MoriPickerMatch *)a;
    const MoriPickerMatch *mb = (const MoriPickerMatch *)b;
    if (ma->score != mb->score) return ma->score > mb->score ? -1 : 1;
    return ma->item_idx < mb->item_idx ? -1 : 1;
}

void picker_refilter(MoriPicker *p) {
    if (p->item_count > p->match_cap) {
        p->matches = mori_xrealloc(p->matches, p->item_count * sizeof(MoriPickerMatch));
        p->match_cap = p->item_count;
    }
    p->match_count = 0;

    Str8 q = sb_as_str8(&p->query);
    for (size_t i = 0; i < p->item_count; i++) {
        int32_t score = 0;
        if (fuzzy_match(q, str8_from_cstr(p->items[i].label), &score, NULL, 0, NULL)) {
            p->matches[p->match_count++] = (MoriPickerMatch){
                .item_idx = i,
                .score = score,
            };
        }
    }

    if (q.len > 0 && p->match_count > 1) {
        qsort(p->matches, p->match_count, sizeof(MoriPickerMatch), cmp_picker_match);
    }

    if (p->match_count == 0) {
        p->selected = 0;
        p->scroll = 0;
    } else if (p->selected >= p->match_count) {
        p->selected = p->match_count - 1;
    }
}

void picker_move(MoriPicker *p, int delta) {
    if (p->match_count == 0) return;
    long long next = (long long)p->selected + delta;
    if (next < 0) next = (long long)(p->match_count - 1);
    else if ((size_t)next >= p->match_count) next = 0;
    p->selected = (size_t)next;
}

const MoriPickerItem *picker_selected_item(const MoriPicker *p) {
    if (p->match_count == 0 || p->selected >= p->match_count) return NULL;
    return &p->items[p->matches[p->selected].item_idx];
}

/* =========================================================================
 * Workspace File Enumeration (.gitignore-aware via git, POSIX fallback)
 * ========================================================================= */

static bool should_skip_dir(const char *name) {
    static const char *ignored[] = {
        ".git", ".hg", ".svn", ".zig-cache", "zig-out",
        "node_modules", "target", "__pycache__", ".cache", ".venv", "vendor",
    };
    for (size_t i = 0; i < MORI_ARRAY_LEN(ignored); i++) {
        if (strcmp(name, ignored[i]) == 0) return true;
    }
    return false;
}

static void walk_dir_recursive(MoriPicker *p, const char *root, const char *rel,
                               size_t max_files, int depth) {
    if (p->item_count >= max_files || depth > 12) return;

    StrBuf full;
    sb_init(&full);
    if (rel && rel[0]) {
        sb_push_fmt(&full, "%s/%s", root, rel);
    } else {
        sb_push_cstr(&full, root);
    }

    DIR *dir = opendir(sb_cstr(&full));
    sb_free(&full);
    if (!dir) return;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && p->item_count < max_files) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strcmp(ent->d_name, ".DS_Store") == 0) continue;

        StrBuf child_rel;
        sb_init(&child_rel);
        if (rel && rel[0]) sb_push_fmt(&child_rel, "%s/%s", rel, ent->d_name);
        else sb_push_cstr(&child_rel, ent->d_name);

        StrBuf child_full;
        sb_init(&child_full);
        sb_push_fmt(&child_full, "%s/%s", root, sb_cstr(&child_rel));

        struct stat st;
        if (lstat(sb_cstr(&child_full), &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                if (!should_skip_dir(ent->d_name)) {
                    walk_dir_recursive(p, root, sb_cstr(&child_rel), max_files, depth + 1);
                }
            } else if (S_ISREG(st.st_mode)) {
                picker_add_item(p, sb_cstr(&child_rel), NULL, 0);
            }
        }
        sb_free(&child_full);
        sb_free(&child_rel);
    }
    closedir(dir);
}

static bool try_populate_via_git(MoriPicker *p, const char *root_dir, size_t max_files) {
    /* Only try git when root_dir is "." or contains .git */
    StrBuf git_check;
    sb_init(&git_check);
    sb_push_fmt(&git_check, "%s/.git", root_dir);
    struct stat st;
    bool has_git = (stat(sb_cstr(&git_check), &st) == 0);
    sb_free(&git_check);
    if (!has_git) return false;

    StrBuf cmd;
    sb_init(&cmd);
    sb_push_fmt(&cmd, "git -C '%s' ls-files --cached --others --exclude-standard 2>/dev/null", root_dir);
    FILE *fp = popen(sb_cstr(&cmd), "r");
    sb_free(&cmd);
    if (!fp) return false;

    char line[1024];
    while (fgets(line, sizeof(line), fp) && p->item_count < max_files) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len > 0) {
            picker_add_item(p, line, NULL, 0);
        }
    }
    int status = pclose(fp);
    return (status == 0 && p->item_count > 0);
}

void picker_populate_files(MoriPicker *p, const char *root_dir, size_t max_files) {
    const char *root = (root_dir && root_dir[0]) ? root_dir : ".";
    if (max_files == 0) max_files = 4096;

    if (!try_populate_via_git(p, root, max_files)) {
        walk_dir_recursive(p, root, "", max_files, 0);
    }
    picker_refilter(p);
}

/* =========================================================================
 * Floating Picker Overlay Renderer
 * ========================================================================= */

void picker_render(const MoriPicker *p, MoriGrid *grid,
                   const MoriTheme *th, bool high_contrast) {
    if (p->kind == MORI_PICKER_NONE || !th) return;
    uint16_t rows = grid->rows;
    uint16_t cols = grid->cols;
    if (rows < 8 || cols < 30) return;

    MoriColor bg_pop    = th->popup_bg;
    MoriColor bg_sel    = th->popup_sel_bg;
    MoriColor fg_border = th->popup_border;
    MoriColor fg_title  = th->popup_title;
    MoriColor fg_text   = th->popup_fg;
    MoriColor fg_match  = th->popup_match;
    MoriColor fg_badge  = th->popup_badge;
    MoriColor fg_prompt = th->popup_key;

    uint8_t border_attr = high_contrast ? MORI_ATTR_BOLD : 0;
    MoriStyle st_pop    = { .fg = fg_text,   .bg = bg_pop, .attr = 0 };
    MoriStyle st_sel    = { .fg = th->sel_fg.kind == MORI_COLOR_RGB ? th->sel_fg : fg_text,
                            .bg = bg_sel,    .attr = MORI_ATTR_BOLD };
    MoriStyle st_border = { .fg = fg_border, .bg = bg_pop, .attr = border_attr };
    MoriStyle st_title  = { .fg = fg_title,  .bg = bg_pop, .attr = MORI_ATTR_BOLD };
    MoriStyle st_prompt = { .fg = fg_prompt, .bg = bg_pop, .attr = MORI_ATTR_BOLD };
    MoriStyle st_badge  = { .fg = fg_badge,  .bg = bg_pop, .attr = 0 };
    MoriStyle st_badge_s= { .fg = fg_title,  .bg = bg_sel, .attr = MORI_ATTR_BOLD };
    MoriStyle st_match  = { .fg = fg_match,  .bg = bg_pop, .attr = MORI_ATTR_BOLD };
    MoriStyle st_match_s= { .fg = fg_match,  .bg = bg_sel, .attr = MORI_ATTR_BOLD };

    uint16_t box_w = (uint16_t)MORI_MIN((uint32_t)(cols - 4), 76u);
    uint16_t box_h = (uint16_t)MORI_MIN((uint32_t)(rows - 4), 18u);
    uint16_t left = (uint16_t)((cols - box_w) / 2);
    uint16_t top = (uint16_t)((rows - 2 - box_h) / 2);

    grid_fill_rect(grid, top, left, box_h, box_w, st_pop);

    /* Rounded box by default, heavy high-contrast box in high_contrast mode */
    const char *tl = high_contrast ? "┏" : "╭";
    const char *tr = high_contrast ? "┓" : "╮";
    const char *bl = high_contrast ? "┗" : "╰";
    const char *br = high_contrast ? "┛" : "╯";
    const char *hz = high_contrast ? "━" : "─";
    const char *vt = high_contrast ? "┃" : "│";
    const char *ml = high_contrast ? "┣" : "├";
    const char *mr = high_contrast ? "┫" : "┤";

    grid_put_grapheme(grid, top, left, tl, 3, 1, st_border);
    grid_put_grapheme(grid, top, (uint16_t)(left + box_w - 1), tr, 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), left, bl, 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), (uint16_t)(left + box_w - 1), br, 3, 1, st_border);
    for (uint16_t x = 1; x + 1 < box_w; x++) {
        grid_put_grapheme(grid, top, (uint16_t)(left + x), hz, 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + 2), (uint16_t)(left + x), hz, 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + box_h - 1), (uint16_t)(left + x), hz, 3, 1, st_border);
    }
    for (uint16_t y = 1; y + 1 < box_h; y++) {
        grid_put_grapheme(grid, (uint16_t)(top + y), left, vt, 3, 1, st_border);
        grid_put_grapheme(grid, (uint16_t)(top + y), (uint16_t)(left + box_w - 1), vt, 3, 1, st_border);
    }
    grid_put_grapheme(grid, (uint16_t)(top + 2), left, ml, 3, 1, st_border);
    grid_put_grapheme(grid, (uint16_t)(top + 2), (uint16_t)(left + box_w - 1), mr, 3, 1, st_border);

    /* Title with match counts */
    StrBuf title;
    sb_init(&title);
    sb_push_fmt(&title, " %s (%zu/%zu) ", p->title ? p->title : "picker",
                p->match_count, p->item_count);
    grid_put_str(grid, top, (uint16_t)(left + 2), (uint16_t)(box_w - 4), sb_as_str8(&title), st_title);
    sb_free(&title);

    /* Query input line */
    uint16_t qrow = (uint16_t)(top + 1);
    grid_put_str(grid, qrow, (uint16_t)(left + 2), 2, STR8_LIT("> "), st_prompt);
    uint16_t qdrawn = grid_put_str(grid, qrow, (uint16_t)(left + 4), (uint16_t)(box_w - 6),
                                   sb_as_str8(&p->query), st_pop);

    /* List viewport */
    uint16_t list_top = (uint16_t)(top + 3);
    uint16_t list_rows = (uint16_t)(box_h - 4);
    size_t scroll = p->scroll;
    if (p->selected < scroll) scroll = p->selected;
    else if (list_rows > 0 && p->selected >= scroll + list_rows) scroll = p->selected + 1 - list_rows;

    Str8 q = sb_as_str8(&p->query);
    for (uint16_t r = 0; r < list_rows; r++) {
        size_t mi = scroll + r;
        if (mi >= p->match_count) break;
        const MoriPickerItem *it = &p->items[p->matches[mi].item_idx];
        bool is_sel = (mi == p->selected);
        uint16_t y = (uint16_t)(list_top + r);

        if (is_sel) {
            grid_fill_rect(grid, y, (uint16_t)(left + 1), 1, (uint16_t)(box_w - 2), st_sel);
            grid_put_grapheme(grid, y, (uint16_t)(left + 2), "▸", 3, 1, st_prompt);
        }

        size_t pos_arr[64];
        size_t pos_cnt = 0;
        if (q.len > 0) {
            (void)fuzzy_match(q, str8_from_cstr(it->label), NULL, pos_arr, 64, &pos_cnt);
        }

        uint16_t badge_w = it->badge ? (uint16_t)(strlen(it->badge) + 1) : 0;
        uint16_t max_lbl = box_w > (uint16_t)(6 + badge_w) ? (uint16_t)(box_w - 6 - badge_w) : 4;

        /* Render label highlighting matched characters */
        Str8 lbl = str8_from_cstr(it->label);
        size_t bp = 0;
        size_t pi = 0;
        uint16_t cx = (uint16_t)(left + 4);
        uint16_t limit = (uint16_t)(cx + max_lbl);
        while (bp < lbl.len && cx < limit) {
            size_t next = mori_utf8_next_grapheme(lbl.data, lbl.len, bp);
            uint32_t w = mori_utf8_grapheme_width(lbl.data + bp, next - bp, 4, 0);
            while (pi < pos_cnt && pos_arr[pi] < bp) pi++;
            bool is_hit = (pi < pos_cnt && pos_arr[pi] == bp);
            MoriStyle cst = is_sel ? (is_hit ? st_match_s : st_sel) : (is_hit ? st_match : st_pop);
            if (w > 0 && cx + w <= limit) {
                grid_put_grapheme(grid, y, cx, lbl.data + bp, next - bp, (uint8_t)w, cst);
                cx = (uint16_t)(cx + w);
            }
            bp = next;
        }

        if (it->badge) {
            uint16_t bx = (uint16_t)(left + box_w - 2 - strlen(it->badge));
            grid_put_str(grid, y, bx, (uint16_t)strlen(it->badge),
                         str8_from_cstr(it->badge), is_sel ? st_badge_s : st_badge);
        }
    }

    grid_set_cursor(grid, qrow, (uint16_t)(left + 4 + qdrawn), true, MORI_CURSOR_BAR);
}
