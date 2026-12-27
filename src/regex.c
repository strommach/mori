#include "regex.h"

#include "pcre2.h"

#include <stdlib.h>

struct MoriRegex {
    pcre2_code *code;
    pcre2_match_data *match_data;
};

MoriRegex *regex_compile(const char *pattern, size_t len, uint32_t flags, StrBuf *err_out) {
    if (!pattern) return NULL;
    uint32_t opts = PCRE2_UTF | PCRE2_UCP | PCRE2_MULTILINE;
    if (flags & MORI_RE_CASELESS) opts |= PCRE2_CASELESS;
    if (flags & MORI_RE_DOTALL)   opts |= PCRE2_DOTALL;
    if (flags & MORI_RE_LITERAL)  opts |= PCRE2_LITERAL;

    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile(
        (PCRE2_SPTR)pattern, len, opts, &errcode, &erroff, NULL);
    if (!code) {
        if (err_out) {
            PCRE2_UCHAR msg[256];
            pcre2_get_error_message(errcode, msg, sizeof(msg));
            sb_push_fmt(err_out, "regex error at offset %zu: %s",
                        (size_t)erroff, (const char *)msg);
        }
        return NULL;
    }

    MoriRegex *re = mori_xcalloc(1, sizeof(MoriRegex));
    re->code = code;
    re->match_data = pcre2_match_data_create_from_pattern(code, NULL);
    if (!re->match_data) {
        pcre2_code_free(code);
        free(re);
        return NULL;
    }
    return re;
}

void regex_free(MoriRegex *re) {
    if (!re) return;
    if (re->match_data) pcre2_match_data_free(re->match_data);
    if (re->code) pcre2_code_free(re->code);
    free(re);
}

bool regex_find_next(MoriRegex *re, const char *subject, size_t len,
                     size_t start_off, MoriMatch *out_match) {
    if (!re || !subject || start_off > len) return false;

    int rc = pcre2_match(
        re->code,
        (PCRE2_SPTR)subject,
        len,
        start_off,
        0,
        re->match_data,
        NULL);
    if (rc <= 0) return false;

    PCRE2_SIZE *ov = pcre2_get_ovector_pointer(re->match_data);
    if (out_match) {
        out_match->start = (size_t)ov[0];
        out_match->end = (size_t)ov[1];
    }
    return true;
}

size_t regex_find_all(MoriRegex *re, const char *subject, size_t len,
                      MoriMatch **out_matches) {
    *out_matches = NULL;
    if (!re || !subject) return 0;

    MoriMatch *list = NULL;
    size_t count = 0;
    size_t cap = 0;

    size_t pos = 0;
    while (pos <= len) {
        MoriMatch m;
        if (!regex_find_next(re, subject, len, pos, &m)) break;

        if (count == cap) {
            cap = cap ? cap * 2 : 16;
            list = mori_xrealloc(list, cap * sizeof(MoriMatch));
        }
        list[count++] = m;

        if (m.end > m.start) {
            pos = m.end;
        } else {
            /* Zero-length match: advance past m.end by one UTF-8 grapheme. */
            if (m.end >= len) break;
            size_t next = mori_utf8_next_grapheme(subject, len, m.end);
            pos = (next > m.end) ? next : (m.end + 1);
        }
    }

    *out_matches = list;
    return count;
}
