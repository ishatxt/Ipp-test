#ifndef IPP_CURSOR_H
#define IPP_CURSOR_H

#include "buffer.h"

#include <stddef.h>

#define MC_MAX_CURSORS 64

typedef struct {
    size_t row;
    size_t col;
    size_t preferred_col;
    int has_anchor;
    size_t anchor_row;
    size_t anchor_col;
} CursorEntry;

typedef struct {
    CursorEntry items[MC_MAX_CURSORS];
    int count;          /* Always >= 1; index 0 is primary. */
    int primary_idx;    /* Index of primary cursor inside items[]. */
    char match_word[128];
    size_t match_len;
} MultiCursor;

void mc_reset(MultiCursor *mc, size_t row, size_t col, size_t preferred_col);
int mc_is_active(const MultiCursor *mc);
int mc_find_at(const MultiCursor *mc, size_t row, size_t col);
int mc_has_secondary_at(const MultiCursor *mc, size_t row, size_t col);
int mc_add(MultiCursor *mc, size_t row, size_t col, size_t preferred_col);
int mc_toggle(MultiCursor *mc, size_t row, size_t col, size_t preferred_col);
void mc_dedup_and_sort(MultiCursor *mc, Buffer *b, int normal_clamp);
void mc_order_desc(const MultiCursor *mc, int indices[MC_MAX_CURSORS]);
int mc_word_at(Buffer *b, size_t row, size_t col,
               char *out, size_t out_cap, size_t *start_out, size_t *end_out);
int mc_add_next_match(MultiCursor *mc, Buffer *b, int tab_width);
int mc_add_vertical(MultiCursor *mc, Buffer *b, int dir, int tab_width);

/* Offset adjustment helpers after a mutation performed bottom-to-top. */
void mc_adjust_insert(MultiCursor *mc, size_t row, size_t col, size_t len, int skip_idx);
void mc_adjust_delete(MultiCursor *mc, size_t row, size_t c0, size_t c1, int skip_idx);
void mc_adjust_split(MultiCursor *mc, size_t row, size_t col, int skip_idx);
void mc_adjust_join(MultiCursor *mc, size_t row, size_t join_col, int skip_idx);

#endif
