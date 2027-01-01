#ifndef IPP_MODAL_H
#define IPP_MODAL_H

#include "buffer.h"
#include "cursor.h"
#include "finder.h"
#include "layout.h"
#include "syntax.h"
#include "term.h"

#include <stddef.h>
#include <stdint.h>

#define DOT_MAX_EVENTS 256

typedef enum {
    MODE_NORMAL = 0,
    MODE_INSERT,
    MODE_REPLACE,
    MODE_VISUAL,
    MODE_COMMAND
} EditorMode;

typedef struct {
    int in_use;
    int pane_id;
    size_t cursor_row;
    size_t cursor_col;
    size_t preferred_col;
    size_t scroll_row;
    size_t scroll_col;
    size_t visual_anchor_row;
    size_t visual_anchor_col;
    int has_bracket_match;
    size_t match_row;
    size_t match_col;
} PaneState;

typedef struct {
    Buffer buf;
    SyntaxLang lang;
    EditorMode mode;

    /* Active pane fields (synced with panes[active] for fast access) */
    size_t cursor_row;
    size_t cursor_col;
    size_t preferred_col;
    size_t scroll_row;
    size_t scroll_col;

    size_t visual_anchor_row;
    size_t visual_anchor_col;

    /* Multi-click & split-divider mouse state */
    int mouse_dragging;
    int drag_divider_node;
    uint64_t last_click_ns;
    int last_click_row;
    int last_click_col;
    int click_count;

    /* Split layout */
    Layout layout;
    PaneState panes[LAYOUT_MAX_PANES];
    int pending_win_op;

    /* Pending operator / count / register */
    int count;
    char pending_op;      /* 'd', 'y', 'c', 'g', or 0 */
    char pending_textobj; /* 'i', 'a', or 0 */
    int pending_reg_prefix;
    char pending_reg;     /* 0, '"', or '+' */

    /* Dot repeat (.) */
    TermEvent dot_events[DOT_MAX_EVENTS];
    size_t dot_len;
    TermEvent dot_staging[DOT_MAX_EVENTS];
    size_t dot_staging_len;
    int dot_recording;
    int dot_replaying;

    /* Command / incremental search state */
    char cmd_prefix;      /* ':', '/', or '?' */
    char cmd_buf[512];
    size_t cmd_len;
    size_t cmd_cursor;

    char cmd_hist[16][256];
    int cmd_hist_len;
    int cmd_hist_pos;

    char search_query[256];
    int search_dir;       /* +1 for '/', -1 for '?' */
    int search_hl_active;
    int search_has_match;
    size_t search_match_row;
    size_t search_match_col;
    size_t search_orig_row;
    size_t search_orig_col;
    size_t search_orig_scroll_row;
    char search_prev_query[256];

    /* Interactive :%s/old/new/gc confirmation state */
    int confirm_replace;
    char sub_old[128];
    char sub_new[128];
    int sub_global;
    int sub_all_lines;
    size_t sub_cur_row;
    size_t sub_cur_col;
    size_t sub_end_row;
    size_t sub_replaced;

    /* Registers (unnamed "" and system clipboard "+) */
    char *yank_buf;
    size_t yank_len;
    int yank_linewise;

    char *plus_yank_buf;
    size_t plus_yank_len;
    int plus_yank_linewise;
    int osc52_pending;

    int has_bracket_match;
    size_t match_row;
    size_t match_col;

    /* Floating modals */
    Finder finder;
    int theme_picker_open;
    int theme_picker_idx;
    int theme_picker_orig;

    /* Native multicursor (fixed 64-slot array, zero heap churn) */
    MultiCursor mc;

    /* View options */
    int show_rnu;
    int show_cursorline;
    int show_indentguides;
    int show_tilde;
    int theme_idx;
    int transparent;
    int tab_width;
    char style_conf_path[512];
    int term_rows;
    int term_cols;
    int viewport_rows;
    int viewport_cols;
    int gutter_width;
    int in_paste;
    int should_quit;

    char status_msg[160];
    int status_is_error;

    char toast_msg[128];
    int toast_is_error;
    uint64_t toast_expire_ns;
} Editor;

int editor_init(Editor *ed);
void editor_free(Editor *ed);
int editor_open_file(Editor *ed, const char *path, size_t target_line);
int editor_handle_event(Editor *ed, const TermEvent *ev);
int editor_exec_command(Editor *ed, const char *cmdline);
void editor_update_bracket_match(Editor *ed);
void editor_show_toast(Editor *ed, const char *msg, int is_error, uint64_t duration_ms);
void editor_set_status(Editor *ed, const char *msg, int is_error);
void editor_clamp_cursor(Editor *ed);
void editor_scroll_to_cursor(Editor *ed, int term_rows, int term_cols);
void editor_sync_layout(Editor *ed, int term_rows, int term_cols);
void editor_save_active_pane(Editor *ed);
void editor_load_active_pane(Editor *ed);
int editor_gutter_width(const Editor *ed);
void editor_visual_range(const Editor *ed, size_t *r0, size_t *c0, size_t *r1, size_t *c1);
int editor_toast_active(const Editor *ed, uint64_t now_ns);
int editor_consume_osc52(Editor *ed, const char **out_text, size_t *out_len);
int editor_load_style(Editor *ed, const char *path);
int editor_save_style(Editor *ed, const char *path);

#endif
