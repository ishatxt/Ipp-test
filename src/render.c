#include "render.h"
#include "buffer.h"
#include "syntax.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOK_SCRATCH_INITIAL 16384

static Color default_color(void) {
    Color c = { 0, 0, 0, 1 };
    return c;
}

static int color_eq(Color a, Color b) {
    if (a.is_default != b.is_default) return 0;
    if (a.is_default) return 1;
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static int cell_eq(Cell a, Cell b) {
    return a.ch == b.ch && a.width == b.width && a.attrs == b.attrs &&
           color_eq(a.fg, b.fg) && color_eq(a.bg, b.bg);
}

static void arena_append(Renderer *r, const char *s, size_t n) {
    if (n == 0 || r->arena_len >= r->arena_cap) return;
    size_t avail = r->arena_cap - r->arena_len;
    if (n > avail) n = avail;
    memcpy(r->frame_arena + r->arena_len, s, n);
    r->arena_len += n;
}

static void arena_append_cstr(Renderer *r, const char *s) {
    arena_append(r, s, strlen(s));
}

static void arena_append_u32_dec(Renderer *r, uint32_t v) {
    char tmp[16];
    size_t i = 0;
    if (v == 0) tmp[i++] = '0';
    else {
        while (v > 0 && i < sizeof(tmp)) {
            tmp[i++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    char out[16];
    for (size_t j = 0; j < i; j++) out[j] = tmp[i - 1 - j];
    arena_append(r, out, i);
}

static void arena_append_utf8(Renderer *r, uint32_t cp) {
    char u[4];
    size_t n = utf8_encode(cp, u);
    arena_append(r, u, n);
}

static void emit_cursor_pos(Renderer *r, int row1, int col1) {
    arena_append(r, "\x1b[", 2);
    arena_append_u32_dec(r, (uint32_t)row1);
    arena_append(r, ";", 1);
    arena_append_u32_dec(r, (uint32_t)col1);
    arena_append(r, "H", 1);
}

static void emit_sgr(Renderer *r, Color fg, Color bg, uint8_t attrs) {
    arena_append(r, "\x1b[0", 3);
    if (attrs & CELL_ATTR_BOLD) arena_append(r, ";1", 2);
    if (attrs & CELL_ATTR_ITALIC) arena_append(r, ";3", 2);
    if (attrs & CELL_ATTR_UNDER) arena_append(r, ";4", 2);

    if (fg.is_default) {
        arena_append(r, ";39", 3);
    } else if (r->color_mode == COLOR_MODE_TRUECOLOR) {
        arena_append(r, ";38;2;", 6);
        arena_append_u32_dec(r, fg.r); arena_append(r, ";", 1);
        arena_append_u32_dec(r, fg.g); arena_append(r, ";", 1);
        arena_append_u32_dec(r, fg.b);
    } else {
        arena_append(r, ";38;5;", 6);
        arena_append_u32_dec(r, theme_rgb_to_256(fg));
    }

    if (bg.is_default) {
        arena_append(r, ";49", 3);
    } else if (r->color_mode == COLOR_MODE_TRUECOLOR) {
        arena_append(r, ";48;2;", 6);
        arena_append_u32_dec(r, bg.r); arena_append(r, ";", 1);
        arena_append_u32_dec(r, bg.g); arena_append(r, ";", 1);
        arena_append_u32_dec(r, bg.b);
    } else {
        arena_append(r, ";48;5;", 6);
        arena_append_u32_dec(r, theme_rgb_to_256(bg));
    }
    arena_append(r, "m", 1);
}

static size_t calc_arena_cap(int rows, int cols) {
    size_t cells = (size_t)rows * (size_t)cols;
    size_t cap = cells * 48 + 8192;
    if (cap < 65536) cap = 65536;
    return cap;
}

int render_init(Renderer *r, int rows, int cols, ColorMode color_mode) {
    memset(r, 0, sizeof(*r));
    if (rows < 4) rows = 4;
    if (cols < 20) cols = 20;
    r->rows = rows;
    r->cols = cols;
    r->color_mode = color_mode;
    r->grid_cap = rows * cols;
    r->prev_grid = (Cell *)calloc((size_t)r->grid_cap, sizeof(Cell));
    r->curr_grid = (Cell *)calloc((size_t)r->grid_cap, sizeof(Cell));
    r->arena_cap = calc_arena_cap(rows, cols);
    r->frame_arena = (char *)malloc(r->arena_cap);
    r->tok_cap = TOK_SCRATCH_INITIAL;
    r->tok_scratch = (uint8_t *)malloc(r->tok_cap);
    r->first_frame = 1;
    r->last_cursor_shape = 0;
    r->force_full_redraw = 1;
    if (!r->prev_grid || !r->curr_grid || !r->frame_arena || !r->tok_scratch) {
        render_free(r);
        return -1;
    }
    return 0;
}

int render_resize(Renderer *r, int rows, int cols) {
    if (rows < 4) rows = 4;
    if (cols < 20) cols = 20;
    if (rows == r->rows && cols == r->cols) return 0;

    int need_cells = rows * cols;
    if (need_cells > r->grid_cap) {
        Cell *np = (Cell *)calloc((size_t)need_cells, sizeof(Cell));
        Cell *nc = (Cell *)calloc((size_t)need_cells, sizeof(Cell));
        if (!np || !nc) { free(np); free(nc); return -1; }
        free(r->prev_grid);
        free(r->curr_grid);
        r->prev_grid = np;
        r->curr_grid = nc;
        r->grid_cap = need_cells;
    }
    size_t need_arena = calc_arena_cap(rows, cols);
    if (need_arena > r->arena_cap) {
        char *na = (char *)malloc(need_arena);
        if (!na) return -1;
        free(r->frame_arena);
        r->frame_arena = na;
        r->arena_cap = need_arena;
    }
    r->rows = rows;
    r->cols = cols;
    r->force_full_redraw = 1;
    return 0;
}

void render_free(Renderer *r) {
    free(r->prev_grid);
    free(r->curr_grid);
    free(r->frame_arena);
    free(r->tok_scratch);
    memset(r, 0, sizeof(*r));
}

void render_invalidate(Renderer *r) {
    r->force_full_redraw = 1;
}

static inline Cell *cell_at(Renderer *r, int row, int col) {
    return &r->curr_grid[row * r->cols + col];
}

static void put_cell(Renderer *r, int row, int col, uint32_t ch, uint8_t width,
                     Color fg, Color bg, uint8_t attrs) {
    if (row < 0 || row >= r->rows || col < 0 || col >= r->cols) return;
    Cell *c = cell_at(r, row, col);
    c->ch = ch;
    c->width = width;
    c->fg = fg;
    c->bg = bg;
    c->attrs = attrs;
}

static void put_str_clipped(Renderer *r, int row, int col, int max_col, const char *s,
                            Color fg, Color bg, uint8_t attrs) {
    if (row < 0 || row >= r->rows || !s) return;
    if (max_col > r->cols) max_col = r->cols;
    size_t len = strlen(s);
    size_t i = 0;
    int x = col;
    while (i < len && x < max_col) {
        uint32_t cp = 0;
        size_t adv = utf8_decode(s + i, len - i, &cp);
        int w = utf8_char_width(cp);
        if (w <= 0) { i += adv; continue; }
        if (w == 2 && x + 1 >= max_col) break;
        if (x >= 0) {
            put_cell(r, row, x, cp, (uint8_t)w, fg, bg, attrs);
            if (w == 2) put_cell(r, row, x + 1, 0, 0, fg, bg, attrs);
        }
        x += w;
        i += adv;
    }
}

static void put_str(Renderer *r, int row, int col, const char *s,
                    Color fg, Color bg, uint8_t attrs) {
    put_str_clipped(r, row, col, r->cols, s, fg, bg, attrs);
}

static void clear_rect(Renderer *r, int row, int col, int rows, int cols, Color fg, Color bg) {
    for (int rr = row; rr < row + rows && rr < r->rows; rr++) {
        for (int cc = col; cc < col + cols && cc < r->cols; cc++) {
            put_cell(r, rr, cc, ' ', 1, fg, bg, 0);
        }
    }
}

static void clear_row(Renderer *r, int row, Color fg, Color bg) {
    clear_rect(r, row, 0, 1, r->cols, fg, bg);
}

static void draw_box(Renderer *r, int top, int left, int h, int w,
                     Color border, Color bg, const char *title, Color title_fg) {
    if (h < 3 || w < 4) return;
    clear_rect(r, top, left, h, w, title_fg, bg);

    put_cell(r, top, left, 0x256D, 1, border, bg, 0);
    for (int i = 1; i < w - 1; i++) put_cell(r, top, left + i, 0x2500, 1, border, bg, 0);
    put_cell(r, top, left + w - 1, 0x256E, 1, border, bg, 0);

    for (int rr = 1; rr < h - 1; rr++) {
        put_cell(r, top + rr, left, 0x2502, 1, border, bg, 0);
        put_cell(r, top + rr, left + w - 1, 0x2502, 1, border, bg, 0);
    }

    put_cell(r, top + h - 1, left, 0x2570, 1, border, bg, 0);
    for (int i = 1; i < w - 1; i++) put_cell(r, top + h - 1, left + i, 0x2500, 1, border, bg, 0);
    put_cell(r, top + h - 1, left + w - 1, 0x256F, 1, border, bg, 0);

    if (title && title[0] && w > 8) {
        put_str_clipped(r, top, left + 2, left + w - 2, title, title_fg, bg, CELL_ATTR_BOLD);
    }
}

static Color token_color(const Theme *th, uint8_t tok) {
    switch (tok) {
        case TOK_KEYWORD:  return th->syn_keyword;
        case TOK_TYPE:     return th->syn_type;
        case TOK_STRING:   return th->syn_string;
        case TOK_COMMENT:  return th->syn_comment;
        case TOK_NUMBER:   return th->syn_number;
        case TOK_FUNC:     return th->syn_func;
        case TOK_PREPROC:  return th->syn_preproc;
        case TOK_OPERATOR: return th->syn_operator;
        default:           return th->fg;
    }
}

static int scan_initial_block_comment(Editor *ed, size_t first_visible) {
    if (ed->lang != LANG_C && ed->lang != LANG_RUST && ed->lang != LANG_JS) return 0;
    size_t start = (first_visible > 120) ? (first_visible - 120) : 0;
    int in_block = 0;
    for (size_t row = start; row < first_visible && row < ed->buf.line_count; row++) {
        size_t len = 0;
        const char *s = buf_line_cstr(&ed->buf, row, &len);
        for (size_t i = 0; i < len; i++) {
            if (in_block) {
                if (i + 1 < len && s[i] == '*' && s[i + 1] == '/') { in_block = 0; i++; }
            } else {
                if (i + 1 < len && s[i] == '/' && s[i + 1] == '/') break;
                if (i + 1 < len && s[i] == '/' && s[i + 1] == '*') { in_block = 1; i++; }
                else if (s[i] == '"' || s[i] == '\'') {
                    char q = s[i++];
                    while (i < len) {
                        if (s[i] == '\\' && i + 1 < len) { i += 2; continue; }
                        if (s[i] == q) break;
                        i++;
                    }
                }
            }
        }
    }
    return in_block;
}

static void draw_pane(Renderer *r, Editor *ed, const Theme *th, const PaneRect *pr,
                      const PaneState *ps, int is_active, Color base_bg) {
    size_t p_scroll_r = is_active ? ed->scroll_row : ps->scroll_row;
    size_t p_scroll_c = is_active ? ed->scroll_col : ps->scroll_col;
    size_t p_cur_r = is_active ? ed->cursor_row : ps->cursor_row;
    size_t p_cur_c = is_active ? ed->cursor_col : ps->cursor_col;
    int p_has_match = is_active ? ed->has_bracket_match : ps->has_bracket_match;
    size_t p_match_r = is_active ? ed->match_row : ps->match_row;
    size_t p_match_c = is_active ? ed->match_col : ps->match_col;

    int gw = editor_gutter_width(ed);
    if (gw >= pr->cols - 2) gw = (pr->cols > 4) ? 2 : 0;
    int num_width = (gw >= 2) ? (gw - 2) : 0;
    if (num_width > 16) num_width = 16;
    int text_cols = (pr->cols > gw) ? (pr->cols - gw) : 0;

    size_t vis_r0 = 0, vis_c0 = 0, vis_r1 = 0, vis_c1 = 0;
    int has_visual = (is_active && ed->mode == MODE_VISUAL);
    if (has_visual) editor_visual_range(ed, &vis_r0, &vis_c0, &vis_r1, &vis_c1);

    int in_block_comment = scan_initial_block_comment(ed, p_scroll_r);
    size_t qlen = (ed->search_hl_active) ? strlen(ed->search_query) : 0;

    for (int lr = 0; lr < pr->rows; lr++) {
        int sr = pr->row + lr;
        size_t file_r = p_scroll_r + (size_t)lr;
        int is_cur_line = (is_active && ed->show_cursorline && file_r == p_cur_r && file_r < ed->buf.line_count);
        Color row_bg = is_cur_line ? th->cursor_line : base_bg;

        clear_rect(r, sr, pr->col, 1, pr->cols, th->fg, row_bg);

        if (file_r >= ed->buf.line_count) {
            if (ed->show_tilde) {
                if (num_width > 0) {
                    put_cell(r, sr, pr->col + num_width - 1, '~', 1, th->tilde_fg, base_bg, 0);
                } else {
                    put_cell(r, sr, pr->col, '~', 1, th->tilde_fg, base_bg, 0);
                }
            }
            continue;
        }

        if (num_width > 0) {
            char num_buf[24];
            if (is_active && file_r == p_cur_r) {
                snprintf(num_buf, sizeof(num_buf), "%*zu", num_width, file_r + 1);
                put_str_clipped(r, sr, pr->col, pr->col + gw, num_buf,
                                th->gutter_active_fg, row_bg, CELL_ATTR_BOLD);
            } else if (ed->show_rnu) {
                size_t rel = (file_r > p_cur_r) ? (file_r - p_cur_r) : (p_cur_r - file_r);
                snprintf(num_buf, sizeof(num_buf), "%*zu", num_width, rel);
                put_str_clipped(r, sr, pr->col, pr->col + gw, num_buf,
                                is_active ? th->gutter_fg : th->tilde_fg, row_bg, 0);
            } else {
                snprintf(num_buf, sizeof(num_buf), "%*zu", num_width, file_r + 1);
                put_str_clipped(r, sr, pr->col, pr->col + gw, num_buf,
                                is_active ? th->gutter_fg : th->tilde_fg, row_bg, 0);
            }
        }

        size_t llen = 0;
        const char *lstr = buf_line_cstr(&ed->buf, file_r, &llen);
        size_t hl_len = (llen <= r->tok_cap) ? llen : r->tok_cap;
        if (hl_len > 0) {
            in_block_comment = syntax_highlight_line(ed->lang, lstr, hl_len,
                                                     in_block_comment, r->tok_scratch);
        }

        size_t lead_ws_cols = 0;
        for (size_t k = 0; k < llen; k++) {
            if (lstr[k] == ' ') lead_ws_cols++;
            else if (lstr[k] == '\t') {
                lead_ws_cols += (size_t)ed->tab_width - (lead_ws_cols % (size_t)ed->tab_width);
            } else break;
        }

        if (ed->show_indentguides) {
            for (size_t gcol = (size_t)ed->tab_width; gcol < lead_ws_cols; gcol += (size_t)ed->tab_width) {
                if (gcol >= p_scroll_c && gcol < p_scroll_c + (size_t)text_cols) {
                    int sx = pr->col + gw + (int)(gcol - p_scroll_c);
                    put_cell(r, sr, sx, 0x258F, 1, th->indent_guide, row_bg, 0);
                }
            }
        }

        size_t dcol = 0;
        size_t i = 0;
        int pane_right = pr->col + pr->cols;
        int text_left = pr->col + gw;
        while (i < llen) {
            uint32_t cp = 0;
            size_t adv = utf8_decode(lstr + i, llen - i, &cp);
            int w = (cp == '\t') ? (ed->tab_width - (int)(dcol % (size_t)ed->tab_width))
                                 : utf8_char_width(cp);
            if (w <= 0) { i += adv; continue; }

            if (dcol + (size_t)w > p_scroll_c && dcol < p_scroll_c + (size_t)text_cols) {
                uint8_t tok = (i < hl_len) ? r->tok_scratch[i] : TOK_NORMAL;
                Color fg = token_color(th, tok);
                Color bg = row_bg;
                uint8_t attrs = (tok == TOK_COMMENT) ? CELL_ATTR_ITALIC : 0;

                if (qlen > 0 && qlen <= llen) {
                    size_t scan_start = (i + 1 > qlen) ? (i + 1 - qlen) : 0;
                    for (size_t m = scan_start; m <= i && m + qlen <= llen; m++) {
                        if (memcmp(lstr + m, ed->search_query, qlen) == 0) {
                            bg = th->search_bg;
                            fg = th->search_fg;
                            attrs = CELL_ATTR_BOLD;
                            break;
                        }
                    }
                }

                if (has_visual) {
                    int in_sel = 0;
                    if (file_r > vis_r0 && file_r < vis_r1) in_sel = 1;
                    else if (file_r == vis_r0 && file_r == vis_r1) in_sel = (i >= vis_c0 && i < vis_c1);
                    else if (file_r == vis_r0) in_sel = (i >= vis_c0);
                    else if (file_r == vis_r1) in_sel = (i < vis_c1);
                    if (in_sel) { bg = th->selection_bg; fg = th->selection_fg; }
                }

                if (p_has_match &&
                    ((file_r == p_cur_r && i == p_cur_c) ||
                     (file_r == p_match_r && i == p_match_c))) {
                    bg = th->bracket_bg;
                    fg = th->bracket_fg;
                    attrs = CELL_ATTR_BOLD;
                }

                int sx = text_left + (int)(dcol - p_scroll_c);
                if (ed->show_indentguides && cp == '\t') {
                    for (int t = 0; t < w && sx + t < pane_right; t++) {
                        if (sx + t >= text_left) {
                            size_t abs_col = dcol + (size_t)t;
                            int is_guide = (abs_col > 0 && abs_col < lead_ws_cols &&
                                            (abs_col % (size_t)ed->tab_width) == 0 && !has_visual);
                            put_cell(r, sr, sx + t, is_guide ? 0x258F : ' ', 1,
                                     is_guide ? th->indent_guide : fg, bg, is_guide ? 0 : attrs);
                        }
                    }
                } else if (cp == '\t') {
                    for (int t = 0; t < w && sx + t < pane_right; t++) {
                        if (sx + t >= text_left) {
                            put_cell(r, sr, sx + t, ' ', 1, fg, bg, attrs);
                        }
                    }
                } else if (cp == ' ') {
                    size_t abs_col = dcol;
                    int is_guide = (ed->show_indentguides && abs_col > 0 && abs_col < lead_ws_cols &&
                                    (abs_col % (size_t)ed->tab_width) == 0 &&
                                    color_eq(bg, row_bg));
                    if (sx >= text_left && sx < pane_right) {
                        put_cell(r, sr, sx, is_guide ? 0x258F : ' ', 1,
                                 is_guide ? th->indent_guide : fg, bg, is_guide ? 0 : attrs);
                    }
                } else if (sx >= text_left && sx + w <= pane_right) {
                    put_cell(r, sr, sx, cp, (uint8_t)w, fg, bg, attrs);
                    if (w == 2) put_cell(r, sr, sx + 1, 0, 0, fg, bg, attrs);
                }
            }
            dcol += (size_t)w;
            i += adv;
        }

        /* Secondary multicursor crisp accent highlights on this line. */
        if (is_active && mc_is_active(&ed->mc)) {
            int pane_right_mc = pr->col + pr->cols;
            int text_left_mc = pr->col + gw;
            for (int ci = 0; ci < ed->mc.count; ci++) {
                if (ci == ed->mc.primary_idx) continue;
                const CursorEntry *ce = &ed->mc.items[ci];
                if (ce->row != file_r) continue;
                size_t cdcol = utf8_display_col(lstr, llen, ce->col, ed->tab_width);
                if (cdcol >= p_scroll_c && cdcol < p_scroll_c + (size_t)text_cols) {
                    int sx = text_left_mc + (int)(cdcol - p_scroll_c);
                    if (sx >= text_left_mc && sx < pane_right_mc) {
                        uint32_t mcp = ' ';
                        int mw = 1;
                        if (ce->col < llen) {
                            utf8_decode(lstr + ce->col, llen - ce->col, &mcp);
                            mw = utf8_char_width(mcp);
                            if (mcp == '\t' || mw <= 0) { mcp = ' '; mw = 1; }
                        }
                        put_cell(r, sr, sx, mcp, (uint8_t)mw,
                                 th->mode_visual_fg, th->mode_visual_bg, CELL_ATTR_BOLD);
                        if (mw == 2 && sx + 1 < pane_right_mc) {
                            put_cell(r, sr, sx + 1, 0, 0,
                                     th->mode_visual_fg, th->mode_visual_bg, CELL_ATTR_BOLD);
                        }
                    }
                }
            }
        }
    }
}

static void draw_finder_modal(Renderer *r, const Editor *ed, const Theme *th,
                              int *out_cur_row, int *out_cur_col) {
    if (!ed->finder.files || !ed->finder.matches) return;
    int mw = r->cols - 8;
    if (mw > 68) mw = 68;
    if (mw < 32) mw = (r->cols > 4) ? (r->cols - 2) : r->cols;
    int mh = r->rows - 6;
    if (mh > 16) mh = 16;
    if (mh < 6) mh = (r->rows > 2) ? (r->rows - 2) : r->rows;
    int top = (r->rows - mh) / 2;
    int left = (r->cols - mw) / 2;
    if (top < 0) top = 0;
    if (left < 0) left = 0;

    Color bg = th->toast_bg;
    draw_box(r, top, left, mh, mw, th->toast_border, bg, " Find File ", th->gutter_active_fg);

    /* Query row */
    int qrow = top + 1;
    put_str_clipped(r, qrow, left + 2, left + mw - 2, "> ", th->mode_command_bg, bg, CELL_ATTR_BOLD);
    put_str_clipped(r, qrow, left + 4, left + mw - 12, ed->finder.query, th->fg, bg, 0);

    char cnt[24];
    snprintf(cnt, sizeof(cnt), "%d/%d", ed->finder.match_count, ed->finder.file_count);
    int cx = left + mw - 2 - (int)strlen(cnt);
    if (cx > left + 6) {
        put_str_clipped(r, qrow, cx, left + mw - 2, cnt, th->status_dim_fg, bg, 0);
    }

    /* Separator line */
    put_cell(r, top + 2, left, 0x251C, 1, th->toast_border, bg, 0);
    for (int i = 1; i < mw - 1; i++) put_cell(r, top + 2, left + i, 0x2500, 1, th->indent_guide, bg, 0);
    put_cell(r, top + 2, left + mw - 1, 0x2524, 1, th->toast_border, bg, 0);

    int list_rows = mh - 4;
    if (list_rows < 1) list_rows = 1;
    int scroll = ed->finder.scroll;
    if (ed->finder.selected < scroll) scroll = ed->finder.selected;
    if (ed->finder.selected >= scroll + list_rows) scroll = ed->finder.selected - list_rows + 1;

    if (ed->finder.match_count == 0) {
        put_str_clipped(r, top + 3, left + 3, left + mw - 2, "No matching files", th->status_dim_fg, bg, CELL_ATTR_ITALIC);
    } else {
        for (int i = 0; i < list_rows && (scroll + i) < ed->finder.match_count; i++) {
            int mi = scroll + i;
            const FinderMatch *m = &ed->finder.matches[mi];
            const char *path = ed->finder.files[m->file_idx];
            int rr = top + 3 + i;
            int is_sel = (mi == ed->finder.selected);
            Color rbg = is_sel ? th->selection_bg : bg;
            Color rfg = is_sel ? th->selection_fg : th->fg;

            clear_rect(r, rr, left + 1, 1, mw - 2, rfg, rbg);
            if (is_sel) {
                put_cell(r, rr, left + 2, 0x25B8, 1, th->gutter_active_fg, rbg, CELL_ATTR_BOLD);
            }

            size_t plen = strlen(path);
            int max_chars = mw - 6;
            size_t start_off = ((int)plen > max_chars) ? (plen - (size_t)max_chars) : 0;
            int x = left + 4;
            int mp = 0;
            while (mp < m->match_count && m->match_pos[mp] < (int)start_off) mp++;
            for (size_t ci = start_off; ci < plen && x < left + mw - 2; ci++) {
                int is_hit = (mp < m->match_count && m->match_pos[mp] == (int)ci);
                if (is_hit) mp++;
                put_cell(r, rr, x++, (uint8_t)path[ci], 1,
                         is_hit ? th->gutter_active_fg : rfg,
                         rbg, is_hit ? CELL_ATTR_BOLD : 0);
            }
        }
    }

    *out_cur_row = qrow;
    *out_cur_col = left + 4 + (int)utf8_display_col(ed->finder.query, ed->finder.query_len, ed->finder.query_len, 4);
    if (*out_cur_col >= left + mw - 2) *out_cur_col = left + mw - 3;
}

static void draw_theme_picker_modal(Renderer *r, const Editor *ed, const Theme *th) {
    int n = theme_count();
    int mw = 38;
    if (mw > r->cols - 4) mw = r->cols - 4;
    int mh = n + 5;
    if (mh > r->rows - 2) mh = r->rows - 2;
    int top = (r->rows - mh) / 2;
    int left = (r->cols - mw) / 2;
    if (top < 0) top = 0;
    if (left < 0) left = 0;

    Color bg = th->toast_bg;
    draw_box(r, top, left, mh, mw, th->toast_border, bg, " Theme Picker ", th->gutter_active_fg);

    for (int i = 0; i < n && (top + 2 + i) < top + mh - 2; i++) {
        const Theme *cand = theme_get(i);
        int rr = top + 2 + i;
        int is_sel = (i == ed->theme_picker_idx);
        Color rbg = is_sel ? th->selection_bg : bg;
        Color rfg = is_sel ? th->selection_fg : th->fg;
        clear_rect(r, rr, left + 1, 1, mw - 2, rfg, rbg);
        if (is_sel) {
            put_cell(r, rr, left + 2, 0x25B8, 1, th->gutter_active_fg, rbg, CELL_ATTR_BOLD);
        }
        put_str_clipped(r, rr, left + 4, left + mw - 8, cand->name, rfg, rbg,
                        is_sel ? CELL_ATTR_BOLD : 0);
        put_cell(r, rr, left + mw - 6, 0x2588, 1, cand->mode_normal_bg, rbg, 0);
        put_cell(r, rr, left + mw - 5, 0x2588, 1, cand->syn_keyword, rbg, 0);
        put_cell(r, rr, left + mw - 4, 0x2588, 1, cand->syn_string, rbg, 0);
    }
    if (mh >= 6) {
        put_str_clipped(r, top + mh - 2, left + 2, left + mw - 2,
                        "j/k preview  Enter save  Esc", th->status_dim_fg, bg, 0);
    }
}

static void draw_toast(Renderer *r, const Theme *th, const char *msg, int is_error) {
    if (!msg || !msg[0] || r->rows < 6 || r->cols < 16) return;
    int msg_w = (int)utf8_display_col(msg, strlen(msg), strlen(msg), 4);
    int max_inner = r->cols - 6;
    if (max_inner < 8) return;
    if (msg_w > max_inner) msg_w = max_inner;

    int box_w = msg_w + 4;
    int top_row = r->rows - 5;
    int left_col = r->cols - box_w - 1;
    if (top_row < 0) top_row = 0;
    if (left_col < 0) left_col = 0;

    Color border = is_error ? th->toast_err_border : th->toast_border;
    Color fg = is_error ? th->toast_err_fg : th->toast_fg;
    Color bg = th->toast_bg;

    draw_box(r, top_row, left_col, 3, box_w, border, bg, NULL, fg);
    put_str_clipped(r, top_row + 1, left_col + 2, left_col + box_w - 2, msg, fg, bg, CELL_ATTR_BOLD);
}

static void populate_grid(Renderer *r, Editor *ed, uint64_t now_ns,
                          int *out_cur_row, int *out_cur_col) {
    const Theme *th = theme_get(ed->theme_idx);
    Color base_bg = ed->transparent ? default_color() : th->bg;

    editor_scroll_to_cursor(ed, r->rows, r->cols);

    /* Render every split pane. */
    for (int i = 0; i < ed->layout.rect_count; i++) {
        const PaneRect *pr = &ed->layout.rects[i];
        int is_active = (pr->pane_id == ed->layout.active_pane);
        const PaneState *ps = NULL;
        for (int p = 0; p < LAYOUT_MAX_PANES; p++) {
            if (ed->panes[p].in_use && ed->panes[p].pane_id == pr->pane_id) {
                ps = &ed->panes[p];
                break;
            }
        }
        if (ps) {
            draw_pane(r, ed, th, pr, ps, is_active, base_bg);
        }
    }

    /* Render thin single-line split dividers (│ / ─). */
    for (int i = 0; i < ed->layout.divider_count; i++) {
        const DividerRect *dr = &ed->layout.dividers[i];
        if (dr->kind == SPLIT_VERT) {
            for (int rr = dr->start; rr < dr->start + dr->length; rr++) {
                put_cell(r, rr, dr->pos, 0x2502, 1, th->gutter_fg, base_bg, 0);
            }
        } else {
            for (int cc = dr->start; cc < dr->start + dr->length; cc++) {
                put_cell(r, dr->pos, cc, 0x2500, 1, th->gutter_fg, base_bg, 0);
            }
        }
    }

    /* 1-line colored statusline */
    int st_row = r->rows - 2;
    clear_row(r, st_row, th->status_fg, th->status_bg);

    const char *mode_label = " NORMAL ";
    Color mode_bg = th->mode_normal_bg;
    Color mode_fg = th->mode_normal_fg;
    if (ed->mode == MODE_INSERT) {
        mode_label = " INSERT "; mode_bg = th->mode_insert_bg; mode_fg = th->mode_insert_fg;
    } else if (ed->mode == MODE_REPLACE) {
        mode_label = " REPLACE "; mode_bg = th->mode_command_bg; mode_fg = th->mode_command_fg;
    } else if (ed->mode == MODE_VISUAL) {
        mode_label = " VISUAL "; mode_bg = th->mode_visual_bg; mode_fg = th->mode_visual_fg;
    } else if (ed->mode == MODE_COMMAND) {
        mode_label = " COMMAND "; mode_bg = th->mode_command_bg; mode_fg = th->mode_command_fg;
    } else if (mc_is_active(&ed->mc)) {
        mode_label = " MULTI "; mode_bg = th->mode_visual_bg; mode_fg = th->mode_visual_fg;
    }
    put_str(r, st_row, 0, mode_label, mode_fg, mode_bg, CELL_ATTR_BOLD);
    int left_x = (int)strlen(mode_label) + 1;

    if (mc_is_active(&ed->mc)) {
        char mbadge[32];
        snprintf(mbadge, sizeof(mbadge), " MULTI \xC3\x97%d ", ed->mc.count);
        put_str(r, st_row, left_x, mbadge, th->mode_command_fg, th->mode_command_bg, CELL_ATTR_BOLD);
        left_x += (int)utf8_display_col(mbadge, strlen(mbadge), strlen(mbadge), 4) + 1;
    }

    const char *fname = "[No Name]";
    if (ed->buf.path && ed->buf.path[0]) {
        const char *slash = strrchr(ed->buf.path, '/');
        fname = slash ? (slash + 1) : ed->buf.path;
    }
    put_str(r, st_row, left_x, fname, th->status_fg, th->status_bg, CELL_ATTR_BOLD);
    left_x += (int)utf8_display_col(fname, strlen(fname), strlen(fname), 4);
    if (ed->buf.modified) {
        put_str(r, st_row, left_x + 1, "\xE2\x97\x8F", th->mode_command_bg, th->status_bg, 0);
        left_x += 2;
    }

    char right_buf[128];
    const char *eol_str = (ed->buf.eol == EOL_CRLF) ? "CRLF" : "LF";
    size_t pct = 0;
    const char *pct_str = NULL;
    char pct_num[16];
    int text_rows = ed->viewport_rows > 0 ? ed->viewport_rows : 1;
    if (ed->buf.line_count <= (size_t)text_rows || ed->scroll_row == 0) pct_str = "Top";
    else if (ed->scroll_row + (size_t)text_rows >= ed->buf.line_count) pct_str = "Bot";
    else {
        pct = (ed->scroll_row * 100) / (ed->buf.line_count - (size_t)text_rows);
        snprintf(pct_num, sizeof(pct_num), "%zu%%", pct);
        pct_str = pct_num;
    }
    size_t cur_llen = 0;
    const char *cur_ls = buf_line_cstr(&ed->buf, ed->cursor_row, &cur_llen);
    size_t disp_col = utf8_display_col(cur_ls, cur_llen, ed->cursor_col, ed->tab_width);

    snprintf(right_buf, sizeof(right_buf), "UTF-8  %s  %zu:%zu  %s ",
             eol_str, ed->cursor_row + 1, disp_col + 1, pct_str);
    int rw = (int)strlen(right_buf);
    int rx = r->cols - rw;
    if (rx > left_x + 1) {
        put_str(r, st_row, rx, right_buf, th->status_dim_fg, th->status_bg, 0);
    }

    /* Bottom command / message line */
    int cmd_row = r->rows - 1;
    clear_row(r, cmd_row, th->fg, base_bg);
    const PaneRect *ar = layout_find_rect(&ed->layout, ed->layout.active_pane);
    int pane_row0 = ar ? ar->row : 0;
    int pane_col0 = ar ? ar->col : 0;
    int gw = editor_gutter_width(ed);

    if (ed->mode == MODE_COMMAND) {
        put_cell(r, cmd_row, 0, (uint32_t)ed->cmd_prefix, 1,
                 th->mode_command_bg, base_bg, CELL_ATTR_BOLD);
        put_str(r, cmd_row, 1, ed->cmd_buf, th->fg, base_bg, 0);
        *out_cur_row = cmd_row;
        *out_cur_col = 1 + (int)utf8_display_col(ed->cmd_buf, ed->cmd_len, ed->cmd_cursor, 4);
    } else {
        if (ed->status_msg[0]) {
            Color mfg = ed->status_is_error ? th->toast_err_fg : th->status_dim_fg;
            put_str(r, cmd_row, 0, ed->status_msg, mfg, base_bg, 0);
        }
        if (ed->pending_win_op || ed->pending_reg_prefix || ed->pending_reg ||
            ed->pending_op || ed->count > 0) {
            char pend[32];
            if (ed->pending_win_op) snprintf(pend, sizeof(pend), "^W");
            else if (ed->pending_reg_prefix) snprintf(pend, sizeof(pend), "\"");
            else if (ed->count > 0 && ed->pending_op && ed->pending_textobj)
                snprintf(pend, sizeof(pend), "%d%c%c", ed->count, ed->pending_op, ed->pending_textobj);
            else if (ed->count > 0 && ed->pending_op)
                snprintf(pend, sizeof(pend), "%d%c", ed->count, ed->pending_op);
            else if (ed->pending_op && ed->pending_textobj)
                snprintf(pend, sizeof(pend), "%c%c", ed->pending_op, ed->pending_textobj);
            else if (ed->pending_op)
                snprintf(pend, sizeof(pend), "%c", ed->pending_op);
            else if (ed->pending_reg)
                snprintf(pend, sizeof(pend), "\"%c", ed->pending_reg);
            else
                snprintf(pend, sizeof(pend), "%d", ed->count);
            int px = r->cols - (int)strlen(pend) - 2;
            if (px > 0) put_str(r, cmd_row, px, pend, th->gutter_active_fg, base_bg, CELL_ATTR_BOLD);
        }
        *out_cur_row = pane_row0 + (int)(ed->cursor_row - ed->scroll_row);
        *out_cur_col = pane_col0 + gw + (int)(disp_col - ed->scroll_col);
    }

    /* Floating modals */
    if (ed->finder.open) {
        draw_finder_modal(r, ed, th, out_cur_row, out_cur_col);
    } else if (ed->theme_picker_open) {
        draw_theme_picker_modal(r, ed, th);
    } else if (editor_toast_active(ed, now_ns)) {
        draw_toast(r, th, ed->toast_msg, ed->toast_is_error);
    }

    if (*out_cur_row < 0) *out_cur_row = 0;
    if (*out_cur_row >= r->rows) *out_cur_row = r->rows - 1;
    if (*out_cur_col < 0) *out_cur_col = 0;
    if (*out_cur_col >= r->cols) *out_cur_col = r->cols - 1;
}

size_t render_build_frame(Renderer *r, Editor *ed, uint64_t now_ns) {
    int cur_row = 0, cur_col = 0;
    populate_grid(r, ed, now_ns, &cur_row, &cur_col);

    r->arena_len = 0;
    arena_append_cstr(r, "\x1b[?2026h\x1b[?25l");

    int full = r->force_full_redraw || r->first_frame;
    int sgr_active = 0;
    Color last_fg = default_color();
    Color last_bg = default_color();
    uint8_t last_attrs = 0;

    for (int row = 0; row < r->rows; row++) {
        int col = 0;
        while (col < r->cols) {
            Cell c = r->curr_grid[row * r->cols + col];
            Cell p = r->prev_grid[row * r->cols + col];
            if (!full && cell_eq(c, p)) { col++; continue; }
            emit_cursor_pos(r, row + 1, col + 1);
            while (col < r->cols) {
                Cell cc = r->curr_grid[row * r->cols + col];
                Cell pp = r->prev_grid[row * r->cols + col];
                if (!full && cell_eq(cc, pp)) break;
                if (cc.width == 0 && cc.ch == 0) { col++; continue; }
                if (!sgr_active || !color_eq(cc.fg, last_fg) ||
                    !color_eq(cc.bg, last_bg) || cc.attrs != last_attrs) {
                    emit_sgr(r, cc.fg, cc.bg, cc.attrs);
                    last_fg = cc.fg;
                    last_bg = cc.bg;
                    last_attrs = cc.attrs;
                    sgr_active = 1;
                }
                arena_append_utf8(r, cc.ch ? cc.ch : ' ');
                col++;
            }
        }
    }

    int shape = CURSOR_SHAPE_BLOCK;
    if (ed->mode == MODE_INSERT || ed->mode == MODE_COMMAND || ed->finder.open) {
        shape = CURSOR_SHAPE_BAR;
    } else if (ed->mode == MODE_REPLACE) {
        shape = CURSOR_SHAPE_UNDERLINE;
    }
    if (shape != r->last_cursor_shape || full) {
        arena_append(r, "\x1b[", 2);
        arena_append_u32_dec(r, (uint32_t)shape);
        arena_append(r, " q", 2);
        r->last_cursor_shape = shape;
    }

    arena_append_cstr(r, "\x1b[0m");
    emit_cursor_pos(r, cur_row + 1, cur_col + 1);
    arena_append_cstr(r, "\x1b[?25h\x1b[?2026l");

    Cell *tmp = r->prev_grid;
    r->prev_grid = r->curr_grid;
    r->curr_grid = tmp;
    r->force_full_redraw = 0;
    r->first_frame = 0;
    return r->arena_len;
}

int render_frame(Renderer *r, Editor *ed, uint64_t now_ns) {
    size_t n = render_build_frame(r, ed, now_ns);
    if (n == 0) return 0;
    return term_write_all(r->frame_arena, n);
}
