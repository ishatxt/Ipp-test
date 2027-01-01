# Changelog

## 1.0.0 — Phase 3 Hardened Release

### Included
- **Pure C11, zero external dependencies:** Links only `libc` (`-std=c11 -O2 -flto -ffunction-sections -fdata-sections -Wall -Wextra -Werror`, `-Wl,--gc-sections`; omits x86-64 tuning flags on `aarch64`, omits `-ldl` everywhere).
- **Zero-alloc rendering:** Pre-allocated double-buffered dirty-cell grid and flat `frame_arena` flushed in one `write()` syscall wrapped in DEC Synchronized Output (`\x1b[?2026h` ... `\x1b[?2026l`).
- **Crash-proof atomic saves:** Same-directory temp file (`mkstemp` on POSIX, `O_EXCL` on Windows) -> `fsync()` / `_commit()` -> `rename()` / `MoveFileExA`, preserving original file permissions and `LF` vs `CRLF` line endings, rejecting directory targets and trailing-slash paths without truncating existing files.
- **UTF-8 safety:** Multi-byte boundary clamping for cursor movement, backspace/delete, horizontal scrolling, wide CJK/emoji display widths, and visual selection.
- **Modal editing & commands:** `NORMAL`, `INSERT`, `VISUAL`, and `COMMAND` (`:`, `/`, `?`) modes; motions/counts (`h/j/k/l`, `w/b/e`, `0/^/$`, `gg/G`, `%`, `5j`, `3dw`); operators and text objects (`dd`, `yy`, `p/P`, `x/X`, `o/O`, `i/I/a/A`, `u`, `Ctrl+R`, `ciw`/`diw`/`di"`/`da{`); `.` dot-repeat; `""`/`"+` registers with OSC 52 clipboard output; live incremental search with `:noh`; `:%s/old/new/g[c]`; `:w`, `:q`, `:q!`, `:wq`, `:e`, `:<line>`, `:set rnu/nornu`, `:set transparent/notransparent`, `:sp`, `:vsp`, `:find`, `:theme`.
- **Splits, mouse & floating modals:** Binary split tree with `Ctrl+W h/j/k/l/q/s/v`, single-line `│`/`─` dividers, SGR 1006 mouse (click, drag-select, double-click word, triple-click line, divider drag-resize, 3-line wheel), lazy-allocated `Ctrl+P` fuzzy file finder (bounds-checked, symlink-loop safe, skipping `.git/`, `node_modules/`, `build/`, `.o` files), and rounded `:theme` live-preview picker.
- **Themes & syntax:** 5 TrueColor themes (`obsidian-mint`, `tokyo-night`, `catppuccin-mocha`, `gruvbox-dark`, `neon`) with 256-color fallback, transparent background toggle, and viewport-only highlighting for C/C++, Rust, Python, JS/TS, Shell, JSON, and Markdown.
- **Safety & timing:** Bracketed paste (`\x1b[?2004h`), `SIGWINCH` resize handling, `Ctrl+Q` unsaved-changes guard, `DECSCUSR` cursor shapes, rounded save/clipboard toasts, and `CLOCK_MONOTONIC` `--bench` startup reporting.

### Platform Caveats
- **Linux (`x86_64` / `aarch64`):** Primary tested environment (`gcc 12.2`, `ASan`+`UBSan`+`LSan`). OSC 52 clipboard paste back from the system clipboard (`"+p`) uses the editor's in-process `+` register rather than querying the terminal clipboard.
- **Termux (Android `aarch64`):** `Makefile` auto-omits x86-64 flags; verify TrueColor via `COLORTERM=truecolor` or rely on the automatic 256-color fallback.
- **Windows (`mingw-w64`):** `#ifdef _WIN32` Console VT, `FindFirstFileA`, `QueryPerformanceCounter`, and `MoveFileExA` guards are in place, but Windows builds and runtime behavior were not executed in this Linux container.
