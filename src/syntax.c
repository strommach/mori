#include "syntax.h"

#include "stb_ds.h"
#include "tomlc17.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_cstr(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = mori_xmalloc(n + 1);
    memcpy(copy, s, n + 1);
    return copy;
}

static void copy_small(char dst[8], const char *src) {
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, 8, "%s", src);
}

static MoriSyntaxDef *def_new(const char *name) {
    MoriSyntaxDef *d = mori_xcalloc(1, sizeof(MoriSyntaxDef));
    d->name = dup_cstr(name);
    sh_new_arena(d->kw_map);
    return d;
}

static void def_free(MoriSyntaxDef *d) {
    if (!d) return;
    free(d->name);
    for (size_t i = 0; i < d->ext_count; i++) free(d->extensions[i]);
    free(d->extensions);
    shfree(d->kw_map);
    free(d);
}

static void def_add_ext(MoriSyntaxDef *d, const char *ext) {
    d->extensions = mori_xrealloc(d->extensions, (d->ext_count + 1) * sizeof(char *));
    d->extensions[d->ext_count++] = dup_cstr(ext);
}

static void def_add_words(MoriSyntaxDef *d, const char *const *words, MoriTokKind kind) {
    for (size_t i = 0; words && words[i]; i++) {
        shput(d->kw_map, (char *)words[i], (uint8_t)kind);
    }
}

static void registry_add(MoriSyntaxRegistry *reg, MoriSyntaxDef *def) {
    /* Replace existing grammar with same name if reloaded */
    for (size_t i = 0; i < reg->count; i++) {
        if (strcmp(reg->defs[i]->name, def->name) == 0) {
            def_free(reg->defs[i]);
            reg->defs[i] = def;
            return;
        }
    }
    if (reg->count == reg->cap) {
        size_t cap = reg->cap ? reg->cap * 2 : 16;
        reg->defs = mori_xrealloc(reg->defs, cap * sizeof(MoriSyntaxDef *));
        reg->cap = cap;
    }
    reg->defs[reg->count++] = def;
}

/* =========================================================================
 * Built-in Pragmatic Language Grammars
 * ========================================================================= */

void syntax_registry_init(MoriSyntaxRegistry *reg) {
    memset(reg, 0, sizeof(*reg));
}

void syntax_registry_free(MoriSyntaxRegistry *reg) {
    for (size_t i = 0; i < reg->count; i++) {
        def_free(reg->defs[i]);
    }
    free(reg->defs);
    memset(reg, 0, sizeof(*reg));
}

void syntax_registry_load_builtins(MoriSyntaxRegistry *reg) {
    /* C / C++ */
    {
        MoriSyntaxDef *d = def_new("c");
        def_add_ext(d, ".c"); def_add_ext(d, ".h");
        def_add_ext(d, ".cc"); def_add_ext(d, ".cpp"); def_add_ext(d, ".hpp");
        copy_small(d->line_comment, "//");
        copy_small(d->block_start, "/*");
        copy_small(d->block_end, "*/");
        d->has_preproc_hash = true;
        d->has_single_quote_strings = true;
        static const char *const kw[] = {
            "auto","break","case","const","continue","default","do","else","enum","extern",
            "for","goto","if","inline","register","restrict","return","sizeof","static",
            "struct","switch","typedef","union","volatile","while","_Alignas","_Alignof",
            "class","namespace","template","typename","public","private","protected","virtual",
            "override","using","new","delete","try","catch","throw","constexpr","nullptr",NULL
        };
        static const char *const ty[] = {
            "void","char","short","int","long","float","double","signed","unsigned","bool",
            "size_t","ssize_t","ptrdiff_t","intptr_t","uintptr_t",
            "int8_t","int16_t","int32_t","int64_t","uint8_t","uint16_t","uint32_t","uint64_t",
            "FILE","DIR","Str8","StrBuf",NULL
        };
        static const char *const cn[] = { "true","false","NULL","EOF","stdin","stdout","stderr",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, ty, MORI_TOK_TYPE);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* Zig */
    {
        MoriSyntaxDef *d = def_new("zig");
        def_add_ext(d, ".zig"); def_add_ext(d, ".zon");
        copy_small(d->line_comment, "//");
        d->has_at_builtins = true;
        d->has_single_quote_strings = true;
        static const char *const kw[] = {
            "addrspace","align","allowzero","and","anyframe","asm","async","await","break",
            "catch","comptime","const","continue","defer","else","enum","errdefer","error",
            "export","extern","fn","for","if","inline","linksection","noalias","noinline",
            "nosuspend","opaque","or","orelse","packed","pub","resume","return","struct",
            "suspend","switch","test","threadlocal","try","union","unreachable","var","volatile","while",NULL
        };
        static const char *const ty[] = {
            "void","bool","noreturn","type","anyerror","anytype","anyopaque",
            "u8","u16","u32","u64","u128","usize","i8","i16","i32","i64","i128","isize",
            "f16","f32","f64","f128","c_int","c_uint","c_char",NULL
        };
        static const char *const cn[] = { "true","false","null","undefined",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, ty, MORI_TOK_TYPE);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* Rust */
    {
        MoriSyntaxDef *d = def_new("rust");
        def_add_ext(d, ".rs");
        copy_small(d->line_comment, "//");
        copy_small(d->block_start, "/*");
        copy_small(d->block_end, "*/");
        static const char *const kw[] = {
            "as","async","await","break","const","continue","crate","dyn","else","enum","extern",
            "fn","for","if","impl","in","let","loop","match","mod","move","mut","pub","ref",
            "return","self","Self","static","struct","super","trait","type","unsafe","use","where","while",NULL
        };
        static const char *const ty[] = {
            "bool","char","str","u8","u16","u32","u64","u128","usize","i8","i16","i32","i64","i128","isize",
            "f32","f64","String","Vec","Option","Result","Box","Arc","Rc","HashMap",NULL
        };
        static const char *const cn[] = { "true","false","Some","None","Ok","Err",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, ty, MORI_TOK_TYPE);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* Python */
    {
        MoriSyntaxDef *d = def_new("python");
        def_add_ext(d, ".py"); def_add_ext(d, ".pyi");
        copy_small(d->line_comment, "#");
        d->has_triple_quotes = true;
        d->has_single_quote_strings = true;
        static const char *const kw[] = {
            "and","as","assert","async","await","break","class","continue","def","del","elif",
            "else","except","finally","for","from","global","if","import","in","is","lambda",
            "match","case","nonlocal","not","or","pass","raise","return","try","while","with","yield",NULL
        };
        static const char *const ty[] = {
            "int","float","str","bytes","bool","list","dict","set","tuple","object","type","Any",NULL
        };
        static const char *const cn[] = { "True","False","None","self",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, ty, MORI_TOK_TYPE);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* Go */
    {
        MoriSyntaxDef *d = def_new("go");
        def_add_ext(d, ".go");
        copy_small(d->line_comment, "//");
        copy_small(d->block_start, "/*");
        copy_small(d->block_end, "*/");
        d->has_backtick_strings = true;
        d->has_single_quote_strings = true;
        static const char *const kw[] = {
            "break","case","chan","const","continue","default","defer","else","fallthrough",
            "for","func","go","goto","if","import","interface","map","package","range",
            "return","select","struct","switch","type","var",NULL
        };
        static const char *const ty[] = {
            "bool","byte","rune","string","error","any","int","int8","int16","int32","int64",
            "uint","uint8","uint16","uint32","uint64","uintptr","float32","float64",NULL
        };
        static const char *const cn[] = { "true","false","nil","iota",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, ty, MORI_TOK_TYPE);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* JavaScript / TypeScript */
    {
        MoriSyntaxDef *d = def_new("javascript");
        def_add_ext(d, ".js"); def_add_ext(d, ".mjs"); def_add_ext(d, ".cjs");
        def_add_ext(d, ".ts"); def_add_ext(d, ".tsx"); def_add_ext(d, ".jsx");
        copy_small(d->line_comment, "//");
        copy_small(d->block_start, "/*");
        copy_small(d->block_end, "*/");
        d->has_backtick_strings = true;
        d->has_single_quote_strings = true;
        static const char *const kw[] = {
            "async","await","break","case","catch","class","const","continue","debugger","default",
            "delete","do","else","enum","export","extends","finally","for","from","function","if",
            "implements","import","in","instanceof","interface","let","new","of","private","protected",
            "public","readonly","return","static","super","switch","this","throw","try","type",
            "typeof","var","void","while","yield",NULL
        };
        static const char *const ty[] = {
            "string","number","boolean","any","unknown","never","object","symbol","bigint",
            "Array","Promise","Record","Map","Set","Date","Error",NULL
        };
        static const char *const cn[] = { "true","false","null","undefined","NaN","Infinity",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, ty, MORI_TOK_TYPE);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* Shell */
    {
        MoriSyntaxDef *d = def_new("shell");
        def_add_ext(d, ".sh"); def_add_ext(d, ".bash"); def_add_ext(d, ".zsh");
        copy_small(d->line_comment, "#");
        d->has_single_quote_strings = true;
        static const char *const kw[] = {
            "if","then","else","elif","fi","for","in","do","done","while","until","case","esac",
            "function","return","local","export","unset","readonly","set","shift","break","continue",NULL
        };
        static const char *const cn[] = { "true","false",NULL };
        def_add_words(d, kw, MORI_TOK_KEYWORD);
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* JSON */
    {
        MoriSyntaxDef *d = def_new("json");
        def_add_ext(d, ".json"); def_add_ext(d, ".jsonc");
        copy_small(d->line_comment, "//");
        static const char *const cn[] = { "true","false","null",NULL };
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* TOML */
    {
        MoriSyntaxDef *d = def_new("toml");
        def_add_ext(d, ".toml");
        copy_small(d->line_comment, "#");
        d->has_triple_quotes = true;
        d->has_single_quote_strings = true;
        d->is_toml = true;
        static const char *const cn[] = { "true","false",NULL };
        def_add_words(d, cn, MORI_TOK_CONSTANT);
        registry_add(reg, d);
    }

    /* Markdown */
    {
        MoriSyntaxDef *d = def_new("markdown");
        def_add_ext(d, ".md"); def_add_ext(d, ".markdown");
        d->is_markdown = true;
        d->has_backtick_strings = true;
        registry_add(reg, d);
    }
}

/* =========================================================================
 * Custom TOML Grammar Loader
 * ========================================================================= */

static void load_toml_word_array(MoriSyntaxDef *d, toml_datum_t tab, const char *key, MoriTokKind kind) {
    toml_datum_t arr = toml_seek(tab, key);
    if (arr.type != TOML_ARRAY) return;
    for (int i = 0; i < arr.u.arr.size; i++) {
        toml_datum_t el = arr.u.arr.elem[i];
        if (el.type == TOML_STRING && el.u.s) {
            shput(d->kw_map, (char *)el.u.s, (uint8_t)kind);
        }
    }
}

bool syntax_registry_load_toml(MoriSyntaxRegistry *reg, const char *toml_text, size_t len, StrBuf *err_out) {
    toml_result_t r = toml_parse(toml_text, (int)len);
    if (!r.ok) {
        if (err_out) sb_push_fmt(err_out, "syntax toml parse error: %s", r.errmsg);
        toml_free(r);
        return false;
    }

    toml_datum_t name = toml_seek(r.toptab, "name");
    if (name.type != TOML_STRING || !name.u.s || !name.u.s[0]) {
        if (err_out) sb_push_cstr(err_out, "syntax toml missing required 'name'");
        toml_free(r);
        return false;
    }

    MoriSyntaxDef *d = def_new(name.u.s);
    toml_datum_t exts = toml_seek(r.toptab, "extensions");
    if (exts.type == TOML_ARRAY) {
        for (int i = 0; i < exts.u.arr.size; i++) {
            toml_datum_t el = exts.u.arr.elem[i];
            if (el.type == TOML_STRING && el.u.s) def_add_ext(d, el.u.s);
        }
    }

    toml_datum_t lc = toml_seek(r.toptab, "line_comment");
    if (lc.type == TOML_STRING && lc.u.s) copy_small(d->line_comment, lc.u.s);

    toml_datum_t bs = toml_seek(r.toptab, "block_comment_start");
    toml_datum_t be = toml_seek(r.toptab, "block_comment_end");
    if (bs.type == TOML_STRING && bs.u.s) copy_small(d->block_start, bs.u.s);
    if (be.type == TOML_STRING && be.u.s) copy_small(d->block_end, be.u.s);

    toml_datum_t sq = toml_seek(r.toptab, "single_quote_strings");
    d->has_single_quote_strings = (sq.type == TOML_BOOLEAN) ? sq.u.boolean : true;
    toml_datum_t tq = toml_seek(r.toptab, "triple_quotes");
    if (tq.type == TOML_BOOLEAN) d->has_triple_quotes = tq.u.boolean;
    toml_datum_t bt = toml_seek(r.toptab, "backtick_strings");
    if (bt.type == TOML_BOOLEAN) d->has_backtick_strings = bt.u.boolean;
    toml_datum_t pp = toml_seek(r.toptab, "preproc_hash");
    if (pp.type == TOML_BOOLEAN) d->has_preproc_hash = pp.u.boolean;

    load_toml_word_array(d, r.toptab, "keywords", MORI_TOK_KEYWORD);
    load_toml_word_array(d, r.toptab, "types", MORI_TOK_TYPE);
    load_toml_word_array(d, r.toptab, "constants", MORI_TOK_CONSTANT);

    registry_add(reg, d);
    toml_free(r);
    return true;
}

bool syntax_registry_load_file(MoriSyntaxRegistry *reg, const char *path, StrBuf *err_out) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    StrBuf sb;
    sb_init(&sb);
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        sb_push_bytes(&sb, chunk, n);
    }
    fclose(fp);
    bool ok = syntax_registry_load_toml(reg, sb_cstr(&sb), sb.len, err_out);
    sb_free(&sb);
    return ok;
}

const MoriSyntaxDef *syntax_find_by_name(const MoriSyntaxRegistry *reg, Str8 name) {
    if (!reg || name.len == 0) return NULL;
    for (size_t i = 0; i < reg->count; i++) {
        if (str8_eq(str8_from_cstr(reg->defs[i]->name), name)) {
            return reg->defs[i];
        }
    }
    return NULL;
}

const MoriSyntaxDef *syntax_detect_for_path(const MoriSyntaxRegistry *reg, const char *path) {
    if (!reg || !path || !path[0]) return NULL;
    Str8 p = str8_from_cstr(path);
    for (size_t i = 0; i < reg->count; i++) {
        const MoriSyntaxDef *d = reg->defs[i];
        for (size_t j = 0; j < d->ext_count; j++) {
            if (str8_ends_with(p, str8_from_cstr(d->extensions[j]))) {
                return d;
            }
        }
    }
    return NULL;
}

/* =========================================================================
 * Fast Line-State Tokenizer (Viewport-Only)
 * ========================================================================= */

static void fill_tok(uint8_t *out, size_t start, size_t end, MoriTokKind kind) {
    if (!out || end <= start) return;
    memset(out + start, (int)kind, end - start);
}

static bool match_at(Str8 s, size_t pos, const char *pat) {
    size_t plen = strlen(pat);
    if (plen == 0 || pos + plen > s.len) return false;
    return memcmp(s.data + pos, pat, plen) == 0;
}

static bool is_ident_start(unsigned char c) {
    return isalpha(c) || c == '_';
}

static bool is_ident_cont(unsigned char c) {
    return isalnum(c) || c == '_';
}

uint8_t syntax_tokenize_line(const MoriSyntaxDef *def, Str8 line,
                             uint8_t start_state, uint8_t *out_toks) {
    if (out_toks && line.len > 0) {
        memset(out_toks, MORI_TOK_NORMAL, line.len);
    }
    if (!def || line.len == 0) return start_state;

    size_t i = 0;
    uint8_t state = start_state;

    /* Markdown fast-path */
    if (def->is_markdown) {
        size_t first = 0;
        while (first < line.len && (line.data[first] == ' ' || line.data[first] == '\t')) first++;
        if (match_at(line, first, "```")) {
            fill_tok(out_toks, 0, line.len, MORI_TOK_COMMENT);
            return (state == MORI_LEX_BACKTICK_STR) ? MORI_LEX_NORMAL : MORI_LEX_BACKTICK_STR;
        }
        if (state == MORI_LEX_BACKTICK_STR) {
            fill_tok(out_toks, 0, line.len, MORI_TOK_STRING);
            return MORI_LEX_BACKTICK_STR;
        }
        if (first < line.len && line.data[first] == '#') {
            fill_tok(out_toks, 0, line.len, MORI_TOK_PREPROC);
            return MORI_LEX_NORMAL;
        }
        if (first < line.len && line.data[first] == '>') {
            fill_tok(out_toks, 0, line.len, MORI_TOK_COMMENT);
            return MORI_LEX_NORMAL;
        }
        while (i < line.len) {
            if (line.data[i] == '`') {
                size_t s = i++;
                while (i < line.len && line.data[i] != '`') i++;
                if (i < line.len) i++;
                fill_tok(out_toks, s, i, MORI_TOK_STRING);
            } else if (match_at(line, i, "**")) {
                size_t s = i;
                i += 2;
                while (i + 1 < line.len && !match_at(line, i, "**")) i++;
                if (i + 1 < line.len) i += 2;
                fill_tok(out_toks, s, i, MORI_TOK_KEYWORD);
            } else if (line.data[i] == '[') {
                size_t s = i++;
                while (i < line.len && line.data[i] != ']') i++;
                if (i < line.len) i++;
                fill_tok(out_toks, s, i, MORI_TOK_FUNCTION);
            } else {
                i++;
            }
        }
        return MORI_LEX_NORMAL;
    }

    /* C/C++ preprocessor lines (`#include`, `#define`, etc.) */
    if (state == MORI_LEX_NORMAL && def->has_preproc_hash) {
        size_t first = 0;
        while (first < line.len && (line.data[first] == ' ' || line.data[first] == '\t')) first++;
        if (first < line.len && line.data[first] == '#') {
            /* Highlight `#directive` as PREPROC, strings/comments on same line still highlighted! */
            size_t end = first + 1;
            while (end < line.len && (line.data[end] == ' ' || line.data[end] == '\t')) end++;
            while (end < line.len && is_ident_cont((unsigned char)line.data[end])) end++;
            fill_tok(out_toks, first, end, MORI_TOK_PREPROC);
            i = end;
        }
    }

    /* TOML section headers `[table]` */
    if (state == MORI_LEX_NORMAL && def->is_toml) {
        size_t first = 0;
        while (first < line.len && (line.data[first] == ' ' || line.data[first] == '\t')) first++;
        if (first < line.len && line.data[first] == '[') {
            size_t end = first + 1;
            while (end < line.len && line.data[end] != ']') end++;
            if (end < line.len) end++;
            if (end < line.len && line.data[end] == ']') end++;
            fill_tok(out_toks, first, end, MORI_TOK_PREPROC);
            i = end;
        }
    }

    size_t bstart_len = strlen(def->block_start);
    size_t bend_len = strlen(def->block_end);

    while (i < line.len) {
        /* Continue multiline block comment */
        if (state == MORI_LEX_BLOCK_COMMENT) {
            size_t s = i;
            bool closed = false;
            while (i < line.len) {
                if (bend_len > 0 && match_at(line, i, def->block_end)) {
                    i += bend_len;
                    closed = true;
                    break;
                }
                i++;
            }
            fill_tok(out_toks, s, i, MORI_TOK_COMMENT);
            if (closed) state = MORI_LEX_NORMAL;
            continue;
        }

        /* Continue multiline triple-quoted or backtick string */
        if (state == MORI_LEX_TRIPLE_DQUOTE || state == MORI_LEX_TRIPLE_SQUOTE ||
            state == MORI_LEX_BACKTICK_STR) {
            const char *closer = (state == MORI_LEX_TRIPLE_DQUOTE) ? "\"\"\""
                               : (state == MORI_LEX_TRIPLE_SQUOTE) ? "'''" : "`";
            size_t clen = strlen(closer);
            size_t s = i;
            bool closed = false;
            while (i < line.len) {
                if (line.data[i] == '\\' && i + 1 < line.len) { i += 2; continue; }
                if (match_at(line, i, closer)) {
                    i += clen;
                    closed = true;
                    break;
                }
                i++;
            }
            fill_tok(out_toks, s, i, MORI_TOK_STRING);
            if (closed) state = MORI_LEX_NORMAL;
            continue;
        }

        /* Line comment */
        if (def->line_comment[0] && match_at(line, i, def->line_comment)) {
            fill_tok(out_toks, i, line.len, MORI_TOK_COMMENT);
            break;
        }

        /* Block comment start */
        if (bstart_len > 0 && match_at(line, i, def->block_start)) {
            size_t s = i;
            i += bstart_len;
            state = MORI_LEX_BLOCK_COMMENT;
            fill_tok(out_toks, s, i, MORI_TOK_COMMENT);
            continue;
        }

        /* Triple-quoted strings */
        if (def->has_triple_quotes && match_at(line, i, "\"\"\"")) {
            size_t s = i;
            i += 3;
            state = MORI_LEX_TRIPLE_DQUOTE;
            fill_tok(out_toks, s, i, MORI_TOK_STRING);
            continue;
        }
        if (def->has_triple_quotes && match_at(line, i, "'''")) {
            size_t s = i;
            i += 3;
            state = MORI_LEX_TRIPLE_SQUOTE;
            fill_tok(out_toks, s, i, MORI_TOK_STRING);
            continue;
        }

        /* Backtick multiline strings */
        if (def->has_backtick_strings && line.data[i] == '`') {
            size_t s = i++;
            state = MORI_LEX_BACKTICK_STR;
            fill_tok(out_toks, s, i, MORI_TOK_STRING);
            continue;
        }

        /* Double / single quoted strings */
        if (line.data[i] == '"' || (def->has_single_quote_strings && line.data[i] == '\'')) {
            char q = line.data[i];
            size_t s = i++;
            while (i < line.len) {
                if (line.data[i] == '\\' && i + 1 < line.len) { i += 2; continue; }
                if (line.data[i] == q) { i++; break; }
                i++;
            }
            fill_tok(out_toks, s, i, MORI_TOK_STRING);
            continue;
        }

        /* Zig @builtins */
        if (def->has_at_builtins && line.data[i] == '@' &&
            i + 1 < line.len && is_ident_start((unsigned char)line.data[i + 1])) {
            size_t s = i++;
            while (i < line.len && is_ident_cont((unsigned char)line.data[i])) i++;
            fill_tok(out_toks, s, i, MORI_TOK_PREPROC);
            continue;
        }

        /* Numbers (decimal, hex 0x, bin 0b, floats) */
        unsigned char c = (unsigned char)line.data[i];
        if (isdigit(c) && (i == 0 || !is_ident_cont((unsigned char)line.data[i - 1]))) {
            size_t s = i++;
            while (i < line.len) {
                unsigned char nc = (unsigned char)line.data[i];
                if (isalnum(nc) || nc == '_' || nc == '.') i++;
                else break;
            }
            fill_tok(out_toks, s, i, MORI_TOK_NUMBER);
            continue;
        }

        /* Identifiers, keywords, types, constants, functions */
        if (is_ident_start(c)) {
            size_t s = i++;
            while (i < line.len && is_ident_cont((unsigned char)line.data[i])) i++;
            size_t wlen = i - s;

            MoriTokKind tk = MORI_TOK_NORMAL;
            if (wlen < 64) {
                char keybuf[64];
                memcpy(keybuf, line.data + s, wlen);
                keybuf[wlen] = '\0';
                MoriKwEntry *kw = def->kw_map;
                ptrdiff_t idx = shgeti(kw, keybuf);
                if (idx >= 0) {
                    tk = (MoriTokKind)kw[idx].value;
                }
            }
            if (tk == MORI_TOK_NORMAL) {
                /* Heuristic: identifier followed by '(' is a function call/decl;
                   ALL_CAPS >= 2 chars with an uppercase letter is a constant. */
                size_t peek = i;
                while (peek < line.len && line.data[peek] == ' ') peek++;
                if (peek < line.len && line.data[peek] == '(') {
                    tk = MORI_TOK_FUNCTION;
                } else if (wlen >= 2) {
                    bool all_upper = true;
                    bool has_alpha = false;
                    for (size_t k = s; k < i; k++) {
                        unsigned char ch = (unsigned char)line.data[k];
                        if (islower(ch)) { all_upper = false; break; }
                        if (isupper(ch)) has_alpha = true;
                    }
                    if (all_upper && has_alpha) tk = MORI_TOK_CONSTANT;
                }
            }
            if (tk != MORI_TOK_NORMAL) {
                fill_tok(out_toks, s, i, tk);
            }
            continue;
        }

        /* Operators & punctuation */
        if (strchr("+-*/%=!<>&|^~?:;.,()[]{}", (char)c) != NULL) {
            fill_tok(out_toks, i, i + 1, MORI_TOK_OPERATOR);
        }
        i++;
    }

    return state;
}

/* =========================================================================
 * Per-Buffer Line-State Cache
 * ========================================================================= */

void syntax_cache_init(MoriSyntaxCache *cache) {
    memset(cache, 0, sizeof(*cache));
}

void syntax_cache_free(MoriSyntaxCache *cache) {
    free(cache->end_states);
    memset(cache, 0, sizeof(*cache));
}

void syntax_cache_invalidate(MoriSyntaxCache *cache) {
    cache->state_count = 0;
    cache->cached_rev = UINT64_MAX;
}

uint8_t syntax_state_for_line(MoriSyntaxCache *cache, MoriBuf *buf,
                              const MoriSyntaxDef *def, size_t target_line) {
    if (!def || target_line == 0) return MORI_LEX_NORMAL;

    if (cache->cached_def != def || cache->cached_rev != buf->revision) {
        cache->state_count = 0;
        cache->cached_def = def;
        cache->cached_rev = buf->revision;
    }

    if (target_line <= cache->state_count) {
        return cache->end_states[target_line - 1];
    }

    if (target_line > cache->state_cap) {
        size_t cap = cache->state_cap ? cache->state_cap : 128;
        while (cap < target_line) cap *= 2;
        cache->end_states = mori_xrealloc(cache->end_states, cap);
        cache->state_cap = cap;
    }

    StrBuf line_sb;
    sb_init(&line_sb);
    uint8_t state = cache->state_count > 0 ? cache->end_states[cache->state_count - 1] : MORI_LEX_NORMAL;
    for (size_t l = cache->state_count; l < target_line; l++) {
        buf_get_line(buf, l, &line_sb);
        state = syntax_tokenize_line(def, sb_as_str8(&line_sb), state, NULL);
        cache->end_states[l] = state;
    }
    sb_free(&line_sb);
    cache->state_count = target_line;
    return state;
}
