#ifndef MORI_SYNTAX_H
#define MORI_SYNTAX_H

#include "base.h"
#include "buf.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MORI_TOK_NORMAL = 0,
    MORI_TOK_COMMENT,
    MORI_TOK_STRING,
    MORI_TOK_NUMBER,
    MORI_TOK_KEYWORD,
    MORI_TOK_TYPE,
    MORI_TOK_CONSTANT,
    MORI_TOK_FUNCTION,
    MORI_TOK_PREPROC,
    MORI_TOK_OPERATOR,
    MORI_TOK_COUNT,
} MoriTokKind;

typedef enum {
    MORI_LEX_NORMAL = 0,
    MORI_LEX_BLOCK_COMMENT,
    MORI_LEX_TRIPLE_DQUOTE,
    MORI_LEX_TRIPLE_SQUOTE,
    MORI_LEX_BACKTICK_STR,
} MoriLexState;

typedef struct {
    char *key;
    uint8_t value; /* MoriTokKind */
} MoriKwEntry;

typedef struct {
    char *name;
    char **extensions;
    size_t ext_count;

    char line_comment[8];
    char block_start[8];
    char block_end[8];

    bool has_preproc_hash;
    bool has_at_builtins;
    bool has_triple_quotes;
    bool has_backtick_strings;
    bool has_single_quote_strings;
    bool is_markdown;
    bool is_toml;

    MoriKwEntry *kw_map; /* stb_ds string hash map */
} MoriSyntaxDef;

typedef struct {
    MoriSyntaxDef **defs;
    size_t count;
    size_t cap;
} MoriSyntaxRegistry;

typedef struct {
    uint64_t cached_rev;
    const MoriSyntaxDef *cached_def;
    uint8_t *end_states;
    size_t state_count;
    size_t state_cap;
} MoriSyntaxCache;

/* Registry lifecycle & lookup */
void syntax_registry_init(MoriSyntaxRegistry *reg);
void syntax_registry_free(MoriSyntaxRegistry *reg);
void syntax_registry_load_builtins(MoriSyntaxRegistry *reg);
bool syntax_registry_load_toml(MoriSyntaxRegistry *reg, const char *toml_text, size_t len, StrBuf *err_out);
bool syntax_registry_load_file(MoriSyntaxRegistry *reg, const char *path, StrBuf *err_out);

const MoriSyntaxDef *syntax_find_by_name(const MoriSyntaxRegistry *reg, Str8 name);
const MoriSyntaxDef *syntax_detect_for_path(const MoriSyntaxRegistry *reg, const char *path);

/* Line-state cache per buffer */
void syntax_cache_init(MoriSyntaxCache *cache);
void syntax_cache_free(MoriSyntaxCache *cache);
void syntax_cache_invalidate(MoriSyntaxCache *cache);

/* Ensure line start-state is computed up through `target_line` and return start state for `target_line`. */
uint8_t syntax_state_for_line(MoriSyntaxCache *cache, MoriBuf *buf,
                              const MoriSyntaxDef *def, size_t target_line);

/*
 * Tokenize a single line `line[0..line.len)` starting in `start_state`.
 * If `out_toks != NULL`, writes `line.len` bytes of MoriTokKind.
 * Returns the ending MoriLexState to feed into the next line.
 */
uint8_t syntax_tokenize_line(const MoriSyntaxDef *def, Str8 line,
                             uint8_t start_state, uint8_t *out_toks);

#endif /* MORI_SYNTAX_H */
