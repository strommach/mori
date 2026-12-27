#include "test.h"
#include "layout.h"

TEST(test_layout_bsp_split_focus_close) {
    MoriWindow wins[3];
    memset(wins, 0, sizeof(wins));
    wins[0].id = 1;
    wins[1].id = 2;
    wins[2].id = 3;

    MoriSplitNode *root = layout_new_leaf(1);
    ASSERT(layout_split(root, 1, MORI_SPLIT_VERTICAL, 2));
    ASSERT(layout_split(root, 2, MORI_SPLIT_HORIZONTAL, 3));

    MoriDivider divs[8];
    size_t dcount = 0;
    layout_compute(root, 0, 0, 22, 81, wins, 3, divs, &dcount, 8);

    ASSERT_EQ_SIZE(2, dcount);
    /* Left pane (id=1): col 0, width 40, full height 22 */
    ASSERT_EQ_INT(0, wins[0].col);
    ASSERT_EQ_INT(40, wins[0].cols);
    ASSERT_EQ_INT(22, wins[0].rows);
    /* Top-right pane (id=2): col 41, width 40, height 10 */
    ASSERT_EQ_INT(41, wins[1].col);
    ASSERT_EQ_INT(40, wins[1].cols);
    ASSERT_EQ_INT(10, wins[1].rows);
    /* Bottom-right pane (id=3): col 41, row 11, height 11 */
    ASSERT_EQ_INT(11, wins[2].row);
    ASSERT_EQ_INT(11, wins[2].rows);

    /* Directional focus: right from 1 -> 2 or 3; down from 2 -> 3; left from 3 -> 1 */
    ASSERT_EQ_INT(3, layout_focus_dir(wins, 3, 2, 0, 1));
    ASSERT_EQ_INT(2, layout_focus_dir(wins, 3, 3, 0, -1));
    ASSERT_EQ_INT(1, layout_focus_dir(wins, 3, 3, -1, 0));

    /* Close window 2 -> window 3 promoted cleanly */
    uint32_t next_win = 0;
    ASSERT(layout_close(&root, 2, &next_win));
    ASSERT_EQ_INT(3, next_win);

    /* Close window 3 -> sole leaf 1 remains */
    ASSERT(layout_close(&root, 3, &next_win));
    ASSERT_EQ_INT(1, next_win);
    ASSERT(!layout_close(&root, 1, &next_win));

    layout_free(root);
}

TEST(test_parse_location_plumbing) {
    MoriLocation loc;

    ASSERT(mori_parse_location(STR8_LIT("src/buf.c:42:7:    buf_insert(&b);"), 0, &loc));
    ASSERT_EQ_STR("src/buf.c", loc.path);
    ASSERT_EQ_SIZE(42, loc.line);
    ASSERT_EQ_SIZE(7, loc.col);

    ASSERT(mori_parse_location(STR8_LIT("src/buf.c:12:4:matched_no_space"), 0, &loc));
    ASSERT_EQ_STR("src/buf.c", loc.path);
    ASSERT_EQ_SIZE(12, loc.line);
    ASSERT_EQ_SIZE(4, loc.col);

    ASSERT(mori_parse_location(STR8_LIT("see ./README.md:15 for details"), 8, &loc));
    ASSERT_EQ_STR("./README.md", loc.path);
    ASSERT_EQ_SIZE(15, loc.line);
    ASSERT_EQ_SIZE(0, loc.col);

    ASSERT(mori_parse_location(STR8_LIT("open \"src/main.c\" now"), 9, &loc));
    ASSERT_EQ_STR("src/main.c", loc.path);
    ASSERT_EQ_SIZE(0, loc.line);
    ASSERT_EQ_SIZE(0, loc.col);
}

void run_layout_tests(void) {
    RUN_TEST(test_layout_bsp_split_focus_close);
    RUN_TEST(test_parse_location_plumbing);
}
