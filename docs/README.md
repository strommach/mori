# `mori` Documentation

Welcome to the documentation for **mori (森)** — a fast, lightweight, selection-first terminal text editor built in C11 with Zig's build system.

## Guides

- **[Features & Architecture](features.md)** — Design philosophy, editing model, buffers, BSP splits, pickers, syntax highlighting, Unix pipes, IPC, and performance benchmarks.
- **[Keymaps & Commands](keymaps.md)** — Complete keybinding reference (Normal, Select, Insert, Prompt, Picker), numeric count prefixes, all `:` commands, and every named action available for remapping.
- **[Configuration, Themes & Syntax](config.md)** — Customizing `mori` with `~/.config/mori/config.toml`, 24-bit TrueColor themes, keymap overrides, live `:reload`, and custom `.toml` syntax grammars.
- **[Extending `mori` (Plugins & IPC)](plugins.md)** — How to build plugins and automations in any language using selection pipes (`|`, `!`, `Alt-!`, `$`), `mori-ctl`, the raw `$MORI_SOCK` Unix socket protocol, and live event streams (`buf-open`, `buf-save`, `buf-close`).
- **[Example Configuration](config.example.toml)** — Ready-to-copy `config.toml` template with the default Mori Forest palette.
