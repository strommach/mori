# Configuration, Themes & Custom Syntax

`mori` is configured with plain TOML files parsed by `tomlc17`. No restart is required — run `:reload` inside `mori` to apply changes live.

---

## Config File Resolution

`mori` searches for your config file in this order:

1. `$MORI_CONFIG` (if set and non-empty)
2. `$XDG_CONFIG_HOME/mori/config.toml`
3. `~/.config/mori/config.toml`

Custom syntax grammars are loaded automatically from every `*.toml` file inside:

- `$XDG_CONFIG_HOME/mori/syntax/` (if `$XDG_CONFIG_HOME` is set), or
- `~/.config/mori/syntax/`

Start from [config.example.toml](config.example.toml):

```sh
mkdir -p ~/.config/mori/syntax
cp docs/config.example.toml ~/.config/mori/config.toml
```

---

## `[editor]` Options

| Key | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `tab_width` | int (`1..16`) | `4` | Display width of `\t` characters |
| `scrolloff` | int (`0..30`) | `5` | Minimum lines kept visible above/below cursor |
| `line_numbers` | bool | `true` | Show line number gutter |
| `relative_line_numbers` | bool | `false` | Show relative jump distances on non-current lines (great for `20j` / `20k`) |
| `syntax` | bool | `true` | Enable viewport syntax highlighting globally |
| `system_clipboard` | bool | `true` | Sync `y`/`d`/`c`/`p`/`P`/`R` directly with the OS clipboard (`pbcopy`/`wl-copy`/`xclip`/`xsel`/`clip.exe`, OSC 52 fallback over SSH) |
| `high_contrast` | bool | `false` | Heavy box borders (`┏━┓┃┗━┛`), bold selections/dividers, and zero dimmed text |

```toml
[editor]
tab_width = 2
scrolloff = 6
line_numbers = true
relative_line_numbers = true
syntax = true
```

---

## `[theme]` Presets & Colors

Choose a built-in preset (`preset = "..."` in `[theme]` or switch live via `:theme <name>`):

| Preset | Style |
| :--- | :--- |
| `forest` *(default)* | Soft dark pine palette |
| `paper` *(alias `light`)* | Warm daylight light theme with cohesive light popups & pickers |
| `retro` *(alias `kakoune`)* | Classic 16-color high-contrast terminal feel (stark black/white, vivid cyan/yellow/magenta/green) |
| `hc-dark` *(alias `high-contrast-dark`)* | WCAG AAA dark (`#000000` / `#FFFFFF` / `#00FFFF` / `#FFE600`) |
| `hc-light` *(alias `high-contrast-light`)* | WCAG AAA daylight (`#FFFFFF` / `#000000` / deep primaries) |
| `amber` *(alias `crt`)* | Monochrome amber CRT phosphor |

Every color key accepts `"#RRGGBB"`, `"RRGGBB"`, or `"default"` (transparent terminal color). Overriding base keys (`bg`, `fg`, `status_bg`, `sel_bg`, `gutter`, etc.) **automatically derives** matching colors for the fuzzy pickers, which-key popup, split dividers, mini status bars, and mode pills — and you can still override any individual overlay/split/pill key explicitly (`popup_bg`, `popup_fg`, `popup_border`, `popup_title`, `popup_sel_bg`, `popup_match`, `popup_badge`, `popup_key`, `popup_group`, `divider_fg`, `mini_bg`, `mini_fg`, `mini_active_bg`, `mini_active_fg`, `sel_fg`, `cursor_fg`, `cursor_inactive`, `mode_fg`, `mode_normal`, `mode_insert`, `mode_select`, `mode_command`, `mode_picker`).

### UI Palette

| Key | Default (Forest) | Used For |
| :--- | :--- | :--- |
| `bg` | `#141A17` | Main editor background |
| `bg_curline` | `#1B231F` | Active line highlight |
| `fg` | `#DCE2D4` | Default text |
| `gutter` | `#55665B` | Line numbers |
| `gutter_cur` | `#A7C98F` | Active line number & pending count |
| `sel_bg` | `#2B4438` | Selection highlight background |
| `cursor_pri` | `#95C27D` | Primary cursor block |
| `cursor_sec` | `#6C9683` | Secondary cursor blocks |
| `status_bg` | `#1E2823` | Statusline background |
| `status_fg` | `#C6D0BE` | Statusline text |
| `err` | `#E06C75` | Error messages |

### Syntax Token Colors

| Key | Default (Forest) | Default Attr |
| :--- | :--- | :--- |
| `comment` | `#617568` | italic |
| `string` | `#98C379` | — |
| `number` | `#D19A66` | — |
| `keyword` | `#C688D6` | bold |
| `type` | `#E5C07B` | — |
| `constant` | `#D19A66` | bold |
| `function` | `#7BB3D4` | — |
| `preproc` | `#6AB5A5` | — |
| `operator` | `#8FA396` | — |

---

## `[keys]` & `[keys.normal]`

Bind any space-separated key sequence to any built-in action name listed in [keymaps.md](keymaps.md). Overrides merge directly into the Key Trie, so the **which-key** popup updates automatically.

```toml
[keys.normal]
"<space> r" = "reload"
"<space> S" = "save"
"g d"       = "goto-location"
"<C-s>"     = "save"
```

---

## Custom Syntax Grammars (`~/.config/mori/syntax/*.toml`)

Drop any `.toml` file into `~/.config/mori/syntax/` and run `:reload`. If `name` matches a built-in grammar, your file replaces it.

| Key | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `name` | string | yes | Language identifier shown in statusline & `:syntax <name>` |
| `extensions` | array of strings | no | File suffixes to match (e.g. `[".lua"]`) |
| `line_comment` | string | no | Line comment prefix (e.g. `"--"`, `"//"`, `"#"`) |
| `block_comment_start` | string | no | Opening multiline comment delimiter |
| `block_comment_end` | string | no | Closing multiline comment delimiter |
| `single_quote_strings` | bool | no | Treat `'...'` as string literals (default `true`) |
| `triple_quotes` | bool | no | Enable `"""..."""` and `'''...'''` multiline strings |
| `backtick_strings` | bool | no | Enable `` `...` `` multiline strings |
| `preproc_hash` | bool | no | Highlight leading `#directive` tokens |
| `keywords` | array of strings | no | Highlighted as `keyword` |
| `types` | array of strings | no | Highlighted as `type` |
| `constants` | array of strings | no | Highlighted as `constant` |

Example (`~/.config/mori/syntax/lua.toml`):

```toml
name = "lua"
extensions = [".lua"]
line_comment = "--"
block_comment_start = "--[["
block_comment_end = "]]"
single_quote_strings = true

keywords = [
  "and", "break", "do", "else", "elseif", "end", "for", "function",
  "goto", "if", "in", "local", "not", "or", "repeat", "return",
  "then", "until", "while",
]
constants = ["true", "false", "nil"]
```
