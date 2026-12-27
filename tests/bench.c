#include "base.h"
#include "buf.h"
#include "editor.h"
#include "regex.h"
#include "render.h"
#include "sel.h"
#include "syntax.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static char *make_synthetic_c(size_t lines, size_t *out_len) {
    StrBuf sb;
    sb_init(&sb);
    sb_reserve(&sb, lines * 56);
    for (size_t i = 0; i < lines; i++) {
        sb_push_fmt(&sb, "int item_%06zu = compute_val(%zu); // comment\n", i, i);
    }
    *out_len = sb.len;
    return sb.data;
}

int main(void) {
    printf("=== mori performance benchmarks ===\n");

    /* 1. Large 25MB buffer load + line index */
    {
        size_t len = 0;
        char *src = make_synthetic_c(500000, &len);
        double t0 = now_ms();
        MoriBuf buf;
        buf_init_from_str(&buf, src, len);
        size_t mid_off = buf_line_start(&buf, 250000);
        size_t l = 0, c = 0;
        buf_byte_to_line_col(&buf, mid_off + 10, &l, &c);
        double t1 = now_ms();
        printf("[1] Load + index %.1f MB (%zu lines): %.2f ms (mid=%zu, l=%zu)\n",
               (double)len / (1024.0 * 1024.0), buf_line_count(&buf), t1 - t0, mid_off, l);
        buf_free(&buf);
        free(src);
    }

    /* 2. Multi-selection regex select + batch replace + undo across 2,000 matches */
    {
        size_t len = 0;
        char *src = make_synthetic_c(2000, &len);
        MoriBuf buf;
        buf_init_from_str(&buf, src, len);
        MoriSelSet set;
        selset_init(&set);
        selset_reset_single(&set, (MoriSel){ .start = 0, .end = buf_len(&buf) });

        MoriRegex *re = regex_compile("compute_val", 11, MORI_RE_NONE, NULL);
        double t0 = now_ms();
        selset_select_regex(&set, &buf, re);
        double t1 = now_ms();
        selset_replace_all(&set, &buf, "eval_fast", 9, true);
        double t2 = now_ms();
        buf_undo(&buf, NULL, NULL);
        double t3 = now_ms();
        printf("[2] 2,000 multi-sels: regex=%.2f ms, replace=%.2f ms, undo=%.2f ms (pieces=%zu)\n",
               t1 - t0, t2 - t1, t3 - t2, buf.piece_count);

        regex_free(re);
        selset_free(&set);
        buf_free(&buf);
        free(src);
    }

    /* 3. Fragmented buffer: 4,000 scattered edits + 20,000 random byte lookups */
    {
        size_t len = 0;
        char *src = make_synthetic_c(4000, &len);
        MoriBuf buf;
        buf_init_from_str(&buf, src, len);

        double t0 = now_ms();
        uint32_t rng = 0x12345678u;
        for (int i = 0; i < 4000; i++) {
            rng = rng * 1664525u + 1013904223u;
            size_t pos = rng % (buf_len(&buf) + 1);
            buf_insert(&buf, pos, "X", 1);
        }
        double t1 = now_ms();
        long sum = 0;
        for (int i = 0; i < 20000; i++) {
            rng = rng * 1664525u + 1013904223u;
            sum += buf_byte_at(&buf, rng % buf_len(&buf));
        }
        double t2 = now_ms();
        printf("[3] Fragmented (%zu pieces): 4k inserts=%.2f ms, 20k random reads=%.2f ms (sum=%ld)\n",
               buf.piece_count, t1 - t0, t2 - t1, sum);
        buf_free(&buf);
        free(src);
    }

    /* 4. 1,000 viewport syntax-highlighted + diff-rendered frames (40x120) */
    {
        MoriEditor ed;
        editor_init(&ed, 40, 120);
        editor_open_file(&ed, "src/editor.c");
        MoriGrid grid;
        grid_init(&grid, 40, 120);
        StrBuf out;
        sb_init(&out);

        double t0 = now_ms();
        for (int i = 0; i < 1000; i++) {
            editor_exec_action(&ed, (i & 1) ? STR8_LIT("move-down") : STR8_LIT("move-up"));
            editor_render(&ed, &grid);
            render_diff_to_sb(&grid, &out);
        }
        double t1 = now_ms();
        printf("[4] 1,000 syntax+diff frames (40x120): %.2f ms total (%.3f ms/frame)\n",
               t1 - t0, (t1 - t0) / 1000.0);

        sb_free(&out);
        grid_free(&grid);
        editor_free(&ed);
    }

    return 0;
}
