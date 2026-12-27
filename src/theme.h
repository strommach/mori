#ifndef MORI_THEME_H
#define MORI_THEME_H

#include "render.h"
#include "syntax.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char name[32];

    /* Core editor surfaces */
    MoriColor bg;
    MoriColor bg_curline;
    MoriColor fg;
    MoriColor gutter;
    MoriColor gutter_cur;
    MoriColor sel_bg;
    MoriColor sel_fg;       /* MORI_COLOR_DEFAULT => preserve syntax fg */
    MoriColor cursor_pri;
    MoriColor cursor_sec;
    MoriColor cursor_inactive;
    MoriColor cursor_fg;
    MoriColor status_bg;
    MoriColor status_fg;
    MoriColor err;

    /* Split dividers & per-pane mini status bars */
    MoriColor divider_fg;
    MoriColor mini_bg;
    MoriColor mini_fg;
    MoriColor mini_active_bg;
    MoriColor mini_active_fg;

    /* Floating overlays: which-key popup & fuzzy pickers */
    MoriColor popup_bg;
    MoriColor popup_fg;
    MoriColor popup_border;
    MoriColor popup_title;
    MoriColor popup_sel_bg;
    MoriColor popup_match;
    MoriColor popup_badge;
    MoriColor popup_key;
    MoriColor popup_group;

    /* Mode pill accents */
    MoriColor mode_fg;
    MoriColor mode_normal;
    MoriColor mode_insert;
    MoriColor mode_select;
    MoriColor mode_command;
    MoriColor mode_picker;

    /* Syntax token styles */
    MoriColor tok_fg[MORI_TOK_COUNT];
    uint8_t tok_attr[MORI_TOK_COUNT];
} MoriTheme;

void theme_init_forest(MoriTheme *t);
bool theme_init_preset(MoriTheme *t, const char *name);
const char *theme_preset_list(void);

#endif /* MORI_THEME_H */
