#include "test.h"
#include "clipboard.h"

#include "pcre2.h"
#include "stb_ds.h"
#include "tomlc17.h"
#include "utf8proc.h"

int mori_tests_run = 0;
int mori_tests_failed = 0;
int mori_current_failed = 0;

TEST(test_vendor_smoke) {
    /* utf8proc */
    utf8proc_int32_t cp = 0;
    utf8proc_ssize_t n = utf8proc_iterate((const utf8proc_uint8_t *)"森", 3, &cp);
    ASSERT_EQ_INT(3, n);
    ASSERT_EQ_INT(0x68EE, cp);
    ASSERT_EQ_INT(2, utf8proc_charwidth(cp));

    /* tomlc17 */
    toml_result_t r = toml_parse("editor = \"mori\"\ntab_width = 4\n", 30);
    ASSERT(r.ok);
    toml_datum_t ed = toml_seek(r.toptab, "editor");
    ASSERT_EQ_INT(TOML_STRING, ed.type);
    ASSERT_EQ_STR("mori", ed.u.s);
    toml_free(r);

    /* pcre2-8 */
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *re = pcre2_compile(
        (PCRE2_SPTR)"\\p{L}+", PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_UCP,
        &errcode, &erroff, NULL);
    ASSERT(re != NULL);
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    int rc = pcre2_match(re, (PCRE2_SPTR)"123森abc", 9, 0, 0, md, NULL);
    ASSERT(rc > 0);
    PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
    ASSERT_EQ_SIZE(3, ov[0]);
    ASSERT_EQ_SIZE(9, ov[1]);
    pcre2_match_data_free(md);
    pcre2_code_free(re);

    /* stb_ds */
    int *arr = NULL;
    arrput(arr, 10);
    arrput(arr, 20);
    ASSERT_EQ_INT(2, arrlen(arr));
    ASSERT_EQ_INT(20, arr[1]);
    arrfree(arr);
}

extern void run_base_tests(void);
extern void run_buf_tests(void);
extern void run_sel_tests(void);
extern void run_tty_tests(void);
extern void run_render_tests(void);
extern void run_keymap_tests(void);
extern void run_picker_tests(void);
extern void run_layout_tests(void);
extern void run_pipe_tests(void);
extern void run_clipboard_tests(void);
extern void run_ipc_tests(void);
extern void run_syntax_tests(void);
extern void run_config_tests(void);
extern void run_editor_tests(void);
extern void run_stress_tests(void);

int main(void) {
    fprintf(stderr, "Running mori test suite:\n");
    RUN_TEST(test_vendor_smoke);
    run_base_tests();
    run_buf_tests();
    run_sel_tests();
    run_tty_tests();
    run_render_tests();
    run_keymap_tests();
    run_picker_tests();
    run_layout_tests();
    run_pipe_tests();
    run_clipboard_tests();
    run_ipc_tests();
    run_syntax_tests();
    run_config_tests();

    /* Isolate host system clipboard during editor & fuzz tests. */
    StrBuf test_clip;
    sb_init(&test_clip);
    clipboard_set_test_buffer(&test_clip);
    run_editor_tests();
    clipboard_set_test_buffer(&test_clip);
    run_stress_tests();
    clipboard_set_test_buffer(NULL);
    sb_free(&test_clip);

    TEST_SUMMARY();
}
