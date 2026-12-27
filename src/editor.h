#ifndef MORI_EDITOR_H
#define MORI_EDITOR_H

#include "base.h"
#include "buf.h"
#include "render.h"
#include "sel.h"
#include "tty.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_MODE_NORMAL = 0,
    MORI_MODE_INSERT,
    MORI_MODE_SELECT,
    MORI_MODE_COMMAND,
} MoriMode;

typedef struct {
    MoriBuf buf;
    MoriSelSet sels;
    MoriMode mode;

    size_t scroll_line;
    size_t scroll_col;
    uint32_t tab_width;

    uint16_t view_rows;
    uint16_t view_cols;

    char pending_prefix; /* e.g. 'g' for gg/ge/gh/gl/gs */
    bool insert_dirty;   /* true if current Insert session mutated buffer */

    StrBuf yank_reg;
    StrBuf cmd_buf;
    StrBuf status_msg;
    bool status_is_err;

    bool running;
    bool needs_render;
} MoriEditor;

void editor_init(MoriEditor *ed, uint16_t rows, uint16_t cols);
void editor_free(MoriEditor *ed);
bool editor_open_file(MoriEditor *ed, const char *path);

void editor_handle_event(MoriEditor *ed, const MoriEvent *ev);
void editor_exec_command(MoriEditor *ed, Str8 cmdline);
void editor_render(MoriEditor *ed, MoriGrid *grid);

#endif /* MORI_EDITOR_H */
