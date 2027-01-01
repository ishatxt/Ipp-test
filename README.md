# I++ (`ipp`)

A fast, minimal, Neovim-style modal terminal text editor written in **100% pure C11** with zero external dependencies (`libc` only).

## Features

- **Zero external dependencies:** Pure C11 with native OS APIs (`termios`, `poll`, `open`/`read`/`write`, `fsync`, `rename` on POSIX; `#ifdef _WIN32` Console VT guards on Windows).
- **Zero per-frame allocations:** Pre-allocated double-buffered dirty-cell grid and flat `frame_arena`, flushed in a single `write()` syscall wrapped in DEC Synchronized Output (`\x1b[?2026h` ... `\x1b[?2026l`).
- **Crash-proof atomic saves:** Same-directory temp file -> `fsync()` -> `rename()`, preserving original file permissions and `LF` vs `CRLF` line endings.
- **UTF-8 & wide-char safe:** Multi-byte boundary clamping for cursor movement, backspace/delete, horizontal scrolling, and visual selection.
- **Modal editing:** `NORMAL`, `INSERT`, `VISUAL`, and `COMMAND` (`:`, `/`, `?`) modes; motions/counts (`h/j/k/l`, `w/b/e`, `0/^/$`, `gg/G`, `%`, `5j`, `3dw`); operators & text objects (`dd`, `yy`, `p/P`, `x/X`, `o/O`, `i/I/a/A`, `u`, `Ctrl+R`, `ciw`/`diw`/`di"`/`da{`); `.` dot-repeat; `""`/`"+` registers with OSC 52 clipboard output; live incremental search with `:noh`; `:%s/old/new/g[c]`.
- **Splits, mouse & floating modals:** Horizontal/vertical splits (`:sp`, `:vsp`, `Ctrl+W h/j/k/l/q/s/v`), full SGR 1006 mouse support, lazy-allocated `Ctrl+P` fuzzy file finder, and floating `:theme` live-preview picker.
- **5 TrueColor themes (with 256-color fallback):** `obsidian-mint`, `tokyo-night`, `catppuccin-mocha`, `gruvbox-dark`, and `neon`, plus `:set transparent` for transparent terminal backgrounds.

## Build & Run

### Linux (`x86_64` / `aarch64`) & Termux

```bash
make clean && make
./ipp                # open empty buffer
./ipp src/main.c     # open file
./ipp src/main.c:10  # open file at line 10
./ipp --bench        # measure startup to Frame 1
```

On `aarch64` (including Termux), `Makefile` automatically omits x86-64 tuning flags (`-march=x86-64 -mtune=generic`). `-ldl` is omitted on all platforms.

### Strip & Size Check

```bash
make strip && ls -lh ipp
```

### Tests (ASan + UBSan + Leak Check)

```bash
LSAN_OPTIONS=detect_leaks=1 make test
```

### Windows (`mingw-w64`)

```bash
make CC=x86_64-w64-mingw32-gcc
```

> Note: `#ifdef _WIN32` guards are maintained for Console VT, `FindFirstFileA`, `QueryPerformanceCounter`, and `MoveFileExA`. Primary runtime testing is performed on Linux `x86_64`.

## Common Commands

| Command / Key | Action |
|---|---|
| `:w`, `:q`, `:q!`, `:wq` | Save, quit, force quit, save & quit |
| `:e <file>`, `:<line>` | Open file or jump to line |
| `:sp`, `:vsp`, `Ctrl+W h/j/k/l/q` | Split panes, navigate, close |
| `Ctrl+P` / `:find` | Fuzzy file finder |
| `Ctrl+Q` | Quit (prompts if buffer has unsaved changes) |
| `/`, `?`, `n`, `N`, `:noh` | Live incremental search & clear highlight |
| `:%s/old/new/g[c]` | Search & replace (optional confirm) |
| `:theme [name]` | Switch theme or open live-preview picker |
| `:set rnu` / `:set nornu` | Toggle relative line numbers |
| `:set transparent` / `:set notransparent` | Toggle transparent background |

## Project Layout

```text
Makefile            # Portable C11 build, strip, and ASan/UBSan test rules
src/
  main.c            # CLI parsing, boot timer, main event loop
  term.c / term.h   # Raw mode, alt screen, SGR 1006 mouse, bracketed paste
  buffer.c / .h     # UTF-8-safe line buffer, undo/redo, atomic save
  layout.c / .h     # Binary split pane layout & hit-testing
  finder.c / .h     # Lazy-allocated fuzzy file finder
  modal.c / .h      # Modal state machine, dot-repeat, registers, commands
  render.c / .h     # Zero-alloc dirty-cell ANSI renderer & modals
  syntax.c / .h     # Viewport-only syntax highlighting
  theme.c / .h      # 5 TrueColor themes + 256-color quantization
tests/
  test_ipp.c        # Unit, rollback, UTF-8, layout, and modal tests
```

## License

See [LICENSE.txt](./LICENSE.txt).
