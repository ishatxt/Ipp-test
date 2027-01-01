#include "layout.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static int alloc_node(Layout *l) {
    for (int i = 0; i < LAYOUT_MAX_NODES; i++) {
        if (!l->nodes[i].in_use) {
            memset(&l->nodes[i], 0, sizeof(l->nodes[i]));
            l->nodes[i].in_use = 1;
            l->nodes[i].parent = -1;
            l->nodes[i].left = -1;
            l->nodes[i].right = -1;
            l->nodes[i].pane_id = -1;
            l->nodes[i].ratio = 0.5f;
            return i;
        }
    }
    return -1;
}

static int find_leaf_node(const Layout *l, int pane_id) {
    for (int i = 0; i < LAYOUT_MAX_NODES; i++) {
        if (l->nodes[i].in_use && l->nodes[i].split == SPLIT_NONE &&
            l->nodes[i].pane_id == pane_id) {
            return i;
        }
    }
    return -1;
}

static int first_leaf_in_subtree(const Layout *l, int node_idx) {
    int cur = node_idx;
    int guard = 0;
    while (cur >= 0 && cur < LAYOUT_MAX_NODES && l->nodes[cur].in_use && guard++ < LAYOUT_MAX_NODES) {
        if (l->nodes[cur].split == SPLIT_NONE) {
            return l->nodes[cur].pane_id;
        }
        cur = l->nodes[cur].left;
    }
    return -1;
}

void layout_init(Layout *l) {
    memset(l, 0, sizeof(*l));
    int root = alloc_node(l);
    l->root = root;
    l->active_pane = 0;
    l->next_pane_id = 1;
    l->nodes[root].split = SPLIT_NONE;
    l->nodes[root].pane_id = 0;
}

int layout_pane_count(const Layout *l) {
    int n = 0;
    for (int i = 0; i < LAYOUT_MAX_NODES; i++) {
        if (l->nodes[i].in_use && l->nodes[i].split == SPLIT_NONE) {
            n++;
        }
    }
    return n;
}

static void compute_node(Layout *l, int idx, int row, int col, int rows, int cols) {
    if (idx < 0 || idx >= LAYOUT_MAX_NODES || !l->nodes[idx].in_use) return;
    LayoutNode *n = &l->nodes[idx];
    n->row = row;
    n->col = col;
    n->rows = rows;
    n->cols = cols;

    if (n->split == SPLIT_NONE) {
        if (l->rect_count < LAYOUT_MAX_PANES) {
            PaneRect *pr = &l->rects[l->rect_count++];
            pr->pane_id = n->pane_id;
            pr->node_idx = idx;
            pr->row = row;
            pr->col = col;
            pr->rows = (rows > 0) ? rows : 1;
            pr->cols = (cols > 0) ? cols : 1;
        }
        return;
    }

    if (n->split == SPLIT_VERT) {
        int usable = cols - 1;
        if (usable < 2) usable = 2;
        int left_w = (int)((float)usable * n->ratio + 0.5f);
        if (left_w < 1) left_w = 1;
        if (left_w > usable - 1) left_w = usable - 1;
        int right_w = usable - left_w;
        int div_col = col + left_w;
        n->div_pos = div_col;

        if (l->divider_count < LAYOUT_MAX_NODES) {
            DividerRect *dr = &l->dividers[l->divider_count++];
            dr->node_idx = idx;
            dr->kind = SPLIT_VERT;
            dr->pos = div_col;
            dr->start = row;
            dr->length = rows;
        }
        compute_node(l, n->left, row, col, rows, left_w);
        compute_node(l, n->right, row, div_col + 1, rows, right_w);
    } else {
        int usable = rows - 1;
        if (usable < 2) usable = 2;
        int top_h = (int)((float)usable * n->ratio + 0.5f);
        if (top_h < 1) top_h = 1;
        if (top_h > usable - 1) top_h = usable - 1;
        int bot_h = usable - top_h;
        int div_row = row + top_h;
        n->div_pos = div_row;

        if (l->divider_count < LAYOUT_MAX_NODES) {
            DividerRect *dr = &l->dividers[l->divider_count++];
            dr->node_idx = idx;
            dr->kind = SPLIT_HORIZ;
            dr->pos = div_row;
            dr->start = col;
            dr->length = cols;
        }
        compute_node(l, n->left, row, col, top_h, cols);
        compute_node(l, n->right, div_row + 1, col, bot_h, cols);
    }
}

void layout_compute(Layout *l, int area_row, int area_col, int area_rows, int area_cols) {
    l->rect_count = 0;
    l->divider_count = 0;
    if (area_rows < 1) area_rows = 1;
    if (area_cols < 1) area_cols = 1;
    compute_node(l, l->root, area_row, area_col, area_rows, area_cols);
}

int layout_split(Layout *l, int pane_id, SplitKind kind, int *new_pane_out) {
    if (kind != SPLIT_HORIZ && kind != SPLIT_VERT) return -1;
    if (layout_pane_count(l) >= LAYOUT_MAX_PANES) return -1;

    int leaf = find_leaf_node(l, pane_id);
    if (leaf < 0) return -1;

    int left_idx = alloc_node(l);
    int right_idx = alloc_node(l);
    if (left_idx < 0 || right_idx < 0) {
        if (left_idx >= 0) l->nodes[left_idx].in_use = 0;
        if (right_idx >= 0) l->nodes[right_idx].in_use = 0;
        return -1;
    }

    int new_id = l->next_pane_id++;
    l->nodes[left_idx].split = SPLIT_NONE;
    l->nodes[left_idx].parent = leaf;
    l->nodes[left_idx].pane_id = pane_id;

    l->nodes[right_idx].split = SPLIT_NONE;
    l->nodes[right_idx].parent = leaf;
    l->nodes[right_idx].pane_id = new_id;

    l->nodes[leaf].split = kind;
    l->nodes[leaf].pane_id = -1;
    l->nodes[leaf].left = left_idx;
    l->nodes[leaf].right = right_idx;
    l->nodes[leaf].ratio = 0.5f;

    l->active_pane = new_id;
    if (new_pane_out) *new_pane_out = new_id;
    return 0;
}

int layout_close(Layout *l, int pane_id, int *new_active_out) {
    if (layout_pane_count(l) <= 1) return -1;

    int leaf = find_leaf_node(l, pane_id);
    if (leaf < 0) return -1;

    int parent = l->nodes[leaf].parent;
    if (parent < 0) return -1;

    int sibling = (l->nodes[parent].left == leaf) ? l->nodes[parent].right
                                                  : l->nodes[parent].left;
    int grand = l->nodes[parent].parent;

    l->nodes[sibling].parent = grand;
    if (grand < 0) {
        l->root = sibling;
    } else if (l->nodes[grand].left == parent) {
        l->nodes[grand].left = sibling;
    } else {
        l->nodes[grand].right = sibling;
    }

    l->nodes[leaf].in_use = 0;
    l->nodes[parent].in_use = 0;

    int next_active = first_leaf_in_subtree(l, sibling);
    if (next_active < 0) next_active = first_leaf_in_subtree(l, l->root);
    l->active_pane = next_active;
    if (new_active_out) *new_active_out = next_active;
    return 0;
}

const PaneRect *layout_find_rect(const Layout *l, int pane_id) {
    for (int i = 0; i < l->rect_count; i++) {
        if (l->rects[i].pane_id == pane_id) return &l->rects[i];
    }
    return (l->rect_count > 0) ? &l->rects[0] : NULL;
}

int layout_hit_pane(const Layout *l, int row, int col) {
    for (int i = 0; i < l->rect_count; i++) {
        const PaneRect *pr = &l->rects[i];
        if (row >= pr->row && row < pr->row + pr->rows &&
            col >= pr->col && col < pr->col + pr->cols) {
            return pr->pane_id;
        }
    }
    return -1;
}

int layout_hit_divider(const Layout *l, int row, int col) {
    for (int i = 0; i < l->divider_count; i++) {
        const DividerRect *dr = &l->dividers[i];
        if (dr->kind == SPLIT_VERT) {
            if (col == dr->pos && row >= dr->start && row < dr->start + dr->length) {
                return dr->node_idx;
            }
        } else {
            if (row == dr->pos && col >= dr->start && col < dr->start + dr->length) {
                return dr->node_idx;
            }
        }
    }
    return -1;
}

int layout_resize_divider(Layout *l, int node_idx, int mouse_row, int mouse_col) {
    if (node_idx < 0 || node_idx >= LAYOUT_MAX_NODES || !l->nodes[node_idx].in_use) {
        return 0;
    }
    LayoutNode *n = &l->nodes[node_idx];
    if (n->split == SPLIT_VERT) {
        int usable = n->cols - 1;
        if (usable < 4) return 0;
        float ratio = (float)(mouse_col - n->col) / (float)usable;
        if (ratio < 0.15f) ratio = 0.15f;
        if (ratio > 0.85f) ratio = 0.85f;
        n->ratio = ratio;
        return 1;
    }
    if (n->split == SPLIT_HORIZ) {
        int usable = n->rows - 1;
        if (usable < 4) return 0;
        float ratio = (float)(mouse_row - n->row) / (float)usable;
        if (ratio < 0.15f) ratio = 0.15f;
        if (ratio > 0.85f) ratio = 0.85f;
        n->ratio = ratio;
        return 1;
    }
    return 0;
}

int layout_navigate(const Layout *l, int active_pane, char dir) {
    const PaneRect *cur = layout_find_rect(l, active_pane);
    if (!cur) return active_pane;

    int cur_cy = cur->row * 2 + cur->rows;
    int cur_cx = cur->col * 2 + cur->cols;
    int best_id = active_pane;
    int best_score = INT_MAX;

    for (int i = 0; i < l->rect_count; i++) {
        const PaneRect *cand = &l->rects[i];
        if (cand->pane_id == active_pane) continue;

        int cand_cy = cand->row * 2 + cand->rows;
        int cand_cx = cand->col * 2 + cand->cols;
        int primary = -1;
        int secondary = 0;

        if (dir == 'h' && cand->col + cand->cols <= cur->col) {
            primary = cur->col - (cand->col + cand->cols);
            secondary = abs(cand_cy - cur_cy);
        } else if (dir == 'l' && cand->col >= cur->col + cur->cols) {
            primary = cand->col - (cur->col + cur->cols);
            secondary = abs(cand_cy - cur_cy);
        } else if (dir == 'k' && cand->row + cand->rows <= cur->row) {
            primary = cur->row - (cand->row + cand->rows);
            secondary = abs(cand_cx - cur_cx);
        } else if (dir == 'j' && cand->row >= cur->row + cur->rows) {
            primary = cand->row - (cur->row + cur->rows);
            secondary = abs(cand_cx - cur_cx);
        }

        if (primary >= 0) {
            int score = primary * 16 + secondary;
            if (score < best_score) {
                best_score = score;
                best_id = cand->pane_id;
            }
        }
    }
    return best_id;
}
