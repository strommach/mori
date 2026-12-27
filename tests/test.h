#ifndef MORI_TEST_H
#define MORI_TEST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int mori_tests_run = 0;
static int mori_tests_failed = 0;
static int mori_current_failed = 0;

#define TEST(name) static void name(void)

#define RUN_TEST(name)                                                       \
    do {                                                                     \
        mori_tests_run++;                                                    \
        mori_current_failed = 0;                                             \
        name();                                                              \
        if (mori_current_failed) {                                           \
            mori_tests_failed++;                                             \
            fprintf(stderr, "  FAIL  %s\n", #name);                          \
        } else {                                                             \
            fprintf(stderr, "  PASS  %s\n", #name);                          \
        }                                                                    \
    } while (0)

#define ASSERT(cond)                                                         \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "        %s:%d: assertion failed: %s\n",         \
                    __FILE__, __LINE__, #cond);                              \
            mori_current_failed = 1;                                         \
            return;                                                          \
        }                                                                    \
    } while (0)

#define ASSERT_EQ_INT(expected, actual)                                      \
    do {                                                                     \
        long long _e = (long long)(expected);                                \
        long long _a = (long long)(actual);                                  \
        if (_e != _a) {                                                      \
            fprintf(stderr,                                                  \
                    "        %s:%d: expected %lld, got %lld (%s vs %s)\n",   \
                    __FILE__, __LINE__, _e, _a, #expected, #actual);         \
            mori_current_failed = 1;                                         \
            return;                                                          \
        }                                                                    \
    } while (0)

#define ASSERT_EQ_SIZE(expected, actual)                                     \
    do {                                                                     \
        size_t _e = (size_t)(expected);                                      \
        size_t _a = (size_t)(actual);                                        \
        if (_e != _a) {                                                      \
            fprintf(stderr,                                                  \
                    "        %s:%d: expected %zu, got %zu (%s vs %s)\n",     \
                    __FILE__, __LINE__, _e, _a, #expected, #actual);         \
            mori_current_failed = 1;                                         \
            return;                                                          \
        }                                                                    \
    } while (0)

#define ASSERT_EQ_STR(expected, actual)                                      \
    do {                                                                     \
        const char *_e = (expected);                                         \
        const char *_a = (actual);                                           \
        if (!_e || !_a || strcmp(_e, _a) != 0) {                             \
            fprintf(stderr,                                                  \
                    "        %s:%d: expected \"%s\", got \"%s\"\n",          \
                    __FILE__, __LINE__, _e ? _e : "(null)",                  \
                    _a ? _a : "(null)");                                     \
            mori_current_failed = 1;                                         \
            return;                                                          \
        }                                                                    \
    } while (0)

#define ASSERT_EQ_MEM(expected, actual, len)                                 \
    do {                                                                     \
        if (memcmp((expected), (actual), (len)) != 0) {                      \
            fprintf(stderr,                                                  \
                    "        %s:%d: memory mismatch (%zu bytes)\n",          \
                    __FILE__, __LINE__, (size_t)(len));                      \
            mori_current_failed = 1;                                         \
            return;                                                          \
        }                                                                    \
    } while (0)

#define TEST_SUMMARY()                                                       \
    do {                                                                     \
        fprintf(stderr, "\n%d/%d tests passed.\n",                           \
                mori_tests_run - mori_tests_failed, mori_tests_run);         \
        return mori_tests_failed ? 1 : 0;                                    \
    } while (0)

#endif /* MORI_TEST_H */
