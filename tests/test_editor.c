#include "test.h"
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

static void assert_ed_buf(const MoriEditor *ed, const char *expected) {
    StrBuf sb;
    sb_init(&sb);
    buf_to_strbuf(&ed->buf, &sb);
    if (strcmp(sb_cstr(&sb), expected) != 0) {
        fprintf(stderr, "        expected \"%s\", got \"%s\"\n", expected, sb_cstr(&sb));
        mori_current_failed = 1;
    }
    sb_free(&sb);
}

TEST(test_editor_modal_insert_delete_undo) {
    MoriEditor ed;
    editor_init(&ed, 24, 80);

    /* Insert "hello world" and exit Insert mode */
    send_str(&ed, "i");
    ASSERT_EQ_INT(MORI_MODE_INSERT, ed.mode);
    send_str(&ed, "hello world");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    ASSERT_EQ_INT(MORI_MODE_NORMAL, ed.mode);
    assert_ed_buf(&ed, "hello world");

    /* Goto start (`gh`), select word (`w`), change (`c`) to "mori " */
    send_str(&ed, "gh");
    send_str(&ed, "w");
    send_str(&ed, "c");
    ASSERT_EQ_INT(MORI_MODE_INSERT, ed.mode);
    send_str(&ed, "mori ");
    send_key(&ed, MORI_KEY_ESC, 0, 0);
    assert_ed_buf(&ed, "mori world");

    /* Undo once -> restores "hello world" atomically! */
    send_str(&ed, "u");
    assert_ed_buf(&ed, "hello world");

    /* Redo (`U`) -> back to "mori world" */
    send_str(&ed, "U");
    assert_ed_buf(&ed, "mori world");

    /* Yank + paste with Helix sticky Select mode (`v`) */
    send_str(&ed, "ghvlll"); /* selects "mori" */
    ASSERT_EQ_INT(MORI_MODE_SELECT, ed.mode);
    send_str(&ed, "y");
    ASSERT_EQ_INT(MORI_MODE_NORMAL, ed.mode);
    ASSERT_EQ_STR("mori", sb_cstr(&ed.yank_reg));
    send_str(&ed, "glp"); /* goto end, paste after */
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

    /* :w /tmp/mori_editor_test.txt */
    send_str(&ed, ":w /tmp/mori_editor_test.txt");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT(!buf_is_dirty(&ed.buf));

    /* Render into a grid and verify output contains status pill and content */
    MoriGrid grid;
    grid_init(&grid, 10, 40);
    editor_render(&ed, &grid);
    StrBuf out;
    sb_init(&out);
    render_diff_to_sb(&grid, &out);
    ASSERT(strstr(sb_cstr(&out), "NOR") != NULL);
    ASSERT(strstr(sb_cstr(&out), "line one") != NULL);
    /* Cursor highlights the last char 'o' with a distinct SGR sequence */
    ASSERT(strstr(sb_cstr(&out), "line tw") != NULL);

    /* :q should cleanly set running = false when unmodified */
    send_str(&ed, ":q");
    send_key(&ed, MORI_KEY_ENTER, 0, 0);
    ASSERT(!ed.running);

    sb_free(&out);
    grid_free(&grid);
    editor_free(&ed);
    unlink(path);
}

void run_editor_tests(void) {
    RUN_TEST(test_editor_modal_insert_delete_undo);
    RUN_TEST(test_editor_command_mode_and_render);
}
