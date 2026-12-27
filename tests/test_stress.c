#include "test.h"
#include "base.h"
#include "buf.h"
#include "editor.h"
#include "render.h"
#include "tty.h"

static uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

TEST(test_stress_buf_oracle) {
    MoriBuf buf;
    buf_init_from_str(&buf, "init\nline\n", 10);

    StrBuf oracle;
    sb_init(&oracle);
    sb_push_cstr(&oracle, "init\nline\n");

    /* Snapshot stack for undo verification */
    StrBuf history[64];
    size_t hist_top = 0;
    sb_init(&history[0]);
    sb_push_str8(&history[0], sb_as_str8(&oracle));

    uint32_t rng = 0xC0FFEE42u;
    const char *snippets[] = {
        "a", "xyz", "\n", "foo\nbar", "森", "e\xCC\x81", "\r\n", "   ", "0123456789"
    };

    for (int step = 0; step < 1200; step++) {
        uint32_t r = xorshift32(&rng);
        int op = (int)(r % 10);

        if (op < 5) {
            /* Random insert */
            size_t pos = oracle.len > 0 ? (xorshift32(&rng) % (oracle.len + 1)) : 0;
            const char *s = snippets[xorshift32(&rng) % MORI_ARRAY_LEN(snippets)];
            size_t slen = strlen(s);
            buf_insert(&buf, pos, s, slen);

            /* Update oracle */
            StrBuf next;
            sb_init(&next);
            sb_push_bytes(&next, oracle.data, pos);
            sb_push_bytes(&next, s, slen);
            sb_push_bytes(&next, oracle.data + pos, oracle.len - pos);
            sb_free(&oracle);
            oracle = next;
        } else if (op < 8 && oracle.len > 0) {
            /* Random delete */
            size_t pos = xorshift32(&rng) % oracle.len;
            size_t max_del = oracle.len - pos;
            size_t dlen = 1 + (xorshift32(&rng) % MORI_MIN(max_del, (size_t)16));
            buf_delete(&buf, pos, dlen);

            memmove(oracle.data + pos, oracle.data + pos + dlen, oracle.len - (pos + dlen) + 1);
            oracle.len -= dlen;
        } else if (op == 8 && hist_top + 1 < 64) {
            /* Commit checkpoint */
            buf_commit(&buf, NULL, 0);
            hist_top++;
            sb_init(&history[hist_top]);
            sb_push_str8(&history[hist_top], sb_as_str8(&oracle));
        } else if (op == 9 && hist_top > 0) {
            /* Undo back to previous committed checkpoint */
            ASSERT(buf_undo(&buf, NULL, NULL));
            sb_free(&history[hist_top]);
            hist_top--;
            sb_clear(&oracle);
            sb_push_str8(&oracle, sb_as_str8(&history[hist_top]));
        }

        /* Every 25 steps verify full byte-for-byte + line count + coordinate invariants */
        if ((step % 25) == 0) {
            StrBuf actual;
            sb_init(&actual);
            buf_to_strbuf(&buf, &actual);
            ASSERT_EQ_SIZE(oracle.len, actual.len);
            if (oracle.len > 0) {
                ASSERT_EQ_MEM(oracle.data, actual.data, oracle.len);
            }
            sb_free(&actual);

            size_t nl = 0;
            for (size_t i = 0; i < oracle.len; i++) {
                if (oracle.data[i] == '\n') nl++;
            }
            ASSERT_EQ_SIZE(nl + 1, buf_line_count(&buf));
            if (oracle.len > 0) {
                size_t probe = xorshift32(&rng) % oracle.len;
                size_t line = 0, col = 0;
                buf_byte_to_line_col(&buf, probe, &line, &col);
                ASSERT_EQ_SIZE(probe, buf_line_start(&buf, line) + col);
            }
        }
    }

    for (size_t i = 0; i <= hist_top; i++) sb_free(&history[i]);
    sb_free(&oracle);
    buf_free(&buf);
}

TEST(test_stress_input_and_utf8_fuzz) {
    uint32_t rng = 0xDEADBEEFu;
    char raw[64];

    for (int iter = 0; iter < 1500; iter++) {
        size_t len = 1 + (xorshift32(&rng) % sizeof(raw));
        for (size_t i = 0; i < len; i++) {
            uint32_t v = xorshift32(&rng);
            /* Bias heavily toward ESC, '[', 'O', high UTF-8 bytes, and digits */
            if ((v & 7) == 0) raw[i] = 0x1B;
            else if ((v & 7) == 1) raw[i] = '[';
            else if ((v & 7) == 2) raw[i] = (char)('0' + (v % 10));
            else if ((v & 7) == 3) raw[i] = (char)(0x80 | (v & 0x7F));
            else raw[i] = (char)(v & 0xFF);
        }

        /* tty_parse_input must always make progress when flush_esc == true */
        size_t pos = 0;
        int guard = 0;
        while (pos < len) {
            MoriEvent ev;
            size_t consumed = 0;
            bool ok = tty_parse_input(raw + pos, len - pos, true, &ev, &consumed);
            if (!ok || consumed == 0) {
                /* Only valid case for !ok with flush_esc is unclosed bracketed paste */
                pos++;
            } else {
                ASSERT(consumed <= len - pos);
                pos += consumed;
            }
            guard++;
            ASSERT(guard <= 128);
        }

        /* Grapheme forward & backward iteration must always terminate cleanly */
        size_t g = 0;
        guard = 0;
        while (g < len) {
            size_t next = mori_utf8_next_grapheme(raw, len, g);
            ASSERT(next > g && next <= len);
            g = next;
            guard++;
            ASSERT(guard <= 128);
        }
        g = len;
        guard = 0;
        while (g > 0) {
            size_t prev = mori_utf8_prev_grapheme(raw, len, g);
            ASSERT(prev < g);
            g = prev;
            guard++;
            ASSERT(guard <= 128);
        }
    }
}

TEST(test_stress_editor_fuzz) {
    MoriEditor ed;
    editor_init(&ed, 16, 50);
    MoriGrid grid;
    grid_init(&grid, 16, 50);
    StrBuf frame;
    sb_init(&frame);

    uint32_t rng = 0x51A7E123u;
    const char *keys = "hjklHJKLwbeWBEvxX;gghlesiabcde\x1b" "dycpPuU[]mp ";
    size_t klen = strlen(keys);

    for (int i = 0; i < 400; i++) {
        uint32_t r = xorshift32(&rng);
        MoriEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.kind = MORI_EV_KEY;

        if ((r % 17) == 0) {
            ev.key.code = MORI_KEY_ESC;
        } else if ((r % 19) == 0) {
            ev.key.code = MORI_KEY_ENTER;
        } else if ((r % 23) == 0) {
            ev.key.code = MORI_KEY_BACKSPACE;
        } else {
            char ch = keys[r % klen];
            if (ch == 0x1B) {
                ev.key.code = MORI_KEY_ESC;
            } else {
                ev.key.code = MORI_KEY_CHAR;
                ev.key.cp = (int32_t)(unsigned char)ch;
                if (ch >= 'A' && ch <= 'Z') ev.key.mods = MORI_MOD_SHIFT;
            }
        }
        editor_handle_event(&ed, &ev);
        if ((i % 10) == 0) {
            editor_render(&ed, &grid);
            render_diff_to_sb(&grid, &frame);
        }
    }

    sb_free(&frame);
    grid_free(&grid);
    editor_free(&ed);
}

void run_stress_tests(void) {
    RUN_TEST(test_stress_buf_oracle);
    RUN_TEST(test_stress_input_and_utf8_fuzz);
    RUN_TEST(test_stress_editor_fuzz);
}
