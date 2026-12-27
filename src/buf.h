#ifndef MORI_BUF_H
#define MORI_BUF_H

#include "base.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_SRC_ORIG = 0,
    MORI_SRC_ADD  = 1,
} MoriPieceSrc;

typedef struct {
    MoriPieceSrc src;
    size_t offset;
    size_t len;
    size_t newlines;
} MoriPiece;

typedef struct {
    size_t pos;
    size_t old_len;
    size_t new_len;
} MoriEditDelta;

typedef struct {
    uint32_t id;
    uint32_t parent;       /* UINT32_MAX for root */
    uint32_t active_child; /* index into children[] for default redo */
    uint32_t *children;
    uint32_t child_count;
    uint32_t child_cap;
    MoriPiece *pieces;
    size_t piece_count;
    size_t total_len;
    size_t total_newlines;
    uint8_t *meta;
    size_t meta_len;
} MoriUndoNode;

typedef struct {
    char *orig_data;
    size_t orig_len;

    char *add_data;
    size_t add_len;
    size_t add_cap;

    MoriPiece *pieces;
    size_t piece_count;
    size_t piece_cap;

    /* Lazily rebuilt piece start byte-offset cache for O(log P) lookups. */
    size_t *piece_starts;
    size_t piece_starts_cap;
    bool piece_cache_dirty;
    uint8_t reads_since_edit;

    size_t total_len;
    size_t total_newlines;

    /* Lazily rebuilt line-start byte offset cache (length == line_count). */
    size_t *line_starts;
    size_t line_starts_count;
    size_t line_starts_cap;
    bool line_cache_dirty;

    /* Branching undo tree. */
    MoriUndoNode *undo_nodes;
    uint32_t undo_count;
    uint32_t undo_cap;
    uint32_t current_undo;
    uint32_t saved_undo;
    uint64_t revision;

    /* Buffer metadata. */
    char *path;
    bool readonly;
    bool scratch;
} MoriBuf;

/* Lifecycle */
void buf_init(MoriBuf *buf);
void buf_init_from_str(MoriBuf *buf, const char *data, size_t len);
void buf_free(MoriBuf *buf);

/* File I/O */
bool buf_load_file(MoriBuf *buf, const char *path, StrBuf *err_out);
bool buf_save_file(MoriBuf *buf, const char *path, StrBuf *err_out);

/* Basic edits (raw — call buf_commit() to record an undo checkpoint). */
MoriEditDelta buf_insert(MoriBuf *buf, size_t pos, const char *data, size_t len);
MoriEditDelta buf_delete(MoriBuf *buf, size_t pos, size_t len);
MoriEditDelta buf_replace(MoriBuf *buf, size_t pos, size_t del_len, const char *ins_data, size_t ins_len);

/* Undo tree */
void buf_commit(MoriBuf *buf, const void *meta, size_t meta_len);
bool buf_undo(MoriBuf *buf, const uint8_t **out_meta, size_t *out_meta_len);
bool buf_redo(MoriBuf *buf, const uint8_t **out_meta, size_t *out_meta_len);
bool buf_redo_branch(MoriBuf *buf, uint32_t branch_idx, const uint8_t **out_meta, size_t *out_meta_len);
uint32_t buf_redo_branch_count(const MoriBuf *buf);
void buf_mark_saved(MoriBuf *buf);
bool buf_is_dirty(const MoriBuf *buf);

/* Queries & Reading */
size_t buf_len(const MoriBuf *buf);
size_t buf_line_count(const MoriBuf *buf);
size_t buf_line_start(MoriBuf *buf, size_t line);
size_t buf_line_end(MoriBuf *buf, size_t line); /* exclusive of '\n' (and '\r' before '\n' if CRLF) */
size_t buf_line_end_with_nl(MoriBuf *buf, size_t line); /* inclusive of '\n' if present */
void buf_byte_to_line_col(MoriBuf *buf, size_t byte_off, size_t *out_line, size_t *out_col_bytes);

size_t buf_read_range(const MoriBuf *buf, size_t start, size_t len, char *out);
void buf_read_range_sb(const MoriBuf *buf, size_t start, size_t len, StrBuf *out);
void buf_get_line(MoriBuf *buf, size_t line, StrBuf *out);
void buf_to_strbuf(const MoriBuf *buf, StrBuf *out);
int buf_byte_at(const MoriBuf *buf, size_t pos); /* returns 0..255 or -1 if out of bounds */

/* Piece-boundary-safe UTF-8 / Grapheme navigation */
size_t buf_next_grapheme(const MoriBuf *buf, size_t pos);
size_t buf_prev_grapheme(const MoriBuf *buf, size_t pos);
size_t buf_floor_grapheme(const MoriBuf *buf, size_t pos);

#endif /* MORI_BUF_H */
