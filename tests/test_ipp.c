#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "../src/buffer.h"
#include "../src/modal.h"
#include "../src/render.h"
#include "../src/syntax.h"
#include "../src/theme.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_pass = 0;
static int g_fail = 0;

#define ASSERT_TRUE(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        g_fail++; \
        return; \
    } \
} while (0)

#define ASSERT_EQ_SIZE(a, b, msg) do { \
    size_t _a = (size_t)(a), _b = (size_t)(b); \
    if (_a != _b) { \
        fprintf(stderr, "FAIL [%s:%d]: %s (got %zu, expected %zu)\n", \
                __FILE__, __LINE__, (msg), _a, _b); \
        g_fail++; \
        return; \
    } \
} while (0)

#define ASSERT_STREQ(a, b, msg) do { \
    const char *_a = (a) ? (a) : ""; \
    const char *_b = (b) ? (b) : ""; \
    if (strcmp(_a, _b) != 0) { \
        fprintf(stderr, "FAIL [%s:%d]: %s (got \"%s\", expected \"%s\")\n", \
                __FILE__, __LINE__, (msg), _a, _b); \
        g_fail++; \
        return; \
    } \
} while (0)

#define RUN_TEST(fn) do { \
    int _before = g_fail; \
    fn(); \
    if (g_fail == _before) { \
        g_pass++; \
        printf("  PASS %s\n", #fn); \
    } \
} while (0)

static void send_key(Editor *ed, KeyType type, uint32_t ch) {
    TermEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.ch = ch;
    editor_handle_event(ed, &ev);
}

static void send_str(Editor *ed, const char *s) {
    size_t len = strlen(s);
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t adv = utf8_decode(s + i, len - i, &cp);
        if (cp == '\n') send_key(ed, KEY_ENTER, '\n');
        else if (cp == '\t') send_key(ed, KEY_TAB, '\t');
        else send_key(ed, KEY_CHAR, cp);
        i += adv;
    }
}

static void send_esc(Editor *ed) {
    send_key(ed, KEY_ESC, 0);
}

static char *read_raw_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    if (len_out) *len_out = n;
    return buf;
}

static void test_utf8_safety(void) {
    const char *sample = "a\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80z"; /* a é 中 😀 z */
    size_t slen = strlen(sample);
    ASSERT_EQ_SIZE(slen, 11, "UTF-8 byte length");

    size_t p = 0;
    uint32_t cp = 0;
    p += utf8_decode(sample + p, slen - p, &cp);
    ASSERT_EQ_SIZE(cp, 'a', "ASCII codepoint");
    p += utf8_decode(sample + p, slen - p, &cp);
    ASSERT_EQ_SIZE(cp, 0x00E9, "2-byte codepoint");
    p += utf8_decode(sample + p, slen - p, &cp);
    ASSERT_EQ_SIZE(cp, 0x4E2D, "3-byte CJK codepoint");
    ASSERT_EQ_SIZE(utf8_char_width(cp), 2, "CJK width == 2");
    p += utf8_decode(sample + p, slen - p, &cp);
    ASSERT_EQ_SIZE(cp, 0x1F600, "4-byte emoji codepoint");
    ASSERT_EQ_SIZE(utf8_char_width(cp), 2, "Emoji width == 2");
    p += utf8_decode(sample + p, slen - p, &cp);
    ASSERT_EQ_SIZE(cp, 'z', "Trailing ASCII");

    ASSERT_EQ_SIZE(utf8_prev_char(sample, 10), 6, "prev from 'z' lands on emoji start");
    ASSERT_EQ_SIZE(utf8_prev_char(sample, 6), 3, "prev from emoji lands on CJK start");
    ASSERT_EQ_SIZE(utf8_prev_char(sample, 3), 1, "prev from CJK lands on é start");
    ASSERT_EQ_SIZE(utf8_clamp_boundary(sample, slen, 8), 6, "clamp inside emoji snaps to start");
    ASSERT_EQ_SIZE(utf8_display_col(sample, slen, slen, 4), 7, "display col: 1+1+2+2+1");

    /* Invalid continuation / truncated sequence safety */
    const char bad[] = { (char)0xF0, (char)0x9F, 0x41 };
    size_t adv = utf8_decode(bad, sizeof(bad), &cp);
    ASSERT_EQ_SIZE(adv, 1, "truncated sequence advances safely by 1");
    ASSERT_EQ_SIZE(cp, 0xFFFD, "truncated sequence yields replacement char");
}

static void test_atomic_save_and_eol(void) {
    char dir_tmpl[] = "/tmp/ipp_test_XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    ASSERT_TRUE(dir != NULL, "mkdtemp succeeded");

    char crlf_path[256];
    snprintf(crlf_path, sizeof(crlf_path), "%s/win.txt", dir);

    /* Write CRLF fixture */
    FILE *f = fopen(crlf_path, "wb");
    ASSERT_TRUE(f != NULL, "create crlf fixture");
    fputs("alpha\r\nbeta\r\n", f);
    fclose(f);
    chmod(crlf_path, 0640);

    Buffer b;
    ASSERT_TRUE(buf_init(&b) == 0, "buf_init");
    char err[128];
    ASSERT_TRUE(buf_load(&b, crlf_path, err, sizeof(err)) == 0, "buf_load crlf");
    ASSERT_EQ_SIZE(b.eol, EOL_CRLF, "detected CRLF");
    ASSERT_EQ_SIZE(b.line_count, 2, "two lines loaded");
    ASSERT_STREQ(buf_line_cstr(&b, 0, NULL), "alpha", "line 0 stripped CR");
    ASSERT_STREQ(buf_line_cstr(&b, 1, NULL), "beta", "line 1 stripped CR");

    /* Modify and atomic save */
    ASSERT_TRUE(buf_insert_bytes(&b, 1, 4, "!", 1, 1, 4) == 0, "insert !");
    ASSERT_TRUE(b.modified == 1, "modified flag set");
    ASSERT_TRUE(buf_save(&b, NULL, err, sizeof(err)) == 0, "atomic save crlf");
    ASSERT_TRUE(b.modified == 0, "modified flag cleared after save");

    size_t raw_len = 0;
    char *raw = read_raw_file(crlf_path, &raw_len);
    ASSERT_TRUE(raw != NULL, "read saved file");
    ASSERT_STREQ(raw, "alpha\r\nbeta!\r\n", "CRLF preserved verbatim");
    free(raw);

    struct stat st;
    ASSERT_TRUE(stat(crlf_path, &st) == 0, "stat saved file");
    ASSERT_EQ_SIZE(st.st_mode & 0777, 0640, "file permissions preserved");

    /* Ensure no leftover temp files exist in directory */
    DIR *dp = opendir(dir);
    ASSERT_TRUE(dp != NULL, "opendir");
    int tmp_leftovers = 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strstr(de->d_name, ".ipp_tmp_")) tmp_leftovers++;
    }
    closedir(dp);
    ASSERT_EQ_SIZE(tmp_leftovers, 0, "no leftover .ipp_tmp_ files");

    buf_free(&b);

    /* Test LF preservation too */
    char lf_path[256];
    snprintf(lf_path, sizeof(lf_path), "%s/unix.txt", dir);
    f = fopen(lf_path, "wb");
    fputs("one\ntwo\n", f);
    fclose(f);
    ASSERT_TRUE(buf_init(&b) == 0, "buf_init lf");
    ASSERT_TRUE(buf_load(&b, lf_path, err, sizeof(err)) == 0, "buf_load lf");
    ASSERT_EQ_SIZE(b.eol, EOL_LF, "detected LF");
    ASSERT_TRUE(buf_save(&b, NULL, err, sizeof(err)) == 0, "atomic save lf");
    raw = read_raw_file(lf_path, &raw_len);
    ASSERT_STREQ(raw, "one\ntwo\n", "LF preserved verbatim");
    free(raw);
    buf_free(&b);

    unlink(crlf_path);
    unlink(lf_path);
    rmdir(dir);
}

static void test_undo_redo_roundtrip(void) {
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");

    send_key(&ed, KEY_CHAR, 'i');
    send_str(&ed, "hello\nworld");
    send_esc(&ed);
    ASSERT_EQ_SIZE(ed.buf.line_count, 2, "two lines after insert");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "hello", "line 0");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "world", "line 1");
    ASSERT_TRUE(ed.buf.modified == 1, "modified after insert");

    /* Undo entire insert session in one step */
    send_key(&ed, KEY_CHAR, 'u');
    ASSERT_EQ_SIZE(ed.buf.line_count, 1, "undo restored 1 line");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "", "undo restored empty line");
    ASSERT_TRUE(ed.buf.modified == 0, "modified cleared when undone to initial state");

    /* Redo with Ctrl+R */
    send_key(&ed, KEY_CTRL_R, 0);
    ASSERT_EQ_SIZE(ed.buf.line_count, 2, "redo restored 2 lines");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "hello", "redo line 0");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "world", "redo line 1");
    ASSERT_TRUE(ed.buf.modified == 1, "modified restored after redo");

    /* Delete line via dd, undo, redo */
    send_str(&ed, "dd");
    ASSERT_EQ_SIZE(ed.buf.line_count, 1, "dd deleted line 1");
    send_key(&ed, KEY_CHAR, 'u');
    ASSERT_EQ_SIZE(ed.buf.line_count, 2, "undo restored deleted line");
    send_key(&ed, KEY_CTRL_R, 0);
    ASSERT_EQ_SIZE(ed.buf.line_count, 1, "redo re-deleted line");

    editor_free(&ed);
}

static void test_modal_motions_and_operators(void) {
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");

    send_key(&ed, KEY_CHAR, 'i');
    send_key(&ed, KEY_PASTE_BEGIN, 0);
    send_str(&ed,
             "int main(void) {\n"
             "    const char *msg = \"hello world\";\n"
             "    int x = 1 + 2;\n"
             "    int y = 3;\n"
             "    int z = 4;\n"
             "    return 0;\n"
             "}\n");
    send_key(&ed, KEY_PASTE_END, 0);
    send_esc(&ed);

    /* gg / G / 1G / counts */
    send_str(&ed, "gg");
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "gg goes to line 0");
    send_str(&ed, "5j");
    ASSERT_EQ_SIZE(ed.cursor_row, 5, "5j moves down 5 lines");
    send_str(&ed, "G");
    ASSERT_EQ_SIZE(ed.cursor_row, 7, "G goes to EOF");
    send_str(&ed, "1G");
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "1G goes to line 1");

    /* % matching bracket across lines */
    send_str(&ed, "$%");
    ASSERT_EQ_SIZE(ed.cursor_row, 6, "% jumped from { to }");
    send_str(&ed, "%");
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "% jumped back to {");

    /* di" inside quoted string */
    send_str(&ed, "2G");
    send_str(&ed, "/hello\n");
    ASSERT_EQ_SIZE(ed.cursor_row, 1, "search found hello on line 2");
    send_str(&ed, "di\"");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "    const char *msg = \"\";", "di\" cleared string");

    /* ciw */
    send_str(&ed, "0w");
    send_str(&ed, "ciwstatic");
    send_esc(&ed);
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "    static char *msg = \"\";", "ciw replaced word");

    /* 3dw deletes "int ", "x ", "= " leaving "    1 + 2;" */
    send_str(&ed, "3G0w3dw");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "    1 + 2;", "3dw deleted 3 tokens");

    /* yy + p */
    send_str(&ed, "4Gyy");
    send_str(&ed, "p");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 4, NULL), "    int y = 3;", "yy+p duplicated line");

    /* da{ removes enclosing braces cleanly */
    send_str(&ed, "2G");
    send_str(&ed, "da{");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "int main(void) ", "da{ deleted block including braces");

    editor_free(&ed);
}

static void test_commands_and_search(void) {
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");

    send_key(&ed, KEY_CHAR, 'i');
    send_str(&ed, "alpha\nbeta\ngamma\nalpha");
    send_esc(&ed);

    /* :set rnu/nornu & transparent */
    ASSERT_TRUE(editor_exec_command(&ed, ":set nornu") == 0, ":set nornu");
    ASSERT_EQ_SIZE(ed.show_rnu, 0, "rnu disabled");
    ASSERT_TRUE(editor_exec_command(&ed, ":set rnu") == 0, ":set rnu");
    ASSERT_EQ_SIZE(ed.show_rnu, 1, "rnu enabled");
    ASSERT_TRUE(editor_exec_command(&ed, ":set transparent") == 0, ":set transparent");
    ASSERT_EQ_SIZE(ed.transparent, 1, "transparent enabled");

    /* :theme */
    ASSERT_TRUE(editor_exec_command(&ed, ":theme tokyo-night") == 0, ":theme tokyo-night");
    ASSERT_STREQ(theme_get(ed.theme_idx)->name, "tokyo-night", "theme switched");
    ASSERT_TRUE(editor_exec_command(&ed, ":theme nonexistent") < 0, "invalid theme fails");

    /* :<line> */
    ASSERT_TRUE(editor_exec_command(&ed, ":3") == 0, ":3 jump");
    ASSERT_EQ_SIZE(ed.cursor_row, 2, "cursor on line 3");

    /* :q blocked when dirty; :q! succeeds */
    ASSERT_TRUE(editor_exec_command(&ed, ":q") < 0, ":q blocked when modified");
    ASSERT_TRUE(ed.should_quit == 0, "still running");
    ASSERT_TRUE(editor_exec_command(&ed, ":q!") == 0, ":q! forces quit");
    ASSERT_TRUE(ed.should_quit == 1, "should_quit set");

    /* Search wrap-around via / and n */
    ed.should_quit = 0;
    send_str(&ed, "gg/alpha\n");
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "first alpha at line 0");
    send_str(&ed, "n");
    ASSERT_EQ_SIZE(ed.cursor_row, 3, "next alpha at line 3");
    send_str(&ed, "n");
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "wrap-around alpha at line 0");

    /* :w + :e */
    char path[] = "/tmp/ipp_cmd_test.txt";
    char wcmd[128];
    snprintf(wcmd, sizeof(wcmd), ":w %s", path);
    ASSERT_TRUE(editor_exec_command(&ed, wcmd) == 0, ":w <file>");
    ASSERT_TRUE(ed.buf.modified == 0, "buffer clean after :w");
    ASSERT_TRUE(ed.toast_msg[0] != '\0', "save toast triggered");

    char ecmd[128];
    snprintf(ecmd, sizeof(ecmd), ":e %s", path);
    ASSERT_TRUE(editor_exec_command(&ed, ecmd) == 0, ":e <file>");
    ASSERT_EQ_SIZE(ed.buf.line_count, 4, "reopened 4 lines");
    unlink(path);

    editor_free(&ed);
}

static void test_syntax_and_renderer(void) {
    ASSERT_EQ_SIZE(syntax_detect("main.c"), LANG_C, "detect C");
    ASSERT_EQ_SIZE(syntax_detect("lib.rs"), LANG_RUST, "detect Rust");
    ASSERT_EQ_SIZE(syntax_detect("app.py"), LANG_PYTHON, "detect Python");
    ASSERT_EQ_SIZE(syntax_detect("index.tsx"), LANG_JS, "detect TS/JS");
    ASSERT_EQ_SIZE(syntax_detect("run.sh"), LANG_SHELL, "detect Shell");
    ASSERT_EQ_SIZE(syntax_detect("data.json"), LANG_JSON, "detect JSON");
    ASSERT_EQ_SIZE(syntax_detect("README.md"), LANG_MARKDOWN, "detect Markdown");

    uint8_t toks[128];
    const char *cline = "int foo = 42; // hi";
    int in_blk = syntax_highlight_line(LANG_C, cline, strlen(cline), 0, toks);
    ASSERT_EQ_SIZE(in_blk, 0, "no open block comment");
    ASSERT_EQ_SIZE(toks[0], TOK_TYPE, "int highlighted as type");
    ASSERT_EQ_SIZE(toks[10], TOK_NUMBER, "42 highlighted as number");
    ASSERT_EQ_SIZE(toks[15], TOK_COMMENT, "// highlighted as comment");

    /* Verify renderer Frame 1 emits DEC Synchronized Output + ~ below EOF + toast box */
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");
    send_key(&ed, KEY_CHAR, 'i');
    send_str(&ed, "int main() { return 0; }");
    send_esc(&ed);
    ed.lang = LANG_C;
    editor_show_toast(&ed, "Saved main.c", 0, 5000);

    Renderer r;
    ASSERT_TRUE(render_init(&r, 24, 80, COLOR_MODE_TRUECOLOR) == 0, "render_init");
    uint64_t now = term_now_ns();
    size_t bytes = render_build_frame(&r, &ed, now);
    ASSERT_TRUE(bytes > 0, "frame bytes > 0");
    ASSERT_TRUE(bytes < r.arena_cap, "frame fits in pre-allocated arena");
    /* Null-terminate temporarily for strstr check inside arena buffer */
    r.frame_arena[bytes] = '\0';
    ASSERT_TRUE(strstr(r.frame_arena, "\x1b[?2026h") != NULL, "DEC sync start present");
    ASSERT_TRUE(strstr(r.frame_arena, "\x1b[?2026l") != NULL, "DEC sync end present");
    ASSERT_TRUE(strstr(r.frame_arena, "\xE2\x95\xAD") != NULL, "rounded toast corner ╭ present");
    ASSERT_TRUE(strstr(r.frame_arena, "Saved main.c") != NULL, "toast message present");
    ASSERT_TRUE(strstr(r.frame_arena, "NORMAL") != NULL, "statusline mode present");
    ASSERT_TRUE(strstr(r.frame_arena, "~") != NULL, "EOF tilde present");

    /* Second unchanged frame should be tiny (dirty-cell diffing!) */
    size_t bytes2 = render_build_frame(&r, &ed, now);
    ASSERT_TRUE(bytes2 < 128, "unchanged frame emits minimal bytes");

    /* 256-color fallback & neon theme preset check */
    ASSERT_TRUE(theme_rgb_to_256(theme_get(0)->mode_normal_bg) >= 16, "256-color quantized");
    int neon_idx = theme_find("neon");
    ASSERT_TRUE(neon_idx >= 0, "neon theme preset exists");
    ASSERT_STREQ(theme_get(neon_idx)->name, "neon", "neon theme name matches");
    ASSERT_TRUE(theme_rgb_to_256(theme_get(neon_idx)->gutter_active_fg) >= 16, "neon cyan 256-color fallback");
    ASSERT_TRUE(theme_rgb_to_256(theme_get(neon_idx)->mode_visual_bg) >= 16, "neon magenta 256-color fallback");

    render_free(&r);
    editor_free(&ed);
}

static void test_fuzzy_matching(void) {
    int pos[16], pc = 0;
    int s_exact = fuzzy_score("main.c", "src/main.c", pos, 16, &pc);
    int s_sub = fuzzy_score("mc", "src/main.c", pos, 16, &pc);
    ASSERT_TRUE(s_exact > s_sub, "exact basename match outranks sparse subsequence");
    ASSERT_TRUE(s_sub >= 0, "subsequence mc matches src/main.c");
    ASSERT_EQ_SIZE(pc, 2, "two match positions recorded");
    ASSERT_EQ_SIZE(pos[0], 4, "first match 'm' at index 4");
    ASSERT_EQ_SIZE(pos[1], 9, "second match 'c' at index 9");
    int s_miss = fuzzy_score("zzz", "src/main.c", pos, 16, &pc);
    ASSERT_TRUE(s_miss < 0, "non-matching pattern returns -1");

    int s_empty = fuzzy_score("", "src/render.c", pos, 16, &pc);
    ASSERT_EQ_SIZE(s_empty, 0, "empty pattern matches with score 0");

    /* Case-insensitive boundary preference */
    int s_bound = fuzzy_score("rb", "src/render_buf.c", pos, 16, &pc);
    int s_mid = fuzzy_score("rb", "src/arbiter.c", pos, 16, &pc);
    ASSERT_TRUE(s_bound > s_mid, "word-boundary match outranks mid-word match");
}

static void test_split_layout_math(void) {
    Layout l;
    layout_init(&l);
    layout_compute(&l, 0, 0, 22, 80);
    ASSERT_EQ_SIZE(layout_pane_count(&l), 1, "initial 1 pane");
    ASSERT_EQ_SIZE(l.divider_count, 0, "no dividers initially");

    int p1 = -1;
    ASSERT_TRUE(layout_split(&l, 0, SPLIT_VERT, &p1) == 0, "vertical split succeeds");
    layout_compute(&l, 0, 0, 22, 80);
    ASSERT_EQ_SIZE(layout_pane_count(&l), 2, "2 panes after vsp");
    ASSERT_EQ_SIZE(l.divider_count, 1, "1 vertical divider");

    const PaneRect *r0 = layout_find_rect(&l, 0);
    const PaneRect *r1 = layout_find_rect(&l, p1);
    ASSERT_TRUE(r0 != NULL && r1 != NULL, "both pane rects exist");
    ASSERT_EQ_SIZE(r0->cols + 1 + r1->cols, 80, "widths + divider fill 80 cols");

    int div_node = layout_hit_divider(&l, 5, r0->cols);
    ASSERT_TRUE(div_node >= 0, "hit-test finds vertical divider");
    ASSERT_TRUE(layout_resize_divider(&l, div_node, 5, 25), "resize divider moves ratio");
    layout_compute(&l, 0, 0, 22, 80);
    r0 = layout_find_rect(&l, 0);
    ASSERT_TRUE(r0->cols >= 22 && r0->cols <= 28, "divider resized near col 25");

    /* Navigation h / l */
    ASSERT_EQ_SIZE(layout_navigate(&l, 0, 'l'), (size_t)p1, "nav right moves to p1");
    ASSERT_EQ_SIZE(layout_navigate(&l, p1, 'h'), 0, "nav left moves to p0");

    /* Horizontal split on p1 and nav j / k */
    int p2 = -1;
    ASSERT_TRUE(layout_split(&l, p1, SPLIT_HORIZ, &p2) == 0, "horizontal split succeeds");
    layout_compute(&l, 0, 0, 22, 80);
    ASSERT_EQ_SIZE(layout_navigate(&l, p1, 'j'), (size_t)p2, "nav down moves to p2");
    ASSERT_EQ_SIZE(layout_navigate(&l, p2, 'k'), (size_t)p1, "nav up moves to p1");

    /* Close p2 -> back to 2 panes */
    int next_active = -1;
    ASSERT_TRUE(layout_close(&l, p2, &next_active) == 0, "close p2 succeeds");
    layout_compute(&l, 0, 0, 22, 80);
    ASSERT_EQ_SIZE(layout_pane_count(&l), 2, "2 panes after close");

    /* Verify vertical split renders thin divider │ in frame */
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");
    ASSERT_TRUE(editor_exec_command(&ed, ":vsp") == 0, ":vsp command");
    Renderer r;
    ASSERT_TRUE(render_init(&r, 24, 80, COLOR_MODE_TRUECOLOR) == 0, "render_init");
    size_t n = render_build_frame(&r, &ed, term_now_ns());
    r.frame_arena[n] = '\0';
    ASSERT_TRUE(strstr(r.frame_arena, "\xE2\x94\x82") != NULL, "vertical divider │ rendered");

    /* Ctrl+W h / l / q via event API */
    TermEvent cw;
    memset(&cw, 0, sizeof(cw));
    cw.type = KEY_CTRL_W;
    editor_handle_event(&ed, &cw);
    send_key(&ed, KEY_CHAR, 'h');
    ASSERT_EQ_SIZE(ed.layout.active_pane, 0, "Ctrl+W h focuses left pane");
    editor_handle_event(&ed, &cw);
    send_key(&ed, KEY_CHAR, 'q');
    ASSERT_EQ_SIZE(layout_pane_count(&ed.layout), 1, "Ctrl+W q closes pane");

    render_free(&r);
    editor_free(&ed);
}

static void test_dot_repeat_and_registers(void) {
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");

    send_key(&ed, KEY_CHAR, 'i');
    send_key(&ed, KEY_PASTE_BEGIN, 0);
    send_str(&ed, "alpha one\nbeta two\ngamma three\ndelta four");
    send_key(&ed, KEY_PASTE_END, 0);
    send_esc(&ed);

    /* Dot repeat on dd */
    send_str(&ed, "ggdd.");
    ASSERT_EQ_SIZE(ed.buf.line_count, 2, "dd followed by . deleted two lines");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "gamma three", "line 0 is gamma three");

    /* Dot repeat on ciwfoo<Esc> */
    send_str(&ed, "gg0ciwfoo");
    send_esc(&ed);
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "foo three", "ciwfoo replaced first word");
    send_str(&ed, "j0.");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "foo four", ". repeated ciwfoo on next line");

    /* Dot repeat on x */
    send_str(&ed, "gg0x.");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "o three", "x then . deleted two chars");

    /* System clipboard register "+y / "+p sets OSC 52 flag */
    send_str(&ed, "gg\"+yy");
    const char *clip = NULL;
    size_t clen = 0;
    ASSERT_TRUE(editor_consume_osc52(&ed, &clip, &clen) == 1, "OSC 52 pending after \"+yy");
    ASSERT_STREQ(clip, "o three", "plus register captured line");
    send_str(&ed, "G\"+p");
    ASSERT_EQ_SIZE(ed.buf.line_count, 3, "\"+p pasted line from plus register");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "o three", "pasted text matches");

    editor_free(&ed);
}

static void test_substitute_search_and_theme_picker(void) {
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");

    send_key(&ed, KEY_CHAR, 'i');
    send_key(&ed, KEY_PASTE_BEGIN, 0);
    send_str(&ed, "foo bar foo\nbaz foo qux\nend foo");
    send_key(&ed, KEY_PASTE_END, 0);
    send_esc(&ed);

    /* Global substitute :%s/old/new/g */
    ASSERT_TRUE(editor_exec_command(&ed, ":%s/foo/mint/g") == 0, ":%s/foo/mint/g");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "mint bar mint", "line 0 all replaced");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "baz mint qux", "line 1 replaced");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "end mint", "line 2 replaced");

    /* Single-line non-global :s */
    send_str(&ed, "gg");
    ASSERT_TRUE(editor_exec_command(&ed, ":s/mint/ipp/") == 0, ":s replaces first on line");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "ipp bar mint", "only first match replaced");

    /* Confirm prompt :%s/mint/X/gc (n, y, a) */
    ASSERT_TRUE(editor_exec_command(&ed, ":%s/mint/X/gc") == 0, "start confirm replace");
    ASSERT_TRUE(ed.confirm_replace == 1, "confirm_replace active");
    send_key(&ed, KEY_CHAR, 'n'); /* skip line 0 mint */
    send_key(&ed, KEY_CHAR, 'y'); /* replace line 1 mint */
    send_key(&ed, KEY_CHAR, 'a'); /* replace remaining (line 2) */
    ASSERT_TRUE(ed.confirm_replace == 0, "confirm_replace finished");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "ipp bar mint", "skipped line 0");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "baz X qux", "replaced line 1");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "end X", "replaced line 2");

    /* Live incremental search + :noh */
    send_str(&ed, "gg/baz");
    ASSERT_EQ_SIZE(ed.search_hl_active, 1, "incremental search activated highlights");
    ASSERT_EQ_SIZE(ed.cursor_row, 1, "incremental preview jumped to baz");
    send_esc(&ed); /* cancel restores origin */
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "Esc restored pre-search cursor");

    send_str(&ed, "/baz\n");
    ASSERT_EQ_SIZE(ed.search_hl_active, 1, "confirmed search highlights on");
    ASSERT_TRUE(editor_exec_command(&ed, ":noh") == 0, ":noh");
    ASSERT_EQ_SIZE(ed.search_hl_active, 0, ":noh cleared highlights");

    /* Backward search ? */
    send_str(&ed, "G?ipp\n");
    ASSERT_EQ_SIZE(ed.cursor_row, 0, "? found ipp backward");

    /* Theme picker live preview & Esc restore */
    int orig = ed.theme_idx;
    ASSERT_TRUE(editor_exec_command(&ed, ":theme") == 0, ":theme opens picker");
    ASSERT_EQ_SIZE(ed.theme_picker_open, 1, "theme picker open");
    send_key(&ed, KEY_ARROW_DOWN, 0);
    ASSERT_TRUE(ed.theme_idx != orig, "live preview changed theme_idx");
    send_esc(&ed);
    ASSERT_EQ_SIZE(ed.theme_picker_open, 0, "picker closed on Esc");
    ASSERT_EQ_SIZE(ed.theme_idx, (size_t)orig, "Esc restored original theme");

    /* Double-click selects word; triple-click selects line */
    TermEvent mc;
    memset(&mc, 0, sizeof(mc));
    mc.type = KEY_MOUSE;
    mc.mouse_action = MOUSE_PRESS;
    mc.mouse_btn = 0;
    mc.mouse_row = 0;
    mc.mouse_col = ed.gutter_width + 1;
    editor_handle_event(&ed, &mc);
    editor_handle_event(&ed, &mc);
    ASSERT_EQ_SIZE(ed.mode, MODE_VISUAL, "double-click entered VISUAL mode");
    size_t r0, c0, r1, c1;
    editor_visual_range(&ed, &r0, &c0, &r1, &c1);
    ASSERT_EQ_SIZE(c0, 0, "word starts at 0");
    ASSERT_EQ_SIZE(c1, 3, "word 'ipp' ends at 3");
    editor_handle_event(&ed, &mc);
    editor_visual_range(&ed, &r0, &c0, &r1, &c1);
    ASSERT_EQ_SIZE(c1, buf_line_len(&ed.buf, 0), "triple-click selected entire line");

    editor_free(&ed);
}

static void test_hardening_edge_cases(void) {
    /* 1. Atomic save rollback: never truncates or leaks temp files on failure */
    char dir_tmpl[] = "/tmp/ipp_hard_XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    ASSERT_TRUE(dir != NULL, "mkdtemp");

    char empty_path[256];
    snprintf(empty_path, sizeof(empty_path), "%s/empty.txt", dir);
    FILE *ef = fopen(empty_path, "wb");
    ASSERT_TRUE(ef != NULL, "create empty file");
    fclose(ef);

    Buffer b;
    char err[128];
    ASSERT_TRUE(buf_init(&b) == 0, "buf_init");
    ASSERT_TRUE(buf_load(&b, empty_path, err, sizeof(err)) == 0, "load zero-length file");
    ASSERT_EQ_SIZE(b.line_count, 1, "zero-length file has 1 empty line");
    ASSERT_STREQ(buf_line_cstr(&b, 0, NULL), "", "line 0 empty");
    ASSERT_EQ_SIZE(b.modified, 0, "zero-length file clean");

    ASSERT_TRUE(buf_insert_bytes(&b, 0, 0, "keep-me", 7, 0, 0) == 0, "edit buffer");
    /* Save to directory path must fail cleanly without altering anything */
    ASSERT_TRUE(buf_save(&b, dir, err, sizeof(err)) < 0, "save to dir fails");
    ASSERT_TRUE(b.modified == 1, "buffer remains dirty after failed save");

    char trailing_slash[280];
    snprintf(trailing_slash, sizeof(trailing_slash), "%s/", dir);
    ASSERT_TRUE(buf_save(&b, trailing_slash, err, sizeof(err)) < 0, "save to trailing slash fails");

    char bad_parent[300];
    snprintf(bad_parent, sizeof(bad_parent), "%s/no_such_dir/file.txt", dir);
    ASSERT_TRUE(buf_save(&b, bad_parent, err, sizeof(err)) < 0, "save to missing dir fails");

    /* Existing zero-length file must still be untouched */
    struct stat st;
    ASSERT_TRUE(stat(empty_path, &st) == 0, "empty file still exists");
    ASSERT_EQ_SIZE(st.st_size, 0, "empty file not truncated or overwritten");

    /* Ensure zero leftover temp files */
    DIR *dp = opendir(dir);
    ASSERT_TRUE(dp != NULL, "opendir");
    int leftovers = 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strstr(de->d_name, ".ipp_tmp_")) leftovers++;
    }
    closedir(dp);
    ASSERT_EQ_SIZE(leftovers, 0, "no leftover temp files after failed saves");
    buf_free(&b);
    unlink(empty_path);
    rmdir(dir);

    /* 2. UTF-8 wide-char editing, deletion, visual selection, and horizontal scroll */
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");
    send_key(&ed, KEY_CHAR, 'i');
    send_str(&ed, "a\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80z"); /* a é 中 😀 z */
    send_key(&ed, KEY_ARROW_LEFT, 0); /* before z */
    send_key(&ed, KEY_BACKSPACE, 0);  /* deletes entire 4-byte 😀 */
    send_esc(&ed);
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "a\xC3\xA9\xE4\xB8\xADz", "backspace removed full 4-byte emoji");

    /* Visual delete on 3-byte CJK char 中 */
    send_str(&ed, "0llvd");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "a\xC3\xA9z", "vd removed full 3-byte CJK char");

    /* Narrow viewport horizontal scroll across remaining UTF-8 */
    Renderer r;
    ASSERT_TRUE(render_init(&r, 10, 20, COLOR_MODE_TRUECOLOR) == 0, "narrow render_init");
    size_t fb = render_build_frame(&r, &ed, term_now_ns());
    ASSERT_TRUE(fb > 0, "narrow UTF-8 frame built cleanly");
    render_free(&r);

    /* 3. Bracketed paste safety: ignored in NORMAL, verbatim (no CR / no double-indent) in INSERT */
    send_key(&ed, KEY_PASTE_BEGIN, 0);
    send_str(&ed, "IGNORED");
    send_key(&ed, KEY_PASTE_END, 0);
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "a\xC3\xA9z", "paste ignored in NORMAL mode");

    send_str(&ed, "A");
    send_key(&ed, KEY_PASTE_BEGIN, 0);
    send_str(&ed, "\r\n  pasted");
    send_key(&ed, KEY_PASTE_END, 0);
    send_esc(&ed);
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "  pasted", "pasted line has no stray CR or extra indent");

    /* 4. Ctrl+Q unsaved prompt and clean quit */
    send_key(&ed, KEY_CTRL_Q, 0);
    ASSERT_EQ_SIZE(ed.should_quit, 0, "Ctrl+Q blocked when dirty");
    ASSERT_TRUE(ed.toast_msg[0] != '\0', "Ctrl+Q shows unsaved toast");
    ASSERT_TRUE(editor_exec_command(&ed, ":q!") == 0, ":q! clears run");
    ed.should_quit = 0;
    ed.buf.modified = 0;
    send_key(&ed, KEY_CTRL_Q, 0);
    ASSERT_EQ_SIZE(ed.should_quit, 1, "Ctrl+Q exits cleanly when unmodified");

    /* 5. Invalid ':' commands fail cleanly without crashing or corrupting buffer */
    ASSERT_TRUE(editor_exec_command(&ed, ":bogus") < 0, ":bogus rejected");
    ASSERT_TRUE(editor_exec_command(&ed, ":set nope") < 0, ":set nope rejected");
    ASSERT_TRUE(editor_exec_command(&ed, ":theme nope") < 0, ":theme nope rejected");
    ASSERT_TRUE(editor_exec_command(&ed, ":%s") < 0, "malformed :%s rejected");
    ASSERT_TRUE(editor_exec_command(&ed, ":e") < 0, "empty :e rejected");
    ASSERT_EQ_SIZE(ed.buf.line_count, 2, "buffer intact after invalid commands");

    /* 6. Fuzzy finder cleanup & symlink-safe scan */
    finder_open(&ed.finder, ".");
    ASSERT_TRUE(ed.finder.open == 1, "finder opened");
    ASSERT_TRUE(ed.finder.file_count > 0, "finder scanned workspace files");
    finder_close(&ed.finder);

    editor_free(&ed);
}

static void test_multicursor_and_utf8(void) {
    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");

    /* Load 3 lines containing 4 occurrences of "foo" (two on line 0!) */
    send_key(&ed, KEY_CHAR, 'i');
    send_key(&ed, KEY_PASTE_BEGIN, 0);
    send_str(&ed, "foo bar foo\nalpha foo\nfoo omega");
    send_key(&ed, KEY_PASTE_END, 0);
    send_key(&ed, KEY_ESC, 0);

    /* Move to (0,0) and press Ctrl+D 3 times to spawn 4 cursors */
    send_str(&ed, "gg0");
    send_key(&ed, KEY_CTRL_D, 0);
    ASSERT_EQ_SIZE(ed.mc.count, 2, "Ctrl+D spawns 2nd cursor on same line");
    send_key(&ed, KEY_CTRL_D, 0);
    ASSERT_EQ_SIZE(ed.mc.count, 3, "Ctrl+D spawns 3rd cursor");
    send_key(&ed, KEY_CTRL_D, 0);
    ASSERT_EQ_SIZE(ed.mc.count, 4, "Ctrl+D spawns 4th cursor");

    /* Verify rendered frame displays MULTI x4 badge */
    Renderer r;
    ASSERT_TRUE(render_init(&r, 24, 80, COLOR_MODE_TRUECOLOR) == 0, "render_init");
    size_t fb = render_build_frame(&r, &ed, term_now_ns());
    ASSERT_TRUE(fb > 0, "multicursor frame built");
    r.frame_arena[fb] = '\0';
    ASSERT_TRUE(strstr(r.frame_arena, "MULTI") != NULL, "statusline shows MULTI badge");
    ASSERT_TRUE(strstr(r.frame_arena, "\xC3\x97" "4") != NULL, "statusline shows x4 count");
    render_free(&r);

    /* Insert multi-byte UTF-8 prefix across ALL 4 cursors simultaneously, backspace one, then type ASCII */
    send_key(&ed, KEY_CHAR, 'i');
    send_key(&ed, KEY_CHAR, 0x00E9); /* é (2 bytes) */
    send_key(&ed, KEY_CHAR, 'X');
    send_key(&ed, KEY_BACKSPACE, 0);
    send_key(&ed, KEY_CHAR, '!');
    send_key(&ed, KEY_ESC, 0);

    ASSERT_EQ_SIZE(ed.mc.count, 1, "Esc collapses back to primary cursor");
    ASSERT_EQ_SIZE(ed.mode, MODE_NORMAL, "Esc returns to NORMAL mode");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "\xC3\xA9!foo bar \xC3\xA9!foo", "line 0 both same-line cursors edited");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "alpha \xC3\xA9!foo", "line 1 cursor edited");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "\xC3\xA9!foo omega", "line 2 cursor edited");

    /* Single atomic undo reverts ALL 4 cursors in ONE step! */
    send_key(&ed, KEY_CHAR, 'u');
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "foo bar foo", "single undo reverted line 0");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "alpha foo", "single undo reverted line 1");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "foo omega", "single undo reverted line 2");

    /* Alt+Down vertical multicursor spawn + dedup on collision */
    send_str(&ed, "gg0");
    TermEvent alt_dn;
    memset(&alt_dn, 0, sizeof(alt_dn));
    alt_dn.type = KEY_ARROW_DOWN;
    alt_dn.alt = 1;
    editor_handle_event(&ed, &alt_dn);
    editor_handle_event(&ed, &alt_dn);
    ASSERT_EQ_SIZE(ed.mc.count, 3, "Alt+Down added cursors on 3 lines");
    send_key(&ed, KEY_CHAR, 'x'); /* deletes first char on all 3 lines */
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "oo bar foo", "x deleted line 0");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "lpha foo", "x deleted line 1");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 2, NULL), "oo omega", "x deleted line 2");
    send_key(&ed, KEY_CHAR, 'u');
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 0, NULL), "foo bar foo", "atomic undo reverted multicursor x");
    ASSERT_STREQ(buf_line_cstr(&ed.buf, 1, NULL), "alpha foo", "atomic undo reverted line 1 x");

    /* Alt+Left-Click toggle adds and removes secondary cursor */
    int gw = editor_gutter_width(&ed);
    TermEvent click;
    memset(&click, 0, sizeof(click));
    click.type = KEY_MOUSE;
    click.mouse_action = MOUSE_PRESS;
    click.mouse_btn = 0;
    click.alt = 1;
    click.mouse_row = 2;
    click.mouse_col = gw + 4;
    editor_handle_event(&ed, &click);
    ASSERT_EQ_SIZE(ed.mc.count, 2, "Alt+Click added secondary cursor");
    editor_handle_event(&ed, &click);
    ASSERT_EQ_SIZE(ed.mc.count, 1, "Alt+Click again toggled secondary cursor off");

    /* Collision dedup: two cursors on row 0 moving '0' merge to 1 */
    send_str(&ed, "gg0");
    click.mouse_row = 0;
    click.mouse_col = gw + 5;
    editor_handle_event(&ed, &click);
    ASSERT_EQ_SIZE(ed.mc.count, 2, "Alt+Click added same-line cursor");
    send_key(&ed, KEY_CHAR, '0');
    ASSERT_EQ_SIZE(ed.mc.count, 1, "overlapping cursors merged on 0 motion");

    editor_free(&ed);
}

static void test_themes_style_conf_and_replace(void) {
    static const char *EXPECTED_THEMES[] = {
        "neon", "obsidian-mint", "tokyo-night", "catppuccin-mocha",
        "gruvbox-dark", "nord", "rose-pine"
    };
    ASSERT_EQ_SIZE(theme_count(), 7, "7 curated themes registered");
    for (int i = 0; i < 7; i++) {
        int idx = theme_find(EXPECTED_THEMES[i]);
        ASSERT_TRUE(idx >= 0, "expected theme found");
        ASSERT_TRUE(theme_rgb_to_256(theme_get(idx)->mode_normal_bg) >= 16, "256-color fallback valid");
    }

    char conf_path[128];
    snprintf(conf_path, sizeof(conf_path), "/tmp/ipp_test_style_%d.conf", (int)getpid());
    (void)remove(conf_path);

    Editor ed;
    ASSERT_TRUE(editor_init(&ed) == 0, "editor_init");
    ASSERT_TRUE(editor_load_style(&ed, conf_path) != 0, "missing style.conf handled gracefully");

    ASSERT_TRUE(editor_exec_command(&ed, ":theme rose-pine") == 0, ":theme rose-pine");
    ASSERT_TRUE(editor_exec_command(&ed, ":set transparent") == 0, ":set transparent");
    ASSERT_TRUE(editor_exec_command(&ed, ":set nornu") == 0, ":set nornu");
    ASSERT_TRUE(editor_exec_command(&ed, ":set nocursorline") == 0, ":set nocursorline");
    ASSERT_TRUE(editor_exec_command(&ed, ":set noindentguides") == 0, ":set noindentguides");
    ASSERT_TRUE(editor_exec_command(&ed, ":set notilde") == 0, ":set notilde");
    editor_free(&ed);

    /* Reload into a fresh Editor and verify every setting round-tripped! */
    Editor ed2;
    ASSERT_TRUE(editor_init(&ed2) == 0, "editor_init 2");
    ASSERT_TRUE(editor_load_style(&ed2, conf_path) == 0, "style.conf reloaded");
    ASSERT_STREQ(theme_get(ed2.theme_idx)->name, "rose-pine", "theme persisted");
    ASSERT_EQ_SIZE(ed2.transparent, 1, "transparent persisted");
    ASSERT_EQ_SIZE(ed2.show_rnu, 0, "rnu persisted");
    ASSERT_EQ_SIZE(ed2.show_cursorline, 0, "cursorline persisted");
    ASSERT_EQ_SIZE(ed2.show_indentguides, 0, "indentguides persisted");
    ASSERT_EQ_SIZE(ed2.show_tilde, 0, "tilde persisted");

    /* Replace mode (R) overwrites characters and uses DECSCUSR underline (4 q) */
    send_key(&ed2, KEY_CHAR, 'i');
    send_str(&ed2, "abcdef");
    send_key(&ed2, KEY_ESC, 0);
    send_str(&ed2, "0RXY");
    Renderer r;
    ASSERT_TRUE(render_init(&r, 24, 80, COLOR_MODE_TRUECOLOR) == 0, "render_init");
    size_t fb = render_build_frame(&r, &ed2, term_now_ns());
    r.frame_arena[fb] = '\0';
    ASSERT_TRUE(strstr(r.frame_arena, "\x1b[4 q") != NULL, "replace mode emits underline cursor");
    ASSERT_TRUE(strstr(r.frame_arena, "REPLACE") != NULL, "replace mode status pill");
    render_free(&r);
    send_key(&ed2, KEY_ESC, 0);
    ASSERT_STREQ(buf_line_cstr(&ed2.buf, 0, NULL), "XYcdef", "replace mode overwrote text");

    editor_free(&ed2);
    (void)remove(conf_path);
}

int main(void) {
    printf("Running I++ (ipp) unit tests...\n");
    RUN_TEST(test_utf8_safety);
    RUN_TEST(test_atomic_save_and_eol);
    RUN_TEST(test_undo_redo_roundtrip);
    RUN_TEST(test_modal_motions_and_operators);
    RUN_TEST(test_commands_and_search);
    RUN_TEST(test_syntax_and_renderer);
    RUN_TEST(test_fuzzy_matching);
    RUN_TEST(test_split_layout_math);
    RUN_TEST(test_dot_repeat_and_registers);
    RUN_TEST(test_substitute_search_and_theme_picker);
    RUN_TEST(test_hardening_edge_cases);
    RUN_TEST(test_multicursor_and_utf8);
    RUN_TEST(test_themes_style_conf_and_replace);
    printf("Results: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
