#include "base.h"

#include "utf8proc.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Checked Allocators
 * ========================================================================= */

static void mori_oom(size_t size) {
    fprintf(stderr, "mori: fatal out-of-memory allocating %zu bytes\n", size);
    abort();
}

void *mori_xmalloc(size_t size) {
    void *p = malloc(size ? size : 1);
    if (!p) mori_oom(size);
    return p;
}

void *mori_xcalloc(size_t count, size_t size) {
    size_t total = count * size;
    void *p = calloc(count ? count : 1, size ? size : 1);
    if (!p) mori_oom(total);
    return p;
}

void *mori_xrealloc(void *ptr, size_t size) {
    void *p = realloc(ptr, size ? size : 1);
    if (!p) mori_oom(size);
    return p;
}

/* =========================================================================
 * Str8
 * ========================================================================= */

Str8 str8_from_cstr(const char *cstr) {
    if (!cstr) return STR8_EMPTY;
    return (Str8){ .data = cstr, .len = strlen(cstr) };
}

bool str8_eq(Str8 a, Str8 b) {
    if (a.len != b.len) return false;
    if (a.len == 0) return true;
    return memcmp(a.data, b.data, a.len) == 0;
}

bool str8_starts_with(Str8 s, Str8 prefix) {
    if (prefix.len > s.len) return false;
    if (prefix.len == 0) return true;
    return memcmp(s.data, prefix.data, prefix.len) == 0;
}

bool str8_ends_with(Str8 s, Str8 suffix) {
    if (suffix.len > s.len) return false;
    if (suffix.len == 0) return true;
    return memcmp(s.data + (s.len - suffix.len), suffix.data, suffix.len) == 0;
}

Str8 str8_slice(Str8 s, size_t start, size_t end) {
    if (start > s.len) start = s.len;
    if (end > s.len) end = s.len;
    if (end < start) end = start;
    return (Str8){ .data = s.data + start, .len = end - start };
}

/* =========================================================================
 * StrBuf
 * ========================================================================= */

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_clear(StrBuf *sb) {
    sb->len = 0;
    if (sb->data) sb->data[0] = '\0';
}

void sb_reserve(StrBuf *sb, size_t additional) {
    size_t needed = sb->len + additional + 1;
    if (needed <= sb->cap) return;
    size_t new_cap = sb->cap ? sb->cap : 64;
    while (new_cap < needed) {
        new_cap *= 2;
    }
    sb->data = mori_xrealloc(sb->data, new_cap);
    sb->cap = new_cap;
}

void sb_push_bytes(StrBuf *sb, const char *data, size_t len) {
    if (len == 0) return;
    sb_reserve(sb, len);
    memcpy(sb->data + sb->len, data, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
}

void sb_push_str8(StrBuf *sb, Str8 s) {
    sb_push_bytes(sb, s.data, s.len);
}

void sb_push_cstr(StrBuf *sb, const char *cstr) {
    if (!cstr) return;
    sb_push_bytes(sb, cstr, strlen(cstr));
}

void sb_push_char(StrBuf *sb, char c) {
    sb_reserve(sb, 1);
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

void sb_push_fmt(StrBuf *sb, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n <= 0) {
        va_end(ap_copy);
        return;
    }
    sb_reserve(sb, (size_t)n);
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap_copy);
    va_end(ap_copy);
    sb->len += (size_t)n;
}

Str8 sb_as_str8(const StrBuf *sb) {
    return (Str8){ .data = sb->data ? sb->data : "", .len = sb->len };
}

const char *sb_cstr(const StrBuf *sb) {
    return sb->data ? sb->data : "";
}

/* =========================================================================
 * Chunked Arena Allocator
 * ========================================================================= */

struct MoriArenaChunk {
    MoriArenaChunk *next;
    size_t cap;
    size_t used;
    uint8_t data[];
};

static size_t align_offset_for_ptr(const uint8_t *base, size_t used, size_t align) {
    if (align <= 1) return used;
    uintptr_t addr = (uintptr_t)(base + used);
    uintptr_t aligned = (addr + (align - 1)) & ~(uintptr_t)(align - 1);
    return used + (size_t)(aligned - addr);
}

static MoriArenaChunk *arena_new_chunk(size_t cap) {
    MoriArenaChunk *c = mori_xmalloc(sizeof(MoriArenaChunk) + cap);
    c->next = NULL;
    c->cap = cap;
    c->used = 0;
    return c;
}

void arena_init(MoriArena *arena, size_t chunk_size) {
    arena->head = NULL;
    arena->current = NULL;
    arena->default_chunk_size = chunk_size ? chunk_size : (64 * 1024);
}

void arena_reset(MoriArena *arena) {
    for (MoriArenaChunk *c = arena->head; c != NULL; c = c->next) {
        c->used = 0;
    }
    arena->current = arena->head;
}

void arena_destroy(MoriArena *arena) {
    MoriArenaChunk *c = arena->head;
    while (c) {
        MoriArenaChunk *next = c->next;
        free(c);
        c = next;
    }
    arena->head = NULL;
    arena->current = NULL;
}

void *arena_alloc(MoriArena *arena, size_t size, size_t align) {
    if (size == 0) size = 1;
    if (align == 0) align = 8;

    MoriArenaChunk *c = arena->current;
    while (c) {
        size_t off = align_offset_for_ptr(c->data, c->used, align);
        if (off + size <= c->cap) {
            c->used = off + size;
            arena->current = c;
            return c->data + off;
        }
        if (c->next) {
            c = c->next;
            c->used = 0;
        } else {
            break;
        }
    }

    size_t cap = MORI_MAX(arena->default_chunk_size, size + align);
    MoriArenaChunk *fresh = arena_new_chunk(cap);
    if (!arena->head) {
        arena->head = fresh;
    } else if (c) {
        c->next = fresh;
    }
    arena->current = fresh;

    size_t off = align_offset_for_ptr(fresh->data, fresh->used, align);
    fresh->used = off + size;
    return fresh->data + off;
}

void *arena_alloc_zero(MoriArena *arena, size_t size, size_t align) {
    void *p = arena_alloc(arena, size, align);
    memset(p, 0, size ? size : 1);
    return p;
}

char *arena_strdup_n(MoriArena *arena, const char *s, size_t len) {
    char *dst = arena_alloc(arena, len + 1, 1);
    if (len > 0 && s) memcpy(dst, s, len);
    dst[len] = '\0';
    return dst;
}

Str8 arena_push_str8(MoriArena *arena, Str8 s) {
    char *dst = arena_strdup_n(arena, s.data, s.len);
    return (Str8){ .data = dst, .len = s.len };
}

/* =========================================================================
 * UTF-8, Grapheme Clusters, Display Width & Word Classification
 * ========================================================================= */

size_t mori_utf8_decode(const char *s, size_t len, int32_t *out_cp) {
    if (len == 0 || !s) {
        if (out_cp) *out_cp = 0;
        return 0;
    }
    utf8proc_int32_t cp = 0;
    utf8proc_ssize_t n = utf8proc_iterate((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)len, &cp);
    if (n <= 0 || cp < 0) {
        if (out_cp) *out_cp = 0xFFFD;
        return 1;
    }
    if (out_cp) *out_cp = (int32_t)cp;
    return (size_t)n;
}

size_t mori_utf8_encode(int32_t cp, char out[4]) {
    if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = 0xFFFD;
    }
    utf8proc_ssize_t n = utf8proc_encode_char((utf8proc_int32_t)cp, (utf8proc_uint8_t *)out);
    if (n <= 0) {
        n = utf8proc_encode_char(0xFFFD, (utf8proc_uint8_t *)out);
    }
    return (size_t)n;
}

size_t mori_utf8_next_grapheme(const char *s, size_t len, size_t byte_off) {
    if (byte_off >= len) return len;

    int32_t prev_cp = 0;
    size_t pos = byte_off + mori_utf8_decode(s + byte_off, len - byte_off, &prev_cp);
    utf8proc_int32_t state = 0;

    while (pos < len) {
        int32_t next_cp = 0;
        size_t n = mori_utf8_decode(s + pos, len - pos, &next_cp);
        if (utf8proc_grapheme_break_stateful(prev_cp, next_cp, &state)) {
            break;
        }
        prev_cp = next_cp;
        pos += n;
    }
    return pos;
}

size_t mori_utf8_prev_grapheme(const char *s, size_t len, size_t byte_off) {
    if (byte_off == 0) return 0;
    if (byte_off > len) byte_off = len;

    /* Find a safe resynchronization point before byte_off (a previous line's '\n'
       strictly before byte_off - 1, or up to 256 bytes back). */
    size_t scan_start = byte_off;
    size_t back_limit = byte_off > 256 ? byte_off - 256 : 0;
    while (scan_start > back_limit) {
        scan_start--;
        if (scan_start + 1 < byte_off && s[scan_start] == '\n') {
            scan_start++;
            break;
        }
    }
    /* Move scan_start forward past any truncated UTF-8 continuation bytes only if we hit back_limit > 0. */
    if (scan_start == back_limit && back_limit > 0) {
        while (scan_start < byte_off && ((unsigned char)s[scan_start] & 0xC0) == 0x80) {
            scan_start++;
        }
        if (scan_start >= byte_off) return byte_off - 1;
    }

    size_t cur = scan_start;
    size_t prev = scan_start;
    while (cur < byte_off) {
        prev = cur;
        cur = mori_utf8_next_grapheme(s, len, cur);
    }
    return prev < byte_off ? prev : (byte_off - 1);
}

size_t mori_utf8_floor_grapheme(const char *s, size_t len, size_t byte_off) {
    if (byte_off >= len) return len;
    if (byte_off == 0) return 0;

    size_t prev = mori_utf8_prev_grapheme(s, len, byte_off);
    size_t end = mori_utf8_next_grapheme(s, len, prev);
    if (end == byte_off) return byte_off;
    return prev;
}

uint32_t mori_utf8_grapheme_width(const char *g, size_t len, uint32_t tab_width, uint32_t col) {
    if (len == 0) return 0;
    if (g[0] == '\t') {
        uint32_t tw = tab_width ? tab_width : 4;
        return tw - (col % tw);
    }
    if (g[0] == '\n' || g[0] == '\r') {
        return 1;
    }

    /* Check base codepoint and look for variation selectors (U+FE0F -> emoji presentation width 2). */
    size_t pos = 0;
    int32_t base_cp = 0;
    pos += mori_utf8_decode(g, len, &base_cp);

    int w = utf8proc_charwidth(base_cp);
    if (w < 0) w = 0;

    while (pos < len) {
        int32_t cp = 0;
        pos += mori_utf8_decode(g + pos, len - pos, &cp);
        if (cp == 0xFE0F && w < 2) {
            w = 2;
        }
    }

    if (w == 0 && (unsigned char)g[0] < 0x20) {
        /* Control characters render as ^X (2 cols). */
        return 2;
    }
    return (uint32_t)w;
}

MoriCharClass mori_char_class(int32_t cp) {
    if (cp == '\n' || cp == '\r') return MORI_CHAR_NEWLINE;
    if (cp == ' ' || cp == '\t') return MORI_CHAR_SPACE;
    if (cp == '_') return MORI_CHAR_WORD;

    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    switch (cat) {
        case UTF8PROC_CATEGORY_LU:
        case UTF8PROC_CATEGORY_LL:
        case UTF8PROC_CATEGORY_LT:
        case UTF8PROC_CATEGORY_LM:
        case UTF8PROC_CATEGORY_LO:
        case UTF8PROC_CATEGORY_ND:
        case UTF8PROC_CATEGORY_NL:
        case UTF8PROC_CATEGORY_NO:
        case UTF8PROC_CATEGORY_MN:
        case UTF8PROC_CATEGORY_MC:
        case UTF8PROC_CATEGORY_ME:
            return MORI_CHAR_WORD;
        case UTF8PROC_CATEGORY_ZS:
        case UTF8PROC_CATEGORY_ZL:
        case UTF8PROC_CATEGORY_ZP:
            return MORI_CHAR_SPACE;
        default:
            return MORI_CHAR_PUNCT;
    }
}
