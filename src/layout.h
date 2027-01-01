#ifndef IPP_LAYOUT_H
#define IPP_LAYOUT_H

#include <stddef.h>

#define LAYOUT_MAX_PANES 16
#define LAYOUT_MAX_NODES 31

typedef enum {
    SPLIT_NONE = 0,  /* Leaf pane */
    SPLIT_HORIZ = 1, /* Top / Bottom with '─' divider */
    SPLIT_VERT = 2   /* Left / Right with '│' divider */
} SplitKind;

typedef struct {
    int in_use;
    SplitKind split;
    int parent;
    int left;     /* first child (or top) */
    int right;    /* second child (or bottom) */
    int pane_id;  /* valid when split == SPLIT_NONE */
    float ratio;  /* 0.15 .. 0.85 for first child */
    int row;
    int col;
    int rows;
    int cols;
    int div_pos;  /* absolute row (HORIZ) or col (VERT) of divider */
} LayoutNode;

typedef struct {
    int pane_id;
    int node_idx;
    int row;
    int col;
    int rows;
    int cols;
} PaneRect;

typedef struct {
    int node_idx;
    SplitKind kind;
    int pos;    /* row for HORIZ, col for VERT */
    int start;  /* col start for HORIZ, row start for VERT */
    int length; /* span length */
} DividerRect;

typedef struct {
    LayoutNode nodes[LAYOUT_MAX_NODES];
    int root;
    int active_pane;
    int next_pane_id;

    PaneRect rects[LAYOUT_MAX_PANES];
    int rect_count;
    DividerRect dividers[LAYOUT_MAX_NODES];
    int divider_count;
} Layout;

void layout_init(Layout *l);
int layout_pane_count(const Layout *l);
void layout_compute(Layout *l, int area_row, int area_col, int area_rows, int area_cols);
int layout_split(Layout *l, int pane_id, SplitKind kind, int *new_pane_out);
int layout_close(Layout *l, int pane_id, int *new_active_out);
const PaneRect *layout_find_rect(const Layout *l, int pane_id);
int layout_hit_pane(const Layout *l, int row, int col);
int layout_hit_divider(const Layout *l, int row, int col);
int layout_resize_divider(Layout *l, int node_idx, int mouse_row, int mouse_col);
int layout_navigate(const Layout *l, int active_pane, char dir);

#endif
