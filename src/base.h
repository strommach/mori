#ifndef MORI_BASE_H
#define MORI_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* =========================================================================
 * Macros & Checked Allocators
 * ========================================================================= */

#define MORI_MIN(a, b) ((a) < (b) ? (a) : (b))
#define MORI_MAX(a, b) ((a) > (b) ? (a) : (b))
#define MORI_CLAMP(v, lo, hi) MORI_MIN(MORI_MAX((v), (lo)), (hi))
#define MORI_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

void *mori_xmalloc(size_t size);
void *mori_xcalloc(size_t count, size_t size);
void *mori_xrealloc(void *ptr, size_t size);

/* =========================================================================
 * Non-owning Byte Slice (Str8)
 * ========================================================================= */

typedef struct {
    const char *data;
    size_t len;
} Str8;

#define STR8_LIT(s) ((Str8){ .data = (s), .len = sizeof(s) - 1 })
#define STR8_EMPTY ((Str8){ .data = "", .len = 0 })

Str8 str8_from_cstr(const char *cstr);
bool str8_eq(Str8 a, Str8 b);
bool str8_starts_with(Str8 s, Str8 prefix);
bool str8_ends_with(Str8 s, Str8 suffix);
Str8 str8_slice(Str8 s, size_t start, size_t end);

/* =========================================================================
 * Growable NUL-Terminated String Builder (StrBuf)
 * ========================================================================= */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_clear(StrBuf *sb);
void sb_reserve(StrBuf *sb, size_t additional);
void sb_push_bytes(StrBuf *sb, const char *data, size_t len);
void sb_push_str8(StrBuf *sb, Str8 s);
void sb_push_cstr(StrBuf *sb, const char *cstr);
void sb_push_char(StrBuf *sb, char c);
void sb_push_fmt(StrBuf *sb, const char *fmt, ...);
Str8 sb_as_str8(const StrBuf *sb);
const char *sb_cstr(const StrBuf *sb);

/* =========================================================================
 * Chunked Arena Allocator
 * ========================================================================= */

typedef struct MoriArenaChunk MoriArenaChunk;

typedef struct {
    MoriArenaChunk *head;
    MoriArenaChunk *current;
    size_t default_chunk_size;
} MoriArena;

void arena_init(MoriArena *arena, size_t chunk_size);
void arena_reset(MoriArena *arena);
void arena_destroy(MoriArena *arena);
void *arena_alloc(MoriArena *arena, size_t size, size_t align);
void *arena_alloc_zero(MoriArena *arena, size_t size, size_t align);
char *arena_strdup_n(MoriArena *arena, const char *s, size_t len);
Str8 arena_push_str8(MoriArena *arena, Str8 s);

#define ARENA_NEW(arena, T) ((T *)arena_alloc_zero((arena), sizeof(T), _Alignof(T)))
#define ARENA_ARRAY(arena, T, n) ((T *)arena_alloc_zero((arena), sizeof(T) * (n), _Alignof(T)))

/* =========================================================================
 * UTF-8, Grapheme Clusters, Display Width & Word Classification
 * ========================================================================= */

typedef enum {
    MORI_CHAR_NEWLINE = 0,
    MORI_CHAR_SPACE,
    MORI_CHAR_WORD,
    MORI_CHAR_PUNCT,
} MoriCharClass;

/* Decode one UTF-8 codepoint. Invalid bytes return length 1 and cp = 0xFFFD. */
size_t mori_utf8_decode(const char *s, size_t len, int32_t *out_cp);

/* Encode a Unicode scalar value to UTF-8 (1..4 bytes). Invalid cp -> U+FFFD. */
size_t mori_utf8_encode(int32_t cp, char out[4]);

/* Advance by one Unicode grapheme cluster from byte_off within s[0..len). */
size_t mori_utf8_next_grapheme(const char *s, size_t len, size_t byte_off);

/* Step back by one Unicode grapheme cluster before byte_off within s[0..len). */
size_t mori_utf8_prev_grapheme(const char *s, size_t len, size_t byte_off);

/* Snap a byte offset down to the start of its containing grapheme cluster. */
size_t mori_utf8_floor_grapheme(const char *s, size_t len, size_t byte_off);

/* Terminal display column width of a single grapheme slice at column `col`. */
uint32_t mori_utf8_grapheme_width(const char *g, size_t len, uint32_t tab_width, uint32_t col);

/* Classify a Unicode codepoint for word-motion semantics (w/b/e). */
MoriCharClass mori_char_class(int32_t cp);

#endif /* MORI_BASE_H */
