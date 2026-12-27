#include "test.h"
#include "tty.h"

TEST(test_tty_parse_basic_and_utf8) {
    MoriEvent ev;
    size_t consumed = 0;

    /* Plain ASCII */
    ASSERT(tty_parse_input("a", 1, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_EV_KEY, ev.kind);
    ASSERT_EQ_INT(MORI_KEY_CHAR, ev.key.code);
    ASSERT_EQ_INT('a', ev.key.cp);
    ASSERT_EQ_INT(MORI_MOD_NONE, ev.key.mods);
    ASSERT_EQ_SIZE(1, consumed);

    /* Shift letter */
    ASSERT(tty_parse_input("G", 1, false, &ev, &consumed));
    ASSERT_EQ_INT('G', ev.key.cp);
    ASSERT_EQ_INT(MORI_MOD_SHIFT, ev.key.mods);

    /* Ctrl-r (0x12) */
    ASSERT(tty_parse_input("\x12", 1, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_CHAR, ev.key.code);
    ASSERT_EQ_INT('r', ev.key.cp);
    ASSERT_EQ_INT(MORI_MOD_CTRL, ev.key.mods);

    /* Multibyte UTF-8 "森" */
    const char *mori_ch = "\xE6\xA3\xAE";
    ASSERT(tty_parse_input(mori_ch, 3, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_CHAR, ev.key.code);
    ASSERT_EQ_INT(0x68EE, ev.key.cp);
    ASSERT_EQ_SIZE(3, consumed);

    /* Alt-; */
    ASSERT(tty_parse_input("\x1b;", 2, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_CHAR, ev.key.code);
    ASSERT_EQ_INT(';', ev.key.cp);
    ASSERT_EQ_INT(MORI_MOD_ALT, ev.key.mods);
    ASSERT_EQ_SIZE(2, consumed);

    /* Lone ESC waits when !flush_esc, emits ESC when flush_esc */
    ASSERT(!tty_parse_input("\x1b", 1, false, &ev, &consumed));
    ASSERT(tty_parse_input("\x1b", 1, true, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_ESC, ev.key.code);
    ASSERT_EQ_SIZE(1, consumed);
}

TEST(test_tty_parse_kitty_and_csi) {
    MoriEvent ev;
    size_t consumed = 0;

    /* Kitty: Ctrl-i = CSI 105;5u (distinguished from Tab!) */
    const char *ci = "\x1b[105;5u";
    ASSERT(tty_parse_input(ci, strlen(ci), false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_CHAR, ev.key.code);
    ASSERT_EQ_INT('i', ev.key.cp);
    ASSERT_EQ_INT(MORI_MOD_CTRL, ev.key.mods);
    ASSERT_EQ_SIZE(strlen(ci), consumed);

    /* Kitty: Shift+Enter = CSI 13;2u */
    const char *se = "\x1b[13;2u";
    ASSERT(tty_parse_input(se, strlen(se), false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_ENTER, ev.key.code);
    ASSERT_EQ_INT(MORI_MOD_SHIFT, ev.key.mods);

    /* Kitty: Esc = CSI 27u */
    ASSERT(tty_parse_input("\x1b[27u", 5, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_ESC, ev.key.code);

    /* VT: Ctrl+Right = CSI 1;5C */
    ASSERT(tty_parse_input("\x1b[1;5C", 6, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_RIGHT, ev.key.code);
    ASSERT_EQ_INT(MORI_MOD_CTRL, ev.key.mods);

    /* VT: Shift+Tab = CSI Z */
    ASSERT(tty_parse_input("\x1b[Z", 3, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_TAB, ev.key.code);
    ASSERT_EQ_INT(MORI_MOD_SHIFT, ev.key.mods);

    /* VT: PageDown = CSI 6~ */
    ASSERT(tty_parse_input("\x1b[6~", 4, false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_KEY_PAGE_DOWN, ev.key.code);

    /* Bracketed Paste */
    const char *paste = "\x1b[200~hello\nworld\x1b[201~";
    ASSERT(tty_parse_input(paste, strlen(paste), false, &ev, &consumed));
    ASSERT_EQ_INT(MORI_EV_PASTE, ev.kind);
    ASSERT(str8_eq(ev.paste, STR8_LIT("hello\nworld")));
    ASSERT_EQ_SIZE(strlen(paste), consumed);
}

void run_tty_tests(void) {
    RUN_TEST(test_tty_parse_basic_and_utf8);
    RUN_TEST(test_tty_parse_kitty_and_csi);
}
