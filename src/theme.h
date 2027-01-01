#ifndef IPP_THEME_H
#define IPP_THEME_H

#include <stdint.h>

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t is_default;
} Color;

typedef struct {
    const char *name;
    Color bg;
    Color fg;
    Color cursor_line;
    Color gutter_fg;
    Color gutter_active_fg;
    Color tilde_fg;
    Color indent_guide;
    Color bracket_bg;
    Color bracket_fg;
    Color selection_bg;
    Color selection_fg;
    Color search_bg;
    Color search_fg;
    Color status_bg;
    Color status_fg;
    Color status_dim_fg;
    Color mode_normal_bg;
    Color mode_normal_fg;
    Color mode_insert_bg;
    Color mode_insert_fg;
    Color mode_visual_bg;
    Color mode_visual_fg;
    Color mode_command_bg;
    Color mode_command_fg;
    Color toast_bg;
    Color toast_fg;
    Color toast_border;
    Color toast_err_fg;
    Color toast_err_border;
    Color syn_keyword;
    Color syn_type;
    Color syn_string;
    Color syn_comment;
    Color syn_number;
    Color syn_func;
    Color syn_preproc;
    Color syn_operator;
} Theme;

int theme_count(void);
const Theme *theme_get(int index);
int theme_find(const char *name);
uint8_t theme_rgb_to_256(Color c);

#endif
