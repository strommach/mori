#include "config.h"

#include "tomlc17.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void theme_init_forest(MoriTheme *t) {
    memset(t, 0, sizeof(*t));
    t->bg         = mori_hex(0x141A17);
    t->bg_curline = mori_hex(0x1B231F);
    t->fg         = mori_hex(0xDCE2D4);
    t->gutter     = mori_hex(0x55665B);
    t->gutter_cur = mori_hex(0xA7C98F);
    t->sel_bg     = mori_hex(0x2B4438);
    t->cursor_pri = mori_hex(0x95C27D);
    t->cursor_sec = mori_hex(0x6C9683);
    t->status_bg  = mori_hex(0x1E2823);
    t->status_fg  = mori_hex(0xC6D0BE);
    t->err        = mori_hex(0xE06C75);

    /* Syntax tokens (Mori Forest palette) */
    t->tok_fg[MORI_TOK_NORMAL]   = t->fg;
    t->tok_fg[MORI_TOK_COMMENT]  = mori_hex(0x617568);
    t->tok_attr[MORI_TOK_COMMENT]= MORI_ATTR_ITALIC;
    t->tok_fg[MORI_TOK_STRING]   = mori_hex(0x98C379);
    t->tok_fg[MORI_TOK_NUMBER]   = mori_hex(0xD19A66);
    t->tok_fg[MORI_TOK_KEYWORD]  = mori_hex(0xC688D6);
    t->tok_attr[MORI_TOK_KEYWORD]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_TYPE]     = mori_hex(0xE5C07B);
    t->tok_fg[MORI_TOK_CONSTANT] = mori_hex(0xD19A66);
    t->tok_attr[MORI_TOK_CONSTANT]= MORI_ATTR_BOLD;
    t->tok_fg[MORI_TOK_FUNCTION] = mori_hex(0x7BB3D4);
    t->tok_fg[MORI_TOK_PREPROC]  = mori_hex(0x6AB5A5);
    t->tok_fg[MORI_TOK_OPERATOR] = mori_hex(0x8FA396);
}

void config_init_defaults(MoriConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->tab_width = 4;
    cfg->scrolloff = 5;
    cfg->line_numbers = true;
    cfg->relative_line_numbers = false;
    cfg->syntax_enabled = true;
    cfg->system_clipboard = true;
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

static void apply_color_key(toml_datum_t tab, const char *key, MoriColor *dst) {
    toml_datum_t d = toml_seek(tab, key);
    if (d.type == TOML_STRING && d.u.s) {
        MoriColor c;
        if (config_parse_hex(d.u.s, &c)) *dst = c;
    }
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
    }

    /* [theme] */
    toml_datum_t th = toml_seek(r.toptab, "theme");
    if (th.type == TOML_TABLE) {
        apply_color_key(th, "bg",         &cfg->theme.bg);
        apply_color_key(th, "bg_curline", &cfg->theme.bg_curline);
        apply_color_key(th, "fg",         &cfg->theme.fg);
        cfg->theme.tok_fg[MORI_TOK_NORMAL] = cfg->theme.fg;
        apply_color_key(th, "gutter",     &cfg->theme.gutter);
        apply_color_key(th, "gutter_cur", &cfg->theme.gutter_cur);
        apply_color_key(th, "sel_bg",     &cfg->theme.sel_bg);
        apply_color_key(th, "cursor_pri", &cfg->theme.cursor_pri);
        apply_color_key(th, "cursor_sec", &cfg->theme.cursor_sec);
        apply_color_key(th, "status_bg",  &cfg->theme.status_bg);
        apply_color_key(th, "status_fg",  &cfg->theme.status_fg);
        apply_color_key(th, "err",        &cfg->theme.err);

        apply_color_key(th, "comment",    &cfg->theme.tok_fg[MORI_TOK_COMMENT]);
        apply_color_key(th, "string",     &cfg->theme.tok_fg[MORI_TOK_STRING]);
        apply_color_key(th, "number",     &cfg->theme.tok_fg[MORI_TOK_NUMBER]);
        apply_color_key(th, "keyword",    &cfg->theme.tok_fg[MORI_TOK_KEYWORD]);
        apply_color_key(th, "type",       &cfg->theme.tok_fg[MORI_TOK_TYPE]);
        apply_color_key(th, "constant",   &cfg->theme.tok_fg[MORI_TOK_CONSTANT]);
        apply_color_key(th, "function",   &cfg->theme.tok_fg[MORI_TOK_FUNCTION]);
        apply_color_key(th, "preproc",    &cfg->theme.tok_fg[MORI_TOK_PREPROC]);
        apply_color_key(th, "operator",   &cfg->theme.tok_fg[MORI_TOK_OPERATOR]);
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
