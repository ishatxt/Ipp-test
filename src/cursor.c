#include "cursor.h"

#include <ctype.h>
#include <string.h>

static int mc_is_word_cp(uint32_t cp) {
    if (cp < 128) {
        return isalnum((int)cp) || cp == '_';
    }
    return cp >= 0xC0;
}

void mc_reset(MultiCursor *mc, size_t row, size_t col, size_t preferred_col) {
    memset(mc, 0, sizeof(*mc));
    mc->items[0].row = row;
    mc->items[0].col = col;
    mc->items[0].preferred_col = preferred_col;
    mc->count = 1;
    mc->primary_idx = 0;
}

int mc_is_active(const MultiCursor *mc) {
    return mc->count > 1;
}

int mc_find_at(const MultiCursor *mc, size_t row, size_t col) {
    for (int i = 0; i < mc->count; i++) {
        if (mc->items[i].row == row && mc->items[i].col == col) {
            return i;
        }
    }
    return -1;
}

int mc_has_secondary_at(const MultiCursor *mc, size_t row, size_t col) {
    if (mc->count <= 1) return 0;
    for (int i = 0; i < mc->count; i++) {
        if (i != mc->primary_idx && mc->items[i].row == row && mc->items[i].col == col) {
            return 1;
        }
    }
    return 0;
}

int mc_add(MultiCursor *mc, size_t row, size_t col, size_t preferred_col) {
    if (mc_find_at(mc, row, col) >= 0) {
        return 0;
    }
    if (mc->count >= MC_MAX_CURSORS) {
        return -1;
    }
    CursorEntry *e = &mc->items[mc->count++];
    memset(e, 0, sizeof(*e));
    e->row = row;
    e->col = col;
    e->preferred_col = preferred_col;
    return 1;
}

int mc_toggle(MultiCursor *mc, size_t row, size_t col, size_t preferred_col) {
    int existing = mc_find_at(mc, row, col);
    if (existing >= 0) {
        if (mc->count <= 1) {
            return 0;
        }
        for (int i = existing; i + 1 < mc->count; i++) {
            mc->items[i] = mc->items[i + 1];
        }
        mc->count--;
        if (mc->primary_idx == existing) {
            mc->primary_idx = 0;
        } else if (mc->primary_idx > existing) {
            mc->primary_idx--;
        }
        return -1;
    }
    return mc_add(mc, row, col, preferred_col);
}

void mc_dedup_and_sort(MultiCursor *mc, Buffer *b, int normal_clamp) {
    if (mc->count <= 0) {
        mc_reset(mc, 0, 0, 0);
        return;
    }
    size_t max_r = (b->line_count > 0) ? (b->line_count - 1) : 0;
    for (int i = 0; i < mc->count; i++) {
        if (mc->items[i].row > max_r) mc->items[i].row = max_r;
        size_t len = 0;
        const char *s = buf_line_cstr(b, mc->items[i].row, &len);
        mc->items[i].col = utf8_clamp_boundary(s, len, mc->items[i].col);
        if (normal_clamp && len > 0 && mc->items[i].col >= len) {
            mc->items[i].col = utf8_prev_char(s, len);
        }
    }

    /* Stable insertion sort ascending by (row, col), tracking primary_idx. */
    int primary = mc->primary_idx;
    if (primary < 0 || primary >= mc->count) primary = 0;

    for (int i = 1; i < mc->count; i++) {
        CursorEntry key = mc->items[i];
        int key_is_primary = (i == primary);
        int j = i - 1;
        while (j >= 0 &&
               (mc->items[j].row > key.row ||
                (mc->items[j].row == key.row && mc->items[j].col > key.col))) {
            mc->items[j + 1] = mc->items[j];
            if (primary == j) primary = j + 1;
            j--;
        }
        mc->items[j + 1] = key;
        if (key_is_primary) primary = j + 1;
    }

    /* Deduplicate adjacent identical positions, preserving primary flag if merged. */
    int out = 0;
    int new_primary = 0;
    for (int i = 0; i < mc->count; i++) {
        if (out > 0 &&
            mc->items[i].row == mc->items[out - 1].row &&
            mc->items[i].col == mc->items[out - 1].col) {
            if (i == primary) {
                new_primary = out - 1;
            }
            continue;
        }
        if (i == primary) {
            new_primary = out;
        }
        mc->items[out++] = mc->items[i];
    }
    mc->count = out;
    mc->primary_idx = (new_primary < out) ? new_primary : 0;
    if (mc->count == 1) {
        mc->match_len = 0;
        mc->match_word[0] = '\0';
    }
}

void mc_order_desc(const MultiCursor *mc, int indices[MC_MAX_CURSORS]) {
    for (int i = 0; i < mc->count; i++) {
        indices[i] = i;
    }
    /* Insertion sort descending by (row, col). */
    for (int i = 1; i < mc->count; i++) {
        int ki = indices[i];
        size_t kr = mc->items[ki].row;
        size_t kc = mc->items[ki].col;
        int j = i - 1;
        while (j >= 0) {
            int ji = indices[j];
            size_t jr = mc->items[ji].row;
            size_t jc = mc->items[ji].col;
            if (jr < kr || (jr == kr && jc < kc)) {
                indices[j + 1] = ji;
                j--;
            } else {
                break;
            }
        }
        indices[j + 1] = ki;
    }
}

int mc_word_at(Buffer *b, size_t row, size_t col,
               char *out, size_t out_cap, size_t *start_out, size_t *end_out) {
    if (row >= b->line_count) return 0;
    size_t len = 0;
    const char *s = buf_line_cstr(b, row, &len);
    if (len == 0) return 0;
    size_t cur = (col < len) ? col : utf8_prev_char(s, len);
    uint32_t cp = 0;
    utf8_decode(s + cur, len - cur, &cp);
    if (!mc_is_word_cp(cp)) return 0;

    size_t start = cur;
    size_t end = utf8_next_char(s, len, cur);
    while (start > 0) {
        size_t p = utf8_prev_char(s, start);
        uint32_t pcp = 0;
        utf8_decode(s + p, len - p, &pcp);
        if (!mc_is_word_cp(pcp)) break;
        start = p;
    }
    while (end < len) {
        uint32_t ncp = 0;
        size_t adv = utf8_decode(s + end, len - end, &ncp);
        if (!mc_is_word_cp(ncp)) break;
        end += adv;
    }
    size_t wlen = end - start;
    if (wlen == 0) return 0;
    if (out && out_cap > 0) {
        size_t copy = (wlen < out_cap - 1) ? wlen : (out_cap - 1);
        memcpy(out, s + start, copy);
        out[copy] = '\0';
    }
    if (start_out) *start_out = start;
    if (end_out) *end_out = end;
    return 1;
}

static int is_whole_word_match(const char *s, size_t len, size_t pos, size_t wlen) {
    if (pos > 0) {
        size_t prev = utf8_prev_char(s, pos);
        uint32_t pcp = 0;
        utf8_decode(s + prev, len - prev, &pcp);
        if (mc_is_word_cp(pcp)) return 0;
    }
    if (pos + wlen < len) {
        uint32_t ncp = 0;
        utf8_decode(s + pos + wlen, len - (pos + wlen), &ncp);
        if (mc_is_word_cp(ncp)) return 0;
    }
    return 1;
}

int mc_add_next_match(MultiCursor *mc, Buffer *b, int tab_width) {
    if (mc->count >= MC_MAX_CURSORS || b->line_count == 0) return 0;

    if (mc->match_len == 0) {
        CursorEntry *prim = &mc->items[mc->primary_idx];
        size_t wstart = 0, wend = 0;
        if (!mc_word_at(b, prim->row, prim->col, mc->match_word,
                        sizeof(mc->match_word), &wstart, &wend)) {
            return 0;
        }
        mc->match_len = strlen(mc->match_word);
        prim->col = wstart;
        size_t llen = 0;
        const char *ls = buf_line_cstr(b, prim->row, &llen);
        prim->preferred_col = utf8_display_col(ls, llen, prim->col, tab_width);
    }

    /* Start scanning after the last cursor in document order. */
    size_t last_r = mc->items[mc->count - 1].row;
    size_t last_c = mc->items[mc->count - 1].col;
    size_t wlen = mc->match_len;
    size_t total = b->line_count;

    for (size_t step = 0; step <= total; step++) {
        size_t r = (last_r + step) % total;
        size_t len = 0;
        const char *s = buf_line_cstr(b, r, &len);
        size_t start_col = (step == 0) ? (last_c + 1) : 0;
        if (start_col + wlen > len) continue;

        size_t pos = start_col;
        while (pos + wlen <= len) {
            const char *hit = strstr(s + pos, mc->match_word);
            if (!hit) break;
            size_t hcol = (size_t)(hit - s);
            if (is_whole_word_match(s, len, hcol, wlen) &&
                mc_find_at(mc, r, hcol) < 0) {
                size_t dcol = utf8_display_col(s, len, hcol, tab_width);
                int added = mc_add(mc, r, hcol, dcol);
                if (added > 0) {
                    mc_dedup_and_sort(mc, b, 0);
                }
                return added;
            }
            pos = hcol + 1;
        }
    }
    return 0;
}

int mc_add_vertical(MultiCursor *mc, Buffer *b, int dir, int tab_width) {
    if (mc->count >= MC_MAX_CURSORS || b->line_count == 0) return 0;
    const CursorEntry *edge = (dir < 0) ? &mc->items[0] : &mc->items[mc->count - 1];
    size_t target_r = edge->row;
    if (dir < 0) {
        if (target_r == 0) return 0;
        target_r--;
    } else {
        if (target_r + 1 >= b->line_count) return 0;
        target_r++;
    }
    size_t llen = 0;
    const char *s = buf_line_cstr(b, target_r, &llen);
    size_t target_c = utf8_byte_for_display_col(s, llen, edge->preferred_col, tab_width);
    int added = mc_add(mc, target_r, target_c, edge->preferred_col);
    if (added > 0) {
        mc_dedup_and_sort(mc, b, 0);
    }
    return added;
}

void mc_adjust_insert(MultiCursor *mc, size_t row, size_t col, size_t len, int skip_idx) {
    if (len == 0) return;
    for (int i = 0; i < mc->count; i++) {
        if (i == skip_idx) continue;
        if (mc->items[i].row == row && mc->items[i].col >= col) {
            mc->items[i].col += len;
        }
    }
}

void mc_adjust_delete(MultiCursor *mc, size_t row, size_t c0, size_t c1, int skip_idx) {
    if (c1 <= c0) return;
    size_t delta = c1 - c0;
    for (int i = 0; i < mc->count; i++) {
        if (i == skip_idx) continue;
        if (mc->items[i].row == row) {
            if (mc->items[i].col >= c1) {
                mc->items[i].col -= delta;
            } else if (mc->items[i].col > c0) {
                mc->items[i].col = c0;
            }
        }
    }
}

void mc_adjust_split(MultiCursor *mc, size_t row, size_t col, int skip_idx) {
    for (int i = 0; i < mc->count; i++) {
        if (i == skip_idx) continue;
        if (mc->items[i].row > row) {
            mc->items[i].row++;
        } else if (mc->items[i].row == row && mc->items[i].col >= col) {
            mc->items[i].row++;
            mc->items[i].col -= col;
        }
    }
}

void mc_adjust_join(MultiCursor *mc, size_t row, size_t join_col, int skip_idx) {
    for (int i = 0; i < mc->count; i++) {
        if (i == skip_idx) continue;
        if (mc->items[i].row == row + 1) {
            mc->items[i].row = row;
            mc->items[i].col += join_col;
        } else if (mc->items[i].row > row + 1) {
            mc->items[i].row--;
        }
    }
}
