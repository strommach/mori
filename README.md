# mori (森 — forest)

A fast, lightweight, selection-first terminal text editor written in **C11** and built with **Zig** (`build.zig`). Inspired by [Kakoune](https://kakoune.org/), [Helix](https://helix-editor.com/), and [ad](https://github.com/sminez/ad) — built for ergonomic navigation, effortless buffer management, and Unix-style hackability without IDE bloat.

> **No built-in LSP. No Tree-sitter. No embedded scripting runtime.** Just a ~860 KB native binary (`mori`) and a 51 KB IPC controller (`mori-ctl`) with zero runtime dependencies beyond `libc`.

---

## Core Design Pillars

1. **Selection-First Modal Editing (`object → action`):** See exactly what is selected before applying an operator; multi-cursor and multi-selection work identically to single-cursor edits inside atomic undo transactions.
2. **First-Class Buffer & Split Management:** Lightweight multi-buffer lifecycle, BSP horizontal/vertical splits with independent cursors, fuzzy file/buffer pickers, and reusable command/grep output buffers with `file:line:col` jump.
3. **Ergonomic Navigation & Discoverable Keymaps:** Low-chording Kakoune × Helix prefix menus (`g`, `m`, `[` / `]`, `Space`) backed by a declarative Key Trie and a live floating **which-key** hint popup.
4. **Lightweight Line-State Syntax Highlighting:** Fast viewport-only tokenizer with cached per-line multiline state for 10 built-in languages (`c`, `zig`, `rust`, `python`, `go`, `javascript`/TS, `shell`, `json`, `toml`, `markdown`) plus custom `.toml` rules.
5. **Hackable via Unix & Text:** Bidirectional selection piping (`|`, `!`, `Alt-!`, `$`) and a non-blocking Unix domain socket IPC server (`$MORI_SOCK` + `mori-ctl`) with live event streaming.

---

## Building & Running

Requires **Zig 0.17+** (`zig cc` compiles the C11 core and all offline-vendored dependencies in `vendor/`):

```sh
# Build ReleaseFast binaries (`zig-out/bin/mori` and `zig-out/bin/mori-ctl`)
zig build -Doptimize=ReleaseFast

# Run directly
zig build run -- README.md

# Run unit & fuzz test suite (Debug with UBSan + ReleaseFast)
zig build test
zig build test -Doptimize=ReleaseFast

# Run performance benchmarks
zig build bench -Doptimize=ReleaseFast
```

---

## Quick Keymap Reference

Press any prefix (`g`, `m`, `[`, `]`, `Space`) to open the live floating **which-key** popup.

| Keys | Action |
| :--- | :--- |
| `[count]` + motion | Repeat motions (`20j`, `15k`, `5l`, `3w`, `4x`, `3C`, `2f,`, `3u`, `20gg`, `20G`) |
| `h j k l` / `H J K L` | Move / Kakoune Shift-extend |
| `v` / `Esc` / `;` / `Alt-;` | Helix sticky Select mode / collapse / flip anchor & head |
| `w b e` / `x` / `f t F T` | Word motions / select line (repeat extends) / jump-to-char |
| `C` / `Alt-C` / `Alt-s` | Copy cursor below / above / split selection by lines |
| `s` / `S` / `Alt-k` / `Alt-K` | Select regex matches / split regex / keep / drop selections |
| `/` / `?` / `n` / `N` / `*` | PCRE2 regex search / next / prev / search selection |
| `,` / `Alt-,` / `)` / `(` / `%` | Keep primary / drop primary / rotate primary / select buffer |
| `i a I A o O` | Insert before / append after / line start / line end / open line |
| `y d c p P R` | Yank / delete / change / paste after / before / replace |
| `u` / `U` (`Ctrl-r`) | Branching undo / redo (restores text and all selections) |
| `g` (`g e h l s f n p`) / `G` | Goto top/line `N` / bottom/line `N` / line start/end/non-blank / `file:line:col` / next/prev buffer |
| `m` (`m i a s d`) | Match bracket / select inside / around / surround add / delete |
| `[` / `]` (`p s b q Space`) | Prev / next paragraph, search, buffer, output location, blank line |
| `Space f` / `Space b` | Fuzzy file picker (`.gitignore`-aware) / fuzzy buffer picker |
| `Space w` (`v s h j k l w q o`) | BSP vertical/horizontal splits, directional focus, close, only |
| `Space /` / `Space !` | Project grep (`*grep*`) / shell command (`*cmd*`); `Enter` jumps to `file:line:col` |
| `Space d` / `Space p` | Close buffer / toggle pin |
| `Space y` / `Y` / `P` / `R` | System clipboard yank / yank-all / paste / replace (`y`/`p` sync automatically by default) |
| `|` / `!` / `Alt-!` / `$` | Pipe replace / insert before / insert after / filter selections by exit code |
| `:w :q :wq :e :bd :reload :syntax :set` | Command mode (`:set relative on`, `:set tab_width 2`, etc.; any action is callable) |

---

## External Control (`mori-ctl` & `$MORI_SOCK`)

Every `mori` instance opens a Unix domain socket (`/tmp/mori-<uid>/mori-<pid>.sock`, or `--sock <path>`) and exports `$MORI_SOCK` to child processes:

```sh
mori-ctl ping
mori-ctl buffers
mori-ctl open src/editor.c:42
mori-ctl read --sel | jq . | mori-ctl write --sel
mori-ctl eval "vs README.md"
mori-ctl events          # stream live buf-open / buf-save / buf-close events
```

---

## Configuration & Themes

Copy [docs/config.example.toml](docs/config.example.toml) to `~/.config/mori/config.toml` (or set `$MORI_CONFIG`), drop custom language grammars in `~/.config/mori/syntax/*.toml`, and run `:reload` inside `mori` to apply changes live without restarting.

---

## Documentation

Full guides live in [docs/](docs/README.md):

- [Features & Architecture](docs/features.md)
- [Keymaps & Commands Reference](docs/keymaps.md)
- [Configuration, Themes & Custom Syntax](docs/config.md)
- [Extending `mori` (Plugins, Pipes & IPC)](docs/plugins.md)
- [Example `config.toml`](docs/config.example.toml)

---

## Benchmarks (`ReleaseFast`, Apple Silicon)

- **23.7 MB file load + 500,001-line index:** `~7.9 ms`
- **2,000 simultaneous multi-selection batch replace / undo:** `~13.2 ms` / `0.00 ms`
- **20,000 random reads on 7,927-piece fragmented buffer:** `~0.26 ms`
- **1,000 syntax-highlighted + diff-rendered frames (40×120):** `~61 ms` (`0.061 ms/frame`)
