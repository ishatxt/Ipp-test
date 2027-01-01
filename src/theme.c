#include "theme.h"

#include <string.h>

#define RGB(rr, gg, bb) { (uint8_t)(rr), (uint8_t)(gg), (uint8_t)(bb), 0 }

static const Theme THEMES[] = {
    {
        .name = "obsidian-mint",
        .bg = RGB(13, 17, 23),
        .fg = RGB(226, 232, 240),
        .cursor_line = RGB(22, 29, 39),
        .gutter_fg = RGB(74, 85, 104),
        .gutter_active_fg = RGB(94, 234, 212),
        .tilde_fg = RGB(52, 61, 75),
        .indent_guide = RGB(36, 45, 58),
        .bracket_bg = RGB(45, 78, 76),
        .bracket_fg = RGB(153, 246, 228),
        .selection_bg = RGB(35, 68, 92),
        .selection_fg = RGB(240, 248, 255),
        .search_bg = RGB(146, 102, 24),
        .search_fg = RGB(255, 251, 235),
        .status_bg = RGB(20, 26, 35),
        .status_fg = RGB(203, 213, 225),
        .status_dim_fg = RGB(113, 128, 150),
        .mode_normal_bg = RGB(94, 234, 212),
        .mode_normal_fg = RGB(11, 15, 20),
        .mode_insert_bg = RGB(110, 231, 183),
        .mode_insert_fg = RGB(11, 15, 20),
        .mode_visual_bg = RGB(196, 181, 253),
        .mode_visual_fg = RGB(17, 13, 28),
        .mode_command_bg = RGB(251, 191, 36),
        .mode_command_fg = RGB(20, 14, 6),
        .toast_bg = RGB(20, 28, 38),
        .toast_fg = RGB(226, 232, 240),
        .toast_border = RGB(94, 234, 212),
        .toast_err_fg = RGB(254, 202, 202),
        .toast_err_border = RGB(248, 113, 113),
        .syn_keyword = RGB(94, 234, 212),
        .syn_type = RGB(125, 211, 252),
        .syn_string = RGB(252, 211, 77),
        .syn_comment = RGB(100, 116, 139),
        .syn_number = RGB(253, 186, 116),
        .syn_func = RGB(147, 197, 253),
        .syn_preproc = RGB(196, 181, 253),
        .syn_operator = RGB(148, 163, 184),
    },
    {
        .name = "tokyo-night",
        .bg = RGB(26, 27, 38),
        .fg = RGB(192, 202, 245),
        .cursor_line = RGB(36, 40, 59),
        .gutter_fg = RGB(86, 95, 137),
        .gutter_active_fg = RGB(122, 162, 247),
        .tilde_fg = RGB(65, 72, 104),
        .indent_guide = RGB(45, 51, 76),
        .bracket_bg = RGB(59, 66, 97),
        .bracket_fg = RGB(255, 158, 100),
        .selection_bg = RGB(54, 74, 130),
        .selection_fg = RGB(220, 228, 255),
        .search_bg = RGB(122, 162, 247),
        .search_fg = RGB(26, 27, 38),
        .status_bg = RGB(22, 22, 30),
        .status_fg = RGB(169, 177, 214),
        .status_dim_fg = RGB(115, 122, 162),
        .mode_normal_bg = RGB(122, 162, 247),
        .mode_normal_fg = RGB(21, 22, 30),
        .mode_insert_bg = RGB(158, 206, 106),
        .mode_insert_fg = RGB(21, 22, 30),
        .mode_visual_bg = RGB(187, 154, 247),
        .mode_visual_fg = RGB(21, 22, 30),
        .mode_command_bg = RGB(224, 175, 104),
        .mode_command_fg = RGB(21, 22, 30),
        .toast_bg = RGB(31, 35, 53),
        .toast_fg = RGB(192, 202, 245),
        .toast_border = RGB(125, 207, 255),
        .toast_err_fg = RGB(247, 118, 142),
        .toast_err_border = RGB(247, 118, 142),
        .syn_keyword = RGB(187, 154, 247),
        .syn_type = RGB(42, 195, 222),
        .syn_string = RGB(158, 206, 106),
        .syn_comment = RGB(86, 95, 137),
        .syn_number = RGB(255, 158, 100),
        .syn_func = RGB(122, 162, 247),
        .syn_preproc = RGB(125, 207, 255),
        .syn_operator = RGB(137, 221, 255),
    },
    {
        .name = "catppuccin-mocha",
        .bg = RGB(30, 30, 46),
        .fg = RGB(205, 214, 244),
        .cursor_line = RGB(42, 43, 60),
        .gutter_fg = RGB(88, 91, 112),
        .gutter_active_fg = RGB(180, 190, 254),
        .tilde_fg = RGB(69, 71, 90),
        .indent_guide = RGB(49, 50, 68),
        .bracket_bg = RGB(69, 71, 90),
        .bracket_fg = RGB(249, 226, 175),
        .selection_bg = RGB(69, 71, 90),
        .selection_fg = RGB(205, 214, 244),
        .search_bg = RGB(249, 226, 175),
        .search_fg = RGB(30, 30, 46),
        .status_bg = RGB(24, 24, 37),
        .status_fg = RGB(186, 194, 222),
        .status_dim_fg = RGB(127, 132, 156),
        .mode_normal_bg = RGB(137, 180, 250),
        .mode_normal_fg = RGB(24, 24, 37),
        .mode_insert_bg = RGB(166, 227, 161),
        .mode_insert_fg = RGB(24, 24, 37),
        .mode_visual_bg = RGB(203, 166, 247),
        .mode_visual_fg = RGB(24, 24, 37),
        .mode_command_bg = RGB(250, 179, 135),
        .mode_command_fg = RGB(24, 24, 37),
        .toast_bg = RGB(36, 39, 58),
        .toast_fg = RGB(205, 214, 244),
        .toast_border = RGB(148, 226, 213),
        .toast_err_fg = RGB(243, 139, 168),
        .toast_err_border = RGB(243, 139, 168),
        .syn_keyword = RGB(203, 166, 247),
        .syn_type = RGB(249, 226, 175),
        .syn_string = RGB(166, 227, 161),
        .syn_comment = RGB(108, 112, 134),
        .syn_number = RGB(250, 179, 135),
        .syn_func = RGB(137, 180, 250),
        .syn_preproc = RGB(245, 194, 231),
        .syn_operator = RGB(137, 220, 235),
    },
    {
        .name = "gruvbox-dark",
        .bg = RGB(40, 40, 40),
        .fg = RGB(235, 219, 178),
        .cursor_line = RGB(50, 48, 47),
        .gutter_fg = RGB(124, 111, 100),
        .gutter_active_fg = RGB(250, 189, 47),
        .tilde_fg = RGB(80, 73, 69),
        .indent_guide = RGB(60, 56, 54),
        .bracket_bg = RGB(80, 73, 69),
        .bracket_fg = RGB(254, 128, 25),
        .selection_bg = RGB(80, 73, 69),
        .selection_fg = RGB(251, 241, 199),
        .search_bg = RGB(215, 153, 33),
        .search_fg = RGB(40, 40, 40),
        .status_bg = RGB(29, 32, 33),
        .status_fg = RGB(213, 196, 161),
        .status_dim_fg = RGB(146, 131, 116),
        .mode_normal_bg = RGB(168, 153, 132),
        .mode_normal_fg = RGB(29, 32, 33),
        .mode_insert_bg = RGB(142, 192, 124),
        .mode_insert_fg = RGB(29, 32, 33),
        .mode_visual_bg = RGB(254, 128, 25),
        .mode_visual_fg = RGB(29, 32, 33),
        .mode_command_bg = RGB(250, 189, 47),
        .mode_command_fg = RGB(29, 32, 33),
        .toast_bg = RGB(50, 48, 47),
        .toast_fg = RGB(235, 219, 178),
        .toast_border = RGB(184, 187, 38),
        .toast_err_fg = RGB(251, 73, 52),
        .toast_err_border = RGB(251, 73, 52),
        .syn_keyword = RGB(251, 73, 52),
        .syn_type = RGB(250, 189, 47),
        .syn_string = RGB(184, 187, 38),
        .syn_comment = RGB(146, 131, 116),
        .syn_number = RGB(211, 134, 155),
        .syn_func = RGB(142, 192, 124),
        .syn_preproc = RGB(254, 128, 25),
        .syn_operator = RGB(131, 165, 152),
    },
    {
        .name = "neon",
        .bg = RGB(10, 10, 20),
        .fg = RGB(234, 234, 245),
        .cursor_line = RGB(22, 20, 42),
        .gutter_fg = RGB(82, 80, 118),
        .gutter_active_fg = RGB(0, 245, 255),
        .tilde_fg = RGB(58, 52, 92),
        .indent_guide = RGB(34, 30, 62),
        .bracket_bg = RGB(56, 30, 88),
        .bracket_fg = RGB(0, 245, 255),
        .selection_bg = RGB(66, 26, 98),
        .selection_fg = RGB(255, 245, 255),
        .search_bg = RGB(255, 46, 166),
        .search_fg = RGB(12, 8, 20),
        .status_bg = RGB(14, 13, 28),
        .status_fg = RGB(224, 226, 248),
        .status_dim_fg = RGB(124, 120, 166),
        .mode_normal_bg = RGB(0, 245, 255),
        .mode_normal_fg = RGB(7, 10, 18),
        .mode_insert_bg = RGB(57, 255, 154),
        .mode_insert_fg = RGB(6, 19, 14),
        .mode_visual_bg = RGB(255, 46, 166),
        .mode_visual_fg = RGB(20, 6, 18),
        .mode_command_bg = RGB(189, 92, 255),
        .mode_command_fg = RGB(14, 6, 24),
        .toast_bg = RGB(18, 16, 36),
        .toast_fg = RGB(234, 234, 245),
        .toast_border = RGB(0, 245, 255),
        .toast_err_fg = RGB(255, 118, 178),
        .toast_err_border = RGB(255, 46, 120),
        .syn_keyword = RGB(255, 46, 166),
        .syn_type = RGB(0, 245, 255),
        .syn_string = RGB(80, 255, 160),
        .syn_comment = RGB(98, 96, 138),
        .syn_number = RGB(255, 165, 64),
        .syn_func = RGB(86, 194, 255),
        .syn_preproc = RGB(189, 92, 255),
        .syn_operator = RGB(255, 110, 199),
    },
};

int theme_count(void) {
    return (int)(sizeof(THEMES) / sizeof(THEMES[0]));
}

const Theme *theme_get(int index) {
    int n = theme_count();
    if (index < 0 || index >= n) {
        return &THEMES[0];
    }
    return &THEMES[index];
}

int theme_find(const char *name) {
    if (!name || !name[0]) {
        return -1;
    }
    int n = theme_count();
    for (int i = 0; i < n; i++) {
        if (strcmp(THEMES[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

uint8_t theme_rgb_to_256(Color c) {
    /* Map RGB to nearest xterm 6x6x6 cube (16..231) or grayscale ramp (232..255). */
    static const uint8_t cube[6] = { 0, 95, 135, 175, 215, 255 };
    int r = c.r;
    int g = c.g;
    int b = c.b;

    int best_idx = 16;
    int best_dist = 0x7fffffff;

    for (int ri = 0; ri < 6; ri++) {
        int dr = r - cube[ri];
        for (int gi = 0; gi < 6; gi++) {
            int dg = g - cube[gi];
            for (int bi = 0; bi < 6; bi++) {
                int db = b - cube[bi];
                int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                if (d < best_dist) {
                    best_dist = d;
                    best_idx = 16 + 36 * ri + 6 * gi + bi;
                }
            }
        }
    }

    for (int k = 0; k < 24; k++) {
        int v = 8 + k * 10;
        int dr = r - v;
        int dg = g - v;
        int db = b - v;
        int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < best_dist) {
            best_dist = d;
            best_idx = 232 + k;
        }
    }

    return (uint8_t)best_idx;
}
