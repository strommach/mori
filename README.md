# mori (forest)

A fast, lightweight, selection-first text editor inspired by [Kakoune](https://kakoune.org/) and [ad](https://github.com/sminez/ad). Built for users who want ergonomic navigation, effortless buffer management, and Unix-style hackability without IDE bloat.

> **Status:** Early Design / Proof of Concept

---

## Why Another Editor?

- **Kakoune** nailed the editing model (`selection -> action`) and Unix composability, making edits visual and predictable.
- **Helix** proved how intuitive modern navigation, buffer pickers, and clean keymap hierarchies can feel out of the box.
- **ad / Plan 9** showed that an editor stays small and endlessly hackable when it delegates heavy lifting to external tools rather than embedding an entire IDE.

mori brings those strengths together while deliberately dropping the weight: **no built-in LSP, no Tree-sitter dependency, and no bloated plugin runtime.**

## Core Design Pillars

### 1. Selection-First Modal Editing
- **Object → Action:** Select text first, see exactly what is affected, then apply an operator—eliminating blind motions.
- **Multi-cursor / Multi-selection native:** Structural edits and batch changes work the exact same way as single-cursor edits.

### 2. First-Class Buffer Management
- Buffers are lightweight, cheap, and central to the workflow.
- Instant buffer switcher, clean split/column layouts, and dedicated scratch/output buffers for shell commands and navigation lists.
- Clear visual indicators for modified, read-only, and background buffers without noisy tab bars.

### 3. Ergonomic Navigation & Discoverable Keymaps
- Cohesive, low-chording keybindings inspired by Kakoune and Helix (`g` for goto, `Space` for buffer/file/window actions, `[` / `]` for bracketed navigation).
- Lightweight, non-intrusive key hint popups (which-key style) so custom and built-in shortcuts are easy to discover and remember.
- Simple, declarative keymap configuration—easy to read, override, and hack.

### 4. Lightweight Syntax Highlighting
- Fast, pragmatic syntax highlighting powered by simple regex/state-machine rules rather than heavy incremental AST parsers.
- Sub-millisecond startup and zero grammar compilation overhead.

### 5. Hackable via Unix & Text
- **Pipe anything:** Filter selections through standard CLI tools (`jq`, `rg`, `sed`, `fmt`, custom scripts) as a first-class editing primitive.
- **External control interface:** Expose open buffers, selections, and editor events over a simple IPC socket or virtual filesystem (inspired by `ad`/9P) so external scripts can drive the editor in any language.

## Planned Feature Set

- **Editing & Navigation:**
  - Normal, Insert, Select/Extend, and Command modes
  - Multiple selections (`s` to select regex matches within selection, `S` to split)
  - Fast jump-to-char, line/word motions, and `g` goto-menu (`gd`, `gl`, `ge`, `gb`, etc.)
- **Buffers & Windows:**
  - Fuzzy buffer & file switcher (built-in minimal matcher or external `fzf`/`fd` pipe)
  - Horizontal/vertical splits and buffer pinning
  - Command output buffers (click or press `Enter` on `file:line:col` to jump straight to source)
- **Customization & Hackability:**
  - Minimal config file for keymaps, theme colors, and simple regex syntax rules
  - IPC socket / CLI helper (`<editor>-ctl`) to open files, read/write buffer contents, and trigger commands externally
