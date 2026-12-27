#include "layout.h"

#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * BSP Split Tree
 * ========================================================================= */

MoriSplitNode *layout_new_leaf(uint32_t win_id) {
    MoriSplitNode *n = mori_xcalloc(1, sizeof(MoriSplitNode));
    n->kind = MORI_SPLIT_LEAF;
    n->win_id = win_id;
    return n;
}

void layout_free(MoriSplitNode *node) {
    if (!node) return;
    layout_free(node->a);
    layout_free(node->b);
    free(node);
}

uint32_t layout_first_leaf(const MoriSplitNode *node) {
    if (!node) return 0;
    if (node->kind == MORI_SPLIT_LEAF) return node->win_id;
    return layout_first_leaf(node->a);
}

bool layout_split(MoriSplitNode *node, uint32_t target_win_id,
                  MoriSplitKind dir, uint32_t new_win_id) {
    if (!node || dir == MORI_SPLIT_LEAF) return false;
    if (node->kind == MORI_SPLIT_LEAF) {
        if (node->win_id != target_win_id) return false;
        node->kind = dir;
        node->a = layout_new_leaf(target_win_id);
        node->b = layout_new_leaf(new_win_id);
        node->win_id = 0;
        return true;
    }
    return layout_split(node->a, target_win_id, dir, new_win_id) ||
           layout_split(node->b, target_win_id, dir, new_win_id);
}

bool layout_close(MoriSplitNode **root_ptr, uint32_t target_win_id, uint32_t *out_next_win) {
    MoriSplitNode *node = *root_ptr;
    if (!node) return false;
    if (node->kind == MORI_SPLIT_LEAF) {
        /* Cannot close the sole remaining root leaf. */
        return false;
    }

    if (node->a && node->a->kind == MORI_SPLIT_LEAF && node->a->win_id == target_win_id) {
        MoriSplitNode *survivor = node->b;
        free(node->a);
        free(node);
        *root_ptr = survivor;
        if (out_next_win) *out_next_win = layout_first_leaf(survivor);
        return true;
    }
    if (node->b && node->b->kind == MORI_SPLIT_LEAF && node->b->win_id == target_win_id) {
        MoriSplitNode *survivor = node->a;
        free(node->b);
        free(node);
        *root_ptr = survivor;
        if (out_next_win) *out_next_win = layout_first_leaf(survivor);
        return true;
    }

    return layout_close(&node->a, target_win_id, out_next_win) ||
           layout_close(&node->b, target_win_id, out_next_win);
}

static MoriWindow *find_window_mut(MoriWindow *windows, size_t count, uint32_t id) {
    for (size_t i = 0; i < count; i++) {
        if (windows[i].id == id) return &windows[i];
    }
    return NULL;
}

void layout_compute(const MoriSplitNode *node,
                    uint16_t row, uint16_t col, uint16_t rows, uint16_t cols,
                    MoriWindow *windows, size_t win_count,
                    MoriDivider *divs, size_t *div_count, size_t max_divs) {
    if (!node || rows == 0 || cols == 0) return;

    if (node->kind == MORI_SPLIT_LEAF) {
        MoriWindow *w = find_window_mut(windows, win_count, node->win_id);
        if (w) {
            w->row = row;
            w->col = col;
            w->rows = rows;
            w->cols = cols;
        }
        return;
    }

    if (node->kind == MORI_SPLIT_VERTICAL) {
        if (cols < 3) {
            layout_compute(node->a, row, col, rows, cols, windows, win_count, divs, div_count, max_divs);
            layout_compute(node->b, row, col, rows, 0, windows, win_count, divs, div_count, max_divs);
            return;
        }
        uint16_t left_w = (uint16_t)((cols - 1) / 2);
        uint16_t right_w = (uint16_t)(cols - 1 - left_w);
        if (divs && div_count && *div_count < max_divs) {
            divs[(*div_count)++] = (MoriDivider){
                .vertical = true,
                .row = row,
                .col = (uint16_t)(col + left_w),
                .len = rows,
            };
        }
        layout_compute(node->a, row, col, rows, left_w, windows, win_count, divs, div_count, max_divs);
        layout_compute(node->b, row, (uint16_t)(col + left_w + 1), rows, right_w,
                       windows, win_count, divs, div_count, max_divs);
    } else {
        if (rows < 3) {
            layout_compute(node->a, row, col, rows, cols, windows, win_count, divs, div_count, max_divs);
            layout_compute(node->b, row, col, 0, cols, windows, win_count, divs, div_count, max_divs);
            return;
        }
        uint16_t top_h = (uint16_t)((rows - 1) / 2);
        uint16_t bot_h = (uint16_t)(rows - 1 - top_h);
        if (divs && div_count && *div_count < max_divs) {
            divs[(*div_count)++] = (MoriDivider){
                .vertical = false,
                .row = (uint16_t)(row + top_h),
                .col = col,
                .len = cols,
            };
        }
        layout_compute(node->a, row, col, top_h, cols, windows, win_count, divs, div_count, max_divs);
        layout_compute(node->b, (uint16_t)(row + top_h + 1), col, bot_h, cols,
                       windows, win_count, divs, div_count, max_divs);
    }
}

uint32_t layout_focus_dir(const MoriWindow *windows, size_t win_count,
                          uint32_t active_id, int dx, int dy) {
    const MoriWindow *cur = NULL;
    for (size_t i = 0; i < win_count; i++) {
        if (windows[i].id == active_id) {
            cur = &windows[i];
            break;
        }
    }
    if (!cur) return active_id;

    int cx = (int)cur->col + (int)cur->cols / 2;
    int cy = (int)cur->row + (int)cur->rows / 2;

    uint32_t best_id = active_id;
    long best_dist = LONG_MAX;

    for (size_t i = 0; i < win_count; i++) {
        const MoriWindow *w = &windows[i];
        if (w->id == active_id || w->rows == 0 || w->cols == 0) continue;

        int wx = (int)w->col + (int)w->cols / 2;
        int wy = (int)w->row + (int)w->rows / 2;
        int diff_x = wx - cx;
        int diff_y = wy - cy;

        if (dx < 0 && diff_x >= 0) continue;
        if (dx > 0 && diff_x <= 0) continue;
        if (dy < 0 && diff_y >= 0) continue;
        if (dy > 0 && diff_y <= 0) continue;

        /* Prefer primary-axis adjacency with secondary-axis overlap. */
        long dist = (long)(diff_x * diff_x + diff_y * diff_y);
        if (dist < best_dist) {
            best_dist = dist;
            best_id = w->id;
        }
    }
    return best_id;
}

uint32_t layout_other_window(const MoriWindow *windows, size_t win_count, uint32_t active_id) {
    for (size_t i = 0; i < win_count; i++) {
        if (windows[i].id != active_id) return windows[i].id;
    }
    return 0;
}

void layout_render_dividers(const MoriDivider *divs, size_t div_count,
                            MoriGrid *grid, const MoriTheme *th, bool high_contrast) {
    MoriStyle st_div = {
        .fg = th ? th->divider_fg : mori_color_default(),
        .bg = th ? th->bg : mori_color_default(),
        .attr = high_contrast ? MORI_ATTR_BOLD : 0,
    };
    const char *vch = high_contrast ? "┃" : "│";
    const char *hch = high_contrast ? "━" : "─";
    for (size_t i = 0; i < div_count; i++) {
        const MoriDivider *d = &divs[i];
        if (d->vertical) {
            for (uint16_t y = 0; y < d->len; y++) {
                grid_put_grapheme(grid, (uint16_t)(d->row + y), d->col, vch, 3, 1, st_div);
            }
        } else {
            for (uint16_t x = 0; x < d->len; x++) {
                grid_put_grapheme(grid, d->row, (uint16_t)(d->col + x), hch, 3, 1, st_div);
            }
        }
    }
}

/* =========================================================================
 * file:line:col Location Parser (for `gf` & Output Buffers)
 * ========================================================================= */

static bool is_path_tok_char(char c) {
    unsigned char u = (unsigned char)c;
    if (isalnum(u)) return true;
    return c == '/' || c == '.' || c == '_' || c == '-' || c == ':' || c == '+' || c == '~';
}

static bool parse_uint_span(Str8 s, size_t *out_val) {
    if (s.len == 0) return false;
    size_t val = 0;
    for (size_t i = 0; i < s.len; i++) {
        if (!isdigit((unsigned char)s.data[i])) return false;
        val = val * 10 + (size_t)(s.data[i] - '0');
    }
    *out_val = val;
    return true;
}

static bool parse_loc_token(Str8 tok, MoriLocation *out) {
    /* Strip surrounding quotes/punctuation */
    while (tok.len > 0 && (tok.data[0] == '"' || tok.data[0] == '\'' || tok.data[0] == '(' || tok.data[0] == '[')) {
        tok = str8_slice(tok, 1, tok.len);
    }
    while (tok.len > 0) {
        char last = tok.data[tok.len - 1];
        if (last == ':' || last == ',' || last == ';' || last == '"' || last == '\'' || last == ')' || last == ']') {
            tok = str8_slice(tok, 0, tok.len - 1);
        } else {
            break;
        }
    }
    if (tok.len == 0) return false;

    /* Parse left-to-right: path[:line[:col]][:matched_text] */
    size_t c1 = 0;
    while (c1 < tok.len && tok.data[c1] != ':') c1++;
    Str8 head = str8_slice(tok, 0, c1);
    if (head.len == 0 || head.len >= sizeof(out->path)) return false;

    size_t line = 0;
    size_t col = 0;

    if (c1 + 1 < tok.len) {
        size_t c2 = c1 + 1;
        while (c2 < tok.len && tok.data[c2] != ':') c2++;
        if (parse_uint_span(str8_slice(tok, c1 + 1, c2), &line)) {
            if (c2 + 1 < tok.len) {
                size_t c3 = c2 + 1;
                while (c3 < tok.len && tok.data[c3] != ':') c3++;
                (void)parse_uint_span(str8_slice(tok, c2 + 1, c3), &col);
            }
        }
    }

    memset(out, 0, sizeof(*out));
    memcpy(out->path, head.data, head.len);
    out->path[head.len] = '\0';
    out->line = line;
    out->col = col;
    return true;
}

bool mori_parse_location(Str8 line, size_t cursor_col, MoriLocation *out_loc) {
    if (line.len == 0) return false;

    /* 1. Try token surrounding cursor_col if cursor is on a path character. */
    if (cursor_col < line.len && is_path_tok_char(line.data[cursor_col])) {
        size_t a = cursor_col;
        while (a > 0 && is_path_tok_char(line.data[a - 1])) a--;
        size_t b = cursor_col;
        while (b < line.len && is_path_tok_char(line.data[b])) b++;
        if (parse_loc_token(str8_slice(line, a, b), out_loc)) {
            return true;
        }
    }

    /* 2. Fallback: first whitespace-delimited token on line (grep/compiler output). */
    size_t a = 0;
    while (a < line.len && (line.data[a] == ' ' || line.data[a] == '\t')) a++;
    size_t b = a;
    while (b < line.len && line.data[b] != ' ' && line.data[b] != '\t') b++;
    return parse_loc_token(str8_slice(line, a, b), out_loc);
}
