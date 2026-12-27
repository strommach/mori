#ifndef MORI_EDITOR_H
#define MORI_EDITOR_H

#include "base.h"
#include "buf.h"
#include "config.h"
#include "keymap.h"
#include "layout.h"
#include "picker.h"
#include "regex.h"
#include "render.h"
#include "sel.h"
#include "syntax.h"
#include "tty.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_MODE_NORMAL = 0,
    MORI_MODE_INSERT,
    MORI_MODE_SELECT,
    MORI_MODE_PROMPT,
    MORI_MODE_PICKER,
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
    MORI_PROMPT_GREP,         /* Space / */
    MORI_PROMPT_SHELL,        /* Space ! */
    MORI_PROMPT_PIPE_REPLACE, /* | */
    MORI_PROMPT_PIPE_BEFORE,  /* ! */
    MORI_PROMPT_PIPE_AFTER,   /* Alt-! */
    MORI_PROMPT_PIPE_FILTER,  /* $ */
} MoriPromptKind;

typedef void (*MoriEventHook)(void *ctx, const char *kind, uint32_t buf_id, const char *detail);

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
    MoriBufferEntry *buffers;
    size_t buf_count;
    size_t buf_cap;
    uint32_t next_buf_id;

    MoriWindow *windows;
    size_t win_count;
    size_t win_cap;
    uint32_t next_win_id;

    MoriSplitNode *layout;
    uint32_t active_win_id;

    uint32_t last_output_buf_id;
    size_t last_output_line;

    MoriMode mode;
    MoriConfig config;
    MoriSyntaxRegistry syntax_reg;
    MoriKeymap keymap;
    const MoriKeyNode *pending_node;
    MoriCharOp pending_charop;
    size_t count_prefix;
    size_t pending_charop_count;

    MoriPromptKind prompt_kind;
    StrBuf prompt_buf;
    MoriPicker picker;

    MoriRegex *last_search;
    StrBuf last_search_pat;

    uint32_t tab_width;
    uint16_t view_rows;
    uint16_t view_cols;

    bool insert_dirty;

    StrBuf yank_reg;
    StrBuf osc52_pending;
    StrBuf status_msg;
    bool status_is_err;

    bool running;
    bool needs_render;

    MoriEventHook event_hook;
    void *event_hook_ctx;
} MoriEditor;

void editor_init(MoriEditor *ed, uint16_t rows, uint16_t cols);
void editor_free(MoriEditor *ed);
bool editor_reload_config(MoriEditor *ed);

/* Buffer & window helpers */
MoriWindow *editor_active_window(MoriEditor *ed);
MoriBufferEntry *editor_active_buffer(MoriEditor *ed);
MoriBufferEntry *editor_find_buffer(MoriEditor *ed, uint32_t id);
MoriWindow *editor_find_window(MoriEditor *ed, uint32_t id);

bool editor_open_file(MoriEditor *ed, const char *path);
bool editor_open_location(MoriEditor *ed, const char *path, size_t line_1based,
                          size_t col_1based, bool prefer_other_window);
uint32_t editor_set_output_buffer(MoriEditor *ed, const char *name,
                                  const char *content, size_t len, bool open_in_split);

void editor_handle_event(MoriEditor *ed, const MoriEvent *ev);
bool editor_exec_action(MoriEditor *ed, Str8 action);
bool editor_exec_action_n(MoriEditor *ed, Str8 action, size_t count, bool has_count);
void editor_exec_command(MoriEditor *ed, Str8 cmdline);
void editor_render(MoriEditor *ed, MoriGrid *grid);

#endif /* MORI_EDITOR_H */
