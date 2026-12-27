#include "test.h"
#include "buf.h"

#include <unistd.h>

static void assert_buf_eq(const MoriBuf *buf, const char *expected) {
    StrBuf sb;
    sb_init(&sb);
    buf_to_strbuf(buf, &sb);
    if (strcmp(sb_cstr(&sb), expected) != 0) {
        fprintf(stderr, "        expected buffer \"%s\", got \"%s\"\n", expected, sb_cstr(&sb));
        mori_current_failed = 1;
    }
    sb_free(&sb);
}

TEST(test_buf_insert_delete_coalesce) {
    MoriBuf buf;
    buf_init_from_str(&buf, "hello world", 11);
    ASSERT_EQ_SIZE(11, buf_len(&buf));
    ASSERT_EQ_SIZE(1, buf_line_count(&buf));

    /* Sequential typing at middle should coalesce into a single add piece. */
    buf_insert(&buf, 5, ",", 1);
    buf_insert(&buf, 6, " ", 1);
    buf_insert(&buf, 7, "mori", 4);
    ASSERT_EQ_SIZE(3, buf.piece_count); /* "hello", ", mori", " world" */
    assert_buf_eq(&buf, "hello, mori world");

    /* Delete across piece boundaries */
    buf_delete(&buf, 3, 9); /* remove "lo, mori " */
    assert_buf_eq(&buf, "helworld");

    /* Delete strictly inside a piece */
    buf_delete(&buf, 3, 2); /* remove "wo" */
    assert_buf_eq(&buf, "helrld");

    /* Replace */
    buf_replace(&buf, 3, 3, "lo!", 3);
    assert_buf_eq(&buf, "hello!");

    buf_free(&buf);
}

TEST(test_buf_lines_and_coords) {
    MoriBuf buf;
    buf_init_from_str(&buf, "alpha\nbeta\r\ngamma\n", 18);
    ASSERT_EQ_SIZE(4, buf_line_count(&buf));

    ASSERT_EQ_SIZE(0, buf_line_start(&buf, 0));
    ASSERT_EQ_SIZE(5, buf_line_end(&buf, 0));

    ASSERT_EQ_SIZE(6, buf_line_start(&buf, 1));
    ASSERT_EQ_SIZE(10, buf_line_end(&buf, 1)); /* strips \r\n */

    ASSERT_EQ_SIZE(12, buf_line_start(&buf, 2));
    ASSERT_EQ_SIZE(17, buf_line_end(&buf, 2));

    ASSERT_EQ_SIZE(18, buf_line_start(&buf, 3));
    ASSERT_EQ_SIZE(18, buf_line_end(&buf, 3));

    StrBuf line;
    sb_init(&line);
    buf_get_line(&buf, 1, &line);
    ASSERT_EQ_STR("beta", sb_cstr(&line));
    sb_free(&line);

    size_t l = 0, c = 0;
    buf_byte_to_line_col(&buf, 14, &l, &c);
    ASSERT_EQ_SIZE(2, l);
    ASSERT_EQ_SIZE(2, c);

    /* Delete newline joining line 0 and line 1 */
    buf_delete(&buf, 5, 1);
    ASSERT_EQ_SIZE(3, buf_line_count(&buf));
    assert_buf_eq(&buf, "alphabeta\r\ngamma\n");

    buf_free(&buf);
}

TEST(test_buf_branching_undo_tree) {
    MoriBuf buf;
    buf_init_from_str(&buf, "base", 4);
    ASSERT(!buf_is_dirty(&buf));

    /* Branch A: "base -> A" */
    buf_insert(&buf, 4, " A", 2);
    uint32_t meta_a = 101;
    buf_commit(&buf, &meta_a, sizeof(meta_a));
    ASSERT(buf_is_dirty(&buf));
    assert_buf_eq(&buf, "base A");

    /* Undo back to root -> clean again! */
    ASSERT(buf_undo(&buf, NULL, NULL));
    ASSERT(!buf_is_dirty(&buf));
    assert_buf_eq(&buf, "base");

    /* Branch B: "base -> B" */
    buf_insert(&buf, 4, " B", 2);
    uint32_t meta_b = 202;
    buf_commit(&buf, &meta_b, sizeof(meta_b));
    assert_buf_eq(&buf, "base B");

    /* Undo to root: now root has 2 redo branches! */
    ASSERT(buf_undo(&buf, NULL, NULL));
    ASSERT_EQ_INT(2, buf_redo_branch_count(&buf));

    /* Default redo goes to Branch B */
    const uint8_t *m = NULL;
    size_t mlen = 0;
    ASSERT(buf_redo(&buf, &m, &mlen));
    ASSERT_EQ_SIZE(sizeof(uint32_t), mlen);
    ASSERT_EQ_INT(202, *(const uint32_t *)m);
    assert_buf_eq(&buf, "base B");

    /* Undo and explicitly jump to Branch A */
    ASSERT(buf_undo(&buf, NULL, NULL));
    ASSERT(buf_redo_branch(&buf, 0, &m, &mlen));
    ASSERT_EQ_INT(101, *(const uint32_t *)m);
    assert_buf_eq(&buf, "base A");

    buf_free(&buf);
}

TEST(test_buf_graphemes_across_pieces) {
    /* Insert combining accent into a separate piece right after 'e'. */
    MoriBuf buf;
    buf_init_from_str(&buf, "ae!", 3);
    buf_insert(&buf, 2, "\xCC\x81", 2); /* e + combining acute across pieces */
    assert_buf_eq(&buf, "ae\xCC\x81!");

    ASSERT_EQ_SIZE(1, buf_next_grapheme(&buf, 0));
    ASSERT_EQ_SIZE(4, buf_next_grapheme(&buf, 1)); /* skips full e + combining acute */
    ASSERT_EQ_SIZE(5, buf_next_grapheme(&buf, 4));

    ASSERT_EQ_SIZE(4, buf_prev_grapheme(&buf, 5));
    ASSERT_EQ_SIZE(1, buf_prev_grapheme(&buf, 4));
    ASSERT_EQ_SIZE(0, buf_prev_grapheme(&buf, 1));

    ASSERT_EQ_SIZE(1, buf_floor_grapheme(&buf, 2));

    buf_free(&buf);
}

TEST(test_buf_save_and_load_atomic) {
    const char *path = "/tmp/mori_test_atomic_io.txt";
    unlink(path);

    MoriBuf buf;
    buf_init_from_str(&buf, "line1\n森\nline3\n", 16);
    buf_insert(&buf, 6, "hi ", 3);
    buf_commit(&buf, NULL, 0);
    ASSERT(buf_is_dirty(&buf));

    StrBuf err;
    sb_init(&err);
    ASSERT(buf_save_file(&buf, path, &err));
    ASSERT(!buf_is_dirty(&buf));

    MoriBuf loaded;
    buf_init(&loaded);
    ASSERT(buf_load_file(&loaded, path, &err));
    assert_buf_eq(&loaded, "line1\nhi 森\nline3\n");
    ASSERT(!buf_is_dirty(&loaded));

    buf_free(&buf);
    buf_free(&loaded);
    sb_free(&err);
    unlink(path);
}

void run_buf_tests(void) {
    RUN_TEST(test_buf_insert_delete_coalesce);
    RUN_TEST(test_buf_lines_and_coords);
    RUN_TEST(test_buf_branching_undo_tree);
    RUN_TEST(test_buf_graphemes_across_pieces);
    RUN_TEST(test_buf_save_and_load_atomic);
}
