#include "test.h"
#include "buf.h"
#include "regex.h"
#include "sel.h"

static void assert_buf_str(const MoriBuf *buf, const char *expected) {
    StrBuf sb;
    sb_init(&sb);
    buf_to_strbuf(buf, &sb);
    if (strcmp(sb_cstr(&sb), expected) != 0) {
        fprintf(stderr, "        expected \"%s\", got \"%s\"\n", expected, sb_cstr(&sb));
        mori_current_failed = 1;
    }
    sb_free(&sb);
}

TEST(test_regex_utf8_and_zero_len) {
    StrBuf err;
    sb_init(&err);

    /* Invalid regex returns NULL with diagnostic */
    MoriRegex *bad = regex_compile("[unclosed", 9, MORI_RE_NONE, &err);
    ASSERT(bad == NULL);
    ASSERT(err.len > 0);

    /* Zero-length anchor regex must not infinite-loop */
    sb_clear(&err);
    MoriRegex *bol = regex_compile("^", 1, MORI_RE_NONE, &err);
    ASSERT(bol != NULL);
    MoriMatch *matches = NULL;
    size_t n = regex_find_all(bol, "a\nb\nc", 5, &matches);
    ASSERT_EQ_SIZE(3, n);
    ASSERT_EQ_SIZE(0, matches[0].start);
    ASSERT_EQ_SIZE(2, matches[1].start);
    ASSERT_EQ_SIZE(4, matches[2].start);
    free(matches);
    regex_free(bol);

    /* Unicode word matches */
    MoriRegex *words = regex_compile("\\p{L}+", 6, MORI_RE_NONE, &err);
    ASSERT(words != NULL);
    const char *s = "foo 森 bar";
    n = regex_find_all(words, s, strlen(s), &matches);
    ASSERT_EQ_SIZE(3, n);
    ASSERT_EQ_SIZE(0, matches[0].start);
    ASSERT_EQ_SIZE(3, matches[0].end);
    ASSERT_EQ_SIZE(4, matches[1].start);
    ASSERT_EQ_SIZE(7, matches[1].end);
    free(matches);
    regex_free(words);
    sb_free(&err);
}

TEST(test_sel_sort_merge_and_primary) {
    MoriBuf buf;
    buf_init_from_str(&buf, "abcdefghij", 10);

    MoriSelSet set;
    selset_init(&set);
    set.count = 0;
    selset_push(&set, (MoriSel){ .start = 6, .end = 9 });
    selset_push(&set, (MoriSel){ .start = 1, .end = 4 });
    selset_push(&set, (MoriSel){ .start = 3, .end = 5 }); /* overlaps [1,4) -> [1,5) */
    set.primary = 2; /* [3,5) is primary -> merged [1,5) should become primary (idx 0) */

    selset_normalize(&set, &buf);
    ASSERT_EQ_SIZE(2, set.count);
    ASSERT_EQ_SIZE(0, set.primary);
    ASSERT_EQ_SIZE(1, set.items[0].start);
    ASSERT_EQ_SIZE(5, set.items[0].end);
    ASSERT_EQ_SIZE(6, set.items[1].start);
    ASSERT_EQ_SIZE(9, set.items[1].end);

    selset_rotate_primary(&set, 1);
    ASSERT_EQ_SIZE(1, set.primary);
    selset_rotate_primary(&set, -1);
    ASSERT_EQ_SIZE(0, set.primary);

    selset_free(&set);
    buf_free(&buf);
}

TEST(test_sel_regex_and_multi_cursor_edits) {
    MoriBuf buf;
    buf_init_from_str(&buf, "foo = 1;\nbar = 2;\nfoo = 3;\n", 27);

    MoriSelSet set;
    selset_init(&set);
    /* Select whole buffer */
    selset_reset_single(&set, (MoriSel){ .start = 0, .end = buf_len(&buf) });

    /* Kakoune `s`: select all occurrences of "foo" */
    MoriRegex *re_foo = regex_compile("foo", 3, MORI_RE_NONE, NULL);
    ASSERT(selset_select_regex(&set, &buf, re_foo));
    ASSERT_EQ_SIZE(2, set.count);
    regex_free(re_foo);

    /* Replace all selections simultaneously in one atomic commit */
    selset_replace_all(&set, &buf, "mori", 4, true);
    assert_buf_str(&buf, "mori = 1;\nbar = 2;\nmori = 3;\n");
    ASSERT_EQ_SIZE(2, set.count);
    ASSERT_EQ_SIZE(0, set.items[0].start);
    ASSERT_EQ_SIZE(4, set.items[0].end);
    ASSERT_EQ_SIZE(19, set.items[1].start);
    ASSERT_EQ_SIZE(23, set.items[1].end);

    /* Insert prefix before both selections */
    selset_insert_before(&set, &buf, "my_", 3, true);
    assert_buf_str(&buf, "my_mori = 1;\nbar = 2;\nmy_mori = 3;\n");

    /* Undo once -> restores "mori = 1;..." AND restores 2 selections! */
    const uint8_t *meta = NULL;
    size_t meta_len = 0;
    ASSERT(buf_undo(&buf, &meta, &meta_len));
    assert_buf_str(&buf, "mori = 1;\nbar = 2;\nmori = 3;\n");
    ASSERT(selset_deserialize(&set, meta, meta_len));
    ASSERT_EQ_SIZE(2, set.count);
    ASSERT_EQ_SIZE(19, set.items[1].start);

    /* Undo again -> back to original "foo" */
    ASSERT(buf_undo(&buf, NULL, NULL));
    assert_buf_str(&buf, "foo = 1;\nbar = 2;\nfoo = 3;\n");

    /* Kakoune `S` (split) + `Alt-k` (keep matching) */
    selset_reset_single(&set, (MoriSel){ .start = 0, .end = buf_len(&buf) });
    MoriRegex *re_nl = regex_compile("\n", 1, MORI_RE_NONE, NULL);
    ASSERT(selset_split_regex(&set, &buf, re_nl));
    ASSERT_EQ_SIZE(3, set.count); /* 3 lines */
    regex_free(re_nl);

    MoriRegex *re_bar = regex_compile("bar", 3, MORI_RE_NONE, NULL);
    ASSERT(selset_filter_regex(&set, &buf, re_bar, false)); /* drop line matching "bar" */
    ASSERT_EQ_SIZE(2, set.count);
    regex_free(re_bar);

    /* Delete both remaining lines */
    selset_delete(&set, &buf, true);
    assert_buf_str(&buf, "\nbar = 2;\n\n");

    selset_free(&set);
    buf_free(&buf);
}

TEST(test_sel_motions_extend_and_sticky_col) {
    MoriBuf buf;
    buf_init_from_str(&buf, "abcdef\nxy\n012345\n", 17);

    MoriSelSet set;
    selset_init(&set);
    selset_reset_single(&set, sel_single_at(&buf, 0));

    /* Move right 4 chars -> 'e' (col 4) */
    selset_move_char(&set, &buf, 4, false, 4);
    ASSERT_EQ_SIZE(4, set.items[0].start);
    ASSERT_EQ_SIZE(5, set.items[0].end);
    ASSERT_EQ_INT(4, set.items[0].wanted_col);

    /* Move down onto short line "xy\n" -> clamps to '\n' (offset 9), keeps wanted_col=4 */
    selset_move_line(&set, &buf, 1, false, 4);
    ASSERT_EQ_SIZE(9, set.items[0].start);
    ASSERT_EQ_INT(4, set.items[0].wanted_col);

    /* Move down onto "012345\n" -> restores column 4 ('4' at offset 14)! */
    selset_move_line(&set, &buf, 1, false, 4);
    ASSERT_EQ_SIZE(14, set.items[0].start);
    ASSERT_EQ_SIZE(15, set.items[0].end);

    /* Extend left twice (crossing backward!) -> selects "234" [12, 15) with head_at_start=true */
    selset_move_char(&set, &buf, -2, true, 4);
    ASSERT_EQ_SIZE(12, set.items[0].start);
    ASSERT_EQ_SIZE(15, set.items[0].end);
    ASSERT(set.items[0].head_at_start);

    /* Extend right 3 times (crosses back over anchor!) -> selects "45" [14, 16) forward */
    selset_move_char(&set, &buf, 3, true, 4);
    ASSERT_EQ_SIZE(14, set.items[0].start);
    ASSERT_EQ_SIZE(16, set.items[0].end);
    ASSERT(!set.items[0].head_at_start);

    /* Select line `x` and repeat `x` */
    selset_goto_line(&set, &buf, 0, false, 4);
    selset_select_line(&set, &buf, false);
    ASSERT_EQ_SIZE(0, set.items[0].start);
    ASSERT_EQ_SIZE(7, set.items[0].end); /* "abcdef\n" */
    selset_select_line(&set, &buf, false);
    ASSERT_EQ_SIZE(0, set.items[0].start);
    ASSERT_EQ_SIZE(10, set.items[0].end); /* "abcdef\nxy\n" */

    selset_free(&set);
    buf_free(&buf);
}

TEST(test_sel_word_motions) {
    MoriBuf buf;
    buf_init_from_str(&buf, "  hello_world(42) next", 22);

    MoriSelSet set;
    selset_init(&set);
    selset_reset_single(&set, sel_single_at(&buf, 0));

    selset_goto_first_nonblank(&set, &buf, false, 4);
    ASSERT_EQ_SIZE(2, set.items[0].start); /* 'h' */

    selset_move_word_next(&set, &buf, false, 4);
    ASSERT_EQ_SIZE(2, set.items[0].start);
    ASSERT_EQ_SIZE(13, set.items[0].end); /* "hello_world" */

    selset_goto_line_end(&set, &buf, false, 4);
    ASSERT_EQ_SIZE(21, set.items[0].start); /* 't' */

    selset_move_word_prev(&set, &buf, false, 4);
    ASSERT_EQ_SIZE(18, set.items[0].start); /* "next" */
    ASSERT_EQ_SIZE(22, set.items[0].end);

    selset_free(&set);
    buf_free(&buf);
}

TEST(test_sel_match_surround_find_and_copy) {
    MoriBuf buf;
    buf_init_from_str(&buf, "fn(a, (b + c))\nfoo\nbar\n\nbaz\n", 28);

    MoriSelSet set;
    selset_init(&set);
    selset_reset_single(&set, sel_single_at(&buf, 2)); /* '(' at offset 2 */

    /* mm: match outer '(' -> ')' at offset 13 */
    ASSERT(selset_match_bracket(&set, &buf, false, 4));
    ASSERT_EQ_SIZE(13, set.items[0].start);

    /* mi(: select inside inner parens around 'b' (offset 7) */
    selset_reset_single(&set, sel_single_at(&buf, 7));
    ASSERT(selset_select_delim(&set, &buf, '(', true));
    ASSERT_EQ_SIZE(7, set.items[0].start);
    ASSERT_EQ_SIZE(12, set.items[0].end); /* "b + c" */

    /* ms[: surround "b + c" with [...] */
    selset_surround_add(&set, &buf, '[', true);
    assert_buf_str(&buf, "fn(a, ([b + c]))\nfoo\nbar\n\nbaz\n");

    /* md[: delete surrounding [...] */
    ASSERT(selset_surround_delete(&set, &buf, '[', true));
    assert_buf_str(&buf, "fn(a, (b + c))\nfoo\nbar\n\nbaz\n");

    /* f + t: jump-to-char */
    selset_reset_single(&set, sel_single_at(&buf, 0));
    selset_find_char(&set, &buf, ',', true, false, false, 4);
    ASSERT_EQ_SIZE(0, set.items[0].start);
    ASSERT_EQ_SIZE(5, set.items[0].end); /* "fn(a," */

    /* C: copy cursor down onto "foo" and "bar" */
    selset_goto_line(&set, &buf, 1, false, 4);
    selset_copy_line(&set, &buf, 1, 4);
    ASSERT_EQ_SIZE(2, set.count);
    ASSERT_EQ_SIZE(15, set.items[0].start); /* 'f' in foo */
    ASSERT_EQ_SIZE(19, set.items[1].start); /* 'b' in bar */

    /* ]p: next paragraph -> blank line (line 3 -> offset 23) */
    selset_keep_primary(&set);
    selset_move_paragraph(&set, &buf, 1, false, 4);
    ASSERT_EQ_SIZE(23, set.items[0].start);

    /* / search next + wrap */
    MoriRegex *re = regex_compile("b[a-z]+", 7, MORI_RE_NONE, NULL);
    ASSERT(selset_search_next(&set, &buf, re, true, false));
    ASSERT_EQ_SIZE(24, set.items[0].start); /* "baz" */
    ASSERT(selset_search_next(&set, &buf, re, true, false));
    ASSERT_EQ_SIZE(19, set.items[0].start); /* wrapped to "bar" */
    regex_free(re);

    selset_free(&set);
    buf_free(&buf);
}

void run_sel_tests(void) {
    RUN_TEST(test_regex_utf8_and_zero_len);
    RUN_TEST(test_sel_sort_merge_and_primary);
    RUN_TEST(test_sel_regex_and_multi_cursor_edits);
    RUN_TEST(test_sel_motions_extend_and_sticky_col);
    RUN_TEST(test_sel_word_motions);
    RUN_TEST(test_sel_match_surround_find_and_copy);
}
