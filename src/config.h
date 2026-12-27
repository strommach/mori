#ifndef MORI_CONFIG_H
#define MORI_CONFIG_H

#include "base.h"
#include "keymap.h"
#include "render.h"
#include "syntax.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    MoriColor bg;
    MoriColor bg_curline;
    MoriColor fg;
    MoriColor gutter;
    MoriColor gutter_cur;
    MoriColor sel_bg;
    MoriColor cursor_pri;
    MoriColor cursor_sec;
    MoriColor status_bg;
    MoriColor status_fg;
    MoriColor err;

    MoriColor tok_fg[MORI_TOK_COUNT];
    uint8_t tok_attr[MORI_TOK_COUNT];
} MoriTheme;

typedef struct {
    uint32_t tab_width;
    uint32_t scrolloff;
    bool line_numbers;
    bool relative_line_numbers;
    bool syntax_enabled;
    bool system_clipboard;
    MoriTheme theme;
} MoriConfig;

void theme_init_forest(MoriTheme *t);
void config_init_defaults(MoriConfig *cfg);

/* Parse "#RRGGBB" hex string into MoriColor. */
bool config_parse_hex(const char *hex, MoriColor *out);

/* Apply TOML text onto `cfg` and optional `keymap`. */
bool config_apply_toml(MoriConfig *cfg, MoriKeymap *km,
                       const char *toml_text, size_t len, StrBuf *err_out);

/* Load user config ($MORI_CONFIG / $XDG_CONFIG_HOME/mori/config.toml / ~/.config/mori/config.toml)
   and any custom .toml files inside ~/.config/mori/syntax/. Returns true if config file was found & loaded. */
bool config_load_user(MoriConfig *cfg, MoriKeymap *km,
                      MoriSyntaxRegistry *syn, StrBuf *err_out);

#endif /* MORI_CONFIG_H */
