#ifndef MORI_REGEX_H
#define MORI_REGEX_H

#include "base.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct MoriRegex MoriRegex;

typedef enum {
    MORI_RE_NONE      = 0,
    MORI_RE_CASELESS  = 1u << 0,
    MORI_RE_DOTALL    = 1u << 1,
    MORI_RE_LITERAL   = 1u << 2,
} MoriRegexFlags;

typedef struct {
    size_t start;
    size_t end;
} MoriMatch;

MoriRegex *regex_compile(const char *pattern, size_t len, uint32_t flags, StrBuf *err_out);
void regex_free(MoriRegex *re);

/* Find first match in subject[0..len) starting at or after start_off. */
bool regex_find_next(MoriRegex *re, const char *subject, size_t len,
                     size_t start_off, MoriMatch *out_match);

/* Find all non-overlapping matches in subject[0..len). Caller frees *out_matches. */
size_t regex_find_all(MoriRegex *re, const char *subject, size_t len,
                      MoriMatch **out_matches);

#endif /* MORI_REGEX_H */
