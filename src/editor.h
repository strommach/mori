#ifndef MORI_EDITOR_H
#define MORI_EDITOR_H

#include "base.h"
#include "buf.h"
#include "keymap.h"
#include "regex.h"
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
    MORI_MODE_PROMPT,
} MoriMode;

typedef enum {
    MORI_PROMPT_NONE = 0,
    MORI_PROMPT_COMMAND,      /* : */
    MORI_PROMPT_SEARCH_FWD,   /* / */
    MORI_PROMPT_SEARCH_BWD,   /* ? */
    MORI_PROMPT_SELECT_REGEX, /* s */
    MORI_PROMPT_SPLIT_REGEX,  /* S */
    MORI_PROMPT_KEEP_REGEX,   /* Alt-k */
    MORI_PROMPT_DROP_REGEX,   /* Alt-K */
} MoriPromptKind;

typedef enum {
    MORI_CHAROP_NONE = 0,
    MORI_CHAROP_FIND_FWD,
    MORI_CHAROP_TILL_FWD,
    MORI_CHAROP_FIND_BWD,
    MORI_CHAROP_TILL_BWD,
    MORI_CHAROP_SEL_INNER,
    MORI_CHAROP_SEL_AROUND,
    MORI_CHAROP_SURROUND_ADD,
    MORI_CHAROP_SURROUND_DEL,
} MoriCharOp;

typedef struct {
    MoriBuf buf;
    MoriSelSet sels;
    MoriMode mode;

    MoriKeymap keymap;
    const MoriKeyNode *pending_node;
    MoriCharOp pending_charop;

    MoriPromptKind prompt_kind;
    StrBuf prompt_buf;

    MoriRegex *last_search;
    StrBuf last_search_pat;

    size_t scroll_line;
    size_t scroll_col;
    uint32_t tab_width;

    uint16_t view_rows;
    uint16_t view_cols;

    bool insert_dirty;

    StrBuf yank_reg;
    StrBuf status_msg;
    bool status_is_err;

    bool running;
    bool needs_render;
} MoriEditor;

void editor_init(MoriEditor *ed, uint16_t rows, uint16_t cols);
void editor_free(MoriEditor *ed);
bool editor_open_file(MoriEditor *ed, const char *path);

void editor_handle_event(MoriEditor *ed, const MoriEvent *ev);
bool editor_exec_action(MoriEditor *ed, Str8 action);
void editor_exec_command(MoriEditor *ed, Str8 cmdline);
void editor_render(MoriEditor *ed, MoriGrid *grid);

#endif /* MORI_EDITOR_H */
