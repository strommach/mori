#include "test.h"
#include "clipboard.h"
#include "editor.h"

#include <unistd.h>

static void send_key(MoriEditor *ed, MoriKeyCode code, int32_t cp, uint32_t mods) {
    MoriEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = MORI_EV_KEY;
    ev.key.code = code;
    ev.key.cp = cp;
    ev.key.mods = mods;
    editor_handle_event(ed, &ev);
}

static void send_str(MoriEditor *ed, const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        uint32_t mods = (s[i] >= 'A' && s[i] <= 'Z') ? MORI_MOD_SHIFT : MORI_MOD_NONE;
        send_key(ed, MORI_KEY_CHAR, (int32_t)(unsigned char)s[i], mods);
    }
}

static void assert_ed_buf(MoriEditor *ed, const char *expected) {
    MoriBufferEntry *be = editor_active_buffer(ed);
    StrBuf sb;
    sb_init(&sb);
    buf_to_strbuf(&be->buf, &sb);
    if (strcmp(sb_cstr(&sb), expected) != 0) {
        fprintf(stderr, "        expected \"%s\", got \"%s\"\n", expected, sb_cstr(&sb));
        mori_current_failed = 1;
    }
    sb_free(&sb);
}

TEST(test_editor_modal_insert_delete_undo) {
    MoriEditor ed;
    editor_init(&ed, 24, 80);

    send_str(&ed, "i");
    ASSERT_EQ_INT(MORI_MODE_INSERT, ed.mode);
    send_str(&ed, "hello world");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    ASSERT_EQ_INT(MORI_MODE_NORMAL, ed.mode);
    assert_ed_buf(&ed, "hello world");

    send_str(&ed, "gh");
    send_str(&ed, "w");
    send_str(&ed, "c");
    ASSERT_EQ_INT(MORI_MODE_INSERT, ed.mode);
    send_str(&ed, "mori ");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    assert_ed_buf(&ed, "mori world");

    send_str(&ed, "u");
    assert_ed_buf(&ed, "hello world");

    send_str(&ed, "U");
    assert_ed_buf(&ed, "mori world");

    send_str(&ed, "ghvlll");
    ASSERT_EQ_INT(MORI_MODE_SELECT, ed.mode);
    send_str(&ed, "y");
    ASSERT_EQ_INT(MORI_MODE_NORMAL, ed.mode);
    ASSERT_EQ_STR("mori", sb_cstr(&ed.yank_reg));
    send_str(&ed, "glp");
    assert_ed_buf(&ed, "mori worldmori");

    editor_free(&ed);
}

TEST(test_editor_command_mode_and_render) {
    const char *path = "/tmp/mori_editor_test.txt";
    unlink(path);

    MoriEditor ed;
    editor_init(&ed, 10, 40);
    send_str(&ed, "i");
    send_str(&ed, "line one");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    send_str(&ed, "line two");
    send_key(&ed, MORI_KEY_ESC, 0, 0);

    send_str(&ed, ":w /tmp/mori_editor_test.txt");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT(!buf_is_dirty(&editor_active_buffer(&ed)->buf));

    MoriGrid grid;
    grid_init(&grid, 10, 40);
    editor_render(&ed, &grid);
    StrBuf out;
    sb_init(&out);
    render_diff_to_sb(&grid, &out);
    ASSERT(strstr(sb_cstr(&out), "NOR") != NULL);
    ASSERT(strstr(sb_cstr(&out), "line one") != NULL);
    ASSERT(strstr(sb_cstr(&out), "line tw") != NULL);

    send_str(&ed, ":q");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT(!ed.running);

    sb_free(&out);
    grid_free(&grid);
    editor_free(&ed);
    unlink(path);
}

TEST(test_editor_which_key_and_multi_selection_ux) {
    MoriEditor ed;
    editor_init(&ed, 20, 70);
    MoriBufferEntry *be = editor_active_buffer(&ed);
    buf_free(&be->buf);
    buf_init_from_str(&be->buf, "foo = (one)\nbar = (two)\nfoo = (three)\n", 38);
    selset_reset_single(&editor_active_window(&ed)->sels, sel_single_at(&be->buf, 0));

    send_str(&ed, "g");
    ASSERT(ed.pending_node != NULL);

    MoriGrid grid;
    grid_init(&grid, 20, 70);
    editor_render(&ed, &grid);
    StrBuf out;
    sb_init(&out);
    render_diff_to_sb(&grid, &out);
    ASSERT(strstr(sb_cstr(&out), "goto") != NULL);
    ASSERT(strstr(sb_cstr(&out), "file start") != NULL);

    send_key(&ed, MORI_KEY_ESC, 0, 0);
    ASSERT(ed.pending_node == NULL);

    send_str(&ed, "%sfoo");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT_EQ_SIZE(2, editor_active_window(&ed)->sels.count);

    send_str(&ed, "cmori");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    assert_ed_buf(&ed, "mori = (one)\nbar = (two)\nmori = (three)\n");

    send_str(&ed, "/two");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    send_str(&ed, "ms[");
    assert_ed_buf(&ed, "mori = (one)\nbar = ([two])\nmori = (three)\n");

    send_str(&ed, "u");
    assert_ed_buf(&ed, "mori = (one)\nbar = (two)\nmori = (three)\n");

    send_str(&ed, "ggC");
    ASSERT_EQ_SIZE(2, editor_active_window(&ed)->sels.count);
    send_str(&ed, "i// ");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    assert_ed_buf(&ed, "// mori = (one)\n// bar = (two)\nmori = (three)\n");

    sb_free(&out);
    grid_free(&grid);
    editor_free(&ed);
}

TEST(test_editor_buffers_splits_picker_and_output_jump) {
    const char *f1 = "/tmp/mori_v04_a.txt";
    const char *f2 = "/tmp/mori_v04_b.txt";
    FILE *fp1 = fopen(f1, "w");
    fputs("alpha\nbeta\ngamma\n", fp1);
    fclose(fp1);
    FILE *fp2 = fopen(f2, "w");
    fputs("one\ntwo\nthree\n", fp2);
    fclose(fp2);

    MoriEditor ed;
    editor_init(&ed, 24, 80);

    ASSERT(editor_open_file(&ed, f1));
    ASSERT(editor_open_file(&ed, f2));
    ASSERT_EQ_SIZE(2, ed.buf_count);
    ASSERT_EQ_STR(f2, editor_active_buffer(&ed)->name);

    /* Open fuzzy buffer picker (`Space b`), filter for `v04_a`, press Enter -> switches to f1! */
    send_str(&ed, " b");
    ASSERT_EQ_INT(MORI_MODE_PICKER, ed.mode);
    send_str(&ed, "v04_a");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT_EQ_INT(MORI_MODE_NORMAL, ed.mode);
    ASSERT_EQ_STR(f1, editor_active_buffer(&ed)->name);

    /* Pin f1 (`Space p`), verify close (`Space d`) is blocked while pinned */
    send_str(&ed, " p");
    ASSERT(editor_active_buffer(&ed)->pinned);
    send_str(&ed, " d");
    ASSERT_EQ_SIZE(2, ed.buf_count);

    /* Vertical split (`Space w v`), verify 2 independent windows render cleanly */
    send_str(&ed, " wv");
    ASSERT_EQ_SIZE(2, ed.win_count);
    MoriGrid grid;
    grid_init(&grid, 24, 80);
    editor_render(&ed, &grid);

    /* Output buffer with file:line:col -> pressing Enter jumps straight to line 3 of f2! */
    StrBuf grep_out;
    sb_init(&grep_out);
    sb_push_fmt(&grep_out, "%s:3:2:three\n", f2);
    editor_set_output_buffer(&ed, "*grep*", grep_out.data, grep_out.len, false);
    sb_free(&grep_out);

    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT_EQ_STR(f2, editor_active_buffer(&ed)->name);
    size_t line = 0, col = 0;
    MoriWindow *aw = editor_active_window(&ed);
    buf_byte_to_line_col(&editor_active_buffer(&ed)->buf,
                         sel_cursor_start(&editor_active_buffer(&ed)->buf, selset_primary(&aw->sels)),
                         &line, &col);
    ASSERT_EQ_SIZE(2, line); /* 0-based line 2 == 1-based line 3! */
    ASSERT_EQ_SIZE(1, col);  /* 0-based col 1 == 1-based col 2! */

    /* Close other windows (`Space w o`) */
    send_str(&ed, " wo");
    ASSERT_EQ_SIZE(1, ed.win_count);

    grid_free(&grid);
    editor_free(&ed);
    unlink(f1);
    unlink(f2);
}

TEST(test_editor_selection_piping) {
    MoriEditor ed;
    editor_init(&ed, 20, 60);
    MoriBufferEntry *be = editor_active_buffer(&ed);
    buf_free(&be->buf);
    buf_init_from_str(&be->buf, "apple\n123\nbanana\n", 17);
    selset_reset_single(&editor_active_window(&ed)->sels, sel_single_at(&be->buf, 0));

    /* Select all, split by newline (`S`), filter `$` keeping only lines with letters! */
    send_str(&ed, "%S\\n");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT_EQ_SIZE(3, editor_active_window(&ed)->sels.count);

    send_str(&ed, "$grep -q '[a-z]'");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT_EQ_SIZE(2, editor_active_window(&ed)->sels.count);

    /* Pipe `|` uppercase transform across both matching selections atomically! */
    send_str(&ed, "|tr a-z A-Z");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    assert_ed_buf(&ed, "APPLE\n123\nBANANA\n");

    /* Undo once reverses both piped selections together */
    send_str(&ed, "u");
    assert_ed_buf(&ed, "apple\n123\nbanana\n");

    editor_free(&ed);
}

TEST(test_editor_syntax_render_and_config_reload) {
    const char *cfile = "/tmp/mori_v06_sample.c";
    const char *cfgfile = "/tmp/mori_v06_config.toml";
    FILE *fp = fopen(cfile, "w");
    fputs("int main(void) {\n    return 0; // ok\n}\n", fp);
    fclose(fp);
    FILE *cfp = fopen(cfgfile, "w");
    fputs("[editor]\ntab_width = 2\n[theme]\nkeyword = \"#123456\"\n", cfp);
    fclose(cfp);

    setenv("MORI_CONFIG", cfgfile, 1);

    MoriEditor ed;
    editor_init(&ed, 12, 60);
    ASSERT_EQ_INT(2, ed.config.tab_width);
    ASSERT(editor_open_file(&ed, cfile));
    ASSERT(editor_active_buffer(&ed)->syntax != NULL);
    ASSERT_EQ_STR("c", editor_active_buffer(&ed)->syntax->name);

    MoriGrid grid;
    grid_init(&grid, 12, 60);
    editor_render(&ed, &grid);
    StrBuf out;
    sb_init(&out);
    render_diff_to_sb(&grid, &out);
    /* Custom keyword color #123456 -> RGB(18, 52, 86) rendered on `return`! */
    ASSERT(strstr(sb_cstr(&out), "38;2;18;52;86") != NULL);

    /* :syntax off disables syntax on buffer */
    editor_exec_command(&ed, STR8_LIT("syntax off"));
    ASSERT(editor_active_buffer(&ed)->syntax == NULL);

    /* :reload re-detects syntax & reloads config */
    editor_exec_command(&ed, STR8_LIT("reload"));
    ASSERT(editor_active_buffer(&ed)->syntax != NULL);
    ASSERT_EQ_STR("c", editor_active_buffer(&ed)->syntax->name);

    unsetenv("MORI_CONFIG");
    sb_free(&out);
    grid_free(&grid);
    editor_free(&ed);
    unlink(cfile);
    unlink(cfgfile);
}

TEST(test_editor_count_prefixes_and_relative_lines) {
    MoriEditor ed;
    editor_init(&ed, 20, 60);
    MoriBufferEntry *be = editor_active_buffer(&ed);
    buf_free(&be->buf);

    StrBuf lines;
    sb_init(&lines);
    for (int i = 1; i <= 50; i++) {
        sb_push_fmt(&lines, "line %02d alpha beta gamma delta\n", i);
    }
    buf_init_from_str(&be->buf, lines.data, lines.len);
    sb_free(&lines);
    selset_reset_single(&editor_active_window(&ed)->sels, sel_single_at(&be->buf, 0));

    /* 20j -> jumps down 20 lines (from line 0 to line 20 = "line 21") */
    send_str(&ed, "20j");
    size_t l = 0, c = 0;
    MoriWindow *aw = editor_active_window(&ed);
    buf_byte_to_line_col(&be->buf, sel_cursor_start(&be->buf, selset_primary(&aw->sels)), &l, &c);
    ASSERT_EQ_SIZE(20, l);

    /* 5k -> jumps up 5 lines (to line 15) */
    send_str(&ed, "5k");
    buf_byte_to_line_col(&be->buf, sel_cursor_start(&be->buf, selset_primary(&aw->sels)), &l, &c);
    ASSERT_EQ_SIZE(15, l);

    /* 10l -> moves 10 chars right */
    send_str(&ed, "10l");
    buf_byte_to_line_col(&be->buf, sel_cursor_start(&be->buf, selset_primary(&aw->sels)), &l, &c);
    ASSERT_EQ_SIZE(10, c);

    /* 35gg -> jumps to 1-based line 35 (0-based 34) */
    send_str(&ed, "35gg");
    buf_byte_to_line_col(&be->buf, sel_cursor_start(&be->buf, selset_primary(&aw->sels)), &l, &c);
    ASSERT_EQ_SIZE(34, l);

    /* 12G -> jumps to 1-based line 12 (0-based 11) */
    send_str(&ed, "12G");
    buf_byte_to_line_col(&be->buf, sel_cursor_start(&be->buf, selset_primary(&aw->sels)), &l, &c);
    ASSERT_EQ_SIZE(11, l);

    /* 4x -> selects 4 lines */
    send_str(&ed, "4x");
    MoriSel p = selset_primary(&aw->sels);
    size_t l_start = 0, l_end = 0;
    buf_byte_to_line_col(&be->buf, p.start, &l_start, NULL);
    buf_byte_to_line_col(&be->buf, p.end - 1, &l_end, NULL);
    ASSERT_EQ_SIZE(11, l_start);
    ASSERT_EQ_SIZE(14, l_end);

    /* 3C -> adds 3 cursors below (total 4 cursors) */
    send_str(&ed, ";3C");
    ASSERT_EQ_SIZE(4, aw->sels.count);

    /* Esc clears pending count cleanly */
    send_str(&ed, "42");
    ASSERT_EQ_SIZE(42, ed.count_prefix);
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    ASSERT_EQ_SIZE(0, ed.count_prefix);

    /* Relative line numbers option */
    editor_exec_command(&ed, STR8_LIT("set relative on"));
    ASSERT(ed.config.relative_line_numbers);

    editor_free(&ed);
}

TEST(test_editor_system_clipboard) {
    StrBuf mock_clip;
    sb_init(&mock_clip);
    clipboard_set_test_buffer(&mock_clip);

    MoriEditor ed;
    editor_init(&ed, 20, 60);
    ASSERT(ed.config.system_clipboard);

    /* Simulate copying text in another app -> `p` in mori pastes it immediately! */
    sb_push_cstr(&mock_clip, "from browser");
    send_str(&ed, "p");
    assert_ed_buf(&ed, "from browser");

    /* Yank in mori (`%y`) syncs directly to system clipboard! */
    send_str(&ed, "%cmori code");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    send_str(&ed, "%y");
    ASSERT_EQ_STR("mori code", sb_cstr(&mock_clip));

    /* Multi-selection `Space Y` joins selections with '\n' into system clipboard */
    send_str(&ed, "%s[a-z]+");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    send_str(&ed, " Y");
    ASSERT_EQ_STR("mori\ncode", sb_cstr(&mock_clip));

    /* `:set clipboard off` disconnects normal y/p while `Space y`/`Space P` remain explicit */
    editor_exec_command(&ed, STR8_LIT("set clipboard off"));
    ASSERT(!ed.config.system_clipboard);
    sb_clear(&mock_clip);
    sb_push_cstr(&mock_clip, "EXTERNAL");
    send_str(&ed, ",ghwy"); /* internal yank "mori " does NOT overwrite mock_clip */
    ASSERT_EQ_STR("EXTERNAL", sb_cstr(&mock_clip));
    send_str(&ed, "% R");  /* explicit `Space R` replaces with system clipboard "EXTERNAL" */
    assert_ed_buf(&ed, "EXTERNAL");

    editor_free(&ed);
    clipboard_set_test_buffer(NULL);
    sb_free(&mock_clip);
}

TEST(test_editor_theme_command_and_overlay_colors) {
    MoriEditor ed;
    editor_init(&ed, 20, 70);

    /* Switch to hc-light + high_contrast mode */
    editor_exec_command(&ed, STR8_LIT("theme hc-light"));
    ASSERT_EQ_STR("hc-light", ed.config.theme.name);
    editor_exec_command(&ed, STR8_LIT("set high_contrast on"));
    ASSERT(ed.config.high_contrast);

    /* Open which-key (`g`) and verify white popup background (48;2;255;255;255) & heavy border `┏`! */
    send_str(&ed, "g");
    MoriGrid grid;
    grid_init(&grid, 20, 70);
    editor_render(&ed, &grid);
    StrBuf out;
    sb_init(&out);
    render_diff_to_sb(&grid, &out);
    ASSERT(strstr(sb_cstr(&out), "48;2;255;255;255") != NULL);
    ASSERT(strstr(sb_cstr(&out), "┏") != NULL);

    /* Open buffer picker (`Esc`, `Space b`) and verify themed picker uses heavy border & white bg */
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    send_str(&ed, " b");
    editor_render(&ed, &grid);
    render_diff_to_sb(&grid, &out);
    ASSERT(strstr(sb_cstr(&out), "buffers") != NULL);
    ASSERT(strstr(sb_cstr(&out), "┏") != NULL);

    /* Switch to retro preset live */
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    editor_exec_command(&ed, STR8_LIT("theme retro"));
    ASSERT_EQ_STR("retro", ed.config.theme.name);

    sb_free(&out);
    grid_free(&grid);
    editor_free(&ed);
}

void run_editor_tests(void) {
    RUN_TEST(test_editor_modal_insert_delete_undo);
    RUN_TEST(test_editor_command_mode_and_render);
    RUN_TEST(test_editor_which_key_and_multi_selection_ux);
    RUN_TEST(test_editor_buffers_splits_picker_and_output_jump);
    RUN_TEST(test_editor_selection_piping);
    RUN_TEST(test_editor_syntax_render_and_config_reload);
    RUN_TEST(test_editor_count_prefixes_and_relative_lines);
    RUN_TEST(test_editor_system_clipboard);
    RUN_TEST(test_editor_theme_command_and_overlay_colors);
}
