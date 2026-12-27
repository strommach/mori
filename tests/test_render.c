#include "test.h"
#include "render.h"

TEST(test_render_diff_and_sync) {
    MoriGrid g;
    grid_init(&g, 4, 16);

    MoriStyle base = { .fg = mori_hex(0xD8DEC9), .bg = mori_hex(0x161D19), .attr = 0 };
    grid_clear(&g, base);
    uint16_t drawn = grid_put_str(&g, 0, 0, 16, STR8_LIT("hi 森!"), base);
    ASSERT_EQ_INT(6, drawn); /* h(1) i(1) ' '(1) 森(2) !(1) */
    grid_set_cursor(&g, 0, 3, true, MORI_CURSOR_BAR);

    StrBuf frame1;
    sb_init(&frame1);
    render_diff_to_sb(&g, &frame1);
    ASSERT(str8_starts_with(sb_as_str8(&frame1), STR8_LIT("\x1b[?2026h")));
    ASSERT(str8_ends_with(sb_as_str8(&frame1), STR8_LIT("\x1b[?2026l")));
    ASSERT(strstr(sb_cstr(&frame1), "hi \xE6\xA3\xAE!") != NULL);
    ASSERT(strstr(sb_cstr(&frame1), "\x1b[6 q") != NULL); /* bar cursor */

    /* Second frame with zero changes emits only sync + cursor positioning (no cell redraw!). */
    StrBuf frame2;
    sb_init(&frame2);
    render_diff_to_sb(&g, &frame2);
    ASSERT(frame2.len < 64);
    ASSERT(strstr(sb_cstr(&frame2), "hi") == NULL);

    /* Mutate a single cell: only that cell should be emitted. */
    grid_put_grapheme(&g, 1, 2, "X", 1, 1, base);
    StrBuf frame3;
    sb_init(&frame3);
    render_diff_to_sb(&g, &frame3);
    ASSERT(strstr(sb_cstr(&frame3), "\x1b[2;3H") != NULL); /* row 2, col 3 (1-based) */
    ASSERT(strstr(sb_cstr(&frame3), "X") != NULL);

    sb_free(&frame1);
    sb_free(&frame2);
    sb_free(&frame3);
    grid_free(&g);
}

void run_render_tests(void) {
    RUN_TEST(test_render_diff_and_sync);
}
