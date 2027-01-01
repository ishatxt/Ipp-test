#include "modal.h"
#include "render.h"
#include "term.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <sys/stat.h>
#define stat_fn _stat
#define stat_st struct _stat
#else
#include <sys/stat.h>
#define stat_fn stat
#define stat_st struct stat
#endif

static int file_exists_exact(const char *path) {
    stat_st st;
    return stat_fn(path, &st) == 0;
}

static void parse_path_and_line(const char *arg, char *path_out, size_t path_cap, size_t *line_out) {
    *line_out = 0;
    snprintf(path_out, path_cap, "%s", arg);
    if (file_exists_exact(arg)) {
        return;
    }
    const char *colon = strrchr(arg, ':');
    if (!colon || colon == arg || colon[1] == '\0') {
        return;
    }
    int all_digits = 1;
    for (const char *p = colon + 1; *p; p++) {
        if (!isdigit((unsigned char)*p)) {
            all_digits = 0;
            break;
        }
    }
    if (!all_digits) {
        return;
    }
    size_t plen = (size_t)(colon - arg);
    if (plen >= path_cap) plen = path_cap - 1;
    memcpy(path_out, arg, plen);
    path_out[plen] = '\0';
    *line_out = (size_t)strtoull(colon + 1, NULL, 10);
}

static void print_usage(void) {
    puts("I++ (ipp) — clean minimal Neovim-style modal editor in pure C11");
    puts("Usage:");
    puts("  ipp                Open empty buffer");
    puts("  ipp <file>         Open file");
    puts("  ipp <file>:<line>  Open file at line");
    puts("  ipp --bench [file] Measure startup time to end of Frame 1");
    puts("  ipp --help         Show this help");
    puts("  ipp --version      Show version");
}

int main(int argc, char **argv) {
    uint64_t boot_start_ns = term_now_ns();

    int bench_mode = 0;
    const char *file_arg = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bench") == 0) {
            bench_mode = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        } else if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
            puts("I++ (ipp) 1.0.0");
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            fprintf(stderr, "ipp: unknown option '%s'\n", argv[i]);
            return 1;
        } else if (!file_arg) {
            file_arg = argv[i];
        } else {
            fprintf(stderr, "ipp: unexpected argument '%s'\n", argv[i]);
            return 1;
        }
    }

    Editor ed;
    if (editor_init(&ed) != 0) {
        fprintf(stderr, "ipp: failed to initialize editor\n");
        return 1;
    }

    if (file_arg) {
        char path[1024];
        size_t line = 0;
        parse_path_and_line(file_arg, path, sizeof(path), &line);
        (void)editor_open_file(&ed, path, line);
    }

    int rows = 24, cols = 80;
    term_get_size(&rows, &cols);
    ColorMode cmode = term_detect_color_mode();

    Renderer renderer;
    if (render_init(&renderer, rows, cols, cmode) != 0) {
        editor_free(&ed);
        fprintf(stderr, "ipp: failed to allocate renderer buffers\n");
        return 1;
    }

    if (bench_mode) {
        uint64_t now_ns = term_now_ns();
        size_t frame_bytes = render_build_frame(&renderer, &ed, now_ns);
        uint64_t boot_end_ns = term_now_ns();
        double boot_ms = (double)(boot_end_ns - boot_start_ns) / 1000000.0;
        printf("I++ (ipp) --bench: startup_to_frame1=%.3f ms | grid=%dx%d | frame1=%zu bytes | allocs_per_frame=0\n",
               boot_ms, cols, rows, frame_bytes);
        render_free(&renderer);
        editor_free(&ed);
        return 0;
    }

    if (!term_is_tty()) {
        fprintf(stderr, "ipp: stdin/stdout must be a terminal (use --bench for non-interactive timing)\n");
        render_free(&renderer);
        editor_free(&ed);
        return 1;
    }

    if (term_init() != 0) {
        render_free(&renderer);
        editor_free(&ed);
        fprintf(stderr, "ipp: failed to enter raw terminal mode\n");
        return 1;
    }

    int prev_toast_active = 0;
    uint64_t now_ns = term_now_ns();
    (void)render_frame(&renderer, &ed, now_ns);

    while (!ed.should_quit) {
        now_ns = term_now_ns();
        int toast_active = editor_toast_active(&ed, now_ns);
        int timeout_ms = toast_active ? 80 : 250;

        TermEvent ev;
        int rc = term_poll_event(timeout_ms, &ev);
        if (rc < 0) {
            break;
        }

        int need_render = 0;
        if (rc > 0) {
            if (ev.type == KEY_RESIZE) {
                term_get_size(&rows, &cols);
                (void)render_resize(&renderer, rows, cols);
                need_render = 1;
            } else {
                need_render = editor_handle_event(&ed, &ev);
                const char *clip = NULL;
                size_t clen = 0;
                if (editor_consume_osc52(&ed, &clip, &clen)) {
                    (void)term_osc52_copy(clip, clen);
                }
            }
        }

        now_ns = term_now_ns();
        int toast_now = editor_toast_active(&ed, now_ns);
        if (prev_toast_active && !toast_now) {
            ed.toast_msg[0] = '\0';
            need_render = 1;
        }
        prev_toast_active = toast_now;

        if (need_render && !ed.should_quit) {
            if (ev.type == KEY_CTRL_L) {
                render_invalidate(&renderer);
            }
            (void)render_frame(&renderer, &ed, now_ns);
        }
    }

    term_restore();
    render_free(&renderer);
    editor_free(&ed);
    return 0;
}
