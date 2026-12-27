#ifndef MORI_RENDER_H
#define MORI_RENDER_H

#include "base.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_COLOR_DEFAULT = 0,
    MORI_COLOR_RGB     = 1,
} MoriColorKind;

typedef struct {
    uint8_t kind;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} MoriColor;

typedef enum {
    MORI_ATTR_NONE      = 0,
    MORI_ATTR_BOLD      = 1u << 0,
    MORI_ATTR_DIM       = 1u << 1,
    MORI_ATTR_ITALIC    = 1u << 2,
    MORI_ATTR_UNDERLINE = 1u << 3,
    MORI_ATTR_REVERSE   = 1u << 4,
} MoriAttr;

typedef struct {
    MoriColor fg;
    MoriColor bg;
    uint8_t attr;
} MoriStyle;

typedef enum {
    MORI_CURSOR_BLOCK     = 0,
    MORI_CURSOR_UNDERLINE = 1,
    MORI_CURSOR_BAR       = 2,
} MoriCursorStyle;

typedef struct {
    char bytes[16];
    uint8_t byte_len;
    uint8_t width; /* 1 or 2; 0 denotes trailing half of a 2-col grapheme */
    MoriStyle style;
} MoriCell;

typedef struct {
    uint16_t rows;
    uint16_t cols;
    MoriCell *front;
    MoriCell *back;
    bool force_full;
    uint16_t cursor_row;
    uint16_t cursor_col;
    bool cursor_visible;
    MoriCursorStyle cursor_style;
} MoriGrid;

static inline MoriColor mori_color_default(void) {
    return (MoriColor){ .kind = MORI_COLOR_DEFAULT, .r = 0, .g = 0, .b = 0 };
}

static inline MoriColor mori_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (MoriColor){ .kind = MORI_COLOR_RGB, .r = r, .g = g, .b = b };
}

static inline MoriColor mori_hex(uint32_t hex) {
    return mori_rgb((uint8_t)((hex >> 16) & 0xFF),
                    (uint8_t)((hex >> 8) & 0xFF),
                    (uint8_t)(hex & 0xFF));
}

void grid_init(MoriGrid *g, uint16_t rows, uint16_t cols);
void grid_free(MoriGrid *g);
void grid_resize(MoriGrid *g, uint16_t rows, uint16_t cols);
void grid_clear(MoriGrid *g, MoriStyle style);
void grid_fill_rect(MoriGrid *g, uint16_t row, uint16_t col, uint16_t h, uint16_t w, MoriStyle style);

void grid_put_grapheme(MoriGrid *g, uint16_t row, uint16_t col,
                       const char *bytes, size_t len, uint8_t width, MoriStyle style);

/* Draws UTF-8 text on `row` starting at `col` clipped to `max_cols`. Returns cols drawn. */
uint16_t grid_put_str(MoriGrid *g, uint16_t row, uint16_t col, uint16_t max_cols,
                      Str8 text, MoriStyle style);

void grid_set_cursor(MoriGrid *g, uint16_t row, uint16_t col,
                     bool visible, MoriCursorStyle style);

/* Diffs `back` against `front` into `out` (DEC 2026 sync wrapped) and swaps buffers. */
void render_diff_to_sb(MoriGrid *g, StrBuf *out);

#endif /* MORI_RENDER_H */
