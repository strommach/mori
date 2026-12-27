#include "test.h"
#include "syntax.h"

TEST(test_syntax_c_multiline_and_tokens) {
    MoriSyntaxRegistry reg;
    syntax_registry_init(&reg);
    syntax_registry_load_builtins(&reg);

    const MoriSyntaxDef *cdef = syntax_detect_for_path(&reg, "src/main.c");
    ASSERT(cdef != NULL);
    ASSERT_EQ_STR("c", cdef->name);

    /* Line 1: preprocessor + string + opening block comment */
    Str8 l1 = STR8_LIT("#include \"buf.h\" /* start");
    uint8_t t1[64];
    uint8_t st1 = syntax_tokenize_line(cdef, l1, MORI_LEX_NORMAL, t1);
    ASSERT_EQ_INT(MORI_TOK_PREPROC, t1[0]);
    ASSERT_EQ_INT(MORI_TOK_STRING, t1[10]);
    ASSERT_EQ_INT(MORI_TOK_COMMENT, t1[18]);
    ASSERT_EQ_INT(MORI_LEX_BLOCK_COMMENT, st1);

    /* Line 2 continues block comment then closes before `int foo(42);` */
    Str8 l2 = STR8_LIT("still comment */ int foo(42);");
    uint8_t t2[64];
    uint8_t st2 = syntax_tokenize_line(cdef, l2, st1, t2);
    ASSERT_EQ_INT(MORI_LEX_NORMAL, st2);
    ASSERT_EQ_INT(MORI_TOK_COMMENT, t2[0]);
    ASSERT_EQ_INT(MORI_TOK_TYPE, t2[17]);     /* int */
    ASSERT_EQ_INT(MORI_TOK_FUNCTION, t2[21]); /* foo */
    ASSERT_EQ_INT(MORI_TOK_NUMBER, t2[25]);   /* 42 */

    /* Custom TOML syntax grammar */
    const char *custom_toml =
        "name = \"mori-dsl\"\n"
        "extensions = [\".mori\"]\n"
        "line_comment = \"--\"\n"
        "keywords = [\"forest\", \"leaf\"]\n";
    StrBuf err;
    sb_init(&err);
    ASSERT(syntax_registry_load_toml(&reg, custom_toml, strlen(custom_toml), &err));
    const MoriSyntaxDef *mdef = syntax_detect_for_path(&reg, "notes.mori");
    ASSERT(mdef != NULL);
    ASSERT_EQ_STR("mori-dsl", mdef->name);

    uint8_t t3[32];
    syntax_tokenize_line(mdef, STR8_LIT("forest -- hi"), MORI_LEX_NORMAL, t3);
    ASSERT_EQ_INT(MORI_TOK_KEYWORD, t3[0]);
    ASSERT_EQ_INT(MORI_TOK_COMMENT, t3[8]);

    sb_free(&err);
    syntax_registry_free(&reg);
}

void run_syntax_tests(void) {
    RUN_TEST(test_syntax_c_multiline_and_tokens);
}
