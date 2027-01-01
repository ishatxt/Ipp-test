#include "modal.h"
#include "theme.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- Utility helpers ---------------- */

static void copy_bounded(char *dst, size_t dst_cap, const char *src) {
    if (dst_cap == 0) return;
    size_t n = strlen(src);
    if (n >= dst_cap) n = dst_cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int is_word_cp(uint32_t cp) {
    if (cp < 128) {
        return isalnum((int)cp) || cp == '_';
    }
    return cp >= 0xC0;
}

static int is_space_cp(uint32_t cp) {
    return cp == ' ' || cp == '\t';
}

static int char_class_cp(uint32_t cp) {
    if (is_space_cp(cp)) return 0;
    if (is_word_cp(cp)) return 1;
    return 2;
}

static size_t first_nonblank(Buffer *b, size_t row) {
    size_t len = 0;
    const char *s = buf_line_cstr(b, row, &len);
    size_t i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    return i;
}

static void editor_set_yank(Editor *ed, const char *text, size_t len, int linewise) {
    char *copy = (char *)malloc(len + 1);
    if (!copy) return;
    if (len > 0 && text) memcpy(copy, text, len);
    copy[len] = '\0';
    free(ed->yank_buf);
    ed->yank_buf = copy;
    ed->yank_len = len;
    ed->yank_linewise = linewise;

    if (ed->pending_reg == '+') {
        char *pcopy = (char *)malloc(len + 1);
        if (pcopy) {
            if (len > 0 && text) memcpy(pcopy, text, len);
            pcopy[len] = '\0';
            free(ed->plus_yank_buf);
            ed->plus_yank_buf = pcopy;
            ed->plus_yank_len = len;
            ed->plus_yank_linewise = linewise;
            ed->osc52_pending = 1;
        }
    }
}

int editor_consume_osc52(Editor *ed, const char **out_text, size_t *out_len) {
    if (!ed->osc52_pending || !ed->plus_yank_buf || ed->plus_yank_len == 0) {
        return 0;
    }
    ed->osc52_pending = 0;
    if (out_text) *out_text = ed->plus_yank_buf;
    if (out_len) *out_len = ed->plus_yank_len;
    return 1;
}

void editor_set_status(Editor *ed, const char *msg, int is_error) {
    if (!msg) {
        ed->status_msg[0] = '\0';
        ed->status_is_error = 0;
        return;
    }
    copy_bounded(ed->status_msg, sizeof(ed->status_msg), msg);
    ed->status_is_error = is_error;
}

void editor_show_toast(Editor *ed, const char *msg, int is_error, uint64_t duration_ms) {
    if (!msg || !msg[0]) {
        ed->toast_msg[0] = '\0';
        ed->toast_expire_ns = 0;
        return;
    }
    copy_bounded(ed->toast_msg, sizeof(ed->toast_msg), msg);
    ed->toast_is_error = is_error;
    ed->toast_expire_ns = term_now_ns() + duration_ms * 1000000ULL;
}

int editor_toast_active(const Editor *ed, uint64_t now_ns) {
    return ed->toast_msg[0] != '\0' && now_ns < ed->toast_expire_ns;
}

static void mc_sync_from_primary(Editor *ed) {
    if (ed->mc.count <= 0) {
        mc_reset(&ed->mc, ed->cursor_row, ed->cursor_col, ed->preferred_col);
        return;
    }
    if (ed->mc.primary_idx < 0 || ed->mc.primary_idx >= ed->mc.count) {
        ed->mc.primary_idx = 0;
    }
    ed->mc.items[ed->mc.primary_idx].row = ed->cursor_row;
    ed->mc.items[ed->mc.primary_idx].col = ed->cursor_col;
    ed->mc.items[ed->mc.primary_idx].preferred_col = ed->preferred_col;
}

static void mc_sync_to_primary(Editor *ed) {
    if (ed->mc.count <= 0) {
        mc_reset(&ed->mc, ed->cursor_row, ed->cursor_col, ed->preferred_col);
        return;
    }
    if (ed->mc.primary_idx < 0 || ed->mc.primary_idx >= ed->mc.count) {
        ed->mc.primary_idx = 0;
    }
    ed->cursor_row = ed->mc.items[ed->mc.primary_idx].row;
    ed->cursor_col = ed->mc.items[ed->mc.primary_idx].col;
    ed->preferred_col = ed->mc.items[ed->mc.primary_idx].preferred_col;
}

static void mc_collapse(Editor *ed) {
    mc_reset(&ed->mc, ed->cursor_row, ed->cursor_col, ed->preferred_col);
}

int editor_load_style(Editor *ed, const char *path) {
    char def_path[512];
    const char *target = path;
    if (!target || !target[0]) {
        if (style_conf_default_path(def_path, sizeof(def_path)) != 0) return -1;
        target = def_path;
    }
    copy_bounded(ed->style_conf_path, sizeof(ed->style_conf_path), target);
    StyleConfig cfg;
    cfg.theme_idx = ed->theme_idx;
    cfg.transparent = ed->transparent;
    cfg.show_rnu = ed->show_rnu;
    cfg.show_cursorline = ed->show_cursorline;
    cfg.show_indentguides = ed->show_indentguides;
    cfg.show_tilde = ed->show_tilde;
    if (style_conf_load(target, &cfg) != 0) {
        return -1;
    }
    ed->theme_idx = cfg.theme_idx;
    ed->transparent = cfg.transparent;
    ed->show_rnu = cfg.show_rnu;
    ed->show_cursorline = cfg.show_cursorline;
    ed->show_indentguides = cfg.show_indentguides;
    ed->show_tilde = cfg.show_tilde;
    return 0;
}

int editor_save_style(Editor *ed, const char *path) {
    const char *target = (path && path[0]) ? path : ed->style_conf_path;
    if (!target || !target[0]) return 0;
    StyleConfig cfg;
    cfg.theme_idx = ed->theme_idx;
    cfg.transparent = ed->transparent;
    cfg.show_rnu = ed->show_rnu;
    cfg.show_cursorline = ed->show_cursorline;
    cfg.show_indentguides = ed->show_indentguides;
    cfg.show_tilde = ed->show_tilde;
    return style_conf_save(target, &cfg);
}

static void maybe_save_style(Editor *ed) {
    if (ed->style_conf_path[0]) {
        (void)editor_save_style(ed, ed->style_conf_path);
    }
}

/* ---------------- Pane state management ---------------- */

static PaneState *find_pane_state(Editor *ed, int pane_id) {
    for (int i = 0; i < LAYOUT_MAX_PANES; i++) {
        if (ed->panes[i].in_use && ed->panes[i].pane_id == pane_id) {
            return &ed->panes[i];
        }
    }
    return NULL;
}

static PaneState *alloc_pane_state(Editor *ed, int pane_id) {
    for (int i = 0; i < LAYOUT_MAX_PANES; i++) {
        if (!ed->panes[i].in_use) {
            memset(&ed->panes[i], 0, sizeof(ed->panes[i]));
            ed->panes[i].in_use = 1;
            ed->panes[i].pane_id = pane_id;
            return &ed->panes[i];
        }
    }
    return NULL;
}

void editor_save_active_pane(Editor *ed) {
    PaneState *ps = find_pane_state(ed, ed->layout.active_pane);
    if (!ps) return;
    ps->cursor_row = ed->cursor_row;
    ps->cursor_col = ed->cursor_col;
    ps->preferred_col = ed->preferred_col;
    ps->scroll_row = ed->scroll_row;
    ps->scroll_col = ed->scroll_col;
    ps->visual_anchor_row = ed->visual_anchor_row;
    ps->visual_anchor_col = ed->visual_anchor_col;
    ps->has_bracket_match = ed->has_bracket_match;
    ps->match_row = ed->match_row;
    ps->match_col = ed->match_col;
}

void editor_load_active_pane(Editor *ed) {
    PaneState *ps = find_pane_state(ed, ed->layout.active_pane);
    if (!ps) return;
    ed->cursor_row = ps->cursor_row;
    ed->cursor_col = ps->cursor_col;
    ed->preferred_col = ps->preferred_col;
    ed->scroll_row = ps->scroll_row;
    ed->scroll_col = ps->scroll_col;
    ed->visual_anchor_row = ps->visual_anchor_row;
    ed->visual_anchor_col = ps->visual_anchor_col;
    ed->has_bracket_match = ps->has_bracket_match;
    ed->match_row = ps->match_row;
    ed->match_col = ps->match_col;
    editor_clamp_cursor(ed);
}

static void clamp_all_panes(Editor *ed) {
    size_t max_r = (ed->buf.line_count > 0) ? (ed->buf.line_count - 1) : 0;
    for (int i = 0; i < LAYOUT_MAX_PANES; i++) {
        if (!ed->panes[i].in_use) continue;
        if (ed->panes[i].cursor_row > max_r) ed->panes[i].cursor_row = max_r;
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->panes[i].cursor_row, &llen);
        ed->panes[i].cursor_col = utf8_clamp_boundary(s, llen, ed->panes[i].cursor_col);
        if (ed->panes[i].scroll_row > max_r) ed->panes[i].scroll_row = max_r;
    }
}

void editor_sync_layout(Editor *ed, int term_rows, int term_cols) {
    if (term_rows < 4) term_rows = 4;
    if (term_cols < 20) term_cols = 20;
    ed->term_rows = term_rows;
    ed->term_cols = term_cols;
    int text_area_rows = term_rows - 2;
    if (text_area_rows < 1) text_area_rows = 1;
    layout_compute(&ed->layout, 0, 0, text_area_rows, term_cols);

    const PaneRect *ar = layout_find_rect(&ed->layout, ed->layout.active_pane);
    int gw = editor_gutter_width(ed);
    ed->gutter_width = gw;
    if (ar) {
        ed->viewport_rows = ar->rows;
        ed->viewport_cols = (ar->cols > gw) ? (ar->cols - gw) : 1;
    } else {
        ed->viewport_rows = text_area_rows;
        ed->viewport_cols = (term_cols > gw) ? (term_cols - gw) : 1;
    }
}

static int do_split(Editor *ed, SplitKind kind, const char *file_arg) {
    editor_save_active_pane(ed);
    int old_id = ed->layout.active_pane;
    PaneState *old_ps = find_pane_state(ed, old_id);
    int new_id = -1;
    if (layout_split(&ed->layout, old_id, kind, &new_id) != 0) {
        editor_show_toast(ed, "Max splits reached", 1, 1800);
        return -1;
    }
    PaneState *nps = alloc_pane_state(ed, new_id);
    if (nps && old_ps) {
        *nps = *old_ps;
        nps->in_use = 1;
        nps->pane_id = new_id;
    }
    editor_load_active_pane(ed);
    editor_sync_layout(ed, ed->term_rows, ed->term_cols);
    if (file_arg && file_arg[0]) {
        (void)editor_open_file(ed, file_arg, 0);
    }
    return 0;
}

static void do_close_split(Editor *ed) {
    if (layout_pane_count(&ed->layout) <= 1) {
        if (ed->buf.modified) {
            editor_show_toast(ed, "Unsaved changes (:q! to force)", 1, 2200);
            editor_set_status(ed, "No write since last change (add ! to override)", 1);
        } else {
            ed->should_quit = 1;
        }
        return;
    }
    int closing = ed->layout.active_pane;
    int next_active = -1;
    if (layout_close(&ed->layout, closing, &next_active) == 0) {
        PaneState *ps = find_pane_state(ed, closing);
        if (ps) ps->in_use = 0;
        editor_load_active_pane(ed);
        editor_sync_layout(ed, ed->term_rows, ed->term_cols);
    }
}

static void do_focus_pane(Editor *ed, int target_id) {
    if (target_id < 0 || target_id == ed->layout.active_pane) return;
    if (!find_pane_state(ed, target_id)) return;
    editor_save_active_pane(ed);
    ed->layout.active_pane = target_id;
    editor_load_active_pane(ed);
    mc_collapse(ed);
    editor_sync_layout(ed, ed->term_rows, ed->term_cols);
    editor_update_bracket_match(ed);
}

/* ---------------- Dot repeat helpers ---------------- */

static void dot_begin(Editor *ed) {
    if (ed->dot_replaying) return;
    ed->dot_recording = 1;
    ed->dot_staging_len = 0;
}

static void dot_push(Editor *ed, const TermEvent *ev) {
    if (!ed->dot_recording || ed->dot_replaying) return;
    if (ed->dot_staging_len < DOT_MAX_EVENTS) {
        ed->dot_staging[ed->dot_staging_len++] = *ev;
    }
}

static void dot_commit(Editor *ed) {
    if (ed->dot_replaying) return;
    if (ed->dot_recording && ed->dot_staging_len > 0) {
        memcpy(ed->dot_events, ed->dot_staging, ed->dot_staging_len * sizeof(TermEvent));
        ed->dot_len = ed->dot_staging_len;
    }
    ed->dot_recording = 0;
    ed->dot_staging_len = 0;
}

static void dot_abort(Editor *ed) {
    if (ed->dot_replaying) return;
    ed->dot_recording = 0;
    ed->dot_staging_len = 0;
}

static void dot_replay(Editor *ed) {
    if (ed->dot_replaying || ed->dot_len == 0) return;
    ed->dot_replaying = 1;
    ed->dot_recording = 0;
    ed->pending_op = 0;
    ed->pending_textobj = 0;
    ed->count = 0;
    for (size_t i = 0; i < ed->dot_len; i++) {
        editor_handle_event(ed, &ed->dot_events[i]);
    }
    ed->dot_replaying = 0;
}

/* ---------------- Gutter & scrolling ---------------- */

int editor_gutter_width(const Editor *ed) {
    size_t lines = ed->buf.line_count > 0 ? ed->buf.line_count : 1;
    int digits = 0;
    while (lines > 0) {
        digits++;
        lines /= 10;
    }
    if (digits < 3) digits = 3;
    return digits + 2;
}

void editor_clamp_cursor(Editor *ed) {
    if (ed->buf.line_count == 0) {
        ed->cursor_row = 0;
        ed->cursor_col = 0;
        return;
    }
    if (ed->cursor_row >= ed->buf.line_count) {
        ed->cursor_row = ed->buf.line_count - 1;
    }
    size_t llen = 0;
    const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &llen);
    ed->cursor_col = utf8_clamp_boundary(s, llen, ed->cursor_col);
    if (ed->mode == MODE_NORMAL && llen > 0 && ed->cursor_col >= llen) {
        ed->cursor_col = utf8_prev_char(s, llen);
    }
}

static void update_preferred_col(Editor *ed) {
    size_t llen = 0;
    const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &llen);
    ed->preferred_col = utf8_display_col(s, llen, ed->cursor_col, ed->tab_width);
}

void editor_scroll_to_cursor(Editor *ed, int term_rows, int term_cols) {
    editor_sync_layout(ed, term_rows, term_cols);
    int text_rows = ed->viewport_rows;
    int text_cols = ed->viewport_cols;

    size_t scrolloff = (text_rows >= 8) ? 2 : 0;
    if (ed->cursor_row < ed->scroll_row + scrolloff) {
        ed->scroll_row = (ed->cursor_row > scrolloff) ? (ed->cursor_row - scrolloff) : 0;
    } else if (ed->cursor_row + scrolloff >= ed->scroll_row + (size_t)text_rows) {
        size_t need = ed->cursor_row + scrolloff + 1;
        ed->scroll_row = (need > (size_t)text_rows) ? (need - (size_t)text_rows) : 0;
    }
    if (ed->buf.line_count <= (size_t)text_rows) {
        ed->scroll_row = 0;
    } else if (ed->scroll_row + (size_t)text_rows > ed->buf.line_count) {
        ed->scroll_row = ed->buf.line_count - (size_t)text_rows;
    }

    size_t llen = 0;
    const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &llen);
    size_t dcol = utf8_display_col(s, llen, ed->cursor_col, ed->tab_width);
    if (dcol < ed->scroll_col) {
        ed->scroll_col = dcol;
    } else if (dcol >= ed->scroll_col + (size_t)text_cols) {
        ed->scroll_col = dcol - (size_t)text_cols + 1;
    }
    editor_save_active_pane(ed);
}

void editor_visual_range(const Editor *ed, size_t *r0, size_t *c0, size_t *r1, size_t *c1) {
    size_t ar = ed->visual_anchor_row, ac = ed->visual_anchor_col;
    size_t br = ed->cursor_row, bc = ed->cursor_col;
    if (ar > br || (ar == br && ac > bc)) {
        size_t tr = ar, tc = ac;
        ar = br; ac = bc;
        br = tr; bc = tc;
    }
    size_t llen = 0;
    const char *s = buf_line_cstr((Buffer *)&ed->buf, br, &llen);
    if (bc < llen) {
        bc = utf8_next_char(s, llen, bc);
    }
    *r0 = ar; *c0 = ac;
    *r1 = br; *c1 = bc;
}

/* ---------------- Bracket matching (%) ---------------- */

static int bracket_info(char ch, char *partner, int *dir) {
    switch (ch) {
        case '(': *partner = ')'; *dir = 1;  return 1;
        case ')': *partner = '('; *dir = -1; return 1;
        case '[': *partner = ']'; *dir = 1;  return 1;
        case ']': *partner = '['; *dir = -1; return 1;
        case '{': *partner = '}'; *dir = 1;  return 1;
        case '}': *partner = '{'; *dir = -1; return 1;
        default: return 0;
    }
}

static int find_matching_bracket(Buffer *b, size_t row, size_t col,
                                 size_t *out_r, size_t *out_c) {
    if (row >= b->line_count) return 0;
    size_t llen = 0;
    const char *s = buf_line_cstr(b, row, &llen);
    if (col >= llen) return 0;
    char open = s[col];
    char partner = 0;
    int dir = 0;
    if (!bracket_info(open, &partner, &dir)) return 0;

    int depth = 0;
    const size_t max_scan_lines = 400;
    size_t scanned = 0;

    if (dir > 0) {
        size_t r = row, c = col;
        while (r < b->line_count && scanned < max_scan_lines) {
            size_t len = 0;
            const char *ls = buf_line_cstr(b, r, &len);
            for (size_t i = c; i < len; i++) {
                if (ls[i] == open) depth++;
                else if (ls[i] == partner) {
                    depth--;
                    if (depth == 0) { *out_r = r; *out_c = i; return 1; }
                }
            }
            r++; c = 0; scanned++;
        }
    } else {
        size_t r = row, c = col;
        while (scanned < max_scan_lines) {
            size_t len = 0;
            const char *ls = buf_line_cstr(b, r, &len);
            size_t i = (c < len) ? c : (len > 0 ? len - 1 : 0);
            if (len > 0) {
                for (;;) {
                    if (ls[i] == open) depth++;
                    else if (ls[i] == partner) {
                        depth--;
                        if (depth == 0) { *out_r = r; *out_c = i; return 1; }
                    }
                    if (i == 0) break;
                    i--;
                }
            }
            if (r == 0) break;
            r--;
            c = buf_line_len(b, r);
            scanned++;
        }
    }
    return 0;
}

void editor_update_bracket_match(Editor *ed) {
    ed->has_bracket_match = find_matching_bracket(
        &ed->buf, ed->cursor_row, ed->cursor_col, &ed->match_row, &ed->match_col);
}

/* ---------------- Lifecycle ---------------- */

int editor_init(Editor *ed) {
    memset(ed, 0, sizeof(*ed));
    if (buf_init(&ed->buf) != 0) return -1;
    layout_init(&ed->layout);
    alloc_pane_state(ed, 0);
    ed->mode = MODE_NORMAL;
    ed->show_rnu = 1;
    ed->show_cursorline = 1;
    ed->show_indentguides = 1;
    ed->show_tilde = 1;
    ed->theme_idx = 0;
    ed->transparent = 0;
    ed->tab_width = 4;
    ed->term_rows = 24;
    ed->term_cols = 80;
    ed->viewport_rows = 22;
    ed->viewport_cols = 75;
    ed->gutter_width = 5;
    ed->drag_divider_node = -1;
    ed->cmd_hist_pos = -1;
    ed->search_dir = 1;
    mc_reset(&ed->mc, 0, 0, 0);
    editor_sync_layout(ed, ed->term_rows, ed->term_cols);
    return 0;
}

void editor_free(Editor *ed) {
    buf_free(&ed->buf);
    finder_free(&ed->finder);
    free(ed->yank_buf);
    free(ed->plus_yank_buf);
    ed->yank_buf = NULL;
    ed->plus_yank_buf = NULL;
    ed->yank_len = 0;
    ed->plus_yank_len = 0;
}

int editor_open_file(Editor *ed, const char *path, size_t target_line) {
    char err[160];
    err[0] = '\0';
    int rc = buf_load(&ed->buf, path, err, sizeof(err));
    if (rc < 0) {
        editor_show_toast(ed, err[0] ? err : "Failed to open file", 1, 2600);
        editor_set_status(ed, err[0] ? err : "Failed to open file", 1);
        return -1;
    }
    ed->lang = syntax_detect(path);
    ed->cursor_row = 0;
    ed->cursor_col = 0;
    ed->scroll_row = 0;
    ed->scroll_col = 0;
    ed->pending_op = 0;
    ed->pending_textobj = 0;
    ed->pending_reg_prefix = 0;
    ed->pending_reg = 0;
    ed->pending_win_op = 0;
    ed->count = 0;
    ed->confirm_replace = 0;
    ed->mode = MODE_NORMAL;
    if (target_line > 0) {
        size_t idx = target_line - 1;
        if (idx >= ed->buf.line_count) idx = ed->buf.line_count - 1;
        ed->cursor_row = idx;
        ed->cursor_col = first_nonblank(&ed->buf, idx);
    }
    editor_clamp_cursor(ed);
    update_preferred_col(ed);
    mc_collapse(ed);
    editor_update_bracket_match(ed);
    editor_save_active_pane(ed);
    clamp_all_panes(ed);
    if (rc == 1) {
        char msg[160];
        snprintf(msg, sizeof(msg), "\"%.120s\" [New]", path);
        editor_set_status(ed, msg, 0);
    } else {
        editor_set_status(ed, "", 0);
    }
    return 0;
}

/* ---------------- Motions ---------------- */

static void motion_word_forward(Buffer *b, size_t *row, size_t *col) {
    size_t r = *row, c = *col;
    size_t len = 0;
    const char *s = buf_line_cstr(b, r, &len);

    if (c < len) {
        uint32_t cp = 0;
        utf8_decode(s + c, len - c, &cp);
        int cls = char_class_cp(cp);
        if (cls != 0) {
            while (c < len) {
                size_t adv = utf8_decode(s + c, len - c, &cp);
                if (char_class_cp(cp) != cls) break;
                c += adv;
            }
        }
    }

    while (r < b->line_count) {
        s = buf_line_cstr(b, r, &len);
        while (c < len) {
            uint32_t cp = 0;
            size_t adv = utf8_decode(s + c, len - c, &cp);
            if (!is_space_cp(cp)) {
                *row = r; *col = c; return;
            }
            c += adv;
        }
        if (r + 1 >= b->line_count) {
            *row = r;
            *col = (len > 0) ? utf8_prev_char(s, len) : 0;
            return;
        }
        r++; c = 0;
    }
}

static void motion_word_end(Buffer *b, size_t *row, size_t *col) {
    size_t r = *row, c = *col;
    size_t len = 0;
    const char *s = buf_line_cstr(b, r, &len);

    if (c < len) c = utf8_next_char(s, len, c);
    while (r < b->line_count) {
        s = buf_line_cstr(b, r, &len);
        while (c < len) {
            uint32_t cp = 0;
            size_t adv = utf8_decode(s + c, len - c, &cp);
            if (!is_space_cp(cp)) break;
            c += adv;
        }
        if (c < len) break;
        if (r + 1 >= b->line_count) {
            *row = r;
            *col = (len > 0) ? utf8_prev_char(s, len) : 0;
            return;
        }
        r++; c = 0;
    }

    uint32_t cp = 0;
    utf8_decode(s + c, len - c, &cp);
    int cls = char_class_cp(cp);
    size_t last = c;
    while (c < len) {
        size_t adv = utf8_decode(s + c, len - c, &cp);
        if (char_class_cp(cp) != cls) break;
        last = c;
        c += adv;
    }
    *row = r;
    *col = last;
}

static void motion_word_back(Buffer *b, size_t *row, size_t *col) {
    size_t r = *row, c = *col;
    size_t len = 0;
    const char *s = buf_line_cstr(b, r, &len);

    while (1) {
        if (c == 0) {
            if (r == 0) { *row = 0; *col = 0; return; }
            r--;
            s = buf_line_cstr(b, r, &len);
            c = len;
            if (len == 0) { *row = r; *col = 0; return; }
        }
        size_t prev = utf8_prev_char(s, c);
        uint32_t cp = 0;
        utf8_decode(s + prev, len - prev, &cp);
        c = prev;
        if (!is_space_cp(cp)) {
            int cls = char_class_cp(cp);
            while (c > 0) {
                size_t p2 = utf8_prev_char(s, c);
                uint32_t cp2 = 0;
                utf8_decode(s + p2, len - p2, &cp2);
                if (char_class_cp(cp2) != cls) break;
                c = p2;
            }
            *row = r; *col = c; return;
        }
    }
}

static void compute_text_object(Buffer *b, size_t row, size_t col,
                                char scope, char obj,
                                int *found, size_t *r0, size_t *c0, size_t *r1, size_t *c1) {
    *found = 0;
    size_t len = 0;
    const char *s = buf_line_cstr(b, row, &len);
    if (len == 0) return;

    if (obj == 'w') {
        size_t cur = (col < len) ? col : utf8_prev_char(s, len);
        uint32_t cp = 0;
        utf8_decode(s + cur, len - cur, &cp);
        int cls = char_class_cp(cp);
        size_t start = cur;
        size_t end = utf8_next_char(s, len, cur);
        while (start > 0) {
            size_t p = utf8_prev_char(s, start);
            uint32_t pcp = 0;
            utf8_decode(s + p, len - p, &pcp);
            if (char_class_cp(pcp) != cls) break;
            start = p;
        }
        while (end < len) {
            uint32_t ncp = 0;
            size_t adv = utf8_decode(s + end, len - end, &ncp);
            if (char_class_cp(ncp) != cls) break;
            end += adv;
        }
        if (scope == 'a') {
            while (end < len && is_space_cp((unsigned char)s[end])) end++;
            if (end == len) {
                while (start > 0 && is_space_cp((unsigned char)s[start - 1])) start--;
            }
        }
        *r0 = row; *c0 = start; *r1 = row; *c1 = end;
        *found = 1;
        return;
    }

    if (obj == '"' || obj == '\'' || obj == '`') {
        size_t left = (size_t)-1, right = (size_t)-1;
        int inside = 0;
        size_t q_start = 0;
        for (size_t i = 0; i < len; i++) {
            if (s[i] == '\\' && i + 1 < len) { i++; continue; }
            if (s[i] == obj) {
                if (!inside) { inside = 1; q_start = i; }
                else {
                    if (col >= q_start && col <= i) { left = q_start; right = i; break; }
                    if (q_start >= col && left == (size_t)-1) { left = q_start; right = i; break; }
                    inside = 0;
                }
            }
        }
        if (left != (size_t)-1 && right != (size_t)-1) {
            *r0 = row; *r1 = row;
            *c0 = (scope == 'i') ? (left + 1) : left;
            *c1 = (scope == 'i') ? right : (right + 1);
            *found = 1;
        }
        return;
    }

    char open_ch = 0, close_ch = 0;
    if (obj == '(' || obj == ')' || obj == 'b') { open_ch = '('; close_ch = ')'; }
    else if (obj == '[' || obj == ']') { open_ch = '['; close_ch = ']'; }
    else if (obj == '{' || obj == '}' || obj == 'B') { open_ch = '{'; close_ch = '}'; }
    else if (obj == '<' || obj == '>') { open_ch = '<'; close_ch = '>'; }
    else return;

    size_t open_r = 0, open_c = 0;
    int found_open = 0, depth = 0;
    size_t r = row;
    for (int back = 0; back < 250; back++) {
        size_t l = 0;
        const char *ls = buf_line_cstr(b, r, &l);
        if (l > 0) {
            size_t i = (r == row) ? (col < l ? col : l - 1) : (l - 1);
            for (;;) {
                if (ls[i] == close_ch && !(r == row && i == col)) depth++;
                else if (ls[i] == open_ch) {
                    if (depth == 0) { open_r = r; open_c = i; found_open = 1; break; }
                    depth--;
                }
                if (i == 0) break;
                i--;
            }
        }
        if (found_open || r == 0) break;
        r--;
    }
    if (!found_open) return;

    size_t close_r = 0, close_c = 0;
    if (!find_matching_bracket(b, open_r, open_c, &close_r, &close_c)) return;
    if (scope == 'i') {
        *r0 = open_r; *c0 = open_c + 1;
        *r1 = close_r; *c1 = close_c;
    } else {
        *r0 = open_r; *c0 = open_c;
        *r1 = close_r; *c1 = close_c + 1;
    }
    *found = 1;
}

/* ---------------- Range edit helpers ---------------- */

static void delete_span(Editor *ed, size_t r0, size_t c0, size_t r1, size_t c1, int yank) {
    if (r0 > r1 || (r0 == r1 && c0 > c1)) {
        size_t tr = r0, tc = c0; r0 = r1; c0 = c1; r1 = tr; c1 = tc;
    }
    if (yank) {
        size_t ylen = 0;
        char *txt = buf_extract_range(&ed->buf, r0, c0, r1, c1, &ylen);
        if (txt) { editor_set_yank(ed, txt, ylen, 0); free(txt); }
    }
    if (r0 == r1) {
        buf_delete_range(&ed->buf, r0, c0, c1, ed->cursor_row, ed->cursor_col);
    } else {
        size_t tail_len = 0;
        const char *tail_src = buf_line_cstr(&ed->buf, r1, &tail_len);
        size_t tail_rem = (c1 < tail_len) ? (tail_len - c1) : 0;
        char *tail = (char *)malloc(tail_rem + 1);
        if (tail) {
            if (tail_rem > 0) memcpy(tail, tail_src + c1, tail_rem);
            tail[tail_rem] = '\0';
        }
        size_t l0 = buf_line_len(&ed->buf, r0);
        if (c0 < l0) buf_delete_range(&ed->buf, r0, c0, l0, ed->cursor_row, ed->cursor_col);
        for (size_t i = r1; i > r0; i--) {
            buf_delete_line(&ed->buf, i, ed->cursor_row, ed->cursor_col);
        }
        if (tail && tail_rem > 0) {
            buf_insert_bytes(&ed->buf, r0, c0, tail, tail_rem, ed->cursor_row, ed->cursor_col);
        }
        free(tail);
    }
    ed->cursor_row = r0;
    ed->cursor_col = c0;
    clamp_all_panes(ed);
}

static void apply_linewise_op(Editor *ed, char op, size_t r0, size_t r1) {
    if (r0 > r1) { size_t t = r0; r0 = r1; r1 = t; }
    if (r1 >= ed->buf.line_count) r1 = ed->buf.line_count - 1;

    size_t ylen = 0;
    size_t last_len = buf_line_len(&ed->buf, r1);
    char *txt = buf_extract_range(&ed->buf, r0, 0, r1, last_len, &ylen);
    if (txt) { editor_set_yank(ed, txt, ylen, 1); free(txt); }
    if (op == 'y') {
        char msg[64];
        snprintf(msg, sizeof(msg), "%zu line%s yanked%s",
                 (r1 - r0 + 1), (r1 == r0) ? "" : "s",
                 (ed->pending_reg == '+') ? " (+)" : "");
        editor_set_status(ed, msg, 0);
        if (ed->pending_reg == '+') editor_show_toast(ed, "Yanked to clipboard", 0, 1500);
        ed->pending_reg = 0;
        dot_abort(ed);
        return;
    }

    ed->pending_reg = 0;
    buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    if (op == 'c') {
        for (size_t i = r1; i > r0; i--) buf_delete_line(&ed->buf, i, ed->cursor_row, ed->cursor_col);
        buf_replace_line(&ed->buf, r0, "", 0, ed->cursor_row, ed->cursor_col);
        ed->cursor_row = r0;
        ed->cursor_col = 0;
        ed->mode = MODE_INSERT;
        clamp_all_panes(ed);
        return;
    }
    for (size_t i = r1; ; i--) {
        buf_delete_line(&ed->buf, i, ed->cursor_row, ed->cursor_col);
        if (i == r0) break;
    }
    ed->cursor_row = (r0 >= ed->buf.line_count) ? (ed->buf.line_count - 1) : r0;
    ed->cursor_col = first_nonblank(&ed->buf, ed->cursor_row);
    buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    clamp_all_panes(ed);
    editor_clamp_cursor(ed);
    dot_commit(ed);
}

static void apply_charwise_op(Editor *ed, char op, size_t r0, size_t c0, size_t r1, size_t c1) {
    if (r0 > r1 || (r0 == r1 && c0 > c1)) {
        size_t tr = r0, tc = c0; r0 = r1; c0 = c1; r1 = tr; c1 = tc;
    }
    if (op == 'y') {
        size_t ylen = 0;
        char *txt = buf_extract_range(&ed->buf, r0, c0, r1, c1, &ylen);
        if (txt) { editor_set_yank(ed, txt, ylen, 0); free(txt); }
        if (ed->pending_reg == '+') {
            editor_show_toast(ed, "Yanked to clipboard", 0, 1500);
        }
        ed->pending_reg = 0;
        dot_abort(ed);
        return;
    }
    ed->pending_reg = 0;
    buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    delete_span(ed, r0, c0, r1, c1, 1);
    if (op == 'c') {
        ed->mode = MODE_INSERT;
    } else {
        buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
        editor_clamp_cursor(ed);
        dot_commit(ed);
    }
}

/* ---------------- Paste (p / P / "+p) ---------------- */

static void paste_yank(Editor *ed, int after, int count) {
    const char *src = ed->yank_buf;
    size_t slen = ed->yank_len;
    int linewise = ed->yank_linewise;
    if (ed->pending_reg == '+') {
        src = ed->plus_yank_buf;
        slen = ed->plus_yank_len;
        linewise = ed->plus_yank_linewise;
    }
    ed->pending_reg = 0;
    if (!src || slen == 0) {
        dot_abort(ed);
        return;
    }
    if (count < 1) count = 1;

    buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    if (linewise) {
        size_t base_row = after ? (ed->cursor_row + 1) : ed->cursor_row;
        size_t ins_row = base_row;
        for (int n = 0; n < count; n++) {
            size_t start = 0;
            for (size_t i = 0; i <= slen; i++) {
                if (i == slen || src[i] == '\n') {
                    buf_insert_line(&ed->buf, ins_row++, src + start,
                                    i - start, ed->cursor_row, ed->cursor_col);
                    start = i + 1;
                }
            }
        }
        ed->cursor_row = base_row;
        ed->cursor_col = first_nonblank(&ed->buf, ed->cursor_row);
    } else {
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &llen);
        size_t ins_col = ed->cursor_col;
        if (after && ins_col < llen) ins_col = utf8_next_char(s, llen, ins_col);
        size_t r = ed->cursor_row, c = ins_col;
        for (int n = 0; n < count; n++) {
            size_t start = 0;
            for (size_t i = 0; i <= slen; i++) {
                if (i == slen || src[i] == '\n') {
                    if (i > start) {
                        buf_insert_bytes(&ed->buf, r, c, src + start,
                                         i - start, ed->cursor_row, ed->cursor_col);
                        c += (i - start);
                    }
                    if (i < slen) {
                        buf_split_line(&ed->buf, r, c, ed->cursor_row, ed->cursor_col);
                        r++; c = 0;
                    }
                    start = i + 1;
                }
            }
        }
        ed->cursor_row = r;
        if (c > 0) {
            const char *ns = buf_line_cstr(&ed->buf, r, &llen);
            ed->cursor_col = utf8_prev_char(ns, c);
        } else {
            ed->cursor_col = 0;
        }
    }
    buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    clamp_all_panes(ed);
    editor_clamp_cursor(ed);
    dot_commit(ed);
}

/* ---------------- Search (/ and ?) ---------------- */

static int run_search(Editor *ed, const char *query, int forward, int include_current) {
    if (!query || !query[0]) return 0;
    size_t qlen = strlen(query);
    size_t total = ed->buf.line_count;
    if (total == 0) return 0;

    if (forward) {
        size_t r = ed->cursor_row;
        size_t start_col = include_current ? ed->cursor_col : ed->cursor_col + 1;
        for (size_t step = 0; step <= total; step++) {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, r, &len);
            if (start_col < len) {
                const char *hit = strstr(s + start_col, query);
                if (hit) {
                    ed->cursor_row = r;
                    ed->cursor_col = (size_t)(hit - s);
                    ed->search_has_match = 1;
                    ed->search_hl_active = 1;
                    ed->search_match_row = r;
                    ed->search_match_col = ed->cursor_col;
                    update_preferred_col(ed);
                    return 1;
                }
            }
            r = (r + 1) % total;
            start_col = 0;
            if (step == total) break;
        }
    } else {
        size_t r = ed->cursor_row;
        size_t limit_col = include_current ? (ed->cursor_col + 1) : ed->cursor_col;
        for (size_t step = 0; step <= total; step++) {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, r, &len);
            size_t lim = (step == 0) ? limit_col : len;
            size_t found_col = (size_t)-1;
            if (qlen <= len) {
                for (size_t i = 0; i + qlen <= len && i < lim; i++) {
                    if (memcmp(s + i, query, qlen) == 0) found_col = i;
                }
            }
            if (found_col != (size_t)-1) {
                ed->cursor_row = r;
                ed->cursor_col = found_col;
                ed->search_has_match = 1;
                ed->search_hl_active = 1;
                ed->search_match_row = r;
                ed->search_match_col = found_col;
                update_preferred_col(ed);
                return 1;
            }
            r = (r == 0) ? (total - 1) : (r - 1);
            if (step == total) break;
        }
    }
    ed->search_has_match = 0;
    return 0;
}

/* ---------------- Substitute (:%s/old/new/g[c]) ---------------- */

static int parse_substitute_cmd(const char *s, int *all_lines,
                                char *old_out, size_t old_cap,
                                char *new_out, size_t new_cap,
                                int *global, int *confirm) {
    *all_lines = 0;
    *global = 0;
    *confirm = 0;
    if (s[0] == '%') {
        *all_lines = 1;
        s++;
    }
    if (s[0] != 's' || s[1] == '\0') return 0;
    char delim = s[1];
    if (isalnum((unsigned char)delim) || isspace((unsigned char)delim)) return 0;
    s += 2;

    size_t oi = 0;
    while (*s && *s != delim) {
        if (*s == '\\' && s[1] == delim) s++;
        if (oi + 1 < old_cap) old_out[oi++] = *s;
        s++;
    }
    old_out[oi] = '\0';
    if (*s != delim || oi == 0) return 0;
    s++;

    size_t ni = 0;
    while (*s && *s != delim) {
        if (*s == '\\' && s[1] == delim) s++;
        if (ni + 1 < new_cap) new_out[ni++] = *s;
        s++;
    }
    new_out[ni] = '\0';
    if (*s == delim) {
        s++;
        while (*s) {
            if (*s == 'g') *global = 1;
            else if (*s == 'c') *confirm = 1;
            s++;
        }
    }
    return 1;
}

static size_t substitute_on_line(Editor *ed, size_t row, const char *old_s, const char *new_s, int global) {
    size_t old_len = strlen(old_s);
    size_t new_len = strlen(new_s);
    if (old_len == 0 || row >= ed->buf.line_count) return 0;

    size_t llen = 0;
    const char *src = buf_line_cstr(&ed->buf, row, &llen);
    if (!strstr(src, old_s)) return 0;

    size_t cap = llen + 64;
    char *out = (char *)malloc(cap);
    if (!out) return 0;
    size_t olen = 0, i = 0, count = 0;

    while (i < llen) {
        if ((global || count == 0) && i + old_len <= llen &&
            memcmp(src + i, old_s, old_len) == 0) {
            if (olen + new_len + 1 > cap) {
                cap = (olen + new_len + 64) * 2;
                char *no = (char *)realloc(out, cap);
                if (!no) { free(out); return count; }
                out = no;
            }
            if (new_len > 0) memcpy(out + olen, new_s, new_len);
            olen += new_len;
            i += old_len;
            count++;
        } else {
            if (olen + 2 > cap) {
                cap = (olen + 64) * 2;
                char *no = (char *)realloc(out, cap);
                if (!no) { free(out); return count; }
                out = no;
            }
            out[olen++] = src[i++];
        }
    }
    out[olen] = '\0';
    if (count > 0) {
        buf_replace_line(&ed->buf, row, out, olen, ed->cursor_row, ed->cursor_col);
    }
    free(out);
    return count;
}

static int find_next_sub_match(Editor *ed) {
    size_t old_len = strlen(ed->sub_old);
    if (old_len == 0) return 0;
    while (ed->sub_cur_row <= ed->sub_end_row && ed->sub_cur_row < ed->buf.line_count) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->sub_cur_row, &len);
        if (ed->sub_cur_col + old_len <= len) {
            const char *hit = strstr(s + ed->sub_cur_col, ed->sub_old);
            if (hit) {
                ed->sub_cur_col = (size_t)(hit - s);
                ed->cursor_row = ed->sub_cur_row;
                ed->cursor_col = ed->sub_cur_col;
                copy_bounded(ed->search_query, sizeof(ed->search_query), ed->sub_old);
                ed->search_hl_active = 1;
                char prompt[160];
                snprintf(prompt, sizeof(prompt), "replace with '%.60s'? (y/n/a/q)", ed->sub_new);
                editor_set_status(ed, prompt, 0);
                return 1;
            }
        }
        ed->sub_cur_row++;
        ed->sub_cur_col = 0;
    }
    return 0;
}

static void finish_confirm_replace(Editor *ed) {
    ed->confirm_replace = 0;
    buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    char msg[96];
    snprintf(msg, sizeof(msg), "Replaced %zu occurrence%s",
             ed->sub_replaced, (ed->sub_replaced == 1) ? "" : "s");
    editor_set_status(ed, msg, 0);
    editor_show_toast(ed, msg, 0, 1800);
    clamp_all_panes(ed);
}

static void handle_confirm_replace_key(Editor *ed, const TermEvent *ev) {
    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C ||
        (ev->type == KEY_CHAR && (ev->ch == 'q' || ev->ch == 'Q'))) {
        finish_confirm_replace(ed);
        return;
    }
    if (ev->type != KEY_CHAR) return;

    size_t old_len = strlen(ed->sub_old);
    size_t new_len = strlen(ed->sub_new);

    if (ev->ch == 'y' || ev->ch == 'Y') {
        buf_delete_range(&ed->buf, ed->sub_cur_row, ed->sub_cur_col,
                         ed->sub_cur_col + old_len, ed->cursor_row, ed->cursor_col);
        if (new_len > 0) {
            buf_insert_bytes(&ed->buf, ed->sub_cur_row, ed->sub_cur_col,
                             ed->sub_new, new_len, ed->cursor_row, ed->cursor_col);
        }
        ed->sub_replaced++;
        if (ed->sub_global) {
            ed->sub_cur_col += new_len;
        } else {
            ed->sub_cur_row++;
            ed->sub_cur_col = 0;
        }
        if (!find_next_sub_match(ed)) finish_confirm_replace(ed);
    } else if (ev->ch == 'n' || ev->ch == 'N') {
        ed->sub_cur_col += (old_len > 0) ? old_len : 1;
        if (!find_next_sub_match(ed)) finish_confirm_replace(ed);
    } else if (ev->ch == 'a' || ev->ch == 'A') {
        do {
            buf_delete_range(&ed->buf, ed->sub_cur_row, ed->sub_cur_col,
                             ed->sub_cur_col + old_len, ed->cursor_row, ed->cursor_col);
            if (new_len > 0) {
                buf_insert_bytes(&ed->buf, ed->sub_cur_row, ed->sub_cur_col,
                                 ed->sub_new, new_len, ed->cursor_row, ed->cursor_col);
            }
            ed->sub_replaced++;
            if (ed->sub_global) {
                ed->sub_cur_col += new_len;
            } else {
                ed->sub_cur_row++;
                ed->sub_cur_col = 0;
            }
        } while (find_next_sub_match(ed));
        finish_confirm_replace(ed);
    }
}

/* ---------------- Ex command parser ---------------- */

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void save_file_action(Editor *ed, const char *path) {
    char err[160];
    err[0] = '\0';
    const char *target = (path && path[0]) ? path : ed->buf.path;
    if (!target || !target[0]) {
        editor_show_toast(ed, "No file name (:w <file>)", 1, 2400);
        editor_set_status(ed, "E32: No file name", 1);
        return;
    }
    uint64_t t0 = term_now_ns();
    if (buf_save(&ed->buf, target, err, sizeof(err)) != 0) {
        editor_show_toast(ed, err[0] ? err : "Save failed", 1, 2600);
        editor_set_status(ed, err[0] ? err : "Save failed", 1);
        return;
    }
    double save_ms = (double)(term_now_ns() - t0) / 1000000.0;
    ed->lang = syntax_detect(ed->buf.path);
    const char *base = strrchr(ed->buf.path, '/');
    base = base ? (base + 1) : ed->buf.path;
    char toast[128];
    snprintf(toast, sizeof(toast), "\xE2\x9C\x93 Written (%.1fms)", save_ms);
    char msg[128];
    snprintf(msg, sizeof(msg), "Saved %.80s (%zuL, %.1fms)", base, ed->buf.line_count, save_ms);
    editor_show_toast(ed, toast, 0, 2200);
    editor_set_status(ed, msg, 0);
}

int editor_exec_command(Editor *ed, const char *cmdline) {
    if (!cmdline) return 0;
    const char *p = skip_ws(cmdline);
    if (*p == ':') p = skip_ws(p + 1);
    if (*p == '\0') return 0;

    char buf[512];
    copy_bounded(buf, sizeof(buf), p);
    size_t blen = strlen(buf);
    while (blen > 0 && (buf[blen - 1] == ' ' || buf[blen - 1] == '\t')) buf[--blen] = '\0';

    /* :%s/old/new/[g][c] or :s/old/new/[g][c] */
    if ((buf[0] == '%' && buf[1] == 's') || (buf[0] == 's' && buf[1] && !isalnum((unsigned char)buf[1]))) {
        int all_lines = 0, global = 0, confirm = 0;
        char old_s[128], new_s[128];
        if (!parse_substitute_cmd(buf, &all_lines, old_s, sizeof(old_s),
                                  new_s, sizeof(new_s), &global, &confirm)) {
            editor_set_status(ed, "Usage: :%s/old/new/g[c]", 1);
            return -1;
        }
        size_t r0 = all_lines ? 0 : ed->cursor_row;
        size_t r1 = all_lines ? (ed->buf.line_count - 1) : ed->cursor_row;
        if (confirm) {
            copy_bounded(ed->sub_old, sizeof(ed->sub_old), old_s);
            copy_bounded(ed->sub_new, sizeof(ed->sub_new), new_s);
            ed->sub_global = global;
            ed->sub_all_lines = all_lines;
            ed->sub_cur_row = r0;
            ed->sub_cur_col = 0;
            ed->sub_end_row = r1;
            ed->sub_replaced = 0;
            buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
            if (find_next_sub_match(ed)) {
                ed->confirm_replace = 1;
                return 0;
            }
            buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
            editor_set_status(ed, "Pattern not found", 1);
            return -1;
        }
        size_t total_rep = 0;
        buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
        for (size_t r = r0; r <= r1 && r < ed->buf.line_count; r++) {
            total_rep += substitute_on_line(ed, r, old_s, new_s, global);
        }
        buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
        clamp_all_panes(ed);
        if (total_rep == 0) {
            editor_set_status(ed, "Pattern not found", 1);
            return -1;
        }
        char msg[96];
        snprintf(msg, sizeof(msg), "Replaced %zu occurrence%s",
                 total_rep, (total_rep == 1) ? "" : "s");
        editor_set_status(ed, msg, 0);
        editor_show_toast(ed, msg, 0, 1800);
        return 0;
    }

    /* :<line> jump */
    int all_digits = (blen > 0);
    for (size_t i = 0; i < blen; i++) {
        if (!isdigit((unsigned char)buf[i])) { all_digits = 0; break; }
    }
    if (all_digits) {
        size_t ln = (size_t)strtoull(buf, NULL, 10);
        if (ln == 0) ln = 1;
        if (ln > ed->buf.line_count) ln = ed->buf.line_count;
        ed->cursor_row = ln - 1;
        ed->cursor_col = first_nonblank(&ed->buf, ed->cursor_row);
        editor_clamp_cursor(ed);
        update_preferred_col(ed);
        editor_update_bracket_match(ed);
        return 0;
    }

    char cmd[64];
    size_t ci = 0;
    const char *s = buf;
    while (*s && !isspace((unsigned char)*s) && ci + 1 < sizeof(cmd)) cmd[ci++] = *s++;
    cmd[ci] = '\0';
    const char *arg = skip_ws(s);

    if (strcmp(cmd, "w") == 0 || strcmp(cmd, "write") == 0) {
        save_file_action(ed, arg);
        return 0;
    }
    if (strcmp(cmd, "q") == 0 || strcmp(cmd, "quit") == 0) {
        if (layout_pane_count(&ed->layout) > 1) {
            do_close_split(ed);
            return 0;
        }
        if (ed->buf.modified) {
            editor_show_toast(ed, "Unsaved changes (:q! to force)", 1, 2400);
            editor_set_status(ed, "No write since last change (add ! to override)", 1);
            return -1;
        }
        ed->should_quit = 1;
        return 0;
    }
    if (strcmp(cmd, "q!") == 0 || strcmp(cmd, "quit!") == 0) {
        ed->should_quit = 1;
        return 0;
    }
    if (strcmp(cmd, "wq") == 0 || strcmp(cmd, "x") == 0 || strcmp(cmd, "wq!") == 0) {
        const char *target = (arg && arg[0]) ? arg : ed->buf.path;
        if (!target || !target[0]) {
            editor_show_toast(ed, "No file name (:wq <file>)", 1, 2400);
            editor_set_status(ed, "E32: No file name", 1);
            return -1;
        }
        char err[160];
        err[0] = '\0';
        if (buf_save(&ed->buf, target, err, sizeof(err)) != 0) {
            editor_show_toast(ed, err[0] ? err : "Save failed", 1, 2600);
            editor_set_status(ed, err[0] ? err : "Save failed", 1);
            return -1;
        }
        ed->should_quit = 1;
        return 0;
    }
    if (strcmp(cmd, "e") == 0 || strcmp(cmd, "edit") == 0 || strcmp(cmd, "e!") == 0) {
        int force = (strcmp(cmd, "e!") == 0);
        if (!arg[0]) { editor_set_status(ed, "Usage: :e <file>", 1); return -1; }
        if (ed->buf.modified && !force) {
            editor_show_toast(ed, "Unsaved changes (:e! to force)", 1, 2400);
            editor_set_status(ed, "No write since last change (use :e!)", 1);
            return -1;
        }
        return editor_open_file(ed, arg, 0);
    }
    if (strcmp(cmd, "sp") == 0 || strcmp(cmd, "split") == 0) {
        return do_split(ed, SPLIT_HORIZ, arg);
    }
    if (strcmp(cmd, "vsp") == 0 || strcmp(cmd, "vsplit") == 0) {
        return do_split(ed, SPLIT_VERT, arg);
    }
    if (strcmp(cmd, "find") == 0) {
        finder_open(&ed->finder, ".");
        if (arg[0]) {
            copy_bounded(ed->finder.query, sizeof(ed->finder.query), arg);
            ed->finder.query_len = strlen(ed->finder.query);
            finder_refresh(&ed->finder);
        }
        return 0;
    }
    if (strcmp(cmd, "noh") == 0 || strcmp(cmd, "nohlsearch") == 0) {
        ed->search_hl_active = 0;
        editor_set_status(ed, "", 0);
        return 0;
    }
    if (strcmp(cmd, "set") == 0) {
        if (strcmp(arg, "rnu") == 0 || strcmp(arg, "relativenumber") == 0) {
            ed->show_rnu = 1; maybe_save_style(ed);
            editor_set_status(ed, "relativenumber on", 0); return 0;
        }
        if (strcmp(arg, "nornu") == 0 || strcmp(arg, "norelativenumber") == 0) {
            ed->show_rnu = 0; maybe_save_style(ed);
            editor_set_status(ed, "relativenumber off", 0); return 0;
        }
        if (strcmp(arg, "transparent") == 0) {
            ed->transparent = 1; maybe_save_style(ed);
            editor_set_status(ed, "transparent background on", 0);
            editor_show_toast(ed, "Transparent bg: ON", 0, 1600);
            return 0;
        }
        if (strcmp(arg, "notransparent") == 0) {
            ed->transparent = 0; maybe_save_style(ed);
            editor_set_status(ed, "transparent background off", 0);
            editor_show_toast(ed, "Transparent bg: OFF", 0, 1600);
            return 0;
        }
        if (strcmp(arg, "cursorline") == 0) {
            ed->show_cursorline = 1; maybe_save_style(ed);
            editor_set_status(ed, "cursorline on", 0); return 0;
        }
        if (strcmp(arg, "nocursorline") == 0) {
            ed->show_cursorline = 0; maybe_save_style(ed);
            editor_set_status(ed, "cursorline off", 0); return 0;
        }
        if (strcmp(arg, "indentguides") == 0) {
            ed->show_indentguides = 1; maybe_save_style(ed);
            editor_set_status(ed, "indentguides on", 0); return 0;
        }
        if (strcmp(arg, "noindentguides") == 0) {
            ed->show_indentguides = 0; maybe_save_style(ed);
            editor_set_status(ed, "indentguides off", 0); return 0;
        }
        if (strcmp(arg, "tilde") == 0) {
            ed->show_tilde = 1; maybe_save_style(ed);
            editor_set_status(ed, "tilde on", 0); return 0;
        }
        if (strcmp(arg, "notilde") == 0) {
            ed->show_tilde = 0; maybe_save_style(ed);
            editor_set_status(ed, "tilde off", 0); return 0;
        }
        char msg[160];
        snprintf(msg, sizeof(msg), "Unknown option: %.120s", arg);
        editor_set_status(ed, msg, 1);
        return -1;
    }
    if (strcmp(cmd, "theme") == 0) {
        if (!arg[0]) {
            ed->theme_picker_open = 1;
            ed->theme_picker_orig = ed->theme_idx;
            ed->theme_picker_idx = ed->theme_idx;
            return 0;
        }
        if (strcmp(arg, "transparent") == 0) {
            ed->transparent = !ed->transparent;
            maybe_save_style(ed);
            editor_show_toast(ed, ed->transparent ? "Transparent bg: ON" : "Transparent bg: OFF", 0, 1800);
            return 0;
        }
        int idx = theme_find(arg);
        if (idx < 0) {
            char msg[160];
            snprintf(msg, sizeof(msg), "Unknown theme: %.120s", arg);
            editor_show_toast(ed, msg, 1, 2200);
            editor_set_status(ed, msg, 1);
            return -1;
        }
        ed->theme_idx = idx;
        maybe_save_style(ed);
        char msg[128];
        snprintf(msg, sizeof(msg), "Theme: %s", theme_get(idx)->name);
        editor_show_toast(ed, msg, 0, 1800);
        editor_set_status(ed, msg, 0);
        return 0;
    }

    char msg[160];
    snprintf(msg, sizeof(msg), "Unknown command: :%.120s", cmd);
    editor_set_status(ed, msg, 1);
    return -1;
}

/* ---------------- Floating modal handlers ---------------- */

static void handle_finder_key(Editor *ed, const TermEvent *ev) {
    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C) {
        finder_close(&ed->finder);
        return;
    }
    if (ev->type == KEY_ENTER) {
        const char *sel = finder_selected_path(&ed->finder);
        char chosen[FINDER_MAX_PATH];
        if (sel) {
            copy_bounded(chosen, sizeof(chosen), sel);
            finder_close(&ed->finder);
            if (ed->buf.modified) {
                editor_show_toast(ed, "Unsaved changes (:w or :q!)", 1, 2200);
                return;
            }
            (void)editor_open_file(ed, chosen, 0);
        } else {
            finder_close(&ed->finder);
        }
        return;
    }
    if (ev->type == KEY_ARROW_UP || ev->type == KEY_CTRL_P) {
        finder_move(&ed->finder, -1);
        return;
    }
    if (ev->type == KEY_ARROW_DOWN || ev->type == KEY_CTRL_N) {
        finder_move(&ed->finder, 1);
        return;
    }
    if (ev->type == KEY_BACKSPACE) {
        if (ed->finder.query_len > 0) {
            size_t prev = utf8_prev_char(ed->finder.query, ed->finder.query_len);
            ed->finder.query_len = prev;
            ed->finder.query[prev] = '\0';
            ed->finder.selected = 0;
            ed->finder.scroll = 0;
            finder_refresh(&ed->finder);
        }
        return;
    }
    if (ev->type == KEY_CHAR && !ev->alt) {
        char u[4];
        size_t ul = utf8_encode(ev->ch, u);
        if (ed->finder.query_len + ul < sizeof(ed->finder.query) - 1) {
            memcpy(ed->finder.query + ed->finder.query_len, u, ul);
            ed->finder.query_len += ul;
            ed->finder.query[ed->finder.query_len] = '\0';
            ed->finder.selected = 0;
            ed->finder.scroll = 0;
            finder_refresh(&ed->finder);
        }
    }
}

static void handle_theme_picker_key(Editor *ed, const TermEvent *ev) {
    int n = theme_count();
    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C) {
        ed->theme_idx = ed->theme_picker_orig;
        ed->theme_picker_open = 0;
        return;
    }
    if (ev->type == KEY_ENTER) {
        ed->theme_idx = ed->theme_picker_idx;
        ed->theme_picker_open = 0;
        maybe_save_style(ed);
        char msg[128];
        snprintf(msg, sizeof(msg), "Theme: %s", theme_get(ed->theme_idx)->name);
        editor_show_toast(ed, msg, 0, 1800);
        editor_set_status(ed, msg, 0);
        return;
    }
    if (ev->type == KEY_ARROW_UP || ev->type == KEY_CTRL_P ||
        (ev->type == KEY_CHAR && ev->ch == 'k')) {
        ed->theme_picker_idx = (ed->theme_picker_idx + n - 1) % n;
        ed->theme_idx = ed->theme_picker_idx; /* live preview */
        return;
    }
    if (ev->type == KEY_ARROW_DOWN || ev->type == KEY_CTRL_N ||
        (ev->type == KEY_CHAR && ev->ch == 'j')) {
        ed->theme_picker_idx = (ed->theme_picker_idx + 1) % n;
        ed->theme_idx = ed->theme_picker_idx; /* live preview */
        return;
    }
}

/* ---------------- Mode handlers ---------------- */

static void enter_insert(Editor *ed) {
    buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    ed->mode = MODE_INSERT;
    ed->pending_op = 0;
    ed->pending_textobj = 0;
    ed->count = 0;
}

static void exit_insert(Editor *ed) {
    int was_multi = mc_is_active(&ed->mc);
    buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
    if (!was_multi) dot_commit(ed);
    else dot_abort(ed);
    ed->mode = MODE_NORMAL;
    if (ed->cursor_col > 0) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        ed->cursor_col = utf8_prev_char(s, ed->cursor_col);
    }
    clamp_all_panes(ed);
    editor_clamp_cursor(ed);
    update_preferred_col(ed);
    mc_collapse(ed);
}

static void mc_apply_insert_bytes(Editor *ed, const char *bytes, size_t blen) {
    int order[MC_MAX_CURSORS];
    mc_order_desc(&ed->mc, order);
    int n = ed->mc.count;
    for (int k = 0; k < n; k++) {
        int idx = order[k];
        CursorEntry *ce = &ed->mc.items[idx];
        buf_insert_bytes(&ed->buf, ce->row, ce->col, bytes, blen, ce->row, ce->col);
        size_t ins_r = ce->row, ins_c = ce->col;
        ce->col += blen;
        mc_adjust_insert(&ed->mc, ins_r, ins_c, blen, idx);
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ce->row, &llen);
        ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
    }
    mc_dedup_and_sort(&ed->mc, &ed->buf, 0);
    mc_sync_to_primary(ed);
    clamp_all_panes(ed);
}

static void mc_apply_enter(Editor *ed) {
    int order[MC_MAX_CURSORS];
    mc_order_desc(&ed->mc, order);
    int n = ed->mc.count;
    for (int k = 0; k < n; k++) {
        int idx = order[k];
        CursorEntry *ce = &ed->mc.items[idx];
        size_t sr = ce->row, sc = ce->col;
        buf_split_line(&ed->buf, sr, sc, sr, sc);
        mc_adjust_split(&ed->mc, sr, sc, idx);
        ce->row = sr + 1;
        ce->col = 0;
        ce->preferred_col = 0;
    }
    mc_dedup_and_sort(&ed->mc, &ed->buf, 0);
    mc_sync_to_primary(ed);
    clamp_all_panes(ed);
}

static void mc_apply_backspace(Editor *ed) {
    int order[MC_MAX_CURSORS];
    mc_order_desc(&ed->mc, order);
    int n = ed->mc.count;
    for (int k = 0; k < n; k++) {
        int idx = order[k];
        CursorEntry *ce = &ed->mc.items[idx];
        if (ce->col > 0) {
            size_t llen = 0;
            const char *s = buf_line_cstr(&ed->buf, ce->row, &llen);
            size_t prev = utf8_prev_char(s, ce->col);
            size_t old_c = ce->col;
            buf_delete_range(&ed->buf, ce->row, prev, old_c, ce->row, old_c);
            ce->col = prev;
            mc_adjust_delete(&ed->mc, ce->row, prev, old_c, idx);
        } else if (ce->row > 0) {
            size_t join_row = ce->row - 1;
            size_t join_col = 0;
            buf_join_next_line(&ed->buf, join_row, &join_col, ce->row, ce->col);
            mc_adjust_join(&ed->mc, join_row, join_col, idx);
            ce->row = join_row;
            ce->col = join_col;
        }
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ce->row, &llen);
        ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
    }
    mc_dedup_and_sort(&ed->mc, &ed->buf, 0);
    mc_sync_to_primary(ed);
    clamp_all_panes(ed);
}

static void mc_apply_delete(Editor *ed, int normal_mode) {
    int order[MC_MAX_CURSORS];
    mc_order_desc(&ed->mc, order);
    int n = ed->mc.count;
    for (int k = 0; k < n; k++) {
        int idx = order[k];
        CursorEntry *ce = &ed->mc.items[idx];
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ce->row, &llen);
        if (ce->col < llen) {
            size_t next = utf8_next_char(s, llen, ce->col);
            buf_delete_range(&ed->buf, ce->row, ce->col, next, ce->row, ce->col);
            mc_adjust_delete(&ed->mc, ce->row, ce->col, next, idx);
        } else if (!normal_mode && ce->row + 1 < ed->buf.line_count) {
            size_t join_col = 0;
            buf_join_next_line(&ed->buf, ce->row, &join_col, ce->row, ce->col);
            mc_adjust_join(&ed->mc, ce->row, join_col, idx);
        }
    }
    mc_dedup_and_sort(&ed->mc, &ed->buf, normal_mode);
    for (int i = 0; i < ed->mc.count; i++) {
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->mc.items[i].row, &llen);
        ed->mc.items[i].preferred_col =
            utf8_display_col(s, llen, ed->mc.items[i].col, ed->tab_width);
    }
    mc_sync_to_primary(ed);
    clamp_all_panes(ed);
}

static void mc_apply_motion(Editor *ed, char m, int normal_clamp) {
    for (int i = 0; i < ed->mc.count; i++) {
        CursorEntry *ce = &ed->mc.items[i];
        size_t llen = 0;
        const char *s = buf_line_cstr(&ed->buf, ce->row, &llen);
        switch (m) {
            case 'h':
                ce->col = utf8_prev_char(s, ce->col);
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            case 'l': {
                size_t next = utf8_next_char(s, llen, ce->col);
                if (!normal_clamp || next < llen) ce->col = next;
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            }
            case 'j':
                if (ce->row + 1 < ed->buf.line_count) {
                    ce->row++;
                    s = buf_line_cstr(&ed->buf, ce->row, &llen);
                    ce->col = utf8_byte_for_display_col(s, llen, ce->preferred_col, ed->tab_width);
                }
                break;
            case 'k':
                if (ce->row > 0) {
                    ce->row--;
                    s = buf_line_cstr(&ed->buf, ce->row, &llen);
                    ce->col = utf8_byte_for_display_col(s, llen, ce->preferred_col, ed->tab_width);
                }
                break;
            case 'w':
                motion_word_forward(&ed->buf, &ce->row, &ce->col);
                s = buf_line_cstr(&ed->buf, ce->row, &llen);
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            case 'b':
                motion_word_back(&ed->buf, &ce->row, &ce->col);
                s = buf_line_cstr(&ed->buf, ce->row, &llen);
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            case 'e':
                motion_word_end(&ed->buf, &ce->row, &ce->col);
                s = buf_line_cstr(&ed->buf, ce->row, &llen);
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            case '0':
                ce->col = 0;
                ce->preferred_col = 0;
                break;
            case '^':
                ce->col = first_nonblank(&ed->buf, ce->row);
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            case '$':
                ce->col = (llen > 0 && normal_clamp) ? utf8_prev_char(s, llen) : llen;
                ce->preferred_col = utf8_display_col(s, llen, ce->col, ed->tab_width);
                break;
            default:
                break;
        }
    }
    mc_dedup_and_sort(&ed->mc, &ed->buf, normal_clamp);
    mc_sync_to_primary(ed);
}

static void handle_replace_key(Editor *ed, const TermEvent *ev) {
    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C) {
        buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
        ed->mode = MODE_NORMAL;
        if (ed->cursor_col > 0) {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            ed->cursor_col = utf8_prev_char(s, ed->cursor_col);
        }
        editor_clamp_cursor(ed);
        update_preferred_col(ed);
        mc_collapse(ed);
        return;
    }
    if (ev->type == KEY_ARROW_LEFT) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        ed->cursor_col = utf8_prev_char(s, ed->cursor_col);
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_ARROW_RIGHT) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        ed->cursor_col = utf8_next_char(s, len, ed->cursor_col);
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_CHAR && !ev->alt && ev->ch != '\r') {
        char u[4];
        size_t ul = utf8_encode(ev->ch, u);
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        if (ed->cursor_col < len) {
            size_t next = utf8_next_char(s, len, ed->cursor_col);
            buf_delete_range(&ed->buf, ed->cursor_row, ed->cursor_col, next,
                             ed->cursor_row, ed->cursor_col);
        }
        buf_insert_bytes(&ed->buf, ed->cursor_row, ed->cursor_col, u, ul,
                         ed->cursor_row, ed->cursor_col);
        ed->cursor_col += ul;
        update_preferred_col(ed);
    }
}

static void push_cmd_history(Editor *ed, const char *cmd) {
    if (!cmd || !cmd[0]) return;
    if (ed->cmd_hist_len > 0 && strcmp(ed->cmd_hist[ed->cmd_hist_len - 1], cmd) == 0) return;
    if (ed->cmd_hist_len < 16) {
        copy_bounded(ed->cmd_hist[ed->cmd_hist_len++], sizeof(ed->cmd_hist[0]), cmd);
    } else {
        for (int i = 1; i < 16; i++) {
            memcpy(ed->cmd_hist[i - 1], ed->cmd_hist[i], sizeof(ed->cmd_hist[0]));
        }
        copy_bounded(ed->cmd_hist[15], sizeof(ed->cmd_hist[0]), cmd);
    }
}

static void update_incremental_search(Editor *ed) {
    if (ed->cmd_prefix != '/' && ed->cmd_prefix != '?') return;
    if (ed->cmd_len == 0) {
        ed->cursor_row = ed->search_orig_row;
        ed->cursor_col = ed->search_orig_col;
        ed->scroll_row = ed->search_orig_scroll_row;
        ed->search_query[0] = '\0';
        ed->search_hl_active = 0;
        return;
    }
    copy_bounded(ed->search_query, sizeof(ed->search_query), ed->cmd_buf);
    ed->search_dir = (ed->cmd_prefix == '/') ? 1 : -1;
    ed->cursor_row = ed->search_orig_row;
    ed->cursor_col = ed->search_orig_col;
    (void)run_search(ed, ed->search_query, ed->search_dir > 0, 1);
}

static void handle_command_key(Editor *ed, const TermEvent *ev) {
    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C) {
        if (ed->cmd_prefix == '/' || ed->cmd_prefix == '?') {
            ed->cursor_row = ed->search_orig_row;
            ed->cursor_col = ed->search_orig_col;
            ed->scroll_row = ed->search_orig_scroll_row;
            copy_bounded(ed->search_query, sizeof(ed->search_query), ed->search_prev_query);
            ed->search_hl_active = 0;
        }
        ed->mode = MODE_NORMAL;
        ed->cmd_len = 0;
        ed->cmd_cursor = 0;
        ed->cmd_buf[0] = '\0';
        return;
    }
    if (ev->type == KEY_ENTER) {
        ed->cmd_buf[ed->cmd_len] = '\0';
        char saved[512];
        memcpy(saved, ed->cmd_buf, ed->cmd_len + 1);
        char prefix = ed->cmd_prefix;
        ed->mode = MODE_NORMAL;
        ed->cmd_len = 0;
        ed->cmd_cursor = 0;
        ed->cmd_buf[0] = '\0';
        ed->cmd_hist_pos = -1;

        if (prefix == ':') {
            push_cmd_history(ed, saved);
            editor_exec_command(ed, saved);
        } else if (prefix == '/' || prefix == '?') {
            ed->search_dir = (prefix == '/') ? 1 : -1;
            if (saved[0]) {
                copy_bounded(ed->search_query, sizeof(ed->search_query), saved);
                ed->cursor_row = ed->search_orig_row;
                ed->cursor_col = ed->search_orig_col;
                if (!run_search(ed, ed->search_query, ed->search_dir > 0, 1)) {
                    char msg[160];
                    snprintf(msg, sizeof(msg), "Pattern not found: %.130s", ed->search_query);
                    editor_set_status(ed, msg, 1);
                    ed->search_hl_active = 0;
                } else {
                    editor_set_status(ed, "", 0);
                }
            }
        }
        return;
    }
    if (ev->type == KEY_BACKSPACE) {
        if (ed->cmd_cursor == 0) {
            if (ed->cmd_len == 0) {
                if (ed->cmd_prefix == '/' || ed->cmd_prefix == '?') {
                    ed->cursor_row = ed->search_orig_row;
                    ed->cursor_col = ed->search_orig_col;
                    ed->scroll_row = ed->search_orig_scroll_row;
                }
                ed->mode = MODE_NORMAL;
            }
            return;
        }
        size_t prev = utf8_prev_char(ed->cmd_buf, ed->cmd_cursor);
        memmove(ed->cmd_buf + prev, ed->cmd_buf + ed->cmd_cursor, ed->cmd_len - ed->cmd_cursor);
        ed->cmd_len -= (ed->cmd_cursor - prev);
        ed->cmd_cursor = prev;
        ed->cmd_buf[ed->cmd_len] = '\0';
        update_incremental_search(ed);
        return;
    }
    if (ev->type == KEY_ARROW_LEFT) {
        ed->cmd_cursor = utf8_prev_char(ed->cmd_buf, ed->cmd_cursor);
        return;
    }
    if (ev->type == KEY_ARROW_RIGHT) {
        ed->cmd_cursor = utf8_next_char(ed->cmd_buf, ed->cmd_len, ed->cmd_cursor);
        return;
    }
    if (ev->type == KEY_HOME) { ed->cmd_cursor = 0; return; }
    if (ev->type == KEY_END) { ed->cmd_cursor = ed->cmd_len; return; }
    if (ev->type == KEY_ARROW_UP && ed->cmd_prefix == ':' && ed->cmd_hist_len > 0) {
        if (ed->cmd_hist_pos < 0) ed->cmd_hist_pos = ed->cmd_hist_len - 1;
        else if (ed->cmd_hist_pos > 0) ed->cmd_hist_pos--;
        copy_bounded(ed->cmd_buf, sizeof(ed->cmd_buf), ed->cmd_hist[ed->cmd_hist_pos]);
        ed->cmd_len = strlen(ed->cmd_buf);
        ed->cmd_cursor = ed->cmd_len;
        return;
    }
    if (ev->type == KEY_ARROW_DOWN && ed->cmd_prefix == ':' && ed->cmd_hist_pos >= 0) {
        ed->cmd_hist_pos++;
        if (ed->cmd_hist_pos >= ed->cmd_hist_len) {
            ed->cmd_hist_pos = -1;
            ed->cmd_buf[0] = '\0';
            ed->cmd_len = 0;
            ed->cmd_cursor = 0;
        } else {
            copy_bounded(ed->cmd_buf, sizeof(ed->cmd_buf), ed->cmd_hist[ed->cmd_hist_pos]);
            ed->cmd_len = strlen(ed->cmd_buf);
            ed->cmd_cursor = ed->cmd_len;
        }
        return;
    }
    if (ev->type == KEY_CHAR && !ev->alt) {
        char u[4];
        size_t ul = utf8_encode(ev->ch, u);
        if (ed->cmd_len + ul < sizeof(ed->cmd_buf) - 1) {
            memmove(ed->cmd_buf + ed->cmd_cursor + ul, ed->cmd_buf + ed->cmd_cursor,
                    ed->cmd_len - ed->cmd_cursor);
            memcpy(ed->cmd_buf + ed->cmd_cursor, u, ul);
            ed->cmd_len += ul;
            ed->cmd_cursor += ul;
            ed->cmd_buf[ed->cmd_len] = '\0';
            update_incremental_search(ed);
        }
    }
}

static void handle_insert_key(Editor *ed, const TermEvent *ev) {
    if (!mc_is_active(&ed->mc)) dot_push(ed, ev);

    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C) {
        exit_insert(ed);
        return;
    }
    if (ev->type == KEY_CTRL_S) {
        buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
        save_file_action(ed, NULL);
        buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
        return;
    }
    if (mc_is_active(&ed->mc)) {
        if (ev->type == KEY_ENTER) { mc_apply_enter(ed); return; }
        if (ev->type == KEY_BACKSPACE) { mc_apply_backspace(ed); return; }
        if (ev->type == KEY_DELETE) { mc_apply_delete(ed, 0); return; }
        if (ev->type == KEY_TAB) { mc_apply_insert_bytes(ed, "    ", (size_t)ed->tab_width <= 4 ? (size_t)ed->tab_width : 4); return; }
        if (ev->type == KEY_ARROW_LEFT) { mc_apply_motion(ed, 'h', 0); return; }
        if (ev->type == KEY_ARROW_RIGHT) { mc_apply_motion(ed, 'l', 0); return; }
        if (ev->type == KEY_ARROW_UP) { mc_apply_motion(ed, 'k', 0); return; }
        if (ev->type == KEY_ARROW_DOWN) { mc_apply_motion(ed, 'j', 0); return; }
        if (ev->type == KEY_HOME) { mc_apply_motion(ed, '0', 0); return; }
        if (ev->type == KEY_END) { mc_apply_motion(ed, '$', 0); return; }
        if (ev->type == KEY_CHAR && !ev->alt && ev->ch != '\r') {
            char u[4];
            size_t ul = utf8_encode(ev->ch, u);
            mc_apply_insert_bytes(ed, u, ul);
        }
        return;
    }
    if (ev->type == KEY_ENTER) {
        size_t indent_len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &indent_len);
        size_t ws = 0;
        while (ws < indent_len && ws < ed->cursor_col && (s[ws] == ' ' || s[ws] == '\t')) ws++;
        char indent[128];
        if (!ed->in_paste && ws > 0) {
            if (ws >= sizeof(indent)) ws = sizeof(indent) - 1;
            memcpy(indent, s, ws);
        } else {
            ws = 0;
        }
        buf_split_line(&ed->buf, ed->cursor_row, ed->cursor_col, ed->cursor_row, ed->cursor_col);
        ed->cursor_row++;
        ed->cursor_col = 0;
        if (ws > 0) {
            buf_insert_bytes(&ed->buf, ed->cursor_row, 0, indent, ws, ed->cursor_row, 0);
            ed->cursor_col = ws;
        }
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_TAB) {
        if (ed->in_paste) {
            buf_insert_bytes(&ed->buf, ed->cursor_row, ed->cursor_col, "\t", 1,
                             ed->cursor_row, ed->cursor_col);
            ed->cursor_col += 1;
        } else {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            size_t dcol = utf8_display_col(s, len, ed->cursor_col, ed->tab_width);
            size_t spaces = (size_t)ed->tab_width - (dcol % (size_t)ed->tab_width);
            char sp[16];
            if (spaces > sizeof(sp)) spaces = sizeof(sp);
            memset(sp, ' ', spaces);
            buf_insert_bytes(&ed->buf, ed->cursor_row, ed->cursor_col, sp, spaces,
                             ed->cursor_row, ed->cursor_col);
            ed->cursor_col += spaces;
        }
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_BACKSPACE) {
        if (ed->cursor_col > 0) {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            size_t prev = utf8_prev_char(s, ed->cursor_col);
            buf_delete_range(&ed->buf, ed->cursor_row, prev, ed->cursor_col,
                             ed->cursor_row, ed->cursor_col);
            ed->cursor_col = prev;
        } else if (ed->cursor_row > 0) {
            size_t join_col = 0;
            buf_join_next_line(&ed->buf, ed->cursor_row - 1, &join_col,
                               ed->cursor_row, ed->cursor_col);
            ed->cursor_row--;
            ed->cursor_col = join_col;
        }
        clamp_all_panes(ed);
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_DELETE) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        if (ed->cursor_col < len) {
            size_t next = utf8_next_char(s, len, ed->cursor_col);
            buf_delete_range(&ed->buf, ed->cursor_row, ed->cursor_col, next,
                             ed->cursor_row, ed->cursor_col);
        } else if (ed->cursor_row + 1 < ed->buf.line_count) {
            buf_join_next_line(&ed->buf, ed->cursor_row, NULL, ed->cursor_row, ed->cursor_col);
        }
        clamp_all_panes(ed);
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_CTRL_W) {
        size_t r = ed->cursor_row, c = ed->cursor_col;
        if (c > 0) {
            motion_word_back(&ed->buf, &r, &c);
            if (r == ed->cursor_row && c < ed->cursor_col) {
                buf_delete_range(&ed->buf, ed->cursor_row, c, ed->cursor_col,
                                 ed->cursor_row, ed->cursor_col);
                ed->cursor_col = c;
            }
        }
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_ARROW_LEFT) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        ed->cursor_col = utf8_prev_char(s, ed->cursor_col);
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_ARROW_RIGHT) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        ed->cursor_col = utf8_next_char(s, len, ed->cursor_col);
        update_preferred_col(ed);
        return;
    }
    if (ev->type == KEY_ARROW_UP) {
        if (ed->cursor_row > 0) {
            ed->cursor_row--;
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            ed->cursor_col = utf8_byte_for_display_col(s, len, ed->preferred_col, ed->tab_width);
        }
        return;
    }
    if (ev->type == KEY_ARROW_DOWN) {
        if (ed->cursor_row + 1 < ed->buf.line_count) {
            ed->cursor_row++;
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            ed->cursor_col = utf8_byte_for_display_col(s, len, ed->preferred_col, ed->tab_width);
        }
        return;
    }
    if (ev->type == KEY_HOME) { ed->cursor_col = 0; update_preferred_col(ed); return; }
    if (ev->type == KEY_END) { ed->cursor_col = buf_line_len(&ed->buf, ed->cursor_row); update_preferred_col(ed); return; }
    if (ev->type == KEY_CHAR && !ev->alt) {
        if (ev->ch == '\r') return;
        char u[4];
        size_t ul = utf8_encode(ev->ch, u);
        buf_insert_bytes(&ed->buf, ed->cursor_row, ed->cursor_col, u, ul,
                         ed->cursor_row, ed->cursor_col);
        ed->cursor_col += ul;
        update_preferred_col(ed);
    }
}

/* ---------------- Mouse (click, drag, double/triple click, dividers, wheel) ---------------- */

static void handle_mouse(Editor *ed, const TermEvent *ev) {
    if (ed->finder.open || ed->theme_picker_open) return;

    /* Active divider drag */
    if (ed->drag_divider_node >= 0) {
        if (ev->mouse_action == MOUSE_DRAG) {
            if (layout_resize_divider(&ed->layout, ed->drag_divider_node,
                                      ev->mouse_row, ev->mouse_col)) {
                editor_sync_layout(ed, ed->term_rows, ed->term_cols);
            }
            return;
        }
        if (ev->mouse_action == MOUSE_RELEASE) {
            ed->drag_divider_node = -1;
            return;
        }
    }

    if (ev->mouse_action == MOUSE_WHEEL_UP || ev->mouse_action == MOUSE_WHEEL_DOWN) {
        int hit = layout_hit_pane(&ed->layout, ev->mouse_row, ev->mouse_col);
        if (hit >= 0 && hit != ed->layout.active_pane) {
            do_focus_pane(ed, hit);
        }
        if (ev->mouse_action == MOUSE_WHEEL_UP) {
            ed->scroll_row = (ed->scroll_row > 3) ? (ed->scroll_row - 3) : 0;
            if (ed->cursor_row >= ed->scroll_row + (size_t)ed->viewport_rows) {
                ed->cursor_row = ed->scroll_row + (size_t)ed->viewport_rows - 1;
                editor_clamp_cursor(ed);
            }
        } else {
            size_t max_scroll = (ed->buf.line_count > (size_t)ed->viewport_rows)
                                    ? (ed->buf.line_count - (size_t)ed->viewport_rows)
                                    : 0;
            ed->scroll_row += 3;
            if (ed->scroll_row > max_scroll) ed->scroll_row = max_scroll;
            if (ed->cursor_row < ed->scroll_row) {
                ed->cursor_row = ed->scroll_row;
                editor_clamp_cursor(ed);
            }
        }
        editor_save_active_pane(ed);
        return;
    }

    /* Check split divider press */
    if (ev->mouse_action == MOUSE_PRESS && ev->mouse_btn == 0) {
        int div_node = layout_hit_divider(&ed->layout, ev->mouse_row, ev->mouse_col);
        if (div_node >= 0) {
            ed->drag_divider_node = div_node;
            ed->mouse_dragging = 0;
            return;
        }
    }

    int hit_pane = layout_hit_pane(&ed->layout, ev->mouse_row, ev->mouse_col);
    if (hit_pane < 0) {
        if (ev->mouse_action == MOUSE_RELEASE) ed->mouse_dragging = 0;
        return;
    }
    if (ev->mouse_action == MOUSE_PRESS && hit_pane != ed->layout.active_pane) {
        do_focus_pane(ed, hit_pane);
    }

    const PaneRect *pr = layout_find_rect(&ed->layout, ed->layout.active_pane);
    if (!pr) return;

    int local_r = ev->mouse_row - pr->row;
    if (local_r < 0) local_r = 0;
    if (local_r >= pr->rows) local_r = pr->rows - 1;
    size_t target_r = ed->scroll_row + (size_t)local_r;
    if (target_r >= ed->buf.line_count) target_r = ed->buf.line_count - 1;

    int gw = editor_gutter_width(ed);
    int local_c = (ev->mouse_col - pr->col) - gw;
    if (local_c < 0) local_c = 0;
    size_t target_dcol = ed->scroll_col + (size_t)local_c;
    size_t llen = 0;
    const char *s = buf_line_cstr(&ed->buf, target_r, &llen);
    size_t target_c = utf8_byte_for_display_col(s, llen, target_dcol, ed->tab_width);

    if (ev->mouse_action == MOUSE_PRESS && ev->mouse_btn == 0 && ev->alt) {
        mc_sync_from_primary(ed);
        int res = mc_toggle(&ed->mc, target_r, target_c, target_dcol);
        mc_dedup_and_sort(&ed->mc, &ed->buf, ed->mode == MODE_NORMAL);
        mc_sync_to_primary(ed);
        if (res > 0) {
            char msg[48];
            snprintf(msg, sizeof(msg), "MULTI \xC3\x97%d", ed->mc.count);
            editor_set_status(ed, msg, 0);
        } else if (res < 0 && ed->mc.count == 1) {
            editor_set_status(ed, "", 0);
        }
        editor_save_active_pane(ed);
        return;
    }

    if (ev->mouse_action == MOUSE_PRESS && ev->mouse_btn == 0) {
        uint64_t now = term_now_ns();
        int close_pos = (abs(ev->mouse_row - ed->last_click_row) == 0 &&
                         abs(ev->mouse_col - ed->last_click_col) <= 1);
        if (close_pos && (now - ed->last_click_ns) < 400000000ULL) {
            ed->click_count = (ed->click_count >= 3) ? 1 : (ed->click_count + 1);
        } else {
            ed->click_count = 1;
        }
        ed->last_click_ns = now;
        ed->last_click_row = ev->mouse_row;
        ed->last_click_col = ev->mouse_col;

        if (ed->click_count == 2) {
            /* Double-click selects whole word in VISUAL mode. */
            int found = 0;
            size_t r0, c0, r1, c1;
            compute_text_object(&ed->buf, target_r, target_c, 'i', 'w', &found, &r0, &c0, &r1, &c1);
            if (found && c1 > c0) {
                ed->mode = MODE_VISUAL;
                ed->visual_anchor_row = r0;
                ed->visual_anchor_col = c0;
                ed->cursor_row = r1;
                ed->cursor_col = utf8_prev_char(s, c1);
                ed->mouse_dragging = 0;
                update_preferred_col(ed);
                mc_collapse(ed);
                editor_save_active_pane(ed);
                return;
            }
        } else if (ed->click_count == 3) {
            /* Triple-click selects whole line in VISUAL mode. */
            ed->mode = MODE_VISUAL;
            ed->visual_anchor_row = target_r;
            ed->visual_anchor_col = 0;
            ed->cursor_row = target_r;
            ed->cursor_col = (llen > 0) ? utf8_prev_char(s, llen) : 0;
            ed->mouse_dragging = 0;
            update_preferred_col(ed);
            mc_collapse(ed);
            editor_save_active_pane(ed);
            return;
        }

        ed->cursor_row = target_r;
        ed->cursor_col = target_c;
        ed->visual_anchor_row = target_r;
        ed->visual_anchor_col = target_c;
        ed->mouse_dragging = 1;
        if (ed->mode == MODE_VISUAL) ed->mode = MODE_NORMAL;
        editor_clamp_cursor(ed);
        update_preferred_col(ed);
        mc_collapse(ed);
        editor_save_active_pane(ed);
    } else if (ev->mouse_action == MOUSE_DRAG && ed->mouse_dragging) {
        ed->cursor_row = target_r;
        ed->cursor_col = target_c;
        if (ed->mode == MODE_NORMAL &&
            (target_r != ed->visual_anchor_row || target_c != ed->visual_anchor_col)) {
            ed->mode = MODE_VISUAL;
        }
        editor_clamp_cursor(ed);
        update_preferred_col(ed);
        editor_save_active_pane(ed);
    } else if (ev->mouse_action == MOUSE_RELEASE) {
        ed->mouse_dragging = 0;
    }
}

/* ---------------- Normal / Visual handler ---------------- */

static void handle_normal_visual_key(Editor *ed, const TermEvent *ev) {
    /* Pending Ctrl+W split command */
    if (ed->pending_win_op) {
        ed->pending_win_op = 0;
        char wch = 0;
        if (ev->type == KEY_CHAR && !ev->alt) wch = (char)ev->ch;
        else if (ev->type == KEY_ARROW_LEFT) wch = 'h';
        else if (ev->type == KEY_ARROW_DOWN) wch = 'j';
        else if (ev->type == KEY_ARROW_UP) wch = 'k';
        else if (ev->type == KEY_ARROW_RIGHT) wch = 'l';
        switch (wch) {
            case 'h': case 'j': case 'k': case 'l': {
                int target = layout_navigate(&ed->layout, ed->layout.active_pane, wch);
                do_focus_pane(ed, target);
                break;
            }
            case 'q':
                do_close_split(ed);
                break;
            case 's':
                (void)do_split(ed, SPLIT_HORIZ, NULL);
                break;
            case 'v':
                (void)do_split(ed, SPLIT_VERT, NULL);
                break;
            default:
                break;
        }
        return;
    }

    if (ev->type == KEY_ESC || ev->type == KEY_CTRL_C) {
        ed->pending_op = 0;
        ed->pending_textobj = 0;
        ed->pending_reg_prefix = 0;
        ed->pending_reg = 0;
        ed->count = 0;
        dot_abort(ed);
        mc_collapse(ed);
        editor_set_status(ed, "", 0);
        if (ed->mode == MODE_VISUAL) ed->mode = MODE_NORMAL;
        return;
    }

    /* Alt+Up / Alt+Down: add cursor directly above/below */
    if (ev->alt && (ev->type == KEY_ARROW_UP || ev->type == KEY_ARROW_DOWN)) {
        mc_sync_from_primary(ed);
        int dir = (ev->type == KEY_ARROW_UP) ? -1 : 1;
        if (mc_add_vertical(&ed->mc, &ed->buf, dir, ed->tab_width) > 0) {
            mc_sync_to_primary(ed);
            char msg[48];
            snprintf(msg, sizeof(msg), "MULTI \xC3\x97%d", ed->mc.count);
            editor_set_status(ed, msg, 0);
        }
        return;
    }

    if (ev->type == KEY_CTRL_P && ed->mode == MODE_NORMAL) {
        finder_open(&ed->finder, ".");
        return;
    }
    if (ev->type == KEY_CTRL_W && ed->mode == MODE_NORMAL) {
        ed->pending_win_op = 1;
        return;
    }
    if (ev->type == KEY_CTRL_Q) {
        if (layout_pane_count(&ed->layout) > 1) {
            do_close_split(ed);
        } else if (ed->buf.modified) {
            editor_show_toast(ed, "Unsaved changes (:w or :q!)", 1, 2400);
            editor_set_status(ed, "No write since last change (:w to save, :q! to force)", 1);
        } else {
            ed->should_quit = 1;
        }
        return;
    }
    if (ev->type == KEY_CTRL_S) {
        save_file_action(ed, NULL);
        return;
    }
    if (ev->type == KEY_CTRL_R) {
        size_t r = ed->cursor_row, c = ed->cursor_col;
        if (buf_redo(&ed->buf, &r, &c)) {
            ed->cursor_row = r; ed->cursor_col = c;
            clamp_all_panes(ed);
            editor_clamp_cursor(ed);
            update_preferred_col(ed);
            mc_collapse(ed);
            editor_set_status(ed, "Redone", 0);
        }
        ed->pending_op = 0; ed->count = 0;
        return;
    }
    /* Ctrl+D / Ctrl+N: spawn multicursor at next matching word occurrence */
    if (ev->type == KEY_CTRL_D || ev->type == KEY_CTRL_N) {
        mc_sync_from_primary(ed);
        if (ed->mode == MODE_VISUAL) ed->mode = MODE_NORMAL;
        int added = mc_add_next_match(&ed->mc, &ed->buf, ed->tab_width);
        mc_sync_to_primary(ed);
        if (added > 0) {
            char msg[64];
            snprintf(msg, sizeof(msg), "MULTI \xC3\x97%d", ed->mc.count);
            editor_set_status(ed, msg, 0);
        } else if (ed->mc.match_len == 0) {
            editor_set_status(ed, "No word under cursor", 0);
        }
        return;
    }
    if (ev->type == KEY_CTRL_U) {
        size_t step = (ed->viewport_rows > 2) ? (size_t)(ed->viewport_rows / 2) : 1;
        ed->cursor_row = (ed->cursor_row > step) ? (ed->cursor_row - step) : 0;
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
        ed->cursor_col = utf8_byte_for_display_col(s, len, ed->preferred_col, ed->tab_width);
        editor_clamp_cursor(ed);
        mc_collapse(ed);
        return;
    }
    if (ev->type == KEY_CTRL_F || ev->type == KEY_PAGE_DOWN) {
        size_t step = (ed->viewport_rows > 2) ? (size_t)(ed->viewport_rows - 2) : 1;
        ed->cursor_row += step;
        editor_clamp_cursor(ed);
        mc_collapse(ed);
        return;
    }
    if (ev->type == KEY_PAGE_UP) {
        size_t step = (ed->viewport_rows > 2) ? (size_t)(ed->viewport_rows - 2) : 1;
        ed->cursor_row = (ed->cursor_row > step) ? (ed->cursor_row - step) : 0;
        editor_clamp_cursor(ed);
        mc_collapse(ed);
        return;
    }

    uint32_t ch = 0;
    if (ev->type == KEY_ARROW_LEFT) ch = 'h';
    else if (ev->type == KEY_ARROW_DOWN) ch = 'j';
    else if (ev->type == KEY_ARROW_UP) ch = 'k';
    else if (ev->type == KEY_ARROW_RIGHT) ch = 'l';
    else if (ev->type == KEY_HOME) ch = '0';
    else if (ev->type == KEY_END) ch = '$';
    else if (ev->type == KEY_CHAR && !ev->alt) ch = ev->ch;
    else return;

    /* Multicursor normal-mode simultaneous actions */
    if (mc_is_active(&ed->mc)) {
        int handled = 1;
        switch (ch) {
            case 'h': case 'j': case 'k': case 'l':
            case 'w': case 'b': case 'e':
            case '0': case '^': case '$':
                mc_apply_motion(ed, (char)ch, 1);
                break;
            case 'x':
                buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
                mc_apply_delete(ed, 1);
                buf_undo_end_group(&ed->buf, ed->cursor_row, ed->cursor_col);
                break;
            case 'i':
                enter_insert(ed);
                break;
            case 'a':
                mc_apply_motion(ed, 'l', 0);
                enter_insert(ed);
                break;
            case 'I':
                mc_apply_motion(ed, '^', 0);
                enter_insert(ed);
                break;
            case 'A':
                mc_apply_motion(ed, '$', 0);
                enter_insert(ed);
                break;
            case 'u': {
                size_t r = ed->cursor_row, c = ed->cursor_col;
                if (buf_undo(&ed->buf, &r, &c)) {
                    ed->cursor_row = r; ed->cursor_col = c;
                    clamp_all_panes(ed);
                    editor_clamp_cursor(ed);
                    update_preferred_col(ed);
                    mc_collapse(ed);
                    editor_set_status(ed, "Undone", 0);
                }
                break;
            }
            default:
                handled = 0;
                break;
        }
        if (handled) return;
    }

    /* Register selector after '"' */
    if (ed->pending_reg_prefix) {
        ed->pending_reg_prefix = 0;
        if (ch == '+' || ch == '"') {
            ed->pending_reg = (char)ch;
        } else {
            ed->pending_reg = 0;
        }
        return;
    }

    /* Text object second key (diw, ci", da{, etc.) */
    if (ed->pending_op && ed->pending_textobj) {
        dot_push(ed, ev);
        int found = 0;
        size_t r0 = 0, c0 = 0, r1 = 0, c1 = 0;
        compute_text_object(&ed->buf, ed->cursor_row, ed->cursor_col,
                            ed->pending_textobj, (char)ch, &found, &r0, &c0, &r1, &c1);
        char op = ed->pending_op;
        ed->pending_op = 0;
        ed->pending_textobj = 0;
        ed->count = 0;
        if (found) {
            apply_charwise_op(ed, op, r0, c0, r1, c1);
        } else {
            ed->pending_reg = 0;
            dot_abort(ed);
        }
        return;
    }

    /* Digit count prefix */
    if (ch >= '1' && ch <= '9') {
        if (ed->dot_recording) dot_push(ed, ev);
        if (ed->count < 10000) ed->count = ed->count * 10 + (int)(ch - '0');
        return;
    }
    if (ch == '0' && ed->count > 0) {
        if (ed->dot_recording) dot_push(ed, ev);
        if (ed->count < 10000) ed->count = ed->count * 10;
        return;
    }

    int count = (ed->count > 0) ? ed->count : 1;

    /* Pending 'g' prefix (gg) */
    if (ed->pending_op == 'g') {
        ed->pending_op = 0;
        ed->count = 0;
        if (ch == 'g') {
            size_t target = (count > 0) ? (size_t)(count - 1) : 0;
            if (target >= ed->buf.line_count) target = ed->buf.line_count - 1;
            ed->cursor_row = target;
            ed->cursor_col = first_nonblank(&ed->buf, target);
            editor_clamp_cursor(ed);
            update_preferred_col(ed);
        }
        return;
    }

    /* Pending operator (d/y/c) */
    if (ed->pending_op == 'd' || ed->pending_op == 'y' || ed->pending_op == 'c') {
        char op = ed->pending_op;
        if (op != 'y') dot_push(ed, ev);

        if (ch == 'i' || ch == 'a') {
            ed->pending_textobj = (char)ch;
            return;
        }
        if ((int)ch == op) {
            size_t r1 = ed->cursor_row + (size_t)count - 1;
            ed->pending_op = 0;
            ed->count = 0;
            apply_linewise_op(ed, op, ed->cursor_row, r1);
            return;
        }
        size_t tr = ed->cursor_row, tc = ed->cursor_col;
        int linewise = 0, inclusive = 0, valid = 1;
        switch (ch) {
            case 'h':
                for (int i = 0; i < count; i++) {
                    size_t len = 0;
                    const char *s = buf_line_cstr(&ed->buf, tr, &len);
                    tc = utf8_prev_char(s, tc);
                }
                break;
            case 'l':
                for (int i = 0; i < count; i++) {
                    size_t len = 0;
                    const char *s = buf_line_cstr(&ed->buf, tr, &len);
                    tc = utf8_next_char(s, len, tc);
                }
                break;
            case 'j':
                tr = ed->cursor_row + (size_t)count;
                if (tr >= ed->buf.line_count) tr = ed->buf.line_count - 1;
                linewise = 1;
                break;
            case 'k':
                tr = (ed->cursor_row > (size_t)count) ? (ed->cursor_row - (size_t)count) : 0;
                linewise = 1;
                break;
            case 'w':
                for (int i = 0; i < count; i++) {
                    if (op == 'c' && i == count - 1) {
                        size_t len = 0;
                        const char *s = buf_line_cstr(&ed->buf, tr, &len);
                        if (tc < len && !is_space_cp((unsigned char)s[tc])) {
                            uint32_t cp = 0;
                            utf8_decode(s + tc, len - tc, &cp);
                            int cls = char_class_cp(cp);
                            while (tc < len) {
                                size_t adv = utf8_decode(s + tc, len - tc, &cp);
                                if (char_class_cp(cp) != cls) break;
                                tc += adv;
                            }
                            break;
                        }
                    }
                    motion_word_forward(&ed->buf, &tr, &tc);
                }
                break;
            case 'e':
                for (int i = 0; i < count; i++) motion_word_end(&ed->buf, &tr, &tc);
                inclusive = 1;
                break;
            case 'b':
                for (int i = 0; i < count; i++) motion_word_back(&ed->buf, &tr, &tc);
                break;
            case '0': tc = 0; break;
            case '^': tc = first_nonblank(&ed->buf, tr); break;
            case '$': tc = buf_line_len(&ed->buf, tr); break;
            case 'G': tr = ed->buf.line_count - 1; linewise = 1; break;
            case 'g': tr = 0; linewise = 1; break;
            case '%':
                if (find_matching_bracket(&ed->buf, ed->cursor_row, ed->cursor_col, &tr, &tc)) inclusive = 1;
                else valid = 0;
                break;
            default: valid = 0; break;
        }
        ed->pending_op = 0;
        ed->count = 0;
        if (!valid) { ed->pending_reg = 0; dot_abort(ed); return; }

        if (linewise) {
            apply_linewise_op(ed, op, ed->cursor_row, tr);
        } else {
            size_t r0 = ed->cursor_row, c0 = ed->cursor_col;
            size_t r1 = tr, c1 = tc;
            if (r0 > r1 || (r0 == r1 && c0 > c1)) {
                size_t xr = r0, xc = c0; r0 = r1; c0 = c1; r1 = xr; c1 = xc;
            }
            if (inclusive) {
                size_t len = 0;
                const char *s = buf_line_cstr(&ed->buf, r1, &len);
                if (c1 < len) c1 = utf8_next_char(s, len, c1);
            }
            apply_charwise_op(ed, op, r0, c0, r1, c1);
        }
        return;
    }

    /* Visual mode actions */
    if (ed->mode == MODE_VISUAL) {
        if (ch == '"') { ed->pending_reg_prefix = 1; return; }
        if (ch == 'd' || ch == 'x' || ch == 'y' || ch == 'c') {
            size_t r0, c0, r1, c1;
            editor_visual_range(ed, &r0, &c0, &r1, &c1);
            char op = (ch == 'x') ? 'd' : (char)ch;
            ed->mode = MODE_NORMAL;
            ed->count = 0;
            apply_charwise_op(ed, op, r0, c0, r1, c1);
            return;
        }
        if (ch == 'v') { ed->mode = MODE_NORMAL; ed->count = 0; return; }
    }

    int has_count = (ed->count > 0);
    ed->count = 0;

    switch (ch) {
        case '"':
            ed->pending_reg_prefix = 1;
            break;
        case '.':
            dot_replay(ed);
            break;
        case 'h': {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            for (int i = 0; i < count; i++) ed->cursor_col = utf8_prev_char(s, ed->cursor_col);
            update_preferred_col(ed);
            break;
        }
        case 'l': {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            for (int i = 0; i < count; i++) {
                size_t next = utf8_next_char(s, len, ed->cursor_col);
                if (next >= len && ed->mode == MODE_NORMAL) break;
                ed->cursor_col = next;
            }
            update_preferred_col(ed);
            break;
        }
        case 'j': {
            ed->cursor_row += (size_t)count;
            if (ed->cursor_row >= ed->buf.line_count) ed->cursor_row = ed->buf.line_count - 1;
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            ed->cursor_col = utf8_byte_for_display_col(s, len, ed->preferred_col, ed->tab_width);
            editor_clamp_cursor(ed);
            break;
        }
        case 'k': {
            ed->cursor_row = (ed->cursor_row > (size_t)count) ? (ed->cursor_row - (size_t)count) : 0;
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            ed->cursor_col = utf8_byte_for_display_col(s, len, ed->preferred_col, ed->tab_width);
            editor_clamp_cursor(ed);
            break;
        }
        case 'w':
            for (int i = 0; i < count; i++) motion_word_forward(&ed->buf, &ed->cursor_row, &ed->cursor_col);
            update_preferred_col(ed);
            break;
        case 'b':
            for (int i = 0; i < count; i++) motion_word_back(&ed->buf, &ed->cursor_row, &ed->cursor_col);
            update_preferred_col(ed);
            break;
        case 'e':
            for (int i = 0; i < count; i++) motion_word_end(&ed->buf, &ed->cursor_row, &ed->cursor_col);
            update_preferred_col(ed);
            break;
        case '0': ed->cursor_col = 0; update_preferred_col(ed); break;
        case '^': ed->cursor_col = first_nonblank(&ed->buf, ed->cursor_row); update_preferred_col(ed); break;
        case '$': {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            ed->cursor_col = (len > 0 && ed->mode == MODE_NORMAL) ? utf8_prev_char(s, len) : len;
            update_preferred_col(ed);
            break;
        }
        case 'G': {
            size_t target = (ed->buf.line_count > 0) ? (ed->buf.line_count - 1) : 0;
            if (has_count) {
                target = (count > 0) ? (size_t)(count - 1) : 0;
                if (target >= ed->buf.line_count) target = ed->buf.line_count - 1;
            }
            ed->cursor_row = target;
            ed->cursor_col = first_nonblank(&ed->buf, ed->cursor_row);
            editor_clamp_cursor(ed);
            update_preferred_col(ed);
            break;
        }
        case 'g':
            ed->pending_op = 'g';
            ed->count = count;
            break;
        case '%': {
            size_t mr = 0, mc = 0;
            if (find_matching_bracket(&ed->buf, ed->cursor_row, ed->cursor_col, &mr, &mc)) {
                ed->cursor_row = mr; ed->cursor_col = mc;
                update_preferred_col(ed);
            }
            break;
        }
        case 'd':
        case 'c':
            dot_begin(ed);
            if (has_count) {
                char num[16];
                int nl = snprintf(num, sizeof(num), "%d", count);
                for (int i = 0; i < nl; i++) {
                    TermEvent de;
                    memset(&de, 0, sizeof(de));
                    de.type = KEY_CHAR;
                    de.ch = (uint32_t)num[i];
                    dot_push(ed, &de);
                }
            }
            dot_push(ed, ev);
            ed->pending_op = (char)ch;
            ed->count = count;
            break;
        case 'y':
            ed->pending_op = 'y';
            ed->count = count;
            break;
        case 'i':
            dot_begin(ed); dot_push(ed, ev);
            enter_insert(ed);
            break;
        case 'I':
            dot_begin(ed); dot_push(ed, ev);
            ed->cursor_col = first_nonblank(&ed->buf, ed->cursor_row);
            enter_insert(ed);
            break;
        case 'a': {
            dot_begin(ed); dot_push(ed, ev);
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            if (ed->cursor_col < len) ed->cursor_col = utf8_next_char(s, len, ed->cursor_col);
            enter_insert(ed);
            break;
        }
        case 'A':
            dot_begin(ed); dot_push(ed, ev);
            ed->cursor_col = buf_line_len(&ed->buf, ed->cursor_row);
            enter_insert(ed);
            break;
        case 'R':
            buf_undo_begin_group(&ed->buf, ed->cursor_row, ed->cursor_col);
            ed->mode = MODE_REPLACE;
            ed->pending_op = 0;
            ed->pending_textobj = 0;
            ed->count = 0;
            break;
        case 'o': {
            dot_begin(ed); dot_push(ed, ev);
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            size_t ws = 0;
            while (ws < len && (s[ws] == ' ' || s[ws] == '\t')) ws++;
            char indent[128];
            if (ws >= sizeof(indent)) ws = sizeof(indent) - 1;
            if (ws > 0) memcpy(indent, s, ws);

            enter_insert(ed);
            buf_insert_line(&ed->buf, ed->cursor_row + 1, indent, ws,
                            ed->cursor_row, ed->cursor_col);
            ed->cursor_row++;
            ed->cursor_col = ws;
            update_preferred_col(ed);
            break;
        }
        case 'O': {
            dot_begin(ed); dot_push(ed, ev);
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            size_t ws = 0;
            while (ws < len && (s[ws] == ' ' || s[ws] == '\t')) ws++;
            char indent[128];
            if (ws >= sizeof(indent)) ws = sizeof(indent) - 1;
            if (ws > 0) memcpy(indent, s, ws);

            enter_insert(ed);
            buf_insert_line(&ed->buf, ed->cursor_row, indent, ws,
                            ed->cursor_row, ed->cursor_col);
            ed->cursor_col = ws;
            update_preferred_col(ed);
            break;
        }
        case 'x': {
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            if (len == 0) break;
            size_t end = ed->cursor_col;
            for (int i = 0; i < count && end < len; i++) end = utf8_next_char(s, len, end);
            if (end > ed->cursor_col) {
                dot_begin(ed);
                if (has_count) {
                    char num[16];
                    int nl = snprintf(num, sizeof(num), "%d", count);
                    for (int i = 0; i < nl; i++) {
                        TermEvent de;
                        memset(&de, 0, sizeof(de));
                        de.type = KEY_CHAR; de.ch = (uint32_t)num[i];
                        dot_push(ed, &de);
                    }
                }
                dot_push(ed, ev);
                apply_charwise_op(ed, 'd', ed->cursor_row, ed->cursor_col, ed->cursor_row, end);
            }
            break;
        }
        case 'X': {
            if (ed->cursor_col == 0) break;
            size_t len = 0;
            const char *s = buf_line_cstr(&ed->buf, ed->cursor_row, &len);
            size_t start = ed->cursor_col;
            for (int i = 0; i < count && start > 0; i++) start = utf8_prev_char(s, start);
            if (start < ed->cursor_col) {
                dot_begin(ed); dot_push(ed, ev);
                apply_charwise_op(ed, 'd', ed->cursor_row, start, ed->cursor_row, ed->cursor_col);
            }
            break;
        }
        case 'p':
            dot_begin(ed); dot_push(ed, ev);
            paste_yank(ed, 1, count);
            break;
        case 'P':
            dot_begin(ed); dot_push(ed, ev);
            paste_yank(ed, 0, count);
            break;
        case 'u': {
            size_t r = ed->cursor_row, c = ed->cursor_col;
            if (buf_undo(&ed->buf, &r, &c)) {
                ed->cursor_row = r; ed->cursor_col = c;
                clamp_all_panes(ed);
                editor_clamp_cursor(ed);
                update_preferred_col(ed);
                editor_set_status(ed, "Undone", 0);
            }
            break;
        }
        case 'v':
            ed->mode = MODE_VISUAL;
            ed->visual_anchor_row = ed->cursor_row;
            ed->visual_anchor_col = ed->cursor_col;
            break;
        case ':':
            ed->mode = MODE_COMMAND;
            ed->cmd_prefix = ':';
            ed->cmd_buf[0] = '\0';
            ed->cmd_len = 0;
            ed->cmd_cursor = 0;
            ed->cmd_hist_pos = -1;
            break;
        case '/':
        case '?':
            ed->mode = MODE_COMMAND;
            ed->cmd_prefix = (char)ch;
            ed->cmd_buf[0] = '\0';
            ed->cmd_len = 0;
            ed->cmd_cursor = 0;
            ed->cmd_hist_pos = -1;
            ed->search_orig_row = ed->cursor_row;
            ed->search_orig_col = ed->cursor_col;
            ed->search_orig_scroll_row = ed->scroll_row;
            copy_bounded(ed->search_prev_query, sizeof(ed->search_prev_query), ed->search_query);
            break;
        case 'n':
            if (ed->search_query[0]) {
                if (!run_search(ed, ed->search_query, ed->search_dir > 0, 0)) {
                    editor_set_status(ed, "Pattern not found", 1);
                }
            }
            break;
        case 'N':
            if (ed->search_query[0]) {
                if (!run_search(ed, ed->search_query, ed->search_dir <= 0, 0)) {
                    editor_set_status(ed, "Pattern not found", 1);
                }
            }
            break;
        default:
            break;
    }
}

int editor_handle_event(Editor *ed, const TermEvent *ev) {
    if (!ev || ev->type == KEY_NONE) return 0;

    if (ev->type == KEY_PASTE_BEGIN) { ed->in_paste = 1; return 0; }
    if (ev->type == KEY_PASTE_END)   { ed->in_paste = 0; return 0; }
    if (ev->type == KEY_RESIZE)      { return 1; }
    if (ev->type == KEY_MOUSE) {
        handle_mouse(ed, ev);
        editor_update_bracket_match(ed);
        return 1;
    }

    if (ed->finder.open) {
        handle_finder_key(ed, ev);
        return 1;
    }
    if (ed->theme_picker_open) {
        handle_theme_picker_key(ed, ev);
        return 1;
    }
    if (ed->confirm_replace) {
        handle_confirm_replace_key(ed, ev);
        editor_update_bracket_match(ed);
        editor_save_active_pane(ed);
        return 1;
    }

    if (ed->in_paste && ed->mode != MODE_INSERT) {
        return 0;
    }

    switch (ed->mode) {
        case MODE_COMMAND:
            handle_command_key(ed, ev);
            break;
        case MODE_INSERT:
            handle_insert_key(ed, ev);
            break;
        case MODE_REPLACE:
            handle_replace_key(ed, ev);
            break;
        case MODE_NORMAL:
        case MODE_VISUAL:
            handle_normal_visual_key(ed, ev);
            break;
    }

    editor_clamp_cursor(ed);
    if (ed->mc.count <= 1) {
        mc_collapse(ed);
    } else {
        mc_sync_from_primary(ed);
    }
    editor_update_bracket_match(ed);
    editor_save_active_pane(ed);
    return 1;
}
