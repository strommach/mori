#include "buf.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* =========================================================================
 * Internal Helpers
 * ========================================================================= */

static size_t count_newlines(const char *data, size_t len) {
    size_t n = 0;
    const char *p = data;
    const char *end = data + len;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        if (!nl) break;
        n++;
        p = nl + 1;
    }
    return n;
}

static const char *piece_data(const MoriBuf *buf, const MoriPiece *p) {
    return (p->src == MORI_SRC_ORIG ? buf->orig_data : buf->add_data) + p->offset;
}

static void pieces_reserve(MoriBuf *buf, size_t needed) {
    if (needed <= buf->piece_cap) return;
    size_t new_cap = buf->piece_cap ? buf->piece_cap : 16;
    while (new_cap < needed) new_cap *= 2;
    buf->pieces = mori_xrealloc(buf->pieces, new_cap * sizeof(MoriPiece));
    buf->piece_cap = new_cap;
}

static size_t add_append(MoriBuf *buf, const char *data, size_t len) {
    size_t off = buf->add_len;
    if (len == 0) return off;
    size_t needed = buf->add_len + len;
    if (needed > buf->add_cap) {
        size_t new_cap = buf->add_cap ? buf->add_cap : 256;
        while (new_cap < needed) new_cap *= 2;
        buf->add_data = mori_xrealloc(buf->add_data, new_cap);
        buf->add_cap = new_cap;
    }
    memcpy(buf->add_data + off, data, len);
    buf->add_len += len;
    return off;
}

static void rebuild_piece_cache(MoriBuf *buf) {
    if (!buf->piece_cache_dirty) return;
    if (buf->piece_count > buf->piece_starts_cap) {
        size_t cap = buf->piece_starts_cap ? buf->piece_starts_cap : 32;
        while (cap < buf->piece_count) cap *= 2;
        buf->piece_starts = mori_xrealloc(buf->piece_starts, cap * sizeof(size_t));
        buf->piece_starts_cap = cap;
    }
    size_t acc = 0;
    for (size_t i = 0; i < buf->piece_count; i++) {
        buf->piece_starts[i] = acc;
        acc += buf->pieces[i].len;
    }
    buf->piece_cache_dirty = false;
}

/* Locate piece index containing `pos` (for pos < total_len) in O(log P). */
static bool find_piece(const MoriBuf *cbuf, size_t pos, size_t *out_idx, size_t *out_inner) {
    if (pos >= cbuf->total_len || cbuf->piece_count == 0) {
        *out_idx = cbuf->piece_count;
        *out_inner = 0;
        return false;
    }
    /* Fast path for small piece counts (no cache rebuild needed). */
    if (cbuf->piece_count <= 8) {
        size_t acc = 0;
        for (size_t i = 0; i < cbuf->piece_count; i++) {
            size_t plen = cbuf->pieces[i].len;
            if (pos < acc + plen) {
                *out_idx = i;
                *out_inner = pos - acc;
                return true;
            }
            acc += plen;
        }
        *out_idx = cbuf->piece_count;
        *out_inner = 0;
        return false;
    }

    MoriBuf *buf = (MoriBuf *)cbuf;
    if (buf->piece_cache_dirty) {
        if (buf->reads_since_edit < 2) {
            buf->reads_since_edit++;
            size_t acc = 0;
            for (size_t i = 0; i < buf->piece_count; i++) {
                size_t plen = buf->pieces[i].len;
                if (pos < acc + plen) {
                    *out_idx = i;
                    *out_inner = pos - acc;
                    return true;
                }
                acc += plen;
            }
            *out_idx = buf->piece_count;
            *out_inner = 0;
            return false;
        }
        rebuild_piece_cache(buf);
    }

    size_t lo = 0;
    size_t hi = buf->piece_count;
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (buf->piece_starts[mid] <= pos) lo = mid;
        else hi = mid;
    }
    *out_idx = lo;
    *out_inner = pos - buf->piece_starts[lo];
    return true;
}

static uint32_t undo_push_node(MoriBuf *buf, uint32_t parent, const void *meta, size_t meta_len) {
    if (buf->undo_count == buf->undo_cap) {
        uint32_t new_cap = buf->undo_cap ? buf->undo_cap * 2 : 16;
        buf->undo_nodes = mori_xrealloc(buf->undo_nodes, new_cap * sizeof(MoriUndoNode));
        buf->undo_cap = new_cap;
    }
    uint32_t id = buf->undo_count++;
    MoriUndoNode *node = &buf->undo_nodes[id];
    memset(node, 0, sizeof(*node));
    node->id = id;
    node->parent = parent;
    node->active_child = 0;
    node->piece_count = buf->piece_count;
    node->total_len = buf->total_len;
    node->total_newlines = buf->total_newlines;
    if (buf->piece_count > 0) {
        node->pieces = mori_xmalloc(buf->piece_count * sizeof(MoriPiece));
        memcpy(node->pieces, buf->pieces, buf->piece_count * sizeof(MoriPiece));
    }
    if (meta && meta_len > 0) {
        node->meta = mori_xmalloc(meta_len);
        memcpy(node->meta, meta, meta_len);
        node->meta_len = meta_len;
    }
    if (parent != UINT32_MAX) {
        MoriUndoNode *p = &buf->undo_nodes[parent];
        if (p->child_count == p->child_cap) {
            uint32_t ccap = p->child_cap ? p->child_cap * 2 : 2;
            p->children = mori_xrealloc(p->children, ccap * sizeof(uint32_t));
            p->child_cap = ccap;
        }
        p->active_child = p->child_count;
        p->children[p->child_count++] = id;
    }
    return id;
}

static void undo_restore_node(MoriBuf *buf, uint32_t id, const uint8_t **out_meta, size_t *out_meta_len) {
    MoriUndoNode *node = &buf->undo_nodes[id];
    pieces_reserve(buf, node->piece_count);
    if (node->piece_count > 0) {
        memcpy(buf->pieces, node->pieces, node->piece_count * sizeof(MoriPiece));
    }
    buf->piece_count = node->piece_count;
    buf->total_len = node->total_len;
    buf->total_newlines = node->total_newlines;
    buf->current_undo = id;
    buf->piece_cache_dirty = true;
    buf->reads_since_edit = 0;
    buf->line_cache_dirty = true;
    buf->revision++;
    if (out_meta) *out_meta = node->meta;
    if (out_meta_len) *out_meta_len = node->meta_len;
}

static void rebuild_line_cache(MoriBuf *buf) {
    if (!buf->line_cache_dirty) return;
    size_t nlines = buf->total_newlines + 1;
    if (nlines > buf->line_starts_cap) {
        size_t new_cap = buf->line_starts_cap ? buf->line_starts_cap : 64;
        while (new_cap < nlines) new_cap *= 2;
        buf->line_starts = mori_xrealloc(buf->line_starts, new_cap * sizeof(size_t));
        buf->line_starts_cap = new_cap;
    }

    size_t idx = 0;
    buf->line_starts[idx++] = 0;

    size_t global_off = 0;
    for (size_t i = 0; i < buf->piece_count; i++) {
        const MoriPiece *p = &buf->pieces[i];
        if (p->newlines > 0) {
            const char *base = piece_data(buf, p);
            size_t local = 0;
            while (local < p->len) {
                const char *nl = memchr(base + local, '\n', p->len - local);
                if (!nl) break;
                size_t nl_pos = (size_t)(nl - base);
                buf->line_starts[idx++] = global_off + nl_pos + 1;
                local = nl_pos + 1;
            }
        }
        global_off += p->len;
    }

    buf->line_starts_count = idx;
    buf->line_cache_dirty = false;
}

/* =========================================================================
 * Lifecycle
 * ========================================================================= */

void buf_init(MoriBuf *buf) {
    memset(buf, 0, sizeof(*buf));
    buf->piece_cache_dirty = true;
    buf->line_cache_dirty = true;
    buf->current_undo = undo_push_node(buf, UINT32_MAX, NULL, 0);
    buf->saved_undo = buf->current_undo;
}

void buf_init_from_str(MoriBuf *buf, const char *data, size_t len) {
    memset(buf, 0, sizeof(*buf));
    if (data && len > 0) {
        buf->orig_data = mori_xmalloc(len);
        memcpy(buf->orig_data, data, len);
        buf->orig_len = len;

        pieces_reserve(buf, 1);
        size_t nl = count_newlines(data, len);
        buf->pieces[0] = (MoriPiece){
            .src = MORI_SRC_ORIG,
            .offset = 0,
            .len = len,
            .newlines = nl,
        };
        buf->piece_count = 1;
        buf->total_len = len;
        buf->total_newlines = nl;
    }
    buf->piece_cache_dirty = true;
    buf->line_cache_dirty = true;
    buf->current_undo = undo_push_node(buf, UINT32_MAX, NULL, 0);
    buf->saved_undo = buf->current_undo;
}

void buf_free(MoriBuf *buf) {
    free(buf->orig_data);
    free(buf->add_data);
    free(buf->pieces);
    free(buf->piece_starts);
    free(buf->line_starts);
    free(buf->path);
    for (uint32_t i = 0; i < buf->undo_count; i++) {
        free(buf->undo_nodes[i].children);
        free(buf->undo_nodes[i].pieces);
        free(buf->undo_nodes[i].meta);
    }
    free(buf->undo_nodes);
    memset(buf, 0, sizeof(*buf));
}

/* =========================================================================
 * File I/O
 * ========================================================================= */

bool buf_load_file(MoriBuf *buf, const char *path, StrBuf *err_out) {
    buf_free(buf);
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) {
            /* New file: initialize empty buffer with path set. */
            buf_init(buf);
            size_t plen = strlen(path);
            buf->path = mori_xmalloc(plen + 1);
            memcpy(buf->path, path, plen + 1);
            return true;
        }
        if (err_out) sb_push_fmt(err_out, "cannot open '%s': %s", path, strerror(errno));
        buf_init(buf);
        return false;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        if (err_out) sb_push_fmt(err_out, "cannot stat '%s': %s", path, strerror(errno));
        close(fd);
        buf_init(buf);
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        if (err_out) sb_push_fmt(err_out, "'%s' is a directory", path);
        close(fd);
        buf_init(buf);
        return false;
    }

    StrBuf content;
    sb_init(&content);
    if (st.st_size > 0) {
        sb_reserve(&content, (size_t)st.st_size);
    }

    char chunk[16384];
    for (;;) {
        ssize_t r = read(fd, chunk, sizeof(chunk));
        if (r < 0) {
            if (errno == EINTR) continue;
            if (err_out) sb_push_fmt(err_out, "read error on '%s': %s", path, strerror(errno));
            sb_free(&content);
            close(fd);
            buf_init(buf);
            return false;
        }
        if (r == 0) break;
        sb_push_bytes(&content, chunk, (size_t)r);
    }
    close(fd);

    buf_init_from_str(buf, content.data, content.len);
    sb_free(&content);

    size_t plen = strlen(path);
    buf->path = mori_xmalloc(plen + 1);
    memcpy(buf->path, path, plen + 1);
    return true;
}

static bool write_all_fd(int fd, const char *data, size_t len) {
    size_t written = 0;
    while (written < len) {
        ssize_t w = write(fd, data + written, len - written);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        written += (size_t)w;
    }
    return true;
}

bool buf_save_file(MoriBuf *buf, const char *path, StrBuf *err_out) {
    const char *target = path ? path : buf->path;
    if (!target || target[0] == '\0') {
        if (err_out) sb_push_cstr(err_out, "no file path specified");
        return false;
    }

    /* Preserve permissions if destination already exists. */
    mode_t mode = 0644;
    struct stat st;
    if (stat(target, &st) == 0) {
        mode = st.st_mode & 07777;
    }

    /* Write atomically via sibling temporary file + rename(). */
    StrBuf tmp_path;
    sb_init(&tmp_path);
    sb_push_fmt(&tmp_path, "%s.mori.tmp.XXXXXX", target);
    int fd = mkstemp(tmp_path.data);
    if (fd < 0) {
        if (err_out) sb_push_fmt(err_out, "cannot create temp file for '%s': %s", target, strerror(errno));
        sb_free(&tmp_path);
        return false;
    }

    bool ok = true;
    for (size_t i = 0; i < buf->piece_count; i++) {
        const MoriPiece *p = &buf->pieces[i];
        if (!write_all_fd(fd, piece_data(buf, p), p->len)) {
            ok = false;
            break;
        }
    }

    if (ok) {
        (void)fchmod(fd, mode);
        if (fsync(fd) < 0 && errno != EINVAL && errno != ENOTSUP) {
            ok = false;
        }
    }
    if (close(fd) < 0) ok = false;

    if (!ok) {
        int saved_err = errno;
        unlink(tmp_path.data);
        if (err_out) sb_push_fmt(err_out, "write failed for '%s': %s", target, strerror(saved_err));
        sb_free(&tmp_path);
        return false;
    }

    if (rename(tmp_path.data, target) < 0) {
        int saved_err = errno;
        unlink(tmp_path.data);
        if (err_out) sb_push_fmt(err_out, "rename failed for '%s': %s", target, strerror(saved_err));
        sb_free(&tmp_path);
        return false;
    }
    sb_free(&tmp_path);

    if (path && (!buf->path || strcmp(buf->path, path) != 0)) {
        free(buf->path);
        size_t plen = strlen(path);
        buf->path = mori_xmalloc(plen + 1);
        memcpy(buf->path, path, plen + 1);
    }
    buf_mark_saved(buf);
    return true;
}

/* =========================================================================
 * Editing Primitives (Piece Table)
 * ========================================================================= */

MoriEditDelta buf_insert(MoriBuf *buf, size_t pos, const char *data, size_t len) {
    if (pos > buf->total_len) pos = buf->total_len;
    MoriEditDelta delta = { .pos = pos, .old_len = 0, .new_len = len };
    if (len == 0 || !data) return delta;

    size_t add_off = add_append(buf, data, len);
    size_t nl = count_newlines(data, len);
    MoriPiece new_piece = {
        .src = MORI_SRC_ADD,
        .offset = add_off,
        .len = len,
        .newlines = nl,
    };

    size_t idx = 0;
    size_t inner = 0;
    bool found = find_piece(buf, pos, &idx, &inner);

    /* Fast path: coalesce sequential typing at the boundary of the tail add piece. */
    if (inner == 0 && idx > 0) {
        MoriPiece *prev = &buf->pieces[idx - 1];
        if (prev->src == MORI_SRC_ADD && prev->offset + prev->len == add_off) {
            prev->len += len;
            prev->newlines += nl;
            buf->total_len += len;
            buf->total_newlines += nl;
            buf->piece_cache_dirty = true;
            buf->reads_since_edit = 0;
            buf->line_cache_dirty = true;
            buf->revision++;
            return delta;
        }
    }

    if (!found || inner == 0) {
        /* Insert new piece cleanly at `idx` without splitting. */
        pieces_reserve(buf, buf->piece_count + 1);
        if (idx < buf->piece_count) {
            memmove(&buf->pieces[idx + 1], &buf->pieces[idx],
                    (buf->piece_count - idx) * sizeof(MoriPiece));
        }
        buf->pieces[idx] = new_piece;
        buf->piece_count++;
    } else {
        /* Split piece[idx] into [left, new_piece, right]. */
        pieces_reserve(buf, buf->piece_count + 2);
        MoriPiece orig_p = buf->pieces[idx];
        const char *pdata = piece_data(buf, &orig_p);
        size_t left_nl = count_newlines(pdata, inner);

        MoriPiece left = {
            .src = orig_p.src,
            .offset = orig_p.offset,
            .len = inner,
            .newlines = left_nl,
        };
        MoriPiece right = {
            .src = orig_p.src,
            .offset = orig_p.offset + inner,
            .len = orig_p.len - inner,
            .newlines = orig_p.newlines - left_nl,
        };

        if (idx + 1 < buf->piece_count) {
            memmove(&buf->pieces[idx + 3], &buf->pieces[idx + 1],
                    (buf->piece_count - idx - 1) * sizeof(MoriPiece));
        }
        buf->pieces[idx] = left;
        buf->pieces[idx + 1] = new_piece;
        buf->pieces[idx + 2] = right;
        buf->piece_count += 2;
    }

    buf->total_len += len;
    buf->total_newlines += nl;
    buf->piece_cache_dirty = true;
    buf->reads_since_edit = 0;
    buf->line_cache_dirty = true;
    buf->revision++;
    return delta;
}

MoriEditDelta buf_delete(MoriBuf *buf, size_t pos, size_t len) {
    if (pos >= buf->total_len || len == 0) {
        return (MoriEditDelta){ .pos = MORI_MIN(pos, buf->total_len), .old_len = 0, .new_len = 0 };
    }
    if (pos + len > buf->total_len) {
        len = buf->total_len - pos;
    }
    MoriEditDelta delta = { .pos = pos, .old_len = len, .new_len = 0 };

    size_t start_idx = 0, start_inner = 0;
    find_piece(buf, pos, &start_idx, &start_inner);

    size_t end_pos = pos + len;
    size_t end_idx = 0, end_inner = 0;
    bool end_found = find_piece(buf, end_pos, &end_idx, &end_inner);
    if (!end_found) {
        end_idx = buf->piece_count;
        end_inner = 0;
    }

    /* Case 1: deletion lies strictly within a single piece. */
    if (start_idx == end_idx) {
        MoriPiece orig_p = buf->pieces[start_idx];
        const char *pdata = piece_data(buf, &orig_p);
        size_t del_nl = count_newlines(pdata + start_inner, len);

        bool keep_left = start_inner > 0;
        bool keep_right = end_inner < orig_p.len;

        if (keep_left && keep_right) {
            pieces_reserve(buf, buf->piece_count + 1);
            size_t left_nl = count_newlines(pdata, start_inner);
            MoriPiece left = {
                .src = orig_p.src,
                .offset = orig_p.offset,
                .len = start_inner,
                .newlines = left_nl,
            };
            MoriPiece right = {
                .src = orig_p.src,
                .offset = orig_p.offset + end_inner,
                .len = orig_p.len - end_inner,
                .newlines = orig_p.newlines - left_nl - del_nl,
            };
            if (start_idx + 1 < buf->piece_count) {
                memmove(&buf->pieces[start_idx + 2], &buf->pieces[start_idx + 1],
                        (buf->piece_count - start_idx - 1) * sizeof(MoriPiece));
            }
            buf->pieces[start_idx] = left;
            buf->pieces[start_idx + 1] = right;
            buf->piece_count++;
        } else if (keep_left) {
            buf->pieces[start_idx].len = start_inner;
            buf->pieces[start_idx].newlines -= del_nl;
        } else if (keep_right) {
            buf->pieces[start_idx].offset += end_inner;
            buf->pieces[start_idx].len -= end_inner;
            buf->pieces[start_idx].newlines -= del_nl;
        } else {
            if (start_idx + 1 < buf->piece_count) {
                memmove(&buf->pieces[start_idx], &buf->pieces[start_idx + 1],
                        (buf->piece_count - start_idx - 1) * sizeof(MoriPiece));
            }
            buf->piece_count--;
        }

        buf->total_len -= len;
        buf->total_newlines -= del_nl;
        buf->piece_cache_dirty = true;
        buf->reads_since_edit = 0;
        buf->line_cache_dirty = true;
        buf->revision++;
        return delta;
    }

    /* Case 2: deletion spans multiple pieces. */
    size_t removed_nl = 0;

    /* Trim or drop start_idx */
    size_t erase_from = start_idx;
    if (start_inner > 0) {
        MoriPiece *sp = &buf->pieces[start_idx];
        const char *pdata = piece_data(buf, sp);
        size_t tail_nl = count_newlines(pdata + start_inner, sp->len - start_inner);
        sp->len = start_inner;
        sp->newlines -= tail_nl;
        removed_nl += tail_nl;
        erase_from = start_idx + 1;
    }

    /* Sum newlines in completely removed middle pieces [erase_from .. end_idx) */
    for (size_t i = erase_from; i < end_idx; i++) {
        removed_nl += buf->pieces[i].newlines;
    }

    /* Trim end_idx if end_inner > 0 */
    size_t erase_to = end_idx;
    if (end_idx < buf->piece_count && end_inner > 0) {
        MoriPiece *ep = &buf->pieces[end_idx];
        const char *pdata = piece_data(buf, ep);
        size_t head_nl = count_newlines(pdata, end_inner);
        ep->offset += end_inner;
        ep->len -= end_inner;
        ep->newlines -= head_nl;
        removed_nl += head_nl;
    }

    if (erase_to > erase_from) {
        size_t count = erase_to - erase_from;
        if (erase_to < buf->piece_count) {
            memmove(&buf->pieces[erase_from], &buf->pieces[erase_to],
                    (buf->piece_count - erase_to) * sizeof(MoriPiece));
        }
        buf->piece_count -= count;
    }

    buf->total_len -= len;
    buf->total_newlines -= removed_nl;
    buf->piece_cache_dirty = true;
    buf->reads_since_edit = 0;
    buf->line_cache_dirty = true;
    buf->revision++;
    return delta;
}

MoriEditDelta buf_replace(MoriBuf *buf, size_t pos, size_t del_len, const char *ins_data, size_t ins_len) {
    MoriEditDelta d1 = buf_delete(buf, pos, del_len);
    MoriEditDelta d2 = buf_insert(buf, d1.pos, ins_data, ins_len);
    return (MoriEditDelta){
        .pos = d1.pos,
        .old_len = d1.old_len,
        .new_len = d2.new_len,
    };
}

/* =========================================================================
 * Undo Tree
 * ========================================================================= */

void buf_commit(MoriBuf *buf, const void *meta, size_t meta_len) {
    buf->current_undo = undo_push_node(buf, buf->current_undo, meta, meta_len);
}

bool buf_undo(MoriBuf *buf, const uint8_t **out_meta, size_t *out_meta_len) {
    MoriUndoNode *cur = &buf->undo_nodes[buf->current_undo];
    if (cur->parent == UINT32_MAX) return false;
    uint32_t parent_id = cur->parent;
    /* Remember which child we came from so redo returns here by default. */
    MoriUndoNode *parent = &buf->undo_nodes[parent_id];
    for (uint32_t i = 0; i < parent->child_count; i++) {
        if (parent->children[i] == cur->id) {
            parent->active_child = i;
            break;
        }
    }
    undo_restore_node(buf, parent_id, out_meta, out_meta_len);
    return true;
}

bool buf_redo(MoriBuf *buf, const uint8_t **out_meta, size_t *out_meta_len) {
    MoriUndoNode *cur = &buf->undo_nodes[buf->current_undo];
    if (cur->child_count == 0) return false;
    uint32_t child_id = cur->children[cur->active_child];
    undo_restore_node(buf, child_id, out_meta, out_meta_len);
    return true;
}

bool buf_redo_branch(MoriBuf *buf, uint32_t branch_idx, const uint8_t **out_meta, size_t *out_meta_len) {
    MoriUndoNode *cur = &buf->undo_nodes[buf->current_undo];
    if (branch_idx >= cur->child_count) return false;
    cur->active_child = branch_idx;
    undo_restore_node(buf, cur->children[branch_idx], out_meta, out_meta_len);
    return true;
}

uint32_t buf_redo_branch_count(const MoriBuf *buf) {
    return buf->undo_nodes[buf->current_undo].child_count;
}

void buf_mark_saved(MoriBuf *buf) {
    buf->saved_undo = buf->current_undo;
}

bool buf_is_dirty(const MoriBuf *buf) {
    if (buf->current_undo != buf->saved_undo) return true;
    /* Also check if uncommitted edits exist since current_undo snapshot. */
    const MoriUndoNode *node = &buf->undo_nodes[buf->current_undo];
    if (node->total_len != buf->total_len || node->piece_count != buf->piece_count) {
        return true;
    }
    if (buf->piece_count > 0 &&
        memcmp(node->pieces, buf->pieces, buf->piece_count * sizeof(MoriPiece)) != 0) {
        return true;
    }
    return false;
}

/* =========================================================================
 * Queries & Reading
 * ========================================================================= */

size_t buf_len(const MoriBuf *buf) {
    return buf->total_len;
}

size_t buf_line_count(const MoriBuf *buf) {
    return buf->total_newlines + 1;
}

size_t buf_line_start(MoriBuf *buf, size_t line) {
    rebuild_line_cache(buf);
    if (line >= buf->line_starts_count) return buf->total_len;
    return buf->line_starts[line];
}

size_t buf_line_end_with_nl(MoriBuf *buf, size_t line) {
    rebuild_line_cache(buf);
    if (line + 1 < buf->line_starts_count) {
        return buf->line_starts[line + 1];
    }
    return buf->total_len;
}

size_t buf_line_end(MoriBuf *buf, size_t line) {
    size_t start = buf_line_start(buf, line);
    size_t end = buf_line_end_with_nl(buf, line);
    if (end > start && buf_byte_at(buf, end - 1) == '\n') {
        end--;
        if (end > start && buf_byte_at(buf, end - 1) == '\r') {
            end--;
        }
    }
    return end;
}

void buf_byte_to_line_col(MoriBuf *buf, size_t byte_off, size_t *out_line, size_t *out_col_bytes) {
    rebuild_line_cache(buf);
    if (byte_off > buf->total_len) byte_off = buf->total_len;

    /* Upper-bound binary search on line_starts[]. */
    size_t lo = 0;
    size_t hi = buf->line_starts_count;
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (buf->line_starts[mid] <= byte_off) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    if (out_line) *out_line = lo;
    if (out_col_bytes) *out_col_bytes = byte_off - buf->line_starts[lo];
}

size_t buf_read_range(const MoriBuf *buf, size_t start, size_t len, char *out) {
    if (start >= buf->total_len || len == 0) return 0;
    if (start + len > buf->total_len) len = buf->total_len - start;

    size_t idx = 0, inner = 0;
    if (!find_piece(buf, start, &idx, &inner)) return 0;

    size_t copied = 0;
    while (copied < len && idx < buf->piece_count) {
        const MoriPiece *p = &buf->pieces[idx];
        size_t avail = p->len - inner;
        size_t take = MORI_MIN(avail, len - copied);
        memcpy(out + copied, piece_data(buf, p) + inner, take);
        copied += take;
        idx++;
        inner = 0;
    }
    return copied;
}

void buf_read_range_sb(const MoriBuf *buf, size_t start, size_t len, StrBuf *out) {
    sb_clear(out);
    if (start >= buf->total_len || len == 0) return;
    if (start + len > buf->total_len) len = buf->total_len - start;
    sb_reserve(out, len);
    size_t n = buf_read_range(buf, start, len, out->data);
    out->len = n;
    out->data[n] = '\0';
}

void buf_get_line(MoriBuf *buf, size_t line, StrBuf *out) {
    size_t start = buf_line_start(buf, line);
    size_t end = buf_line_end(buf, line);
    buf_read_range_sb(buf, start, end - start, out);
}

void buf_to_strbuf(const MoriBuf *buf, StrBuf *out) {
    buf_read_range_sb(buf, 0, buf->total_len, out);
}

int buf_byte_at(const MoriBuf *buf, size_t pos) {
    if (pos >= buf->total_len) return -1;
    size_t idx = 0, inner = 0;
    if (!find_piece(buf, pos, &idx, &inner)) return -1;
    return (unsigned char)piece_data(buf, &buf->pieces[idx])[inner];
}

/* =========================================================================
 * Piece-Boundary-Safe Grapheme Navigation
 * ========================================================================= */

size_t buf_next_grapheme(const MoriBuf *buf, size_t pos) {
    if (pos >= buf->total_len) return buf->total_len;
    /* ASCII fast-path: non-CR ASCII followed by ASCII (or EOF) is always a 1-byte grapheme. */
    char pair[2];
    size_t pn = buf_read_range(buf, pos, 2, pair);
    if (pn >= 1 && (unsigned char)pair[0] < 0x80 && pair[0] != '\r') {
        if (pn == 1 || (unsigned char)pair[1] < 0x80) {
            return pos + 1;
        }
    }
    char window[256];
    size_t n = buf_read_range(buf, pos, sizeof(window), window);
    size_t step = mori_utf8_next_grapheme(window, n, 0);
    return pos + step;
}

size_t buf_prev_grapheme(const MoriBuf *buf, size_t pos) {
    if (pos == 0) return 0;
    if (pos > buf->total_len) pos = buf->total_len;
    /* ASCII fast-path: prev byte is ASCII and not '\n' after '\r'. */
    if (pos >= 2) {
        char pair[2];
        if (buf_read_range(buf, pos - 2, 2, pair) == 2 &&
            (unsigned char)pair[1] < 0x80 &&
            !(pair[0] == '\r' && pair[1] == '\n') &&
            (unsigned char)pair[0] < 0x80) {
            return pos - 1;
        }
    } else if (pos == 1) {
        int b = buf_byte_at(buf, 0);
        if (b >= 0 && b < 0x80) return 0;
    }
    size_t win_start = pos > 256 ? pos - 256 : 0;
    char window[256];
    size_t n = buf_read_range(buf, win_start, pos - win_start, window);
    /* Advance win_start past leading UTF-8 continuation bytes only if we sliced mid-char. */
    size_t skip = 0;
    if (win_start > 0) {
        while (skip < n && ((unsigned char)window[skip] & 0xC0) == 0x80) {
            skip++;
        }
        if (skip >= n) return pos - 1;
    }
    size_t rel_prev = mori_utf8_prev_grapheme(window + skip, n - skip, n - skip);
    size_t res = win_start + skip + rel_prev;
    return res < pos ? res : (pos - 1);
}

size_t buf_floor_grapheme(const MoriBuf *buf, size_t pos) {
    if (pos >= buf->total_len) return buf->total_len;
    if (pos == 0) return 0;
    /* ASCII fast-path: any ASCII byte other than '\n' (which may follow '\r') starts its own grapheme. */
    int b = buf_byte_at(buf, pos);
    if (b >= 0 && b < 0x80 && b != '\n') return pos;
    size_t prev = buf_prev_grapheme(buf, pos);
    size_t next = buf_next_grapheme(buf, prev);
    if (next == pos) return pos;
    return prev;
}
