#include "render.h"

#include <stdlib.h>
#include <string.h>

static bool color_eq(MoriColor a, MoriColor b) {
    if (a.kind != b.kind) return false;
    if (a.kind == MORI_COLOR_DEFAULT) return true;
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static bool style_eq(MoriStyle a, MoriStyle b) {
    return a.attr == b.attr && color_eq(a.fg, b.fg) && color_eq(a.bg, b.bg);
}

static bool cell_eq(const MoriCell *a, const MoriCell *b) {
    if (a->width != b->width || a->byte_len != b->byte_len) return false;
    if (!style_eq(a->style, b->style)) return false;
    if (a->byte_len > 0 && memcmp(a->bytes, b->bytes, a->byte_len) != 0) return false;
    return true;
}

static MoriCell make_blank_cell(MoriStyle style) {
    MoriCell c;
    memset(&c, 0, sizeof(c));
    c.bytes[0] = ' ';
    c.byte_len = 1;
    c.width = 1;
    c.style = style;
    return c;
}

static MoriCell *cell_at(MoriCell *buf, uint16_t cols, uint16_t row, uint16_t col) {
    return &buf[(size_t)row * (size_t)cols + (size_t)col];
}

void grid_init(MoriGrid *g, uint16_t rows, uint16_t cols) {
    memset(g, 0, sizeof(*g));
    grid_resize(g, rows, cols);
}

void grid_free(MoriGrid *g) {
    free(g->front);
    free(g->back);
    memset(g, 0, sizeof(*g));
}

void grid_resize(MoriGrid *g, uint16_t rows, uint16_t cols) {
    if (rows == 0) rows = 1;
    if (cols == 0) cols = 1;
    if (g->rows == rows && g->cols == cols && g->front && g->back) {
        return;
    }

    free(g->front);
    free(g->back);
    size_t total = (size_t)rows * (size_t)cols;
    g->front = mori_xcalloc(total, sizeof(MoriCell));
    g->back = mori_xcalloc(total, sizeof(MoriCell));
    g->rows = rows;
    g->cols = cols;
    g->force_full = true;
    g->cursor_visible = true;
    g->cursor_style = MORI_CURSOR_BLOCK;

    MoriStyle def = { .fg = mori_color_default(), .bg = mori_color_default(), .attr = 0 };
    grid_clear(g, def);
}

void grid_clear(MoriGrid *g, MoriStyle style) {
    MoriCell blank = make_blank_cell(style);
    size_t total = (size_t)g->rows * (size_t)g->cols;
    for (size_t i = 0; i < total; i++) {
        g->back[i] = blank;
    }
}

void grid_fill_rect(MoriGrid *g, uint16_t row, uint16_t col, uint16_t h, uint16_t w, MoriStyle style) {
    MoriCell blank = make_blank_cell(style);
    uint16_t r_end = (uint16_t)MORI_MIN((uint32_t)row + h, (uint32_t)g->rows);
    uint16_t c_end = (uint16_t)MORI_MIN((uint32_t)col + w, (uint32_t)g->cols);
    for (uint16_t r = row; r < r_end; r++) {
        for (uint16_t c = col; c < c_end; c++) {
            *cell_at(g->back, g->cols, r, c) = blank;
        }
    }
}

static void clear_wide_orphan(MoriGrid *g, uint16_t row, uint16_t col) {
    MoriCell *cur = cell_at(g->back, g->cols, row, col);
    if (cur->width == 0 && col > 0) {
        /* Overwriting trailing half of a wide char: blank out its leading cell. */
        MoriCell *lead = cell_at(g->back, g->cols, row, (uint16_t)(col - 1));
        *lead = make_blank_cell(lead->style);
    } else if (cur->width == 2 && col + 1 < g->cols) {
        /* Overwriting leading half of a wide char: blank out its trailing cell. */
        MoriCell *trail = cell_at(g->back, g->cols, row, (uint16_t)(col + 1));
        *trail = make_blank_cell(trail->style);
    }
}

void grid_put_grapheme(MoriGrid *g, uint16_t row, uint16_t col,
                       const char *bytes, size_t len, uint8_t width, MoriStyle style) {
    if (row >= g->rows || col >= g->cols) return;
    if (width == 0) return;

    /* If a 2-column grapheme won't fit at the last column, draw a styled space instead. */
    if (width == 2 && col + 1 >= g->cols) {
        clear_wide_orphan(g, row, col);
        *cell_at(g->back, g->cols, row, col) = make_blank_cell(style);
        return;
    }

    clear_wide_orphan(g, row, col);
    if (width == 2) {
        clear_wide_orphan(g, row, (uint16_t)(col + 1));
    }

    MoriCell *c = cell_at(g->back, g->cols, row, col);
    memset(c, 0, sizeof(*c));
    size_t copy_len = len <= sizeof(c->bytes) ? len : sizeof(c->bytes);
    if (copy_len > 0 && bytes) {
        memcpy(c->bytes, bytes, copy_len);
    } else {
        c->bytes[0] = ' ';
        copy_len = 1;
    }
    c->byte_len = (uint8_t)copy_len;
    c->width = width;
    c->style = style;

    if (width == 2) {
        MoriCell *cont = cell_at(g->back, g->cols, row, (uint16_t)(col + 1));
        memset(cont, 0, sizeof(*cont));
        cont->width = 0;
        cont->byte_len = 0;
        cont->style = style;
    }
}

uint16_t grid_put_str(MoriGrid *g, uint16_t row, uint16_t col, uint16_t max_cols,
                      Str8 text, MoriStyle style) {
    if (row >= g->rows || col >= g->cols || max_cols == 0) return 0;
    uint16_t limit = (uint16_t)MORI_MIN((uint32_t)col + max_cols, (uint32_t)g->cols);
    uint16_t cur_col = col;
    size_t pos = 0;

    while (pos < text.len && cur_col < limit) {
        size_t next = mori_utf8_next_grapheme(text.data, text.len, pos);
        uint32_t w = mori_utf8_grapheme_width(text.data + pos, next - pos, 4, (uint32_t)(cur_col - col));
        if (w == 0) {
            pos = next;
            continue;
        }
        if (cur_col + w > limit) break;
        if (text.data[pos] == '\t') {
            for (uint32_t s = 0; s < w && cur_col < limit; s++) {
                grid_put_grapheme(g, row, cur_col++, " ", 1, 1, style);
            }
        } else {
            grid_put_grapheme(g, row, cur_col, text.data + pos, next - pos, (uint8_t)w, style);
            cur_col = (uint16_t)(cur_col + w);
        }
        pos = next;
    }
    return (uint16_t)(cur_col - col);
}

void grid_set_cursor(MoriGrid *g, uint16_t row, uint16_t col,
                     bool visible, MoriCursorStyle style) {
    g->cursor_row = row < g->rows ? row : (uint16_t)(g->rows - 1);
    g->cursor_col = col < g->cols ? col : (uint16_t)(g->cols - 1);
    g->cursor_visible = visible;
    g->cursor_style = style;
}

static void emit_sgr(StrBuf *out, MoriStyle st) {
    sb_push_cstr(out, "\x1b[0");
    if (st.attr & MORI_ATTR_BOLD)      sb_push_cstr(out, ";1");
    if (st.attr & MORI_ATTR_DIM)       sb_push_cstr(out, ";2");
    if (st.attr & MORI_ATTR_ITALIC)    sb_push_cstr(out, ";3");
    if (st.attr & MORI_ATTR_UNDERLINE) sb_push_cstr(out, ";4");
    if (st.attr & MORI_ATTR_REVERSE)   sb_push_cstr(out, ";7");

    if (st.fg.kind == MORI_COLOR_RGB) {
        sb_push_fmt(out, ";38;2;%u;%u;%u", st.fg.r, st.fg.g, st.fg.b);
    }
    if (st.bg.kind == MORI_COLOR_RGB) {
        sb_push_fmt(out, ";48;2;%u;%u;%u", st.bg.r, st.bg.g, st.bg.b);
    }
    sb_push_char(out, 'm');
}

void render_diff_to_sb(MoriGrid *g, StrBuf *out) {
    sb_clear(out);

    /* Begin DEC 2026 synchronized update & hide cursor during paint. */
    sb_push_cstr(out, "\x1b[?2026h\x1b[?25l");

    bool have_style = false;
    MoriStyle active_style;
    memset(&active_style, 0, sizeof(active_style));

    int cur_r = -1;
    int cur_c = -1;

    for (uint16_t r = 0; r < g->rows; r++) {
        for (uint16_t c = 0; c < g->cols; c++) {
            MoriCell *back = cell_at(g->back, g->cols, r, c);
            MoriCell *front = cell_at(g->front, g->cols, r, c);

            /* Skip trailing cell of wide grapheme (drawn by leading cell). */
            if (back->width == 0) {
                continue;
            }

            bool changed = g->force_full || !cell_eq(back, front);
            if (!changed && back->width == 2 && c + 1 < g->cols) {
                /* Also check trailing cell diff in case a wide char replaced two narrow ones. */
                changed = !cell_eq(cell_at(g->back, g->cols, r, (uint16_t)(c + 1)),
                                   cell_at(g->front, g->cols, r, (uint16_t)(c + 1)));
            }
            if (!changed) continue;

            if (cur_r != (int)r || cur_c != (int)c) {
                sb_push_fmt(out, "\x1b[%u;%uH", (unsigned)(r + 1), (unsigned)(c + 1));
                cur_r = (int)r;
                cur_c = (int)c;
            }

            if (!have_style || !style_eq(active_style, back->style)) {
                emit_sgr(out, back->style);
                active_style = back->style;
                have_style = true;
            }

            sb_push_bytes(out, back->bytes, back->byte_len);
            cur_c += (int)back->width;
        }
    }

    /* Reset attributes before positioning cursor. */
    if (have_style) {
        sb_push_cstr(out, "\x1b[0m");
    }

    /* Set cursor shape, position, and visibility. */
    if (g->cursor_visible) {
        const char *shape = "\x1b[2 q";
        if (g->cursor_style == MORI_CURSOR_UNDERLINE) shape = "\x1b[4 q";
        else if (g->cursor_style == MORI_CURSOR_BAR)  shape = "\x1b[6 q";
        sb_push_cstr(out, shape);
        sb_push_fmt(out, "\x1b[%u;%uH\x1b[?25h",
                    (unsigned)(g->cursor_row + 1), (unsigned)(g->cursor_col + 1));
    }

    /* End DEC 2026 synchronized update. */
    sb_push_cstr(out, "\x1b[?2026l");

    /* Commit back buffer into front buffer. */
    memcpy(g->front, g->back, (size_t)g->rows * (size_t)g->cols * sizeof(MoriCell));
    g->force_full = false;
}
