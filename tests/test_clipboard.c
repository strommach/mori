#include "test.h"
#include "clipboard.h"

TEST(test_clipboard_osc52_and_mock_roundtrip) {
    /* RFC 4648 base64 OSC 52 vectors */
    StrBuf seq;
    sb_init(&seq);

    clipboard_osc52_encode(STR8_LIT("mori"), &seq);
    ASSERT_EQ_STR("\x1b]52;c;bW9yaQ==\x07", sb_cstr(&seq));

    sb_clear(&seq);
    clipboard_osc52_encode(STR8_LIT("hello!"), &seq);
    ASSERT_EQ_STR("\x1b]52;c;aGVsbG8h\x07", sb_cstr(&seq));

    sb_clear(&seq);
    clipboard_osc52_encode(STR8_LIT("ab"), &seq);
    ASSERT_EQ_STR("\x1b]52;c;YWI=\x07", sb_cstr(&seq));

    /* In-memory clipboard roundtrip (does not touch host system clipboard) */
    StrBuf mock;
    sb_init(&mock);
    clipboard_set_test_buffer(&mock);

    ASSERT(clipboard_set(STR8_LIT("copied from mori 森"), NULL));
    StrBuf got;
    sb_init(&got);
    ASSERT(clipboard_get(&got));
    ASSERT_EQ_STR("copied from mori 森", sb_cstr(&got));

    clipboard_set_test_buffer(NULL);
    sb_free(&got);
    sb_free(&mock);
    sb_free(&seq);
}

void run_clipboard_tests(void) {
    RUN_TEST(test_clipboard_osc52_and_mock_roundtrip);
}
