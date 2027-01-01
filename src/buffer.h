#ifndef IPP_BUFFER_H
#define IPP_BUFFER_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    EOL_LF = 0,
    EOL_CRLF = 1
} EolMode;

/* Per-line gap buffer: O(1) amortized edits at cursor, contiguous read via line_materialize(). */
typedef struct {
    char *data;
    size_t cap;
    size_t gap_start;
    size_t gap_end;
} Line;

typedef enum {
    UNDO_SET_LINE = 0,
    UNDO_INSERT_LINE,
    UNDO_DELETE_LINE
} UndoKind;

typedef struct {
    UndoKind kind;
    uint32_t group_id;
    size_t row;
    size_t before_row;
    size_t before_col;
    size_t after_row;
    size_t after_col;
    char *old_text;
    size_t old_len;
    char *new_text;
    size_t new_len;
} UndoOp;

typedef struct {
    Line *lines;
    size_t line_count;
    size_t line_cap;
    char *path;
    EolMode eol;
    int modified;

    UndoOp *undo;
    size_t undo_len;
    size_t undo_cap;
    size_t undo_pos;
    uint32_t current_group;
    uint32_t next_group;
    size_t saved_undo_pos;
    int recording_undo;
} Buffer;

/* UTF-8 helpers */
size_t utf8_seq_len(unsigned char lead);
size_t utf8_decode(const char *s, size_t len, uint32_t *cp_out);
size_t utf8_encode(uint32_t cp, char out[4]);
size_t utf8_prev_char(const char *s, size_t byte_pos);
size_t utf8_next_char(const char *s, size_t len, size_t byte_pos);
int utf8_char_width(uint32_t cp);
size_t utf8_clamp_boundary(const char *s, size_t len, size_t byte_pos);
size_t utf8_display_col(const char *s, size_t len, size_t byte_pos, int tab_width);
size_t utf8_byte_for_display_col(const char *s, size_t len, size_t target_col, int tab_width);

/* Buffer lifecycle & IO */
int buf_init(Buffer *b);
void buf_free(Buffer *b);
int buf_clear(Buffer *b);
int buf_load(Buffer *b, const char *path, char *err, size_t err_cap);
int buf_save(Buffer *b, const char *path, char *err, size_t err_cap);
int buf_set_path(Buffer *b, const char *path);

/* Line access (gap moved to end so returned pointer is contiguous NUL-terminated). */
size_t buf_line_len(const Buffer *b, size_t row);
const char *buf_line_cstr(Buffer *b, size_t row, size_t *len_out);

/* Undo group control */
void buf_undo_begin_group(Buffer *b, size_t cursor_row, size_t cursor_col);
void buf_undo_end_group(Buffer *b, size_t cursor_row, size_t cursor_col);
int buf_undo(Buffer *b, size_t *row_out, size_t *col_out);
int buf_redo(Buffer *b, size_t *row_out, size_t *col_out);

/* Editing primitives (all record undo if recording_undo != 0). */
int buf_insert_bytes(Buffer *b, size_t row, size_t col, const char *src, size_t len,
                     size_t cur_row, size_t cur_col);
int buf_delete_range(Buffer *b, size_t row, size_t start_col, size_t end_col,
                     size_t cur_row, size_t cur_col);
int buf_insert_line(Buffer *b, size_t row, const char *text, size_t len,
                    size_t cur_row, size_t cur_col);
int buf_delete_line(Buffer *b, size_t row, size_t cur_row, size_t cur_col);
int buf_replace_line(Buffer *b, size_t row, const char *text, size_t len,
                     size_t cur_row, size_t cur_col);
int buf_split_line(Buffer *b, size_t row, size_t col, size_t cur_row, size_t cur_col);
int buf_join_next_line(Buffer *b, size_t row, size_t *join_col_out,
                       size_t cur_row, size_t cur_col);

/* Extract text range into heap-allocated NUL-terminated buffer (caller frees). */
char *buf_extract_range(Buffer *b, size_t r0, size_t c0, size_t r1, size_t c1, size_t *out_len);

#endif
