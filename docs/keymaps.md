# Keymaps & Commands Reference

Every Normal/Select keybinding lives in a declarative **Key Trie** (`src/keymap.c`). Press any prefix key (`g`, `m`, `[`, `]`, `Space`, `Space w`) to inspect valid next keys live in the floating **which-key** popup.

You can override any binding or add new chords in `~/.config/mori/config.toml` under `[keys.normal]` — see [Configuration](config.md).

---

## Numeric Count Prefixes

In Normal and Select modes, type digits before a motion or repeatable action:

| Example | Effect |
| :--- | :--- |
| `20j` / `20k` | Move down / up 20 lines |
| `10h` / `10l` | Move left / right 10 graphemes |
| `3w` / `2b` / `4e` | Move 3 words forward / 2 back / 4 word-ends |
| `4x` | Select 4 lines |
| `20gg` / `20G` | Jump directly to 1-based line 20 |
| `3C` / `2Alt-C` | Copy cursor 3 lines below / 2 lines above |
| `2f,` / `3t;` | Jump to 2nd `,` / till 3rd `;` |
| `3n` / `3N` | Jump to 3rd next / previous search match |
| `3u` / `2U` | Undo 3 changes / redo 2 changes |
| `Esc` | Cancel pending count or prefix |

> Tip: Enable relative line numbers with `:set relative on` (or `relative_line_numbers = true` in `config.toml`) to make `20j`/`20k` effortless.

---

## Motions & Navigation

| Key | Extend Key | Action Name | Description |
| :--- | :--- | :--- | :--- |
| `h` / `<left>` | `H` | `move-left` / `extend-left` | Move / extend left |
| `j` / `<down>` | `J` | `move-down` / `extend-down` | Move / extend down (sticky col) |
| `k` / `<up>` | `K` | `move-up` / `extend-up` | Move / extend up (sticky col) |
| `l` / `<right>` | `L` | `move-right` / `extend-right` | Move / extend right |
| `w` | `W` | `word-next` / `extend-word-next` | Next word |
| `b` | `B` | `word-prev` / `extend-word-prev` | Previous word |
| `e` | `E` | `word-end` / `extend-word-end` | End of word |
| `x` | `X` | `select-line` / `extend-line` | Select current line (repeat extends) |
| `f` `<ch>` | — | `find-char-fwd` | Jump onto `<ch>` forward |
| `t` `<ch>` | — | `till-char-fwd` | Jump just before `<ch>` forward |
| `F` `<ch>` | — | `find-char-bwd` | Jump onto `<ch>` backward |
| `T` `<ch>` | — | `till-char-bwd` | Jump just after `<ch>` backward |
| `<home>` | — | `goto-line-start` | Start of line |
| `<end>` | — | `goto-line-end` | End of line |
| `<pgup>` / `<pgdn>` | — | `page-up` / `page-down` | Scroll full page |
| `<C-u>` / `<C-d>` | — | `half-page-up` / `half-page-down` | Scroll half page |
| `G` | — | `goto-bottom` | Last line (or line `N` with `NG`) |
| `<ret>` | — | `output-jump` | Jump to `file:line:col` in output buffers, else move down |

---

## Selection Manipulation & Multi-Cursor

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `v` | `toggle-select` | Toggle Helix sticky Select/Extend mode |
| `<esc>` / `<C-c>` | `normal-collapse` | Cancel pending prefix/count, return to Normal, collapse to cursor |
| `;` | `collapse-sel` | Collapse each selection to its cursor |
| `Alt-;` | `flip-sel` | Swap anchor and head of every selection |
| `,` | `keep-primary` | Keep only the primary selection |
| `Alt-,` | `remove-primary` | Drop the primary selection |
| `)` / `(` | `rotate-sel-next` / `rotate-sel-prev` | Cycle which selection is primary |
| `%` | `select-all` | Select the entire buffer |
| `C` | `copy-cursor-down` | Add cursor on the line below |
| `Alt-C` | `copy-cursor-up` | Add cursor on the line above |
| `Alt-s` | `split-lines` | Split multi-line selections into one selection per line |

---

## Search & Regex Multi-Selection (PCRE2)

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `/` | `prompt-search-fwd` | Search forward by PCRE2 regex |
| `?` | `prompt-search-bwd` | Search backward by PCRE2 regex |
| `n` / `N` | `search-next` / `search-prev` | Next / previous search match (wraps) |
| `*` | `search-selection` | Set literal search pattern to primary selection |
| `s` | `prompt-select-re` | Select all regex matches **inside** current selections |
| `S` | `prompt-split-re` | Split current selections on regex matches |
| `Alt-k` | `prompt-keep-re` | Keep only selections matching regex |
| `Alt-K` | `prompt-drop-re` | Drop selections matching regex |

---

## Editing, Insert Mode & Undo

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `i` | `insert-before` | Insert before each selection |
| `a` | `insert-after` | Append after each selection |
| `I` | `insert-line-start` | Insert at first non-blank of line |
| `A` | `insert-line-end` | Append at end of line |
| `o` / `O` | `open-below` / `open-above` | Open new line below / above and enter Insert |
| `y` | `yank` | Yank primary selection |
| `d` / `<del>` | `delete` | Yank & delete all selections |
| `c` | `change` | Yank, delete all selections, enter Insert |
| `p` / `P` | `paste-after` / `paste-before` | Paste yanked text after / before each selection |
| `R` | `replace-yank` | Replace all selections with yanked text |
| `u` | `undo` | Undo last commit (restores text + selections) |
| `U` / `<C-r>` | `redo` | Redo commit (restores text + selections) |
| `:` | `prompt-command` | Open command prompt |
| `<C-q>` | `quit` | Quit (prompts if unsaved changes exist) |

Inside **Insert** mode: `Esc` or `Ctrl-c` commits the session as one undo node and returns to Normal. `Left` / `Right` move all carets, `Backspace` / `Delete` edit at all carets.

---

## Unix Selection Pipes

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `\|` | `prompt-pipe-replace` | Pipe each selection into `$SHELL -c <cmd>` and replace with stdout (atomic; aborts on non-zero exit) |
| `!` | `prompt-pipe-before` | Insert shell command stdout before each selection |
| `Alt-!` | `prompt-pipe-after` | Insert shell command stdout after each selection |
| `$` | `prompt-pipe-filter` | Filter selections, keeping only those where command exits `0` |

---

## Prefix Menus

### Goto (`g`)

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `gg` | `goto-top` | First line (or line `N` with `Ngg`) |
| `ge` | `goto-bottom` | Last line (or line `N` with `Nge`) |
| `gh` | `goto-line-start` | Start of current line |
| `gl` | `goto-line-end` | End of current line |
| `gs` | `goto-first-nonblank` | First non-whitespace character |
| `gf` | `goto-location` | Open `file[:line[:col]]` under cursor |
| `gn` / `gp` | `buffer-next` / `buffer-prev` | Next / previous buffer |

### Match & Surround (`m`)

Supported delimiters: `( )`, `[ ]`, `{ }`, `< >`, `"`, `'`, `` ` `` (plus `b` for `()` and `B` for `{}`).

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `mm` | `match-bracket` | Jump to matching bracket |
| `mi` `<d>` | `select-inner` | Select inside delimiter pair |
| `ma` `<d>` | `select-around` | Select around delimiter pair (inclusive) |
| `ms` `<d>` | `surround-add` | Surround all selections with delimiter pair |
| `md` `<d>` | `surround-delete` | Delete enclosing delimiter pair |

### Bracketed Navigation (`[` / `]`)

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `[p` / `]p` | `prev-paragraph` / `next-paragraph` | Previous / next paragraph |
| `[s` / `]s` | `search-prev` / `search-next` | Previous / next search match |
| `[b` / `]b` | `buffer-prev` / `buffer-next` | Previous / next buffer |
| `[q` / `]q` | `loc-prev` / `loc-next` | Previous / next location in last output buffer |
| `[<space>` / `]<space>` | `add-blank-above` / `add-blank-below` | Insert blank line above / below |

### Leader (`Space`)

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `Space f` | `picker-files` | Open fuzzy file picker |
| `Space b` | `picker-buffers` | Open fuzzy buffer picker |
| `Space /` | `prompt-grep` | Project grep -> `*grep*` output buffer |
| `Space !` | `prompt-shell` | Shell command -> `*cmd*` output buffer |
| `Space s` | `prompt-select-re` | Select regex matches inside selections |
| `Space d` | `buffer-close` | Close current buffer |
| `Space p` | `buffer-pin` | Toggle pin on current buffer |
| `Space y` | `yank-clipboard` | Explicitly yank primary selection to system clipboard |
| `Space Y` | `yank-clipboard-all` | Yank all selections (newline-joined) to system clipboard |
| `Space P` | `paste-clipboard` | Explicitly paste from system clipboard |
| `Space R` | `replace-clipboard` | Explicitly replace selections with system clipboard |
| `Space a` | `select-all` | Select entire buffer |
| `Space q` | `quit` | Quit / close window |

### Window Splits (`Space w`)

| Key | Action Name | Description |
| :--- | :--- | :--- |
| `Space w v` | `split-vertical` | Split vertically (left \| right) |
| `Space w s` | `split-horizontal` | Split horizontally (top / bottom) |
| `Space w h` | `win-left` | Focus left window |
| `Space w j` | `win-down` | Focus window below |
| `Space w k` | `win-up` | Focus window above |
| `Space w l` | `win-right` | Focus right window |
| `Space w w` | `win-next` | Cycle to next window |
| `Space w q` | `win-close` | Close active window |
| `Space w o` | `win-only` | Close all other windows |
| `Space w S` | `save` | Save active buffer |

---

## Fuzzy Picker Keys

| Key | Effect |
| :--- | :--- |
| Typing / `Backspace` | Filter candidates live |
| `Down` / `Ctrl-n` / `Ctrl-j` | Next candidate |
| `Up` / `Ctrl-p` / `Ctrl-k` | Previous candidate |
| `Enter` | Open selected file / switch to selected buffer |
| `Esc` / `Ctrl-c` | Close picker |

---

## Command Mode (`:`)

Any named action from the tables above can also be invoked directly from `:` (e.g. `:split-vertical`, `:reload`, `:select-all`). Built-in commands:

| Command | Effect |
| :--- | :--- |
| `:<N>` | Jump to 1-based line `N` |
| `:w [path]` / `:write` | Save buffer atomically (optionally to new path) |
| `:q` / `:quit` | Close split window, or quit if sole window and clean |
| `:q!` / `:qa!` | Force quit discarding unsaved changes |
| `:qa` | Quit all windows if no buffer is dirty |
| `:wq [path]` / `:x` | Write and close/quit |
| `:e <path>` / `:edit` | Open file in a buffer |
| `:bn` / `:bp` | Next / previous buffer |
| `:bd` / `:bd!` | Close buffer (force with `!` to override pin/dirty) |
| `:ls` / `:buffers` | Open fuzzy buffer picker |
| `:vs [path]` / `:vsplit` | Vertical split (optionally opening `path`) |
| `:sp [path]` / `:split` | Horizontal split (optionally opening `path`) |
| `:only` | Close all other split windows |
| `:grep <pattern>` | Run `rg --vimgrep` / `grep -rn` into `*grep*` |
| `:!<shell cmd>` | Run shell command into `*cmd*` |
| `:reload` | Reload `config.toml`, theme, keymaps, and custom syntax grammars |
| `:syntax <lang\|off>` | Show, set, or disable syntax highlighting for the active buffer |
| `:theme [preset]` | Show active theme or switch preset live (`forest`, `paper`, `retro`, `hc-dark`, `hc-light`, `amber`) |
| `:set tab_width <1..16>` | Set display tab width |
| `:set line_numbers <on\|off>` | Toggle line number gutter |
| `:set relative <on\|off>` | Toggle relative line numbers |
| `:set syntax <on\|off>` | Toggle global syntax highlighting |
| `:set clipboard <on\|off>` | Toggle connected system clipboard (`system_clipboard`) |
| `:set high_contrast <on\|off>` | Toggle high-contrast heavy borders & bold overlays (`:set hc on\|off`) |

---

## Key Specification Syntax

When writing key overrides in `config.toml`, separate chords with spaces:

- Literal single characters: `"a"`, `"G"`, `"/"`, `":"`
- Modifiers inside `<...>`: `C-` (Ctrl), `A-` or `M-` (Alt/Meta), `S-` (Shift) — e.g. `"<C-r>"`, `"<A-k>"`, `"<A-S-k>"`
- Named special keys: `<space>` / `<spc>`, `<esc>`, `<ret>` / `<enter>` / `<cr>`, `<tab>`, `<bs>` / `<backspace>`, `<del>` / `<delete>`, `<up>`, `<down>`, `<left>`, `<right>`, `<home>`, `<end>`, `<pgup>`, `<pgdn>`, `<lt>`, `<gt>`
