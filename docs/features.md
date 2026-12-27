# Features & Architecture

`mori` combines the best ideas of three minimalist editors while staying small and dependency-free:

- **Kakoune** — `selection -> action` editing model, multi-selection regex primitives, and Unix composability.
- **Helix** — sticky Select mode (`v`), discoverable prefix menus (`g`, `m`, `[` / `]`, `Space`), and fuzzy pickers.
- **ad / Plan 9** — small core that delegates heavy lifting to external tools over a clean IPC interface instead of embedding an LSP, Tree-sitter, or scripting runtime.

---

## 1. Selection-First Modal Editing

- **Object -> Action:** Motions select text first so you see exactly what will be affected before running an operator (`y`, `d`, `c`, `p`, `P`, `R`, `|`).
- **Four Core Modes:**
  - **Normal (`NOR`):** Navigate, select, manipulate selections, trigger operators and prefix menus.
  - **Insert (`INS`):** Zero-width carets across all active selections; typing, Backspace, Delete, and Enter apply to every cursor simultaneously.
  - **Select (`SEL`):** Toggle sticky extend mode with `v` (Helix-style), or hold `Shift` on motions like `H`/`J`/`K`/`L`/`W`/`B`/`E`/`X` (Kakoune-style).
  - **Prompt / Picker (`CMD` / `PCK`):** Unified prompt line for `:`, `/`, `?`, `s`, `S`, `Alt-k`, `Alt-K`, `Space /`, `Space !`, `|`, `!`, `Alt-!`, `$`, and centered fuzzy pickers.
- **Numeric Count Prefixes:** Prefix almost any motion, selection op, jump, or undo/redo with a count — e.g. `20j`, `15k`, `5l`, `3w`, `4x`, `3C`, `2f,`, `3n`, `3u`, `20gg`, `20G`. Optional relative line numbers (`:set relative on` or `relative_line_numbers = true`) show exact jump distances.
- **UTF-8 & Grapheme-Safe:** Powered by `utf8proc` — CJK characters, combining accents, and emoji sequences move, select, delete, and render accurately with exact display column widths.

## 2. Multi-Cursor & Multi-Selection Engine

Multiple selections are a first-class primitive, not a bolted-on mode:

- **Create selections:** `C` / `Alt-C` (copy cursor below/above), `s` (select PCRE2 regex matches inside selections), `S` (split selections on regex), `Alt-s` (split selection by lines).
- **Filter & manage:** `Alt-k` / `Alt-K` (keep/drop selections matching regex), `$` (filter selections by shell command exit code), `,` / `Alt-,` (keep/drop primary), `(` / `)` (rotate primary), `;` (collapse to cursor), `Alt-;` (flip anchor/head).
- **Atomic Undo:** Every multi-cursor edit commits as a single node in a **branching undo tree** storing both text snapshots and the exact selection set. Pressing `u` restores both the text and all selections together.

## 3. Fast Piece-Table Buffer & Storage

- Original file content is kept immutable alongside an append-only add buffer.
- Sequential typing coalesces into the tail piece to prevent fragmentation.
- Lazy **prefix-sum piece cache** (`O(log P)` lookups) and **line-offset cache** keep large files snappy.
- **Atomic saves:** Writes go through a sibling temporary file (`mkstemp`), preserve permissions (`fchmod`), `fsync`, and atomically `rename()` over the destination.
- **Read-only & scratch flags:** Modified (`[+]`), read-only (`[RO]`), pinned (`[PIN]`), and active (`[*]`) indicators without noisy tab bars.

## 4. First-Class Buffers, BSP Splits & Output Buffers

- **Multi-buffer table:** Open multiple files from the CLI (`mori a.c b.c`) or with `:e`, `Space f`, or `mori-ctl open`. Switch with `gn`/`gp`, `[b`/`]b`, `:bn`/`:bp`, or the fuzzy buffer picker (`Space b`). Pin important buffers with `Space p` so `:bd` / `Space d` won't close them accidentally.
- **BSP Window Splits:** Split vertically (`Space w v` / `:vs`) or horizontally (`Space w s` / `:sp`). Every window keeps its **own cursor set and scroll position**, even when two windows view the same buffer. Navigate geometrically with `Space w h/j/k/l`, cycle with `Space w w`, close with `Space w q`, or maximize with `Space w o`.
- **Command & Grep Output Buffers:**
  - `Space /` or `:grep <pattern>` runs `rg --vimgrep` (falling back to `grep -rn`) into a reusable read-only `*grep*` buffer.
  - `Space !` or `:!<cmd>` runs any shell command into `*cmd*`.
  - Press **`Enter`** on a line in an output buffer (or **`gf`** anywhere) to jump straight to `file:line:col` in the adjacent split. Use `[q` / `]q` to cycle through locations.

## 5. Fuzzy Pickers & Which-Key Hints

- **Fuzzy Matcher:** Case-insensitive subsequence scorer with bonuses for consecutive runs, word/path boundaries, camelCase transitions, exact case, and basename matches — plus matched-character highlighting.
- **`.gitignore`-Aware File Picker (`Space f`):** Uses `git ls-files --cached --others --exclude-standard` inside git repositories and falls back to a fast POSIX recursive walker skipping `.git`, `node_modules`, `target`, `zig-out`, `vendor`, etc.
- **Live Which-Key Popup:** Pressing any prefix (`g`, `m`, `[`, `]`, `Space`, `Space w`) displays a rounded floating hint box built directly from the active Key Trie — so custom bindings in `config.toml` automatically stay accurate.

## 6. Lightweight Syntax Highlighting

- Viewport-only **line-state lexer** with cached per-line `end_state` for multiline block comments, triple-quoted strings, backtick strings, and Markdown code fences.
- **10 built-in grammars:** `c` (`.c`, `.h`, `.cc`, `.cpp`, `.hpp`), `zig` (`.zig`, `.zon`), `rust` (`.rs`), `python` (`.py`, `.pyi`), `go` (`.go`), `javascript` (`.js`, `.mjs`, `.cjs`, `.ts`, `.tsx`, `.jsx`), `shell` (`.sh`, `.bash`, `.zsh`), `json` (`.json`, `.jsonc`), `toml` (`.toml`), and `markdown` (`.md`, `.markdown`).
- Add your own languages by dropping `.toml` files into `~/.config/mori/syntax/`.

## 7. Terminal Renderer & Input

- Custom POSIX raw TTY layer (no `ncurses` / `termbox2`).
- **Kitty Keyboard Protocol** (`CSI > 1 u`) with automatic VT/xterm fallback and bracketed paste (`?2004h`).
- **Double-buffered cell-grid diff renderer** wrapped in **DEC 2026 synchronized output** (`?2026h` / `?2026l`), 24-bit TrueColor, per-mode cursor shapes (block / bar / underline), and single-`write()` frame flushing.
- Crash-safe `atexit` terminal restoration and `SIGWINCH` self-pipe handling.

## 8. Unix Hackability (Pipes & IPC)

- **Selection Piping:** `|` transforms each selection through `$SHELL -c <cmd>` atomically, `!` / `Alt-!` insert command output before/after selections, and `$` filters selections by exit code. All piping uses a deadlock-free non-blocking `poll()` loop.
- **Built-in System Clipboard:** Connected by default (`system_clipboard = true`) so `y`/`d`/`c`/`p`/`P`/`R` work seamlessly with external apps — auto-detecting `pbcopy`/`pbpaste` (macOS), `wl-copy`/`wl-paste` (Wayland), `xclip`/`xsel` (X11), `clip.exe` (WSL), and falling back to **OSC 52** over SSH. Explicit `Space y` / `Space Y` / `Space P` / `Space R` actions always target the system clipboard even if `:set clipboard off`.
- **Unix Domain Socket IPC:** Every instance exposes `$MORI_SOCK` (`/tmp/mori-<uid>/mori-<pid>.sock`, or `--sock <path>`) multiplexed in the **same `poll()` loop** as TTY input. Drive it from any script or `mori-ctl`. See [Extending `mori`](plugins.md).

## 9. Vendored Stack & Performance

Everything is statically compiled by `zig build` with zero external runtime dependencies beyond `libc`:

- `utf8proc` 2.12.0 (MIT) — UTF-8, grapheme clusters, display width, Unicode categories
- `pcre2-8` 10.47 (BSD-3) — UTF-8 + UCP regular expressions
- `tomlc17` (MIT) — TOML parsing for config and custom syntax files
- `stb_ds.h` (MIT/PD) — hash maps for syntax keyword lookup

Measured in `ReleaseFast` on Apple Silicon (`zig build bench -Doptimize=ReleaseFast`):

| Benchmark | Result |
| :--- | :--- |
| Load + index 23.7 MB file (500,001 lines) | `~7.8 ms` |
| 2,000 simultaneous multi-selection replace / undo | `~13.3 ms` / `0.00 ms` |
| 20,000 random reads on 7,927-piece fragmented buffer | `~0.29 ms` |
| 1,000 syntax-highlighted + diff-rendered frames (40x120) | `~63 ms` (`0.063 ms/frame`) |
