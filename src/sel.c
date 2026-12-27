#include "sel.h"

#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Internal Helpers
 * ========================================================================= */

static void selset_reserve(MoriSelSet *set, size_t needed) {
    if (needed <= set->cap) return;
    size_t new_cap = set->cap ? set->cap : 8;
    while (new_cap < needed) new_cap *= 2;
    set->items = mori_xrealloc(set->items, new_cap * sizeof(MoriSel));
    set->cap = new_cap;
}

static uint32_t compute_display_col(MoriBuf *buf, size_t byte_off, uint32_t tab_width) {
    size_t line = 0, col_bytes = 0;
    buf_byte_to_line_col(buf, byte_off, &line, &col_bytes);
    size_t lstart = buf_line_start(buf, line);

    StrBuf line_text;
    sb_init(&line_text);
    buf_read_range_sb(buf, lstart, col_bytes, &line_text);

    uint32_t col = 0;
    size_t pos = 0;
    while (pos < line_text.len) {
        size_t next = mori_utf8_next_grapheme(line_text.data, line_text.len, pos);
        col += mori_utf8_grapheme_width(line_text.data + pos, next - pos, tab_width, col);
        pos = next;
    }
    sb_free(&line_text);
    return col;
}

static size_t line_col_to_byte(MoriBuf *buf, size_t line, uint32_t target_col, uint32_t tab_width) {
    size_t lstart = buf_line_start(buf, line);
    size_t lend = buf_line_end(buf, line);
    if (lend <= lstart) return lstart;

    StrBuf line_text;
    sb_init(&line_text);
    buf_read_range_sb(buf, lstart, lend - lstart, &line_text);

    uint32_t col = 0;
    size_t pos = 0;
    size_t last_start = 0;
    while (pos < line_text.len) {
        size_t next = mori_utf8_next_grapheme(line_text.data, line_text.len, pos);
        uint32_t w = mori_utf8_grapheme_width(line_text.data + pos, next - pos, tab_width, col);
        if (col + w > target_col) {
            last_start = pos;
            sb_free(&line_text);
            return lstart + last_start;
        }
        col += w;
        last_start = pos;
        pos = next;
    }

    sb_free(&line_text);
    /* Land on the newline (or last grapheme if no newline at EOF). */
    size_t with_nl = buf_line_end_with_nl(buf, line);
    if (with_nl > lend) {
        return lend; /* cursor sits on '\n' or '\r\n' */
    }
    return lstart + last_start;
}

static void commit_with_selset(MoriBuf *buf, const MoriSelSet *set) {
    size_t meta_len = 0;
    uint8_t *meta = selset_serialize(set, &meta_len);
    buf_commit(buf, meta, meta_len);
    free(meta);
}

static MoriCharClass char_class_at(const MoriBuf *buf, size_t pos) {
    char tmp[8];
    size_t n = buf_read_range(buf, pos, sizeof(tmp), tmp);
    if (n == 0) return MORI_CHAR_NEWLINE;
    int32_t cp = 0;
    mori_utf8_decode(tmp, n, &cp);
    return mori_char_class(cp);
}

/* =========================================================================
 * Lifecycle & Geometry
 * ========================================================================= */

void selset_init(MoriSelSet *set) {
    memset(set, 0, sizeof(*set));
    selset_push(set, (MoriSel){ .start = 0, .end = 0, .head_at_start = false, .wanted_col = 0 });
    set->primary = 0;
}

void selset_free(MoriSelSet *set) {
    free(set->items);
    memset(set, 0, sizeof(*set));
}

void selset_clone(MoriSelSet *dst, const MoriSelSet *src) {
    selset_reserve(dst, src->count);
    if (src->count > 0) {
        memcpy(dst->items, src->items, src->count * sizeof(MoriSel));
    }
    dst->count = src->count;
    dst->primary = src->primary;
}

void selset_reset_single(MoriSelSet *set, MoriSel s) {
    selset_reserve(set, 1);
    set->items[0] = s;
    set->count = 1;
    set->primary = 0;
}

void selset_push(MoriSelSet *set, MoriSel s) {
    selset_reserve(set, set->count + 1);
    set->items[set->count++] = s;
}

size_t sel_cursor_start(const MoriBuf *buf, MoriSel s) {
    if (s.start >= s.end) return s.start;
    if (s.head_at_start) return s.start;
    size_t p = buf_prev_grapheme(buf, s.end);
    return p < s.start ? s.start : p;
}

size_t sel_cursor_end(const MoriBuf *buf, MoriSel s) {
    if (s.start >= s.end) return s.end;
    if (!s.head_at_start) return s.end;
    size_t n = buf_next_grapheme(buf, s.start);
    return n > s.end ? s.end : n;
}

size_t sel_anchor_start(const MoriBuf *buf, MoriSel s) {
    if (s.start >= s.end) return s.start;
    if (!s.head_at_start) return s.start;
    size_t p = buf_prev_grapheme(buf, s.end);
    return p < s.start ? s.start : p;
}

MoriSel sel_single_at(const MoriBuf *buf, size_t pos) {
    size_t blen = buf_len(buf);
    if (pos >= blen) {
        return (MoriSel){ .start = blen, .end = blen, .head_at_start = false, .wanted_col = 0 };
    }
    size_t start = buf_floor_grapheme(buf, pos);
    size_t end = buf_next_grapheme(buf, start);
    return (MoriSel){ .start = start, .end = end, .head_at_start = false, .wanted_col = 0 };
}

MoriSel sel_from_anchor_cursor(const MoriBuf *buf, size_t anchor_pos, size_t cursor_pos) {
    size_t blen = buf_len(buf);
    anchor_pos = (anchor_pos >= blen) ? blen : buf_floor_grapheme(buf, anchor_pos);
    cursor_pos = (cursor_pos >= blen) ? blen : buf_floor_grapheme(buf, cursor_pos);

    if (cursor_pos >= anchor_pos) {
        size_t end = (cursor_pos < blen) ? buf_next_grapheme(buf, cursor_pos) : blen;
        return (MoriSel){
            .start = anchor_pos,
            .end = end,
            .head_at_start = false,
            .wanted_col = 0,
        };
    } else {
        size_t end = (anchor_pos < blen) ? buf_next_grapheme(buf, anchor_pos) : blen;
        return (MoriSel){
            .start = cursor_pos,
            .end = end,
            .head_at_start = true,
            .wanted_col = 0,
        };
    }
}

/* =========================================================================
 * Normalization & Multi-Selection Management
 * ========================================================================= */

typedef struct {
    MoriSel sel;
    bool is_primary;
} TaggedSel;

static int cmp_tagged_sel(const void *a, const void *b) {
    const TaggedSel *sa = (const TaggedSel *)a;
    const TaggedSel *sb = (const TaggedSel *)b;
    if (sa->sel.start != sb->sel.start) return sa->sel.start < sb->sel.start ? -1 : 1;
    if (sa->sel.end != sb->sel.end)     return sa->sel.end < sb->sel.end ? -1 : 1;
    return 0;
}

void selset_normalize(MoriSelSet *set, const MoriBuf *buf) {
    if (set->count == 0) {
        selset_reset_single(set, sel_single_at(buf, 0));
        return;
    }
    if (set->primary >= set->count) {
        set->primary = set->count - 1;
    }

    size_t blen = buf_len(buf);
    TaggedSel *tagged = mori_xmalloc(set->count * sizeof(TaggedSel));
    for (size_t i = 0; i < set->count; i++) {
        MoriSel s = set->items[i];
        if (s.start > blen) s.start = blen;
        if (s.end > blen)   s.end = blen;
        if (s.end < s.start) {
            size_t tmp = s.start;
            s.start = s.end;
            s.end = tmp;
        }
        s.start = buf_floor_grapheme(buf, s.start);
        if (s.end < blen) {
            size_t floored = buf_floor_grapheme(buf, s.end);
            if (floored < s.end) {
                s.end = buf_next_grapheme(buf, floored);
            }
        }
        if (s.start == s.end && s.start < blen) {
            s.end = buf_next_grapheme(buf, s.start);
        }
        tagged[i].sel = s;
        tagged[i].is_primary = (i == set->primary);
    }

    qsort(tagged, set->count, sizeof(TaggedSel), cmp_tagged_sel);

    size_t out_count = 0;
    size_t new_primary = 0;
    for (size_t i = 0; i < set->count; i++) {
        if (out_count == 0) {
            set->items[out_count] = tagged[i].sel;
            if (tagged[i].is_primary) new_primary = 0;
            out_count++;
            continue;
        }

        MoriSel *prev = &set->items[out_count - 1];
        MoriSel cur = tagged[i].sel;
        bool overlaps = (cur.start < prev->end) ||
                        (cur.start == prev->start && cur.end == prev->end);
        if (overlaps) {
            if (cur.end > prev->end) {
                prev->end = cur.end;
            }
            if (tagged[i].is_primary) {
                prev->head_at_start = cur.head_at_start;
                prev->wanted_col = cur.wanted_col;
                new_primary = out_count - 1;
            }
        } else {
            set->items[out_count] = cur;
            if (tagged[i].is_primary) new_primary = out_count;
            out_count++;
        }
    }

    set->count = out_count;
    set->primary = new_primary;
    free(tagged);
}

void selset_flip(MoriSelSet *set) {
    for (size_t i = 0; i < set->count; i++) {
        set->items[i].head_at_start = !set->items[i].head_at_start;
    }
}

void selset_collapse(MoriSelSet *set, const MoriBuf *buf) {
    for (size_t i = 0; i < set->count; i++) {
        size_t c = sel_cursor_start(buf, set->items[i]);
        uint32_t wcol = set->items[i].wanted_col;
        set->items[i] = sel_single_at(buf, c);
        set->items[i].wanted_col = wcol;
    }
    selset_normalize(set, buf);
}

void selset_keep_primary(MoriSelSet *set) {
    if (set->count <= 1) return;
    MoriSel p = selset_primary(set);
    selset_reset_single(set, p);
}

bool selset_remove_primary(MoriSelSet *set) {
    if (set->count <= 1) return false;
    if (set->primary + 1 < set->count) {
        memmove(&set->items[set->primary], &set->items[set->primary + 1],
                (set->count - set->primary - 1) * sizeof(MoriSel));
    }
    set->count--;
    if (set->primary >= set->count) {
        set->primary = set->count - 1;
    }
    return true;
}

void selset_rotate_primary(MoriSelSet *set, int delta) {
    if (set->count <= 1) return;
    long long n = (long long)set->count;
    long long next = ((long long)set->primary + delta) % n;
    if (next < 0) next += n;
    set->primary = (size_t)next;
}

MoriSel selset_primary(const MoriSelSet *set) {
    if (set->count == 0) {
        return (MoriSel){ .start = 0, .end = 0, .head_at_start = false, .wanted_col = 0 };
    }
    size_t idx = set->primary < set->count ? set->primary : 0;
    return set->items[idx];
}

/* =========================================================================
 * Undo Serialization
 * ========================================================================= */

typedef struct {
    size_t count;
    size_t primary;
} SelSetHeader;

uint8_t *selset_serialize(const MoriSelSet *set, size_t *out_len) {
    size_t total = sizeof(SelSetHeader) + set->count * sizeof(MoriSel);
    uint8_t *raw = mori_xmalloc(total);
    SelSetHeader hdr = { .count = set->count, .primary = set->primary };
    memcpy(raw, &hdr, sizeof(hdr));
    if (set->count > 0) {
        memcpy(raw + sizeof(hdr), set->items, set->count * sizeof(MoriSel));
    }
    if (out_len) *out_len = total;
    return raw;
}

bool selset_deserialize(MoriSelSet *set, const uint8_t *data, size_t len) {
    if (!data || len < sizeof(SelSetHeader)) return false;
    SelSetHeader hdr;
    memcpy(&hdr, data, sizeof(hdr));
    if (len != sizeof(SelSetHeader) + hdr.count * sizeof(MoriSel)) return false;
    if (hdr.count == 0) return false;

    selset_reserve(set, hdr.count);
    memcpy(set->items, data + sizeof(hdr), hdr.count * sizeof(MoriSel));
    set->count = hdr.count;
    set->primary = hdr.primary < hdr.count ? hdr.primary : 0;
    return true;
}

/* =========================================================================
 * Delta Shifting & Atomic Multi-Selection Mutations
 * ========================================================================= */

static size_t shift_pos(size_t p, MoriEditDelta d) {
    if (p < d.pos) return p;
    if (p >= d.pos + d.old_len) {
        return p - d.old_len + d.new_len;
    }
    return d.pos + d.new_len;
}

void selset_apply_deltas(MoriSelSet *set, const MoriBuf *buf,
                         const MoriEditDelta *deltas, size_t delta_count) {
    for (size_t d = 0; d < delta_count; d++) {
        for (size_t i = 0; i < set->count; i++) {
            set->items[i].start = shift_pos(set->items[i].start, deltas[d]);
            set->items[i].end   = shift_pos(set->items[i].end, deltas[d]);
        }
    }
    selset_normalize(set, buf);
}

void selset_delete(MoriSelSet *set, MoriBuf *buf, bool commit) {
    selset_normalize(set, buf);

    /* Apply edits back-to-front so earlier selection offsets remain valid,
       then compute final positions in forward order using cumulative shift. */
    size_t n = set->count;
    size_t *del_lens = mori_xmalloc(n * sizeof(size_t));
    size_t *orig_starts = mori_xmalloc(n * sizeof(size_t));
    for (size_t i = 0; i < n; i++) {
        orig_starts[i] = set->items[i].start;
        del_lens[i] = set->items[i].end - set->items[i].start;
    }

    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        if (del_lens[idx] > 0) {
            buf_delete(buf, orig_starts[idx], del_lens[idx]);
        }
    }

    size_t removed_so_far = 0;
    for (size_t i = 0; i < n; i++) {
        size_t new_pos = orig_starts[i] - removed_so_far;
        set->items[i] = sel_single_at(buf, new_pos);
        removed_so_far += del_lens[i];
    }

    free(del_lens);
    free(orig_starts);
    selset_normalize(set, buf);
    if (commit) commit_with_selset(buf, set);
}

void selset_insert_before(MoriSelSet *set, MoriBuf *buf, const char *text, size_t len, bool commit) {
    if (!text || len == 0) return;
    selset_normalize(set, buf);

    size_t n = set->count;
    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        buf_insert(buf, set->items[idx].start, text, len);
    }

    /* Each selection shifts right by (i + 1) * len (insert happened right before start). */
    for (size_t i = 0; i < n; i++) {
        size_t shift = (i + 1) * len;
        set->items[i].start += shift;
        set->items[i].end   += shift;
    }

    selset_normalize(set, buf);
    if (commit) commit_with_selset(buf, set);
}

void selset_insert_after(MoriSelSet *set, MoriBuf *buf, const char *text, size_t len, bool commit) {
    if (!text || len == 0) return;
    selset_normalize(set, buf);

    size_t n = set->count;
    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        buf_insert(buf, set->items[idx].end, text, len);
    }

    /* Selection i shifts right by i * len (inserts at earlier selections), and we move
       selection to cover the newly inserted text or land at the end of inserted text. */
    for (size_t i = 0; i < n; i++) {
        size_t prior_shift = i * len;
        size_t ins_start = set->items[i].end + prior_shift;
        size_t ins_end = ins_start + len;
        set->items[i] = (MoriSel){
            .start = ins_start,
            .end = ins_end,
            .head_at_start = false,
            .wanted_col = 0,
        };
    }

    selset_normalize(set, buf);
    if (commit) commit_with_selset(buf, set);
}

void selset_replace_each(MoriSelSet *set, MoriBuf *buf, const Str8 *replacements, size_t count, bool commit) {
    if (!replacements || count == 0) return;
    selset_normalize(set, buf);

    size_t n = set->count;
    size_t *old_starts = mori_xmalloc(n * sizeof(size_t));
    size_t *old_lens = mori_xmalloc(n * sizeof(size_t));
    size_t *new_lens = mori_xmalloc(n * sizeof(size_t));

    for (size_t i = 0; i < n; i++) {
        old_starts[i] = set->items[i].start;
        old_lens[i] = set->items[i].end - set->items[i].start;
        Str8 r = replacements[i < count ? i : (count - 1)];
        new_lens[i] = r.len;
    }

    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        Str8 r = replacements[idx < count ? idx : (count - 1)];
        buf_replace(buf, old_starts[idx], old_lens[idx], r.data, r.len);
    }

    ptrdiff_t delta_acc = 0;
    for (size_t i = 0; i < n; i++) {
        size_t new_start = (size_t)((ptrdiff_t)old_starts[i] + delta_acc);
        if (new_lens[i] > 0) {
            set->items[i] = (MoriSel){
                .start = new_start,
                .end = new_start + new_lens[i],
                .head_at_start = false,
                .wanted_col = 0,
            };
        } else {
            set->items[i] = sel_single_at(buf, new_start);
        }
        delta_acc += (ptrdiff_t)new_lens[i] - (ptrdiff_t)old_lens[i];
    }

    free(old_starts);
    free(old_lens);
    free(new_lens);
    selset_normalize(set, buf);
    if (commit) commit_with_selset(buf, set);
}

void selset_replace_all(MoriSelSet *set, MoriBuf *buf, const char *text, size_t len, bool commit) {
    Str8 rep = { .data = text ? text : "", .len = len };
    selset_replace_each(set, buf, &rep, 1, commit);
}

/* =========================================================================
 * Regex Selection Primitives (s, S, Alt-k, Alt-K)
 * ========================================================================= */

bool selset_select_regex(MoriSelSet *set, const MoriBuf *buf, MoriRegex *re) {
    if (!re) return false;
    selset_normalize(set, buf);

    MoriSelSet next;
    memset(&next, 0, sizeof(next));
    StrBuf slice;
    sb_init(&slice);

    for (size_t i = 0; i < set->count; i++) {
        MoriSel s = set->items[i];
        buf_read_range_sb(buf, s.start, s.end - s.start, &slice);
        MoriMatch *matches = NULL;
        size_t mcount = regex_find_all(re, slice.data ? slice.data : "", slice.len, &matches);
        for (size_t j = 0; j < mcount; j++) {
            size_t ms = s.start + matches[j].start;
            size_t me = s.start + matches[j].end;
            if (me == ms && ms < buf_len(buf)) {
                me = buf_next_grapheme(buf, ms);
            }
            selset_push(&next, (MoriSel){
                .start = ms,
                .end = me,
                .head_at_start = false,
                .wanted_col = 0,
            });
        }
        free(matches);
    }

    sb_free(&slice);
    if (next.count == 0) {
        selset_free(&next);
        return false;
    }

    selset_free(set);
    *set = next;
    set->primary = 0;
    selset_normalize(set, buf);
    return true;
}

bool selset_split_regex(MoriSelSet *set, const MoriBuf *buf, MoriRegex *re) {
    if (!re) return false;
    selset_normalize(set, buf);

    MoriSelSet next;
    memset(&next, 0, sizeof(next));
    StrBuf slice;
    sb_init(&slice);

    for (size_t i = 0; i < set->count; i++) {
        MoriSel s = set->items[i];
        buf_read_range_sb(buf, s.start, s.end - s.start, &slice);
        MoriMatch *matches = NULL;
        size_t mcount = regex_find_all(re, slice.data ? slice.data : "", slice.len, &matches);

        size_t cur = 0;
        for (size_t j = 0; j < mcount; j++) {
            if (matches[j].start > cur) {
                selset_push(&next, (MoriSel){
                    .start = s.start + cur,
                    .end = s.start + matches[j].start,
                    .head_at_start = false,
                    .wanted_col = 0,
                });
            }
            cur = matches[j].end;
        }
        if (cur < slice.len) {
            selset_push(&next, (MoriSel){
                .start = s.start + cur,
                .end = s.start + slice.len,
                .head_at_start = false,
                .wanted_col = 0,
            });
        }
        free(matches);
    }

    sb_free(&slice);
    if (next.count == 0) {
        selset_free(&next);
        return false;
    }

    selset_free(set);
    *set = next;
    set->primary = 0;
    selset_normalize(set, buf);
    return true;
}

bool selset_filter_regex(MoriSelSet *set, const MoriBuf *buf, MoriRegex *re, bool keep_matching) {
    if (!re) return false;
    selset_normalize(set, buf);

    MoriSelSet next;
    memset(&next, 0, sizeof(next));
    StrBuf slice;
    sb_init(&slice);

    size_t new_primary = 0;
    for (size_t i = 0; i < set->count; i++) {
        MoriSel s = set->items[i];
        buf_read_range_sb(buf, s.start, s.end - s.start, &slice);
        bool matched = regex_find_next(re, slice.data ? slice.data : "", slice.len, 0, NULL);
        if (matched == keep_matching) {
            if (i == set->primary) new_primary = next.count;
            selset_push(&next, s);
        }
    }

    sb_free(&slice);
    if (next.count == 0) {
        selset_free(&next);
        return false;
    }

    selset_free(set);
    *set = next;
    set->primary = new_primary < next.count ? new_primary : 0;
    selset_normalize(set, buf);
    return true;
}

/* =========================================================================
 * Core Motions
 * ========================================================================= */

static void apply_target(MoriSel *s, MoriBuf *buf, size_t target_pos, bool extend,
                         bool update_wanted_col, uint32_t tab_width) {
    uint32_t prev_wanted = s->wanted_col;
    if (extend) {
        size_t anchor = sel_anchor_start(buf, *s);
        *s = sel_from_anchor_cursor(buf, anchor, target_pos);
    } else {
        *s = sel_single_at(buf, target_pos);
    }
    if (update_wanted_col) {
        s->wanted_col = compute_display_col(buf, sel_cursor_start(buf, *s), tab_width);
    } else {
        s->wanted_col = prev_wanted;
    }
}

void selset_move_char(MoriSelSet *set, MoriBuf *buf, int delta, bool extend, uint32_t tab_width) {
    if (delta == 0) return;
    size_t blen = buf_len(buf);
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        if (delta > 0) {
            for (int step = 0; step < delta; step++) {
                size_t nxt = buf_next_grapheme(buf, cur);
                if (nxt >= blen) {
                    /* Stay on last grapheme unless buffer is empty. */
                    break;
                }
                cur = nxt;
            }
        } else {
            for (int step = 0; step < -delta; step++) {
                if (cur == 0) break;
                cur = buf_prev_grapheme(buf, cur);
            }
        }
        apply_target(&set->items[i], buf, cur, extend, true, tab_width);
    }
    selset_normalize(set, buf);
}

void selset_move_line(MoriSelSet *set, MoriBuf *buf, int delta, bool extend, uint32_t tab_width) {
    if (delta == 0) return;
    size_t nlines = buf_line_count(buf);
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t line = 0, col_bytes = 0;
        buf_byte_to_line_col(buf, cur, &line, &col_bytes);

        long long target_line = (long long)line + delta;
        if (target_line < 0) target_line = 0;
        if ((size_t)target_line >= nlines) target_line = (long long)(nlines - 1);

        size_t target_pos = line_col_to_byte(buf, (size_t)target_line, set->items[i].wanted_col, tab_width);
        apply_target(&set->items[i], buf, target_pos, extend, false, tab_width);
    }
    selset_normalize(set, buf);
}

void selset_move_word_next(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    size_t blen = buf_len(buf);
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t start_pos = cur;
        if (cur >= blen) continue;

        MoriCharClass cls = char_class_at(buf, cur);
        /* Advance through current class (or single newline). */
        if (cls == MORI_CHAR_NEWLINE) {
            cur = buf_next_grapheme(buf, cur);
        } else {
            while (cur < blen && char_class_at(buf, cur) == cls) {
                cur = buf_next_grapheme(buf, cur);
            }
        }
        /* Skip trailing horizontal whitespace. */
        while (cur < blen && char_class_at(buf, cur) == MORI_CHAR_SPACE) {
            cur = buf_next_grapheme(buf, cur);
        }
        if (cur >= blen && blen > 0) {
            cur = buf_prev_grapheme(buf, blen);
        }

        if (extend) {
            apply_target(&set->items[i], buf, cur, true, true, tab_width);
        } else {
            /* Kakoune/Helix `w` selects from current start through end of skipped word/spaces. */
            size_t end_pos = cur > start_pos ? cur : buf_next_grapheme(buf, cur);
            if (end_pos > blen) end_pos = blen;
            set->items[i] = (MoriSel){
                .start = start_pos,
                .end = end_pos,
                .head_at_start = false,
                .wanted_col = compute_display_col(buf, sel_cursor_start(buf, (MoriSel){
                    .start = start_pos, .end = end_pos, .head_at_start = false
                }), tab_width),
            };
        }
    }
    selset_normalize(set, buf);
}

void selset_move_word_prev(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t orig = cur;
        if (cur == 0) continue;

        cur = buf_prev_grapheme(buf, cur);
        /* Skip whitespace backwards. */
        while (cur > 0 && char_class_at(buf, cur) == MORI_CHAR_SPACE) {
            cur = buf_prev_grapheme(buf, cur);
        }
        MoriCharClass cls = char_class_at(buf, cur);
        if (cls != MORI_CHAR_NEWLINE) {
            while (cur > 0) {
                size_t prev = buf_prev_grapheme(buf, cur);
                if (char_class_at(buf, prev) != cls) break;
                cur = prev;
            }
        }

        if (extend) {
            apply_target(&set->items[i], buf, cur, true, true, tab_width);
        } else {
            set->items[i] = sel_from_anchor_cursor(buf, orig, cur);
            set->items[i].wanted_col = compute_display_col(buf, cur, tab_width);
        }
    }
    selset_normalize(set, buf);
}

void selset_move_word_end(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    size_t blen = buf_len(buf);
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t orig = cur;
        if (cur >= blen) continue;

        size_t nxt = buf_next_grapheme(buf, cur);
        if (nxt < blen) cur = nxt;

        while (cur < blen && (char_class_at(buf, cur) == MORI_CHAR_SPACE ||
                              char_class_at(buf, cur) == MORI_CHAR_NEWLINE)) {
            cur = buf_next_grapheme(buf, cur);
        }
        if (cur >= blen && blen > 0) {
            cur = buf_prev_grapheme(buf, blen);
        } else {
            MoriCharClass cls = char_class_at(buf, cur);
            while (cur < blen) {
                size_t step = buf_next_grapheme(buf, cur);
                if (step >= blen || char_class_at(buf, step) != cls) break;
                cur = step;
            }
        }

        if (extend) {
            apply_target(&set->items[i], buf, cur, true, true, tab_width);
        } else {
            set->items[i] = sel_from_anchor_cursor(buf, orig, cur);
            set->items[i].wanted_col = compute_display_col(buf, cur, tab_width);
        }
    }
    selset_normalize(set, buf);
}

void selset_select_line(MoriSelSet *set, MoriBuf *buf, bool extend) {
    size_t nlines = buf_line_count(buf);
    for (size_t i = 0; i < set->count; i++) {
        MoriSel *s = &set->items[i];
        size_t cur = sel_cursor_start(buf, *s);
        size_t line = 0, col = 0;
        buf_byte_to_line_col(buf, cur, &line, &col);

        size_t lstart = buf_line_start(buf, line);
        size_t lend = buf_line_end_with_nl(buf, line);

        /* If already spanning the full current line (Kakoune/Helix `x` repeat), extend to next line. */
        if (s->start <= lstart && s->end >= lend && line + 1 < nlines) {
            size_t next_end = buf_line_end_with_nl(buf, line + 1);
            s->start = extend ? MORI_MIN(s->start, lstart) : s->start;
            s->end = next_end;
            s->head_at_start = false;
        } else {
            s->start = extend ? MORI_MIN(s->start, lstart) : lstart;
            s->end = extend ? MORI_MAX(s->end, lend) : lend;
            s->head_at_start = false;
        }
    }
    selset_normalize(set, buf);
}

void selset_goto_line_start(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t line = 0;
        buf_byte_to_line_col(buf, cur, &line, NULL);
        size_t target = buf_line_start(buf, line);
        apply_target(&set->items[i], buf, target, extend, true, tab_width);
    }
    selset_normalize(set, buf);
}

void selset_goto_line_end(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t line = 0;
        buf_byte_to_line_col(buf, cur, &line, NULL);
        size_t lstart = buf_line_start(buf, line);
        size_t lend = buf_line_end(buf, line);
        size_t target = (lend > lstart) ? buf_prev_grapheme(buf, lend) : lstart;
        apply_target(&set->items[i], buf, target, extend, true, tab_width);
    }
    selset_normalize(set, buf);
}

void selset_goto_first_nonblank(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t line = 0;
        buf_byte_to_line_col(buf, cur, &line, NULL);
        size_t pos = buf_line_start(buf, line);
        size_t lend = buf_line_end(buf, line);
        while (pos < lend && char_class_at(buf, pos) == MORI_CHAR_SPACE) {
            pos = buf_next_grapheme(buf, pos);
        }
        apply_target(&set->items[i], buf, pos, extend, true, tab_width);
    }
    selset_normalize(set, buf);
}

void selset_goto_line(MoriSelSet *set, MoriBuf *buf, size_t line, bool extend, uint32_t tab_width) {
    size_t nlines = buf_line_count(buf);
    if (line >= nlines) line = nlines - 1;
    size_t target = buf_line_start(buf, line);
    for (size_t i = 0; i < set->count; i++) {
        apply_target(&set->items[i], buf, target, extend, true, tab_width);
    }
    selset_normalize(set, buf);
}

/* =========================================================================
 * Advanced Multi-Selection, Jump-to-Char, Match/Surround & Search
 * ========================================================================= */

void selset_copy_line(MoriSelSet *set, MoriBuf *buf, int delta, uint32_t tab_width) {
    if (delta == 0 || set->count == 0) return;
    MoriSel pri = selset_primary(set);
    size_t cur = sel_cursor_start(buf, pri);
    size_t line = 0;
    buf_byte_to_line_col(buf, cur, &line, NULL);

    long long next_line = (long long)line + delta;
    size_t nlines = buf_line_count(buf);
    if (next_line < 0 || (size_t)next_line >= nlines) return;

    uint32_t col = pri.wanted_col;
    if (col == 0) {
        col = compute_display_col(buf, cur, tab_width);
    }
    size_t target = line_col_to_byte(buf, (size_t)next_line, col, tab_width);
    MoriSel added = sel_single_at(buf, target);
    added.wanted_col = col;

    selset_push(set, added);
    set->primary = set->count - 1;
    selset_normalize(set, buf);
}

void selset_split_lines(MoriSelSet *set, MoriBuf *buf) {
    selset_normalize(set, buf);
    MoriSelSet next;
    memset(&next, 0, sizeof(next));

    for (size_t i = 0; i < set->count; i++) {
        MoriSel s = set->items[i];
        size_t l0 = 0, l1 = 0;
        buf_byte_to_line_col(buf, s.start, &l0, NULL);
        size_t last_byte = s.end > s.start ? buf_prev_grapheme(buf, s.end) : s.start;
        buf_byte_to_line_col(buf, last_byte, &l1, NULL);

        for (size_t l = l0; l <= l1; l++) {
            size_t ls = buf_line_start(buf, l);
            size_t le = buf_line_end(buf, l);
            size_t seg_s = MORI_MAX(ls, s.start);
            size_t seg_e = MORI_MIN(le, s.end);
            if (seg_e <= seg_s) {
                selset_push(&next, sel_single_at(buf, seg_s));
            } else {
                selset_push(&next, (MoriSel){ .start = seg_s, .end = seg_e });
            }
        }
    }
    if (next.count > 0) {
        selset_free(set);
        *set = next;
        set->primary = 0;
        selset_normalize(set, buf);
    } else {
        selset_free(&next);
    }
}

static int32_t codepoint_at(const MoriBuf *buf, size_t pos) {
    char tmp[8];
    size_t n = buf_read_range(buf, pos, sizeof(tmp), tmp);
    if (n == 0) return -1;
    int32_t cp = 0;
    mori_utf8_decode(tmp, n, &cp);
    return cp;
}

void selset_find_char(MoriSelSet *set, MoriBuf *buf, int32_t target_cp,
                      bool forward, bool till, bool extend, uint32_t tab_width) {
    size_t blen = buf_len(buf);
    for (size_t i = 0; i < set->count; i++) {
        size_t orig = sel_cursor_start(buf, set->items[i]);
        size_t anchor = extend ? sel_anchor_start(buf, set->items[i]) : orig;
        bool found = false;
        size_t hit = orig;

        if (forward) {
            size_t pos = buf_next_grapheme(buf, orig);
            if (till && pos < blen && codepoint_at(buf, pos) == target_cp) {
                pos = buf_next_grapheme(buf, pos);
            }
            while (pos < blen) {
                if (codepoint_at(buf, pos) == target_cp) {
                    hit = till ? buf_prev_grapheme(buf, pos) : pos;
                    found = true;
                    break;
                }
                pos = buf_next_grapheme(buf, pos);
            }
        } else {
            size_t pos = orig;
            if (till && pos > 0) {
                size_t prev = buf_prev_grapheme(buf, pos);
                if (codepoint_at(buf, prev) == target_cp) pos = prev;
            }
            while (pos > 0) {
                pos = buf_prev_grapheme(buf, pos);
                if (codepoint_at(buf, pos) == target_cp) {
                    hit = till ? buf_next_grapheme(buf, pos) : pos;
                    found = true;
                    break;
                }
            }
        }

        if (found) {
            set->items[i] = sel_from_anchor_cursor(buf, anchor, hit);
            set->items[i].wanted_col = compute_display_col(buf, sel_cursor_start(buf, set->items[i]), tab_width);
        }
    }
    selset_normalize(set, buf);
}

static bool delim_pair(char d, char *open_ch, char *close_ch) {
    switch (d) {
        case '(': case ')': case 'b': *open_ch = '('; *close_ch = ')'; return true;
        case '[': case ']':           *open_ch = '['; *close_ch = ']'; return true;
        case '{': case '}': case 'B': *open_ch = '{'; *close_ch = '}'; return true;
        case '<': case '>':           *open_ch = '<'; *close_ch = '>'; return true;
        case '"':                     *open_ch = '"'; *close_ch = '"'; return true;
        case '\'':                    *open_ch = '\''; *close_ch = '\''; return true;
        case '`':                     *open_ch = '`'; *close_ch = '`'; return true;
        default: return false;
    }
}

static bool is_open_bracket(int c, char *close_out) {
    switch (c) {
        case '(': *close_out = ')'; return true;
        case '[': *close_out = ']'; return true;
        case '{': *close_out = '}'; return true;
        case '<': *close_out = '>'; return true;
        default: return false;
    }
}

static bool is_close_bracket(int c, char *open_out) {
    switch (c) {
        case ')': *open_out = '('; return true;
        case ']': *open_out = '['; return true;
        case '}': *open_out = '{'; return true;
        case '>': *open_out = '<'; return true;
        default: return false;
    }
}

bool selset_match_bracket(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width) {
    size_t blen = buf_len(buf);
    bool any_matched = false;

    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        int ch = buf_byte_at(buf, cur);
        char mate = 0;
        bool forward = false;

        if (is_open_bracket(ch, &mate)) {
            forward = true;
        } else if (is_close_bracket(ch, &mate)) {
            forward = false;
        } else {
            /* Scan forward on the current line to locate the next bracket. */
            size_t line = 0;
            buf_byte_to_line_col(buf, cur, &line, NULL);
            size_t lend = buf_line_end(buf, line);
            bool found_br = false;
            for (size_t p = cur; p < lend; p++) {
                int c = buf_byte_at(buf, p);
                if (is_open_bracket(c, &mate)) {
                    cur = p;
                    ch = c;
                    forward = true;
                    found_br = true;
                    break;
                }
                if (is_close_bracket(c, &mate)) {
                    cur = p;
                    ch = c;
                    forward = false;
                    found_br = true;
                    break;
                }
            }
            if (!found_br) continue;
        }

        int depth = 1;
        bool matched = false;
        size_t match_pos = cur;

        if (forward) {
            for (size_t p = cur + 1; p < blen; p++) {
                int c = buf_byte_at(buf, p);
                if (c == ch) depth++;
                else if (c == (unsigned char)mate) {
                    depth--;
                    if (depth == 0) {
                        match_pos = p;
                        matched = true;
                        break;
                    }
                }
            }
        } else {
            for (size_t p = cur; p > 0; p--) {
                int c = buf_byte_at(buf, p - 1);
                if (c == ch) depth++;
                else if (c == (unsigned char)mate) {
                    depth--;
                    if (depth == 0) {
                        match_pos = p - 1;
                        matched = true;
                        break;
                    }
                }
            }
        }

        if (matched) {
            apply_target(&set->items[i], buf, match_pos, extend, true, tab_width);
            any_matched = true;
        }
    }

    if (any_matched) selset_normalize(set, buf);
    return any_matched;
}

static bool find_enclosing_delim(MoriBuf *buf, size_t cur, char open_ch, char close_ch,
                                 size_t *out_open, size_t *out_close) {
    size_t blen = buf_len(buf);
    if (open_ch == close_ch) {
        /* Symmetric quotes: scan within current line. */
        size_t line = 0;
        buf_byte_to_line_col(buf, cur, &line, NULL);
        size_t lstart = buf_line_start(buf, line);
        size_t lend = buf_line_end(buf, line);

        /* Collect quote positions on the line (skipping backslash-escaped quotes). */
        size_t qpos[128];
        size_t qcount = 0;
        for (size_t p = lstart; p < lend && qcount < 128; p++) {
            int c = buf_byte_at(buf, p);
            if (c == '\\' && p + 1 < lend) {
                p++;
                continue;
            }
            if (c == (unsigned char)open_ch) {
                qpos[qcount++] = p;
            }
        }
        for (size_t i = 0; i + 1 < qcount; i += 2) {
            if (cur >= qpos[i] && cur <= qpos[i + 1]) {
                *out_open = qpos[i];
                *out_close = qpos[i + 1];
                return true;
            }
        }
        /* Fallback: next pair on line after cursor */
        for (size_t i = 0; i + 1 < qcount; i += 2) {
            if (qpos[i] > cur) {
                *out_open = qpos[i];
                *out_close = qpos[i + 1];
                return true;
            }
        }
        return false;
    }

    /* Paired delimiters: walk backward to find enclosing open_ch, then forward to close_ch. */
    size_t open_pos = 0;
    bool found_open = false;
    int depth = 0;

    if (cur < blen && buf_byte_at(buf, cur) == (unsigned char)open_ch) {
        open_pos = cur;
        found_open = true;
    } else {
        size_t p = cur;
        if (p < blen && buf_byte_at(buf, p) == (unsigned char)close_ch) {
            /* Cursor is on closing delimiter: start one byte before it. */
            if (p == 0) return false;
            p--;
        }
        for (;;) {
            int c = buf_byte_at(buf, p);
            if (c == (unsigned char)close_ch && p != cur) {
                depth++;
            } else if (c == (unsigned char)open_ch) {
                if (depth == 0) {
                    open_pos = p;
                    found_open = true;
                    break;
                }
                depth--;
            }
            if (p == 0) break;
            p--;
        }
    }
    if (!found_open) return false;

    depth = 1;
    for (size_t p = open_pos + 1; p < blen; p++) {
        int c = buf_byte_at(buf, p);
        if (c == (unsigned char)open_ch) {
            depth++;
        } else if (c == (unsigned char)close_ch) {
            depth--;
            if (depth == 0) {
                *out_open = open_pos;
                *out_close = p;
                return true;
            }
        }
    }
    return false;
}

bool selset_select_delim(MoriSelSet *set, MoriBuf *buf, char delim, bool inner) {
    char open_ch = 0, close_ch = 0;
    if (!delim_pair(delim, &open_ch, &close_ch)) return false;

    bool any = false;
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t op = 0, cl = 0;
        if (!find_enclosing_delim(buf, cur, open_ch, close_ch, &op, &cl)) continue;

        if (inner) {
            size_t s = op + 1;
            size_t e = cl;
            if (e <= s) {
                set->items[i] = sel_single_at(buf, s);
            } else {
                set->items[i] = (MoriSel){ .start = s, .end = e, .head_at_start = false };
            }
        } else {
            set->items[i] = (MoriSel){ .start = op, .end = cl + 1, .head_at_start = false };
        }
        any = true;
    }

    if (any) selset_normalize(set, buf);
    return any;
}

void selset_surround_add(MoriSelSet *set, MoriBuf *buf, char delim, bool commit) {
    char open_ch = delim, close_ch = delim;
    (void)delim_pair(delim, &open_ch, &close_ch);

    selset_normalize(set, buf);
    size_t n = set->count;
    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        buf_insert(buf, set->items[idx].end, &close_ch, 1);
        buf_insert(buf, set->items[idx].start, &open_ch, 1);
    }

    for (size_t i = 0; i < n; i++) {
        size_t prior = i * 2;
        set->items[i].start += prior;
        set->items[i].end   += prior + 2;
    }

    selset_normalize(set, buf);
    if (commit) commit_with_selset(buf, set);
}

bool selset_surround_delete(MoriSelSet *set, MoriBuf *buf, char delim, bool commit) {
    char open_ch = 0, close_ch = 0;
    if (!delim_pair(delim, &open_ch, &close_ch)) return false;

    selset_normalize(set, buf);
    size_t n = set->count;
    size_t *opens = mori_xmalloc(n * sizeof(size_t));
    size_t *closes = mori_xmalloc(n * sizeof(size_t));
    bool *ok = mori_xcalloc(n, sizeof(bool));
    bool any = false;

    for (size_t i = 0; i < n; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        if (find_enclosing_delim(buf, cur, open_ch, close_ch, &opens[i], &closes[i])) {
            /* Avoid double-deleting the exact same pair if multiple cursors sit inside it. */
            bool dup = false;
            for (size_t j = 0; j < i; j++) {
                if (ok[j] && opens[j] == opens[i] && closes[j] == closes[i]) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                ok[i] = true;
                any = true;
            }
        }
    }

    if (!any) {
        free(opens);
        free(closes);
        free(ok);
        return false;
    }

    /* Delete back-to-front: close delimiter before open delimiter. */
    for (size_t i = n; i > 0; i--) {
        size_t idx = i - 1;
        if (!ok[idx]) continue;
        buf_delete(buf, closes[idx], 1);
        buf_delete(buf, opens[idx], 1);
    }

    /* Shift selections cleanly. */
    size_t del_count = 0;
    for (size_t i = 0; i < n; i++) {
        if (ok[i]) {
            size_t new_start = opens[i] - del_count;
            size_t inner_len = closes[i] > opens[i] + 1 ? (closes[i] - opens[i] - 1) : 0;
            if (inner_len > 0) {
                set->items[i] = (MoriSel){ .start = new_start, .end = new_start + inner_len };
            } else {
                set->items[i] = sel_single_at(buf, new_start);
            }
            del_count += 2;
        }
    }

    free(opens);
    free(closes);
    free(ok);
    selset_normalize(set, buf);
    if (commit) commit_with_selset(buf, set);
    return true;
}

static bool is_blank_line(MoriBuf *buf, size_t line) {
    size_t s = buf_line_start(buf, line);
    size_t e = buf_line_end(buf, line);
    for (size_t p = s; p < e; p++) {
        int c = buf_byte_at(buf, p);
        if (c != ' ' && c != '\t') return false;
    }
    return true;
}

void selset_move_paragraph(MoriSelSet *set, MoriBuf *buf, int delta, bool extend, uint32_t tab_width) {
    if (delta == 0) return;
    size_t nlines = buf_line_count(buf);
    for (size_t i = 0; i < set->count; i++) {
        size_t cur = sel_cursor_start(buf, set->items[i]);
        size_t line = 0;
        buf_byte_to_line_col(buf, cur, &line, NULL);

        if (delta > 0) {
            /* Skip current blank lines, then non-blank lines, landing on next blank line or EOF. */
            while (line + 1 < nlines && is_blank_line(buf, line)) line++;
            while (line + 1 < nlines && !is_blank_line(buf, line)) line++;
        } else {
            if (line > 0) line--;
            while (line > 0 && is_blank_line(buf, line)) line--;
            while (line > 0 && !is_blank_line(buf, line - 1)) line--;
        }

        size_t target = buf_line_start(buf, line);
        apply_target(&set->items[i], buf, target, extend, true, tab_width);
    }
    selset_normalize(set, buf);
}

bool selset_search_next(MoriSelSet *set, MoriBuf *buf, MoriRegex *re, bool forward, bool extend) {
    if (!re || buf_len(buf) == 0) return false;

    StrBuf text;
    sb_init(&text);
    buf_to_strbuf(buf, &text);

    MoriMatch *matches = NULL;
    size_t count = regex_find_all(re, text.data, text.len, &matches);
    sb_free(&text);

    if (count == 0) {
        free(matches);
        return false;
    }

    MoriSel pri = selset_primary(set);
    MoriMatch chosen = matches[0];

    if (forward) {
        bool found = false;
        for (size_t i = 0; i < count; i++) {
            if (matches[i].start >= pri.end) {
                chosen = matches[i];
                found = true;
                break;
            }
        }
        if (!found) chosen = matches[0]; /* wrap to start */
    } else {
        bool found = false;
        for (size_t i = count; i > 0; i--) {
            if (matches[i - 1].start < pri.start) {
                chosen = matches[i - 1];
                found = true;
                break;
            }
        }
        if (!found) chosen = matches[count - 1]; /* wrap to end */
    }

    free(matches);

    if (chosen.end == chosen.start && chosen.start < buf_len(buf)) {
        chosen.end = buf_next_grapheme(buf, chosen.start);
    }

    if (extend) {
        size_t anchor = sel_anchor_start(buf, pri);
        size_t target = chosen.end > chosen.start ? buf_prev_grapheme(buf, chosen.end) : chosen.start;
        set->items[set->primary] = sel_from_anchor_cursor(buf, anchor, target);
    } else {
        selset_reset_single(set, (MoriSel){
            .start = chosen.start,
            .end = chosen.end,
            .head_at_start = false,
            .wanted_col = 0,
        });
    }
    selset_normalize(set, buf);
    return true;
}
