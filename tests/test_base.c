#include "test.h"
#include "base.h"

TEST(test_str8_and_strbuf) {
    Str8 a = STR8_LIT("mori-editor");
    ASSERT(str8_starts_with(a, STR8_LIT("mori")));
    ASSERT(str8_ends_with(a, STR8_LIT("editor")));
    ASSERT(str8_eq(str8_slice(a, 5, 11), STR8_LIT("editor")));

    StrBuf sb;
    sb_init(&sb);
    sb_push_cstr(&sb, "hello");
    sb_push_char(&sb, ' ');
    sb_push_fmt(&sb, "%s #%d", "mori", 42);
    ASSERT_EQ_STR("hello mori #42", sb_cstr(&sb));
    ASSERT_EQ_SIZE(14, sb.len);
    sb_clear(&sb);
    ASSERT_EQ_SIZE(0, sb.len);
    ASSERT_EQ_STR("", sb_cstr(&sb));
    sb_free(&sb);
}

TEST(test_arena_alloc_and_reset) {
    MoriArena arena;
    arena_init(&arena, 256);

    int *nums = ARENA_ARRAY(&arena, int, 10);
    for (int i = 0; i < 10; i++) {
        ASSERT_EQ_INT(0, nums[i]);
        nums[i] = i * 3;
    }
    Str8 s = arena_push_str8(&arena, STR8_LIT("forest"));
    ASSERT(str8_eq(s, STR8_LIT("forest")));

    /* Allocation larger than chunk_size should spill smoothly into a new chunk. */
    char *big = arena_alloc_zero(&arena, 1024, 16);
    ASSERT(((uintptr_t)big % 16) == 0);
    big[0] = 'x';
    big[1023] = 'y';

    arena_reset(&arena);
    Str8 s2 = arena_push_str8(&arena, STR8_LIT("reused"));
    ASSERT(str8_eq(s2, STR8_LIT("reused")));

    arena_destroy(&arena);
}

TEST(test_utf8_graphemes_and_width) {
    /* "a" + "e\u0301" (decomposed é: 1 + 2 bytes) + "森" (3 bytes) + "\r\n" (2 bytes) */
    const char *text = "ae\xCC\x81\xE6\xA3\xAE\r\n";
    size_t len = strlen(text);
    ASSERT_EQ_SIZE(9, len);

    /* Forward grapheme stepping */
    size_t g1 = mori_utf8_next_grapheme(text, len, 0);
    ASSERT_EQ_SIZE(1, g1); /* "a" */
    size_t g2 = mori_utf8_next_grapheme(text, len, g1);
    ASSERT_EQ_SIZE(4, g2); /* "e\u0301" */
    size_t g3 = mori_utf8_next_grapheme(text, len, g2);
    ASSERT_EQ_SIZE(7, g3); /* "森" */
    size_t g4 = mori_utf8_next_grapheme(text, len, g3);
    ASSERT_EQ_SIZE(9, g4); /* "\r\n" as single grapheme */

    /* Backward grapheme stepping */
    ASSERT_EQ_SIZE(7, mori_utf8_prev_grapheme(text, len, 9));
    ASSERT_EQ_SIZE(4, mori_utf8_prev_grapheme(text, len, 7));
    ASSERT_EQ_SIZE(1, mori_utf8_prev_grapheme(text, len, 4));
    ASSERT_EQ_SIZE(0, mori_utf8_prev_grapheme(text, len, 1));

    /* Floor snapping inside combining sequence or multibyte char */
    ASSERT_EQ_SIZE(1, mori_utf8_floor_grapheme(text, len, 2));
    ASSERT_EQ_SIZE(1, mori_utf8_floor_grapheme(text, len, 3));
    ASSERT_EQ_SIZE(4, mori_utf8_floor_grapheme(text, len, 5));

    /* Display widths */
    ASSERT_EQ_INT(1, mori_utf8_grapheme_width("a", 1, 4, 0));
    ASSERT_EQ_INT(1, mori_utf8_grapheme_width("e\xCC\x81", 3, 4, 0));
    ASSERT_EQ_INT(2, mori_utf8_grapheme_width("\xE6\xA3\xAE", 3, 4, 0));
    ASSERT_EQ_INT(4, mori_utf8_grapheme_width("\t", 1, 4, 0));
    ASSERT_EQ_INT(3, mori_utf8_grapheme_width("\t", 1, 4, 1));
    ASSERT_EQ_INT(1, mori_utf8_grapheme_width("\t", 1, 4, 3));

    /* Char classification */
    ASSERT_EQ_INT(MORI_CHAR_WORD, mori_char_class('_'));
    ASSERT_EQ_INT(MORI_CHAR_WORD, mori_char_class(0x68EE)); /* 森 */
    ASSERT_EQ_INT(MORI_CHAR_SPACE, mori_char_class(' '));
    ASSERT_EQ_INT(MORI_CHAR_NEWLINE, mori_char_class('\n'));
    ASSERT_EQ_INT(MORI_CHAR_PUNCT, mori_char_class('('));
}

void run_base_tests(void) {
    RUN_TEST(test_str8_and_strbuf);
    RUN_TEST(test_arena_alloc_and_reset);
    RUN_TEST(test_utf8_graphemes_and_width);
}
