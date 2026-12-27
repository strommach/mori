#include "test.h"
#include "config.h"

TEST(test_config_toml_theme_and_keys) {
    MoriConfig cfg;
    config_init_defaults(&cfg);
    ASSERT_EQ_INT(4, cfg.tab_width);
    ASSERT(cfg.syntax_enabled);

    MoriKeymap km;
    keymap_init(&km);
    keymap_load_defaults(&km);

    const char *toml =
        "[editor]\n"
        "tab_width = 2\n"
        "scrolloff = 8\n"
        "line_numbers = false\n"
        "\n"
        "[theme]\n"
        "bg = \"#101512\"\n"
        "keyword = \"#FF5555\"\n"
        "\n"
        "[keys.normal]\n"
        "\"g d\" = \"goto-location\"\n"
        "\"<space> r\" = \"reload\"\n";

    StrBuf err;
    sb_init(&err);
    ASSERT(config_apply_toml(&cfg, &km, toml, strlen(toml), &err));
    ASSERT_EQ_INT(2, cfg.tab_width);
    ASSERT_EQ_INT(8, cfg.scrolloff);
    ASSERT(!cfg.line_numbers);
    ASSERT_EQ_INT(0x10, cfg.theme.bg.r);
    ASSERT_EQ_INT(0xFF, cfg.theme.tok_fg[MORI_TOK_KEYWORD].r);
    ASSERT_EQ_INT(0x55, cfg.theme.tok_fg[MORI_TOK_KEYWORD].g);

    /* Verify custom key override landed in trie */
    MoriKey kg = { .code = MORI_KEY_CHAR, .cp = 'g' };
    MoriKey kd = { .code = MORI_KEY_CHAR, .cp = 'd' };
    const MoriKeyNode *n = keymap_step(keymap_step(km.root, kg), kd);
    ASSERT(n != NULL);
    ASSERT_EQ_STR("goto-location", n->action);

    sb_free(&err);
    keymap_free(&km);
}

TEST(test_config_theme_presets_and_surface_derivation) {
    MoriConfig cfg;
    config_init_defaults(&cfg);

    /* Minimal white theme overrides ONLY bg/fg/status_bg/sel_bg:
       popups, borders, dividers, and cursors must derive automatically! */
    const char *white_toml =
        "[editor]\n"
        "high_contrast = true\n"
        "[theme]\n"
        "bg = \"#FFFFFF\"\n"
        "fg = \"#111111\"\n"
        "status_bg = \"#EEEEEE\"\n"
        "sel_bg = \"#CCE0FF\"\n";

    ASSERT(config_apply_toml(&cfg, NULL, white_toml, strlen(white_toml), NULL));
    ASSERT(cfg.high_contrast);
    ASSERT_EQ_INT(0xEE, cfg.theme.popup_bg.r);
    ASSERT_EQ_INT(0x11, cfg.theme.popup_fg.r);
    ASSERT_EQ_INT(0xCC, cfg.theme.popup_sel_bg.r);
    ASSERT_EQ_INT(0xFF, cfg.theme.cursor_fg.r);

    /* Built-in presets */
    ASSERT(theme_init_preset(&cfg.theme, "retro"));
    ASSERT_EQ_STR("retro", cfg.theme.name);
    ASSERT_EQ_INT(0x00, cfg.theme.bg.r);
    ASSERT_EQ_INT(0xFF, cfg.theme.cursor_pri.r);

    ASSERT(theme_init_preset(&cfg.theme, "paper"));
    ASSERT_EQ_INT(0xFA, cfg.theme.bg.r);

    ASSERT(theme_init_preset(&cfg.theme, "hc-dark"));
    ASSERT_EQ_INT(0xFF, cfg.theme.popup_border.r);

    ASSERT(theme_init_preset(&cfg.theme, "hc-light"));
    ASSERT_EQ_INT(0xFF, cfg.theme.bg.r);
    ASSERT_EQ_INT(0x00, cfg.theme.popup_border.r);

    ASSERT(theme_init_preset(&cfg.theme, "amber"));
    ASSERT_EQ_INT(0xFF, cfg.theme.fg.r);

    /* Terminal-default transparent color support */
    MoriColor def;
    ASSERT(config_parse_color("default", &def));
    ASSERT_EQ_INT(MORI_COLOR_DEFAULT, def.kind);
}

void run_config_tests(void) {
    RUN_TEST(test_config_toml_theme_and_keys);
    RUN_TEST(test_config_theme_presets_and_surface_derivation);
}
