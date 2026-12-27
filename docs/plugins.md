# Extending `mori` (Plugins, Pipes & IPC)

`mori` intentionally has **no embedded Lua/JS/Lisp runtime**. Instead, plugins are ordinary programs written in **any language** (`sh`, `python`, `awk`, `jq`, `go`, `rust`, `zig`, `c`, etc.) that compose with the editor through three lightweight mechanisms:

1. **Selection Pipes (`|`, `!`, `Alt-!`, `$`)** — transform, generate, or filter text inline.
2. **IPC Control (`mori-ctl` & `$MORI_SOCK`)** — inspect buffers, read/write text or selections, open files, evaluate commands, and subscribe to live editor events (`buf-open`, `buf-save`, `buf-close`).
3. **Declarative TOML Files** — custom keymaps, themes, and syntax grammars reloaded live with `:reload`.

Because `mori` automatically exports `$MORI_SOCK` to every child process it spawns, tools invoked via `|`, `!`, or `Space !` can immediately talk back to the exact editor instance that launched them.

---

## 1. Selection Pipes (Fastest Way to Extend Editing)

Every pipe runs `$SHELL -c <cmd>` with deadlock-free non-blocking `poll()` I/O:

- **`|` (pipe replace):** Feeds each active selection to stdin independently, replaces all selections with stdout in **one atomic undo commit**. Aborts cleanly without modifying the buffer if any command exits non-zero.
- **`!` / `Alt-!` (pipe insert):** Inserts command stdout before / after every selection.
- **`$` (pipe filter):** Runs the command against each selection and keeps only selections where exit code is `0`.

### Handy Examples

```text
| jq .                    # Pretty-print JSON selection
| sort -u                 # Sort & deduplicate selected lines
| fmt -w 80               # Reflow paragraph to 80 columns
| python3 -c 'import sys; print(sys.stdin.read().upper(), end="")'
$ grep -q TODO            # Keep only selections containing TODO
! date +%Y-%m-%d          # Insert today's date before cursor(s)
```

---

## 2. `mori-ctl` CLI Reference

`mori-ctl` connects to `$MORI_SOCK`, `--sock <path>`, or auto-discovers the newest socket in `/tmp/mori-<uid>/`:

```sh
mori-ctl [--sock <path>] <command> [args...]
```

| Command | Output / Behavior |
| :--- | :--- |
| `mori-ctl ping` | Prints `pong` |
| `mori-ctl buffers` | Lists open buffers as tab-separated lines: `<id>\t<flags>\t<lines>\t<name>` (`*` active, `+` dirty, `P` pinned, `R` read-only, `-` none) |
| `mori-ctl open <file>[:line[:col]]` | Opens file and jumps to optional 1-based line/col |
| `mori-ctl read [--sel] [buf_id]` | Writes full buffer (or primary selection) bytes to stdout |
| `mori-ctl write [--sel] [buf_id]` | Replaces buffer (or all active selections) with stdin bytes |
| `mori-ctl eval <command...>` | Runs any `:` command or named action (e.g. `eval "vs README.md"`, `eval reload`) |
| `mori-ctl events` | Streams live editor events until the editor exits |

---

## 3. Raw `$MORI_SOCK` Wire Protocol

To drive `mori` directly from Python, Go, Rust, or `socat` without spawning `mori-ctl`, speak the simple line-oriented protocol over the Unix stream socket (`AF_UNIX`, `SOCK_STREAM`):

### Requests

| Request | Reply |
| :--- | :--- |
| `PING\n` | `OK pong\n` |
| `BUFFERS\n` | `OK <byte_len>\n<tsv bytes>` |
| `OPEN <path>[:line[:col]]\n` | `OK <buf_id>\n` or `ERR <msg>\n` |
| `EVAL <cmd>\n` | `OK <status_msg>\n` or `ERR <msg>\n` |
| `READ [buf_id]\n` | `OK <byte_len>\n<raw bytes>` or `ERR <msg>\n` |
| `READ_SEL\n` | `OK <byte_len>\n<raw bytes>` or `ERR <msg>\n` |
| `WRITE <byte_len> [buf_id]\n<raw bytes>` | `OK\n` or `ERR <msg>\n` |
| `WRITE_SEL <byte_len>\n<raw bytes>` | `OK\n` or `ERR <msg>\n` |
| `SUBSCRIBE\n` | `OK subscribed\n` then event stream |

### Event Stream Format

After `SUBSCRIBE\n`, the server pushes one line per lifecycle event:

```text
EVENT <kind> <buf_id> <detail>\n
```

Current event kinds:
- `EVENT buf-open <buf_id> <name>`
- `EVENT buf-save <buf_id> <name>`
- `EVENT buf-close <buf_id> <name>`

> Note: A `SUBSCRIBE` connection is dedicated to receiving events — open a second connection for issuing `READ`/`WRITE`/`EVAL`/`OPEN` commands.

---

## 4. Writing Real Plugins

### Example A: Auto-Format on Save (Shell)

A 15-line daemon that watches `mori-ctl events` and formats saved `.c` / `.zig` files, then reloads them in `mori`:

```sh
#!/bin/sh
# Usage: ./mori-autoformat.sh (run with $MORI_SOCK set, or pass --sock)
set -eu

mori-ctl events | while read -r _ kind buf_id path; do
    [ "$kind" = "buf-save" ] || continue
    case "$path" in
        *.zig)
            zig fmt "$path" >/dev/null 2>&1 || continue
            mori-ctl write "$buf_id" < "$path"
            mori-ctl eval "w" >/dev/null
            ;;
        *.py)
            ruff format --quiet "$path" 2>/dev/null || continue
            mori-ctl write "$buf_id" < "$path"
            ;;
    esac
done
```

### Example B: Live Linter into `*cmd*` Output Buffer (Python)

Connects directly to `$MORI_SOCK`, listens for `buf-save`, runs a linter, and populates a clickable output buffer in `mori` (where `Enter` jumps straight to `file:line:col`):

```python
#!/usr/bin/env python3
import os, socket, subprocess, sys

sock_path = os.environ["MORI_SOCK"]

def ipc_call(msg: str) -> str:
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.connect(sock_path)
        s.sendall((msg + "\n").encode())
        return s.recv(4096).decode(errors="replace")

with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sub:
    sub.connect(sock_path)
    sub.sendall(b"SUBSCRIBE\n")
    f = sub.makefile("r", encoding="utf-8", errors="replace")
    assert f.readline().startswith("OK")

    for line in f:
        parts = line.strip().split(" ", 3)
        if len(parts) < 4 or parts[1] != "buf-save":
            continue
        path = parts[3]
        if not path.endswith(".py"):
            continue
        res = subprocess.run(["ruff", "check", "--output-format=concise", path],
                             capture_output=True, text=True)
        if res.stdout.strip():
            ipc_call(f"EVAL !ruff check --output-format=concise {path}")
```

### Example C: External File Picker Integration (`fzf`)

From a shell or tmux pane alongside `mori`:

```sh
choice=$(git ls-files | fzf) && [ -n "$choice" ] && mori-ctl open "$choice"
```

### Example D: Custom Buffer Filter Script Inside `mori`

Because `mori` exports `$MORI_SOCK`, a script invoked from `Space !` can inspect every open buffer and jump directly to a match:

```sh
#!/bin/sh
# Save as ~/.local/bin/mori-pick-buf (chmod +x)
target=$(mori-ctl buffers | fzf | cut -f4)
[ -n "$target" ] && mori-ctl open "$target"
```

---

## 5. Adding Built-In Actions (C Core)

If you want a new native editing action inside `mori` itself:

1. Handle the action string in `editor_exec_action_n()` in `src/editor.c`.
2. (Optional) Bind a default key in `keymap_load_defaults()` in `src/keymap.c`.
3. Add a unit test in `tests/test_editor.c` and run `zig build test`.

Once added, the action is automatically usable from:
- Keybindings in `config.toml` (`[keys.normal]`)
- The floating **which-key** popup
- Command mode (`:<action-name>`)
- `mori-ctl eval <action-name>`
