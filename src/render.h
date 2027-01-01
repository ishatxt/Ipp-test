#ifndef IPP_RENDER_H
#define IPP_RENDER_H

#include "modal.h"
#include "term.h"
#include "theme.h"

#include <stddef.h>
#include <stdint.h>

#define CELL_ATTR_BOLD   0x01
#define CELL_ATTR_ITALIC 0x02
#define CELL_ATTR_UNDER  0x04

typedef struct {
    uint32_t ch;
    Color fg;
    Color bg;
    uint8_t width;
    uint8_t attrs;
} Cell;

typedef struct {
    int rows;
    int cols;
    int grid_cap;
    Cell *prev_grid;
    Cell *curr_grid;

    char *frame_arena;
    size_t arena_cap;
    size_t arena_len;

    uint8_t *tok_scratch;
    size_t tok_cap;

    ColorMode color_mode;
    int first_frame;
    int last_cursor_shape;
    int force_full_redraw;
} Renderer;

int render_init(Renderer *r, int rows, int cols, ColorMode color_mode);
int render_resize(Renderer *r, int rows, int cols);
void render_free(Renderer *r);
void render_invalidate(Renderer *r);

/* Builds frame into pre-allocated frame_arena (ZERO malloc/free per frame). */
size_t render_build_frame(Renderer *r, Editor *ed, uint64_t now_ns);

/* Builds frame and flushes in one write() syscall wrapped in DEC Synchronized Output. */
int render_frame(Renderer *r, Editor *ed, uint64_t now_ns);

#endif
