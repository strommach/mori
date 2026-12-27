#include "editor.h"
#include "render.h"
#include "tty.h"
#include "version.h"

#include <stdio.h>
#include <string.h>

static void print_usage(void) {
    printf(
        "mori %s — fast, lightweight, selection-first text editor\n"
        "\n"
        "Usage:\n"
        "  mori [options] [file...]\n"
        "\n"
        "Options:\n"
        "  -h, --help      Show this help message\n"
        "  -v, --version   Show version information\n"
        "\n"
        "Quick Keys:\n"
        "  h j k l / H J K L   Move / extend selection\n"
        "  w b e / x / f t     Word / line / jump-to-char\n"
        "  v / Esc / ; / ,     Select mode / Normal / collapse / keep primary\n"
        "  s S / A-k A-K / C   Regex select / split / filter / cursor below\n"
        "  / ? n N *           Regex search & search selection\n"
        "  g / m / [ ] / Space Prefix menus (with live which-key hints)\n"
        "  Space f / Space b   Fuzzy file & buffer pickers\n"
        "  Space w (v/s/hjkl)  BSP window splits & focus\n"
        "  Space / / Space !   Project grep & shell command output buffers\n"
        "  u / U               Undo / redo\n"
        "  :w :q :wq :e :bd    Command mode\n",
        MORI_VERSION);
}

int main(int argc, char **argv) {
    const char *files[128];
    size_t file_count = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            printf("mori %s\n", MORI_VERSION);
            return 0;
        }
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage();
            return 0;
        }
        if (file_count < MORI_ARRAY_LEN(files)) {
            files[file_count++] = argv[i];
        }
    }

    MoriTty *tty = tty_open();
    if (!tty) {
        fprintf(stderr, "mori: failed to initialize terminal (not a TTY?)\n");
        return 1;
    }

    uint16_t rows = 24, cols = 80;
    tty_get_size(tty, &rows, &cols);

    MoriGrid grid;
    grid_init(&grid, rows, cols);

    MoriEditor ed;
    editor_init(&ed, rows, cols);
    for (size_t i = 0; i < file_count; i++) {
        editor_open_file(&ed, files[i]);
    }
    if (file_count > 1) {
        /* Start viewing the first file passed on the command line. */
        editor_open_file(&ed, files[0]);
    }

    StrBuf frame;
    sb_init(&frame);

    while (ed.running) {
        if (ed.needs_render) {
            editor_render(&ed, &grid);
            render_diff_to_sb(&grid, &frame);
            if (!tty_write_all(tty, frame.data, frame.len)) {
                break;
            }
        }

        MoriEvent ev;
        if (tty_poll_event(tty, -1, &ev)) {
            do {
                if (ev.kind == MORI_EV_RESIZE) {
                    grid_resize(&grid, ev.rows, ev.cols);
                }
                editor_handle_event(&ed, &ev);
            } while (ed.running && tty_poll_event(tty, 0, &ev));
        }
    }

    sb_free(&frame);
    editor_free(&ed);
    grid_free(&grid);
    tty_close(tty);
    return 0;
}
