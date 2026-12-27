#ifndef MORI_LAYOUT_H
#define MORI_LAYOUT_H

#include "base.h"
#include "buf.h"
#include "render.h"
#include "sel.h"
#include "syntax.h"
#include "theme.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t id;
    MoriBuf buf;
    char *name;       /* Display name (path or *scratch*, *grep*, *cmd*) */
    bool pinned;
    bool output_buf;  /* If true, Enter jumps to file:line:col on current line */
    const MoriSyntaxDef *syntax;
    MoriSyntaxCache syn_cache;
} MoriBufferEntry;

typedef struct {
    uint32_t id;
    uint32_t buf_id;
    MoriSelSet sels;
    size_t scroll_line;
    size_t scroll_col;
    uint16_t row;
    uint16_t col;
    uint16_t rows;
    uint16_t cols;
} MoriWindow;

typedef enum {
    MORI_SPLIT_LEAF = 0,
    MORI_SPLIT_VERTICAL,   /* left | right */
    MORI_SPLIT_HORIZONTAL, /* top / bottom */
} MoriSplitKind;

typedef struct MoriSplitNode MoriSplitNode;

struct MoriSplitNode {
    MoriSplitKind kind;
    uint32_t win_id;     /* Valid when kind == MORI_SPLIT_LEAF */
    MoriSplitNode *a;    /* Left or Top child */
    MoriSplitNode *b;    /* Right or Bottom child */
};

typedef struct {
    bool vertical;
    uint16_t row;
    uint16_t col;
    uint16_t len;
} MoriDivider;

typedef struct {
    char path[512];
    size_t line; /* 1-based; 0 if not present */
    size_t col;  /* 1-based; 0 if not present */
} MoriLocation;

/* BSP Layout operations */
MoriSplitNode *layout_new_leaf(uint32_t win_id);
void layout_free(MoriSplitNode *node);
bool layout_split(MoriSplitNode *node, uint32_t target_win_id,
                  MoriSplitKind dir, uint32_t new_win_id);
bool layout_close(MoriSplitNode **root_ptr, uint32_t target_win_id, uint32_t *out_next_win);
uint32_t layout_first_leaf(const MoriSplitNode *node);

/* Compute screen rects for all windows and optionally collect split dividers. */
void layout_compute(const MoriSplitNode *node,
                    uint16_t row, uint16_t col, uint16_t rows, uint16_t cols,
                    MoriWindow *windows, size_t win_count,
                    MoriDivider *divs, size_t *div_count, size_t max_divs);

/* Geometric directional window focus (dx in {-1,0,1}, dy in {-1,0,1}). */
uint32_t layout_focus_dir(const MoriWindow *windows, size_t win_count,
                          uint32_t active_id, int dx, int dy);

/* Return another split window ID != active_id, or 0 if only 1 window exists. */
uint32_t layout_other_window(const MoriWindow *windows, size_t win_count, uint32_t active_id);

/* Draw split divider lines onto grid using active theme. */
void layout_render_dividers(const MoriDivider *divs, size_t div_count,
                            MoriGrid *grid, const MoriTheme *th, bool high_contrast);

/*
 * Parse `file:line:col` or `file:line` or plain file path from a line of text.
 * If `cursor_col < line.len`, prioritizes the token under cursor; otherwise checks
 * from the start of the line (ideal for grep/compiler output buffers).
 */
bool mori_parse_location(Str8 line, size_t cursor_col, MoriLocation *out_loc);

#endif /* MORI_LAYOUT_H */
