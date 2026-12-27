#include "config.h"

#include "tomlc17.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Built-in Theme Presets (Forest, Paper, Retro, HC-Dark, HC-Light, Amber)
 * ========================================================================= */

static void derive_ui_from_base(MoriTheme *t) {
    t->tok_fg[MORI_TOK_NORMAL] = t->fg;
    t->cursor_fg        = t->bg;
    t->cursor_inactive  = t->gutter;
    t->divider_fg       = t->gutter;
    t->mini_bg          = t->bg_curline;
    t->mini_fg          = t->gutter;
    t->mini_active_bg   = t->status_bg;
    t->mini_active_fg   = t->gutter_cur;

    t->popup_bg         = t->status_bg;
    t->popup_fg         = t->fg;
    t->popup_border     = t->gutter;
    t->popup_title      = t->gutter_cur;
    t->popup_sel_bg     = t->sel_bg;
    t->popup_match      = t->tok_fg[MORI_TOK_TYPE];
    t->popup_badge      = t->gutter;
    t->popup_key        = t->cursor_pri;
    t->popup_group      = t->tok_fg[MORI_TOK_NUMBER];

    t->mode_fg          = t->bg;
    t->mode_normal      = t->cursor_pri;
    t->mode_insert      = t->tok_fg[MORI_TOK_FUNCTION];
    t->mode_select      = t->tok_fg[MORI_TOK_NUMBER];
    t->mode_command     = t->tok_fg[MORI_TOK_KEYWORD];
    t->mode_picker      = t->tok_fg[MORI_TOK_TYPE];
}

void theme_init_forest(MoriTheme *t) {
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "forest");
    t->bg         = mori_hex(0x141A17);
    t->bg_curline = mori_hex(0x1B231F);
    t->fg         = mori_hex(0xDCE2D4);
    t->gutter     = mori_hex(0x55665B);
    t->gutter_cur = mori_hex(0xA7C98F);
    t->sel_bg     = mori_hex(0x2B4438);
    t->sel_fg     = mori_color_default();
    t->cursor_pri = mori_hex(0x95C27D);
    t->cursor_sec = mori_hex(0x6C9683);
    t->status_bg  = mori_hex(0x1E2823);
    t->status_fg  = mori_hex(0xC6D0BE);
    t->err        = mori_hex(0xE06C75);

    t->tok_fg[MORI_TOK_NORMAL]    = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]   = mori_hex(0x617568);
    t->tok_attr[MORI_TOK_COMMENT] = MORI_ATTR_ITALIC;
    t->tok_fg[MORI_TOK_STRING]    = mori_hex(0x98C379);
    t->tok_fg[MORI_TOK_NUMBER]    = mori_hex(0xD19A66);
    t->tok_fg[MORI_TOK_KEYWORD]   = mori_hex(0xC688D6);
    t->tok_attr[MORI_TOK_KEYWORD] = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]      = mori_hex(0xE5C07B);
    t->tok_fg[MORI_TOK_CONSTANT]  = mori_hex(0xD19A66);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION]  = mori_hex(0x7BB3D4);
    t->tok_fg[MORI_TOK_PREPROC]   = mori_hex(0x6AB5A5);
    t->tok_fg[MORI_TOK_OPERATOR]  = mori_hex(0x8FA396);

    derive_ui_from_base(t);
    t->popup_bg        = mori_hex(0x18211C);
    t->popup_border    = mori_hex(0x466251);
    t->divider_fg      = mori_hex(0x364A3E);
    t->cursor_inactive = mori_hex(0x4E685B);
    t->mode_normal     = mori_hex(0x7DA869);
    t->mode_insert     = mori_hex(0x6B9EC4);
    t->mode_select     = mori_hex(0xD19A66);
    t->mode_command    = mori_hex(0xB48EAD);
    t->mode_picker     = mori_hex(0xE5C07B);
}

static void theme_init_paper(MoriTheme *t) {
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "paper");
    t->bg         = mori_hex(0xFAF8F2);
    t->bg_curline = mori_hex(0xEFECE2);
    t->fg         = mori_hex(0x1E2320);
    t->gutter     = mori_hex(0x8B948C);
    t->gutter_cur = mori_hex(0x2F6B43);
    t->sel_bg     = mori_hex(0xCDE3D2);
    t->sel_fg     = mori_hex(0x141A17);
    t->cursor_pri = mori_hex(0x2F6B43);
    t->cursor_sec = mori_hex(0x4F8A64);
    t->status_bg  = mori_hex(0xE6E2D6);
    t->status_fg  = mori_hex(0x252B27);
    t->err        = mori_hex(0xC0392B);

    t->tok_fg[MORI_TOK_NORMAL]    = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]   = mori_hex(0x737D75);
    t->tok_attr[MORI_TOK_COMMENT] = MORI_ATTR_ITALIC;
    t->tok_fg[MORI_TOK_STRING]    = mori_hex(0x2E7D32);
    t->tok_fg[MORI_TOK_NUMBER]    = mori_hex(0xB35A00);
    t->tok_fg[MORI_TOK_KEYWORD]   = mori_hex(0x7B2D8E);
    t->tok_attr[MORI_TOK_KEYWORD] = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]      = mori_hex(0x8F5E00);
    t->tok_fg[MORI_TOK_CONSTANT]  = mori_hex(0xA63A2B);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION]  = mori_hex(0x1E5F8A);
    t->tok_fg[MORI_TOK_PREPROC]   = mori_hex(0x0E6B6B);
    t->tok_fg[MORI_TOK_OPERATOR]  = mori_hex(0x525E56);

    derive_ui_from_base(t);
    t->popup_bg     = mori_hex(0xF2EFE6);
    t->popup_border = mori_hex(0x9BA49C);
    t->popup_match  = mori_hex(0xB35A00);
    t->divider_fg   = mori_hex(0xC2BEB2);
    t->mode_fg      = mori_hex(0xFAF8F2);
}

static void theme_init_retro(MoriTheme *t) {
    /* Classic Kakoune / 16-color terminal retro aesthetic */
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "retro");
    t->bg         = mori_hex(0x000000);
    t->bg_curline = mori_hex(0x121212);
    t->fg         = mori_hex(0xE5E5E5);
    t->gutter     = mori_hex(0x808080);
    t->gutter_cur = mori_hex(0xFFFF00);
    t->sel_bg     = mori_hex(0x005FAF);
    t->sel_fg     = mori_hex(0xFFFFFF);
    t->cursor_pri = mori_hex(0xFFFFFF);
    t->cursor_sec = mori_hex(0x00FFFF);
    t->status_bg  = mori_hex(0x0000AF);
    t->status_fg  = mori_hex(0xFFFFFF);
    t->err        = mori_hex(0xFF3333);

    t->tok_fg[MORI_TOK_NORMAL]    = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]   = mori_hex(0x00AFDF);
    t->tok_fg[MORI_TOK_STRING]    = mori_hex(0xFF55FF);
    t->tok_fg[MORI_TOK_NUMBER]    = mori_hex(0x00FF5F);
    t->tok_fg[MORI_TOK_KEYWORD]   = mori_hex(0xFFFF00);
    t->tok_attr[MORI_TOK_KEYWORD] = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]      = mori_hex(0x00FF00);
    t->tok_attr[MORI_TOK_TYPE]    = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_CONSTANT]  = mori_hex(0xFF5555);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION]  = mori_hex(0x55FFFF);
    t->tok_fg[MORI_TOK_PREPROC]   = mori_hex(0x00DFDF);
    t->tok_fg[MORI_TOK_OPERATOR]  = mori_hex(0xFFFFFF);

    derive_ui_from_base(t);
    t->popup_bg     = mori_hex(0x00005F);
    t->popup_fg     = mori_hex(0xFFFFFF);
    t->popup_border = mori_hex(0x00FFFF);
    t->popup_title  = mori_hex(0xFFFF00);
    t->popup_sel_bg = mori_hex(0x0087AF);
    t->popup_match  = mori_hex(0xFFFF00);
    t->popup_badge  = mori_hex(0x00FFFF);
    t->popup_key    = mori_hex(0x00FF5F);
    t->popup_group  = mori_hex(0xFF55FF);
    t->divider_fg   = mori_hex(0x00AFDF);
    t->mini_bg      = mori_hex(0x1C1C1C);
    t->mini_fg      = mori_hex(0xB0B0B0);
    t->mini_active_bg = mori_hex(0x005FAF);
    t->mini_active_fg = mori_hex(0xFFFFFF);
    t->mode_fg      = mori_hex(0x000000);
    t->mode_normal  = mori_hex(0x00FF5F);
    t->mode_insert  = mori_hex(0x00FFFF);
    t->mode_select  = mori_hex(0xFFFF00);
    t->mode_command = mori_hex(0xFF55FF);
    t->mode_picker  = mori_hex(0xFFFFFF);
}

static void theme_init_hc_dark(MoriTheme *t) {
    /* Ultra high-contrast dark (WCAG AAA) */
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "hc-dark");
    t->bg         = mori_hex(0x000000);
    t->bg_curline = mori_hex(0x161616);
    t->fg         = mori_hex(0xFFFFFF);
    t->gutter     = mori_hex(0xA6A6A6);
    t->gutter_cur = mori_hex(0xFFE600);
    t->sel_bg     = mori_hex(0x0047AB);
    t->sel_fg     = mori_hex(0xFFFFFF);
    t->cursor_pri = mori_hex(0x00FFFF);
    t->cursor_sec = mori_hex(0xFFE600);
    t->status_bg  = mori_hex(0x1A1A1A);
    t->status_fg  = mori_hex(0xFFFFFF);
    t->err        = mori_hex(0xFF4D4D);

    t->tok_fg[MORI_TOK_NORMAL]    = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]   = mori_hex(0x7FE57F);
    t->tok_fg[MORI_TOK_STRING]    = mori_hex(0xFFB86C);
    t->tok_fg[MORI_TOK_NUMBER]    = mori_hex(0x80FFEA);
    t->tok_fg[MORI_TOK_KEYWORD]   = mori_hex(0xFFE600);
    t->tok_attr[MORI_TOK_KEYWORD] = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]      = mori_hex(0x66D9FF);
    t->tok_attr[MORI_TOK_TYPE]    = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_CONSTANT]  = mori_hex(0xFF79C6);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION]  = mori_hex(0x78DCE8);
    t->tok_fg[MORI_TOK_PREPROC]   = mori_hex(0xBD93F9);
    t->tok_fg[MORI_TOK_OPERATOR]  = mori_hex(0xFFFFFF);

    derive_ui_from_base(t);
    t->popup_bg     = mori_hex(0x0A0A0A);
    t->popup_border = mori_hex(0xFFFFFF);
    t->popup_sel_bg = mori_hex(0x0047AB);
    t->popup_match  = mori_hex(0xFFE600);
    t->divider_fg   = mori_hex(0xFFFFFF);
    t->mode_fg      = mori_hex(0x000000);
    t->mode_normal  = mori_hex(0x00FF66);
    t->mode_insert  = mori_hex(0x00FFFF);
    t->mode_select  = mori_hex(0xFFE600);
    t->mode_command = mori_hex(0xFF79C6);
    t->mode_picker  = mori_hex(0xFFFFFF);
}

static void theme_init_hc_light(MoriTheme *t) {
    /* Ultra high-contrast daylight (WCAG AAA) */
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "hc-light");
    t->bg         = mori_hex(0xFFFFFF);
    t->bg_curline = mori_hex(0xEBEBEB);
    t->fg         = mori_hex(0x000000);
    t->gutter     = mori_hex(0x555555);
    t->gutter_cur = mori_hex(0x000000);
    t->sel_bg     = mori_hex(0xB3D4FF);
    t->sel_fg     = mori_hex(0x000000);
    t->cursor_pri = mori_hex(0x000000);
    t->cursor_sec = mori_hex(0x0044CC);
    t->status_bg  = mori_hex(0x000000);
    t->status_fg  = mori_hex(0xFFFFFF);
    t->err        = mori_hex(0xB00000);

    t->tok_fg[MORI_TOK_NORMAL]    = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]   = mori_hex(0x006400);
    t->tok_fg[MORI_TOK_STRING]    = mori_hex(0xA31515);
    t->tok_fg[MORI_TOK_NUMBER]    = mori_hex(0x095858);
    t->tok_fg[MORI_TOK_KEYWORD]   = mori_hex(0x0000CC);
    t->tok_attr[MORI_TOK_KEYWORD] = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]      = mori_hex(0x004E64);
    t->tok_attr[MORI_TOK_TYPE]    = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_CONSTANT]  = mori_hex(0x7A007A);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION]  = mori_hex(0x5C2D00);
    t->tok_fg[MORI_TOK_PREPROC]   = mori_hex(0x6B008F);
    t->tok_fg[MORI_TOK_OPERATOR]  = mori_hex(0x000000);

    derive_ui_from_base(t);
    t->popup_bg     = mori_hex(0xFFFFFF);
    t->popup_fg     = mori_hex(0x000000);
    t->popup_border = mori_hex(0x000000);
    t->popup_title  = mori_hex(0x0000CC);
    t->popup_sel_bg = mori_hex(0xB3D4FF);
    t->popup_match  = mori_hex(0xB00000);
    t->popup_badge  = mori_hex(0x333333);
    t->popup_key    = mori_hex(0x0000CC);
    t->popup_group  = mori_hex(0x7A007A);
    t->divider_fg   = mori_hex(0x000000);
    t->mini_bg      = mori_hex(0xE0E0E0);
    t->mini_fg      = mori_hex(0x222222);
    t->mini_active_bg = mori_hex(0x000000);
    t->mini_active_fg = mori_hex(0xFFFFFF);
    t->mode_fg      = mori_hex(0xFFFFFF);
    t->mode_normal  = mori_hex(0x006400);
    t->mode_insert  = mori_hex(0x0000CC);
    t->mode_select  = mori_hex(0x994C00);
    t->mode_command = mori_hex(0x7A007A);
    t->mode_picker  = mori_hex(0x004E64);
}

static void theme_init_amber(MoriTheme *t) {
    /* Nostalgic amber phosphor CRT terminal */
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "amber");
    t->bg         = mori_hex(0x0D0900);
    t->bg_curline = mori_hex(0x1C1300);
    t->fg         = mori_hex(0xFFB000);
    t->gutter     = mori_hex(0x8A5D00);
    t->gutter_cur = mori_hex(0xFFD97D);
    t->sel_bg     = mori_hex(0x523700);
    t->sel_fg     = mori_hex(0xFFF0C2);
    t->cursor_pri = mori_hex(0xFFB000);
    t->cursor_sec = mori_hex(0xCC8A00);
    t->status_bg  = mori_hex(0x291B00);
    t->status_fg  = mori_hex(0xFFD97D);
    t->err        = mori_hex(0xFF5500);

    t->tok_fg[MORI_TOK_NORMAL]    = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]   = mori_hex(0x8A5D00);
    t->tok_attr[MORI_TOK_COMMENT] = MORI_ATTR_ITALIC;
    t->tok_fg[MORI_TOK_STRING]    = mori_hex(0xFFE08A);
    t->tok_fg[MORI_TOK_NUMBER]    = mori_hex(0xFFCC4D);
    t->tok_fg[MORI_TOK_KEYWORD]   = mori_hex(0xFFF0C2);
    t->tok_attr[MORI_TOK_KEYWORD] = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]      = mori_hex(0xFFD97D);
    t->tok_attr[MORI_TOK_TYPE]    = MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_CONSTANT]  = mori_hex(0xFFE6A3);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION]  = mori_hex(0xFFCA47);
    t->tok_fg[MORI_TOK_PREPROC]   = mori_hex(0xE69500);
    t->tok_fg[MORI_TOK_OPERATOR]  = mori_hex(0xCC8800);

    derive_ui_from_base(t);
    t->popup_bg     = mori_hex(0x160F00);
    t->popup_border = mori_hex(0xCC8800);
    t->divider_fg   = mori_hex(0x8A5D00);
    t->mode_fg      = mori_hex(0x0D0900);
}

bool theme_init_preset(MoriTheme *t, const char *name) {
    if (!name || !name[0]) return false;
    if (strcmp(name, "forest") == 0) { theme_init_forest(t); return true; }
    if (strcmp(name, "paper") == 0 || strcmp(name, "light") == 0) { theme_init_paper(t); return true; }
    if (strcmp(name, "retro") == 0 || strcmp(name, "kakoune") == 0) { theme_init_retro(t); return true; }
    if (strcmp(name, "hc-dark") == 0 || strcmp(name, "high-contrast-dark") == 0) { theme_init_hc_dark(t); return true; }
    if (strcmp(name, "hc-light") == 0 || strcmp(name, "high-contrast-light") == 0) { theme_init_hc_light(t); return true; }
    if (strcmp(name, "amber") == 0 || strcmp(name, "crt") == 0) { theme_init_amber(t); return true; }
    return false;
}

const char *theme_preset_list(void) {
    return "forest, paper, retro, hc-dark, hc-light, amber";
}

/* =========================================================================
 * Config Defaults & TOML Parsing
 * ========================================================================= */

void config_init_defaults(MoriConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->tab_width = 4;
    cfg->scrolloff = 5;
    cfg->line_numbers = true;
    cfg->relative_line_numbers = false;
    cfg->syntax_enabled = true;
    cfg->system_clipboard = true;
    cfg->high_contrast = false;
    theme_init_forest(&cfg->theme);
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool config_parse_hex(const char *hex, MoriColor *out) {
    if (!hex) return false;
    if (hex[0] == '#') hex++;
    if (strlen(hex) != 6) return false;
    int v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = hex_val(hex[i]);
        if (v[i] < 0) return false;
    }
    *out = mori_rgb((uint8_t)((v[0] << 4) | v[1]),
                    (uint8_t)((v[2] << 4) | v[3]),
                    (uint8_t)((v[4] << 4) | v[5]));
    return true;
}

bool config_parse_color(const char *str, MoriColor *out) {
    if (!str) return false;
    if (strcmp(str, "default") == 0 || strcmp(str, "none") == 0) {
        *out = mori_color_default();
        return true;
    }
    return config_parse_hex(str, out);
}

static bool apply_color_key(toml_datum_t tab, const char *key, MoriColor *dst) {
    toml_datum_t d = toml_seek(tab, key);
    if (d.type == TOML_STRING && d.u.s) {
        MoriColor c;
        if (config_parse_color(d.u.s, &c)) {
            *dst = c;
            return true;
        }
    }
    return false;
}

static void apply_key_table(MoriKeymap *km, toml_datum_t tab) {
    if (!km || tab.type != TOML_TABLE) return;
    for (int i = 0; i < tab.u.tab.size; i++) {
        const char *seq = tab.u.tab.key[i];
        toml_datum_t val = tab.u.tab.value[i];
        if (val.type == TOML_STRING && val.u.s) {
            keymap_bind(km, seq, val.u.s, val.u.s);
        }
    }
}

bool config_apply_toml(MoriConfig *cfg, MoriKeymap *km,
                       const char *toml_text, size_t len, StrBuf *err_out) {
    toml_result_t r = toml_parse(toml_text, (int)len);
    if (!r.ok) {
        if (err_out) sb_push_fmt(err_out, "config.toml error: %s", r.errmsg);
        toml_free(r);
        return false;
    }

    /* [editor] */
    toml_datum_t ed = toml_seek(r.toptab, "editor");
    if (ed.type == TOML_TABLE) {
        toml_datum_t tw = toml_seek(ed, "tab_width");
        if (tw.type == TOML_INT64 && tw.u.int64 >= 1 && tw.u.int64 <= 16) {
            cfg->tab_width = (uint32_t)tw.u.int64;
        }
        toml_datum_t so = toml_seek(ed, "scrolloff");
        if (so.type == TOML_INT64 && so.u.int64 >= 0 && so.u.int64 <= 30) {
            cfg->scrolloff = (uint32_t)so.u.int64;
        }
        toml_datum_t ln = toml_seek(ed, "line_numbers");
        if (ln.type == TOML_BOOLEAN) cfg->line_numbers = ln.u.boolean;
        toml_datum_t rln = toml_seek(ed, "relative_line_numbers");
        if (rln.type == TOML_BOOLEAN) cfg->relative_line_numbers = rln.u.boolean;
        toml_datum_t sy = toml_seek(ed, "syntax");
        if (sy.type == TOML_BOOLEAN) cfg->syntax_enabled = sy.u.boolean;
        toml_datum_t cb = toml_seek(ed, "system_clipboard");
        if (cb.type == TOML_BOOLEAN) cfg->system_clipboard = cb.u.boolean;
        toml_datum_t hc = toml_seek(ed, "high_contrast");
        if (hc.type == TOML_BOOLEAN) cfg->high_contrast = hc.u.boolean;
    }

    /* [theme] */
    toml_datum_t th = toml_seek(r.toptab, "theme");
    if (th.type == TOML_TABLE) {
        toml_datum_t preset = toml_seek(th, "preset");
        if (preset.type == TOML_STRING && preset.u.s) {
            (void)theme_init_preset(&cfg->theme, preset.u.s);
        }

        /* Apply core colors first, then smart-derive popup/split/pill colors if any core changed! */
        bool base_changed = false;
        base_changed |= apply_color_key(th, "bg",         &cfg->theme.bg);
        base_changed |= apply_color_key(th, "bg_curline", &cfg->theme.bg_curline);
        base_changed |= apply_color_key(th, "fg",         &cfg->theme.fg);
        base_changed |= apply_color_key(th, "gutter",     &cfg->theme.gutter);
        base_changed |= apply_color_key(th, "gutter_cur", &cfg->theme.gutter_cur);
        base_changed |= apply_color_key(th, "sel_bg",     &cfg->theme.sel_bg);
        base_changed |= apply_color_key(th, "cursor_pri", &cfg->theme.cursor_pri);
        base_changed |= apply_color_key(th, "cursor_sec", &cfg->theme.cursor_sec);
        base_changed |= apply_color_key(th, "status_bg",  &cfg->theme.status_bg);
        base_changed |= apply_color_key(th, "status_fg",  &cfg->theme.status_fg);
        base_changed |= apply_color_key(th, "err",        &cfg->theme.err);

        base_changed |= apply_color_key(th, "comment",    &cfg->theme.tok_fg[MORI_TOK_COMMENT]);
        base_changed |= apply_color_key(th, "string",     &cfg->theme.tok_fg[MORI_TOK_STRING]);
        base_changed |= apply_color_key(th, "number",     &cfg->theme.tok_fg[MORI_TOK_NUMBER]);
        base_changed |= apply_color_key(th, "keyword",    &cfg->theme.tok_fg[MORI_TOK_KEYWORD]);
        base_changed |= apply_color_key(th, "type",       &cfg->theme.tok_fg[MORI_TOK_TYPE]);
        base_changed |= apply_color_key(th, "constant",   &cfg->theme.tok_fg[MORI_TOK_CONSTANT]);
        base_changed |= apply_color_key(th, "function",   &cfg->theme.tok_fg[MORI_TOK_FUNCTION]);
        base_changed |= apply_color_key(th, "preproc",    &cfg->theme.tok_fg[MORI_TOK_PREPROC]);
        base_changed |= apply_color_key(th, "operator",   &cfg->theme.tok_fg[MORI_TOK_OPERATOR]);

        if (base_changed) {
            derive_ui_from_base(&cfg->theme);
        }

        /* Explicit fine-grained surface/overlay overrides (win over derived defaults!) */
        apply_color_key(th, "sel_fg",          &cfg->theme.sel_fg);
        apply_color_key(th, "cursor_fg",       &cfg->theme.cursor_fg);
        apply_color_key(th, "cursor_inactive", &cfg->theme.cursor_inactive);
        apply_color_key(th, "divider_fg",      &cfg->theme.divider_fg);
        apply_color_key(th, "mini_bg",         &cfg->theme.mini_bg);
        apply_color_key(th, "mini_fg",         &cfg->theme.mini_fg);
        apply_color_key(th, "mini_active_bg",  &cfg->theme.mini_active_bg);
        apply_color_key(th, "mini_active_fg",  &cfg->theme.mini_active_fg);
        apply_color_key(th, "popup_bg",        &cfg->theme.popup_bg);
        apply_color_key(th, "popup_fg",        &cfg->theme.popup_fg);
        apply_color_key(th, "popup_border",    &cfg->theme.popup_border);
        apply_color_key(th, "popup_title",     &cfg->theme.popup_title);
        apply_color_key(th, "popup_sel_bg",    &cfg->theme.popup_sel_bg);
        apply_color_key(th, "popup_match",     &cfg->theme.popup_match);
        apply_color_key(th, "popup_badge",     &cfg->theme.popup_badge);
        apply_color_key(th, "popup_key",       &cfg->theme.popup_key);
        apply_color_key(th, "popup_group",     &cfg->theme.popup_group);
        apply_color_key(th, "mode_fg",         &cfg->theme.mode_fg);
        apply_color_key(th, "mode_normal",     &cfg->theme.mode_normal);
        apply_color_key(th, "mode_insert",     &cfg->theme.mode_insert);
        apply_color_key(th, "mode_select",     &cfg->theme.mode_select);
        apply_color_key(th, "mode_command",    &cfg->theme.mode_command);
        apply_color_key(th, "mode_picker",     &cfg->theme.mode_picker);
    }

    /* [keys] and [keys.normal] */
    if (km) {
        toml_datum_t keys = toml_seek(r.toptab, "keys");
        if (keys.type == TOML_TABLE) {
            apply_key_table(km, keys);
            toml_datum_t kn = toml_seek(keys, "normal");
            if (kn.type == TOML_TABLE) apply_key_table(km, kn);
        }
    }

    toml_free(r);
    return true;
}

static bool resolve_config_dir(StrBuf *out_dir) {
    sb_clear(out_dir);
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        sb_push_fmt(out_dir, "%s/mori", xdg);
        return true;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        sb_push_fmt(out_dir, "%s/.config/mori", home);
        return true;
    }
    return false;
}

static void load_user_syntax_dir(MoriSyntaxRegistry *syn, const char *cfg_dir) {
    if (!syn || !cfg_dir || !cfg_dir[0]) return;
    StrBuf sdir;
    sb_init(&sdir);
    sb_push_fmt(&sdir, "%s/syntax", cfg_dir);

    DIR *d = opendir(sb_cstr(&sdir));
    if (!d) {
        sb_free(&sdir);
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        Str8 name = str8_from_cstr(ent->d_name);
        if (!str8_ends_with(name, STR8_LIT(".toml"))) continue;
        StrBuf fpath;
        sb_init(&fpath);
        sb_push_fmt(&fpath, "%s/%s", sb_cstr(&sdir), ent->d_name);
        (void)syntax_registry_load_file(syn, sb_cstr(&fpath), NULL);
        sb_free(&fpath);
    }
    closedir(d);
    sb_free(&sdir);
}

bool config_load_user(MoriConfig *cfg, MoriKeymap *km,
                      MoriSyntaxRegistry *syn, StrBuf *err_out) {
    StrBuf cfg_dir;
    sb_init(&cfg_dir);
    bool have_dir = resolve_config_dir(&cfg_dir);
    if (have_dir && syn) {
        load_user_syntax_dir(syn, sb_cstr(&cfg_dir));
    }

    StrBuf cfg_path;
    sb_init(&cfg_path);
    const char *env_cfg = getenv("MORI_CONFIG");
    if (env_cfg && env_cfg[0]) {
        sb_push_cstr(&cfg_path, env_cfg);
    } else if (have_dir) {
        sb_push_fmt(&cfg_path, "%s/config.toml", sb_cstr(&cfg_dir));
    }
    sb_free(&cfg_dir);

    if (cfg_path.len == 0) {
        sb_free(&cfg_path);
        return false;
    }

    FILE *fp = fopen(sb_cstr(&cfg_path), "rb");
    sb_free(&cfg_path);
    if (!fp) return false;

    StrBuf text;
    sb_init(&text);
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        sb_push_bytes(&text, chunk, n);
    }
    fclose(fp);

    bool ok = config_apply_toml(cfg, km, sb_cstr(&text), text.len, err_out);
    sb_free(&text);
    return ok;
}
