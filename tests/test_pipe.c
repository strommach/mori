#include "test.h"
#include "pipe.h"

TEST(test_pipe_transform_and_large_io) {
    StrBuf out, err;
    sb_init(&out);
    sb_init(&err);
    int code = -1;

    /* Simple filter transform */
    ASSERT(mori_pipe_run("tr a-z A-Z", STR8_LIT("hello mori"), &out, &err, &code));
    ASSERT_EQ_INT(0, code);
    ASSERT_EQ_STR("HELLO MORI", sb_cstr(&out));

    /* Exit code predicate */
    ASSERT(mori_pipe_run("grep -q needle", STR8_LIT("haystack needle"), &out, &err, &code));
    ASSERT_EQ_INT(0, code);
    ASSERT(mori_pipe_run("grep -q needle", STR8_LIT("just hay"), &out, &err, &code));
    ASSERT(code != 0);

    /* Large payload (> 128KB, exceeds OS pipe buffer) must not deadlock! */
    StrBuf big;
    sb_init(&big);
    for (int i = 0; i < 16384; i++) {
        sb_push_cstr(&big, "0123456789abcdef");
    }
    ASSERT(mori_pipe_run("cat", sb_as_str8(&big), &out, &err, &code));
    ASSERT_EQ_INT(0, code);
    ASSERT_EQ_SIZE(big.len, out.len);
    ASSERT(str8_eq(sb_as_str8(&big), sb_as_str8(&out)));

    sb_free(&big);
    sb_free(&out);
    sb_free(&err);
}

void run_pipe_tests(void) {
    RUN_TEST(test_pipe_transform_and_large_io);
}
