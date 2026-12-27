#include "test.h"
#include "picker.h"

TEST(test_fuzzy_match_ranking) {
    int32_t s_exact = 0, s_boundary = 0, s_scattered = 0, s_none = 0;
    size_t pos[16];
    size_t pcnt = 0;

    ASSERT(fuzzy_match(STR8_LIT("buf"), STR8_LIT("src/buf.c"), &s_exact, pos, 16, &pcnt));
    ASSERT_EQ_SIZE(3, pcnt);
    ASSERT_EQ_SIZE(4, pos[0]);

    ASSERT(fuzzy_match(STR8_LIT("buf"), STR8_LIT("src/base_util_file.c"), &s_boundary, NULL, 0, NULL));
    ASSERT(fuzzy_match(STR8_LIT("buf"), STR8_LIT("axbxcxuxyxfxzzz.c"), &s_scattered, NULL, 0, NULL));
    ASSERT(!fuzzy_match(STR8_LIT("xyz"), STR8_LIT("src/buf.c"), &s_none, NULL, 0, NULL));

    /* Basename consecutive match > boundary match > scattered match */
    ASSERT(s_exact > s_boundary);
    ASSERT(s_boundary > s_scattered);
}

TEST(test_picker_filter_and_navigation) {
    MoriPicker p;
    picker_init(&p);
    picker_open(&p, MORI_PICKER_BUFFERS, "buffers");
    picker_add_item(&p, "README.md", "[+]", 1);
    picker_add_item(&p, "src/editor.c", NULL, 2);
    picker_add_item(&p, "src/buf.c", "[*]", 3);
    picker_refilter(&p);

    ASSERT_EQ_SIZE(3, p.match_count);
    ASSERT_EQ_INT(1, picker_selected_item(&p)->id);

    picker_move(&p, 1);
    ASSERT_EQ_INT(2, picker_selected_item(&p)->id);

    /* Filter for "buf" */
    sb_push_cstr(&p.query, "buf");
    picker_refilter(&p);
    ASSERT_EQ_SIZE(1, p.match_count);
    ASSERT_EQ_INT(3, picker_selected_item(&p)->id);

    /* Render smoke check */
    MoriTheme th;
    theme_init_forest(&th);
    MoriGrid grid;
    grid_init(&grid, 20, 70);
    picker_render(&p, &grid, &th, false);
    StrBuf out;
    sb_init(&out);
    render_diff_to_sb(&grid, &out);
    ASSERT(strstr(sb_cstr(&out), "buffers (1/3)") != NULL);

    sb_free(&out);
    grid_free(&grid);
    picker_free(&p);
}

void run_picker_tests(void) {
    RUN_TEST(test_fuzzy_match_ranking);
    RUN_TEST(test_picker_filter_and_navigation);
}
