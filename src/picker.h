#ifndef MORI_PICKER_H
#define MORI_PICKER_H

#include "base.h"
#include "render.h"
#include "theme.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_PICKER_NONE = 0,
    MORI_PICKER_BUFFERS,
    MORI_PICKER_FILES,
} MoriPickerKind;

typedef struct {
    char *label;    /* Primary searchable text (e.g. relative file path or buffer name) */
    char *badge;    /* Optional right-aligned tag (e.g. "[+] [*]" or "[RO]") */
    uint32_t id;    /* Buffer ID when kind == MORI_PICKER_BUFFERS */
} MoriPickerItem;

typedef struct {
    size_t item_idx;
    int32_t score;
} MoriPickerMatch;

typedef struct {
    MoriPickerKind kind;
    char *title;
    StrBuf query;

    MoriPickerItem *items;
    size_t item_count;
    size_t item_cap;

    MoriPickerMatch *matches;
    size_t match_count;
    size_t match_cap;

    size_t selected;
    size_t scroll;
} MoriPicker;

/*
 * Fast fzf-style subsequence fuzzy matcher.
 * Returns true if every char in `query` matches `text` in order (case-insensitive),
 * writing a higher-is-better score to `*out_score`.
 * Optionally records matched byte offsets in `out_positions[0..max_pos)`.
 */
bool fuzzy_match(Str8 query, Str8 text, int32_t *out_score,
                 size_t *out_positions, size_t max_pos, size_t *out_pos_count);

/* Picker lifecycle */
void picker_init(MoriPicker *p);
void picker_free(MoriPicker *p);
void picker_clear(MoriPicker *p);
void picker_open(MoriPicker *p, MoriPickerKind kind, const char *title);
void picker_add_item(MoriPicker *p, const char *label, const char *badge, uint32_t id);
void picker_refilter(MoriPicker *p);
void picker_move(MoriPicker *p, int delta);
const MoriPickerItem *picker_selected_item(const MoriPicker *p);

/* Populate file picker from `root_dir` (uses git ls-files when available, else POSIX walk). */
void picker_populate_files(MoriPicker *p, const char *root_dir, size_t max_files);

/* Render floating picker overlay onto `grid` using active theme. */
void picker_render(const MoriPicker *p, MoriGrid *grid,
                   const MoriTheme *th, bool high_contrast);

#endif /* MORI_PICKER_H */
