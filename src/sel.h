#ifndef MORI_SEL_H
#define MORI_SEL_H

#include "base.h"
#include "buf.h"
#include "regex.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * A directed selection represented as half-open byte offsets [start, end)
 * aligned on UTF-8 grapheme boundaries.
 *
 * In Normal/Select mode, a selection over existing text spans at least one
 * grapheme (end > start), where the active cursor grapheme is at the front
 * when `head_at_start == true` or at the end when `head_at_start == false`.
 * At EOF (or in an empty buffer), start == end == buf_len(buf).
 */
typedef struct {
    size_t start;
    size_t end;
    bool head_at_start;
    uint32_t wanted_col;
} MoriSel;

typedef struct {
    MoriSel *items;
    size_t count;
    size_t cap;
    size_t primary;
} MoriSelSet;

/* Lifecycle */
void selset_init(MoriSelSet *set);
void selset_free(MoriSelSet *set);
void selset_clone(MoriSelSet *dst, const MoriSelSet *src);
void selset_reset_single(MoriSelSet *set, MoriSel s);
void selset_push(MoriSelSet *set, MoriSel s);

/* Selection geometry helpers */
size_t sel_cursor_start(const MoriBuf *buf, MoriSel s);
size_t sel_cursor_end(const MoriBuf *buf, MoriSel s);
size_t sel_anchor_start(const MoriBuf *buf, MoriSel s);
MoriSel sel_single_at(const MoriBuf *buf, size_t pos);
MoriSel sel_from_anchor_cursor(const MoriBuf *buf, size_t anchor_pos, size_t cursor_pos);

/* Normalization & multi-selection management */
void selset_normalize(MoriSelSet *set, const MoriBuf *buf);
void selset_flip(MoriSelSet *set);
void selset_collapse(MoriSelSet *set, const MoriBuf *buf);
void selset_keep_primary(MoriSelSet *set);
bool selset_remove_primary(MoriSelSet *set);
void selset_rotate_primary(MoriSelSet *set, int delta);
MoriSel selset_primary(const MoriSelSet *set);

/* Undo metadata serialization (stores selection set snapshot inside MoriBuf undo nodes) */
uint8_t *selset_serialize(const MoriSelSet *set, size_t *out_len);
bool selset_deserialize(MoriSelSet *set, const uint8_t *data, size_t len);

/* Apply edit deltas (e.g. from another window editing the same buffer) */
void selset_apply_deltas(MoriSelSet *set, const MoriBuf *buf,
                         const MoriEditDelta *deltas, size_t delta_count);

/* Atomic multi-selection buffer mutations (each commits one undo node) */
void selset_delete(MoriSelSet *set, MoriBuf *buf, bool commit);
void selset_insert_before(MoriSelSet *set, MoriBuf *buf, const char *text, size_t len, bool commit);
void selset_insert_after(MoriSelSet *set, MoriBuf *buf, const char *text, size_t len, bool commit);
void selset_replace_all(MoriSelSet *set, MoriBuf *buf, const char *text, size_t len, bool commit);
void selset_replace_each(MoriSelSet *set, MoriBuf *buf, const Str8 *replacements, size_t count, bool commit);

/* Kakoune-style regex selection primitives (s, S, Alt-k, Alt-K) */
bool selset_select_regex(MoriSelSet *set, const MoriBuf *buf, MoriRegex *re);
bool selset_split_regex(MoriSelSet *set, const MoriBuf *buf, MoriRegex *re);
bool selset_filter_regex(MoriSelSet *set, const MoriBuf *buf, MoriRegex *re, bool keep_matching);

/* Core motions (extend == true for Select mode / Shift motions) */
void selset_move_char(MoriSelSet *set, MoriBuf *buf, int delta, bool extend, uint32_t tab_width);
void selset_move_line(MoriSelSet *set, MoriBuf *buf, int delta, bool extend, uint32_t tab_width);
void selset_move_word_next(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
void selset_move_word_prev(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
void selset_move_word_end(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
void selset_select_line(MoriSelSet *set, MoriBuf *buf, bool extend);
void selset_goto_line_start(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
void selset_goto_line_end(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
void selset_goto_first_nonblank(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
void selset_goto_line(MoriSelSet *set, MoriBuf *buf, size_t line, bool extend, uint32_t tab_width);

/* Advanced Kakoune/Helix motions, match/surround, and search */
void selset_copy_line(MoriSelSet *set, MoriBuf *buf, int delta, uint32_t tab_width);
void selset_split_lines(MoriSelSet *set, MoriBuf *buf);
void selset_find_char(MoriSelSet *set, MoriBuf *buf, int32_t target_cp,
                      bool forward, bool till, bool extend, uint32_t tab_width);
bool selset_match_bracket(MoriSelSet *set, MoriBuf *buf, bool extend, uint32_t tab_width);
bool selset_select_delim(MoriSelSet *set, MoriBuf *buf, char delim, bool inner);
void selset_surround_add(MoriSelSet *set, MoriBuf *buf, char delim, bool commit);
bool selset_surround_delete(MoriSelSet *set, MoriBuf *buf, char delim, bool commit);
void selset_move_paragraph(MoriSelSet *set, MoriBuf *buf, int delta, bool extend, uint32_t tab_width);
bool selset_search_next(MoriSelSet *set, MoriBuf *buf, MoriRegex *re, bool forward, bool extend);

#endif /* MORI_SEL_H */
