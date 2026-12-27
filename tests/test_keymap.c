#include "test.h"
#include "keymap.h"

TEST(test_keymap_parse_and_format) {
    MoriKey k;
    ASSERT(keymap_parse_key(STR8_LIT("<space>"), &k));
    ASSERT_EQ_INT(MORI_KEY_CHAR, k.code);
    ASSERT_EQ_INT(' ', k.cp);

    StrBuf fmt;
    sb_init(&fmt);
    keymap_format_key(k, &fmt);
    ASSERT_EQ_STR("Space", sb_cstr(&fmt));

    ASSERT(keymap_parse_key(STR8_LIT("<A-k>"), &k));
    ASSERT_EQ_INT('k', k.cp);
    ASSERT_EQ_INT(MORI_MOD_ALT, k.mods);
    sb_clear(&fmt);
    keymap_format_key(k, &fmt);
    ASSERT_EQ_STR("A-k", sb_cstr(&fmt));

    ASSERT(keymap_parse_key(STR8_LIT("<C-r>"), &k));
    ASSERT_EQ_INT('r', k.cp);
    ASSERT_EQ_INT(MORI_MOD_CTRL, k.mods);

    ASSERT(keymap_parse_key(STR8_LIT("<A-K>"), &k));
    ASSERT_EQ_INT('K', k.cp);
    ASSERT_EQ_INT(MORI_MOD_ALT | MORI_MOD_SHIFT, k.mods);

    sb_free(&fmt);
}

TEST(test_keymap_trie_and_overrides) {
    MoriKeymap km;
    keymap_init(&km);
    keymap_load_defaults(&km);

    /* Step `g` -> prefix node labeled "goto" with children */
    MoriKey kg = { .code = MORI_KEY_CHAR, .cp = 'g', .mods = 0 };
    const MoriKeyNode *gn = keymap_step(km.root, kg);
    ASSERT(gn != NULL);
    ASSERT(gn->child_count >= 5);
    ASSERT_EQ_STR("goto", gn->label);

    /* Step `g` then `h` -> leaf "goto-line-start" */
    MoriKey kh = { .code = MORI_KEY_CHAR, .cp = 'h', .mods = 0 };
    const MoriKeyNode *gh = keymap_step(gn, kh);
    ASSERT(gh != NULL);
    ASSERT_EQ_STR("goto-line-start", gh->action);

    /* Override existing binding */
    ASSERT(keymap_bind(&km, "g h", "custom-home", "my home"));
    gh = keymap_step(gn, kh);
    ASSERT_EQ_STR("custom-home", gh->action);
    ASSERT_EQ_STR("my home", gh->label);

    /* Step `<space>` -> prefix node with children */
    MoriKey ksp = { .code = MORI_KEY_CHAR, .cp = ' ', .mods = 0 };
    const MoriKeyNode *spn = keymap_step(km.root, ksp);
    ASSERT(spn != NULL);
    ASSERT(spn->child_count >= 4);

    keymap_free(&km);
}

void run_keymap_tests(void) {
    RUN_TEST(test_keymap_parse_and_format);
    RUN_TEST(test_keymap_trie_and_overrides);
}
