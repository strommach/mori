#ifndef MORI_KEYMAP_H
#define MORI_KEYMAP_H

#include "base.h"
#include "tty.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct MoriKeyNode MoriKeyNode;

struct MoriKeyNode {
    MoriKey key;
    char *label;            /* Human-readable hint shown in which-key popup */
    char *action;           /* Named action for leaf nodes (NULL for pure prefixes) */
    MoriKeyNode **children;
    size_t child_count;
    size_t child_cap;
};

typedef struct {
    MoriKeyNode *root;
} MoriKeymap;

/* Key spec parsing & display formatting (e.g. "<space>", "<C-r>", "<A-k>", "g") */
bool keymap_parse_key(Str8 spec, MoriKey *out_key);
void keymap_format_key(MoriKey key, StrBuf *out);
bool keymap_key_eq(MoriKey a, MoriKey b);

/* Lifecycle */
void keymap_init(MoriKeymap *km);
void keymap_free(MoriKeymap *km);

/*
 * Bind a space-separated key sequence (e.g. "g h", "<space> w v", "<A-k>")
 * to a named action and human-readable label.
 * Returns false if any key spec in `seq` is invalid.
 */
bool keymap_bind(MoriKeymap *km, const char *seq, const char *action, const char *label);

/* Set a group title on a prefix node (e.g. "g" -> "goto", "<space>" -> "space"). */
bool keymap_set_group(MoriKeymap *km, const char *seq, const char *label);

/* Step one key down from `node` (pass km->root at start of sequence). */
const MoriKeyNode *keymap_step(const MoriKeyNode *node, MoriKey key);

/* Populate default Kakoune x Helix keybindings for Normal/Select modes. */
void keymap_load_defaults(MoriKeymap *km);

#endif /* MORI_KEYMAP_H */
