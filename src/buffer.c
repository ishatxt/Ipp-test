#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "buffer.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define LINE_MIN_CAP 32
#define UNDO_MAX_OPS 4096

/* ---------------- UTF-8 helpers ---------------- */

size_t utf8_seq_len(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

static int is_utf8_cont(unsigned char c) {
    return (c & 0xC0) == 0x80;
}

size_t utf8_decode(const char *s, size_t len, uint32_t *cp_out) {
    if (len == 0) {
        if (cp_out) *cp_out = 0;
        return 0;
    }
    unsigned char b0 = (unsigned char)s[0];
    if (b0 < 0x80) {
        if (cp_out) *cp_out = b0;
        return 1;
    }
    size_t expect = utf8_seq_len(b0);
    if (expect == 1 || expect > len) {
        if (cp_out) *cp_out = 0xFFFD;
        return 1;
    }
    uint32_t cp = 0;
    if (expect == 2) cp = b0 & 0x1F;
    else if (expect == 3) cp = b0 & 0x0F;
    else cp = b0 & 0x07;

    for (size_t i = 1; i < expect; i++) {
        unsigned char bi = (unsigned char)s[i];
        if (!is_utf8_cont(bi)) {
            if (cp_out) *cp_out = 0xFFFD;
            return 1;
        }
        cp = (cp << 6) | (bi & 0x3F);
    }

    if ((expect == 2 && cp < 0x80) ||
        (expect == 3 && cp < 0x800) ||
        (expect == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
        (cp >= 0xD800 && cp <= 0xDFFF)) {
        if (cp_out) *cp_out = 0xFFFD;
        return 1;
    }
    if (cp_out) *cp_out = cp;
    return expect;
}

size_t utf8_encode(uint32_t cp, char out[4]) {
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    out[0] = (char)0xEF;
    out[1] = (char)0xBF;
    out[2] = (char)0xBD;
    return 3;
}

size_t utf8_clamp_boundary(const char *s, size_t len, size_t byte_pos) {
    if (byte_pos >= len) return len;
    size_t pos = byte_pos;
    size_t steps = 0;
    while (pos > 0 && is_utf8_cont((unsigned char)s[pos]) && steps < 3) {
        pos--;
        steps++;
    }
    return pos;
}

size_t utf8_prev_char(const char *s, size_t byte_pos) {
    if (byte_pos == 0) return 0;
    size_t pos = byte_pos - 1;
    size_t steps = 0;
    while (pos > 0 && is_utf8_cont((unsigned char)s[pos]) && steps < 3) {
        pos--;
        steps++;
    }
    return pos;
}

size_t utf8_next_char(const char *s, size_t len, size_t byte_pos) {
    if (byte_pos >= len) return len;
    uint32_t cp = 0;
    size_t step = utf8_decode(s + byte_pos, len - byte_pos, &cp);
    return (byte_pos + step <= len) ? (byte_pos + step) : len;
}

int utf8_char_width(uint32_t cp) {
    if (cp == 0) return 0;
    if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 1;
    /* Combining marks */
    if ((cp >= 0x0300 && cp <= 0x036F) ||
        (cp >= 0x1AB0 && cp <= 0x1AFF) ||
        (cp >= 0x1DC0 && cp <= 0x1DFF) ||
        (cp >= 0x20D0 && cp <= 0x20FF) ||
        (cp >= 0xFE20 && cp <= 0xFE2F)) {
        return 0;
    }
    /* CJK, Hangul, Fullwidth, common Emoji ranges */
    if ((cp >= 0x1100 && cp <= 0x115F) ||
        (cp >= 0x2E80 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE10 && cp <= 0xFE19) ||
        (cp >= 0xFE30 && cp <= 0xFE6F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) ||
        (cp >= 0x1F300 && cp <= 0x1FAFF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

size_t utf8_display_col(const char *s, size_t len, size_t byte_pos, int tab_width) {
    if (tab_width <= 0) tab_width = 4;
    if (byte_pos > len) byte_pos = len;
    size_t col = 0;
    size_t i = 0;
    while (i < byte_pos) {
        uint32_t cp = 0;
        size_t adv = utf8_decode(s + i, len - i, &cp);
        if (cp == '\t') {
            col += (size_t)tab_width - (col % (size_t)tab_width);
        } else {
            col += (size_t)utf8_char_width(cp);
        }
        i += adv;
    }
    return col;
}

size_t utf8_byte_for_display_col(const char *s, size_t len, size_t target_col, int tab_width) {
    if (tab_width <= 0) tab_width = 4;
    size_t col = 0;
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t adv = utf8_decode(s + i, len - i, &cp);
        size_t w = (cp == '\t') ? ((size_t)tab_width - (col % (size_t)tab_width))
                                : (size_t)utf8_char_width(cp);
        if (col + w > target_col) {
            break;
        }
        col += w;
        i += adv;
    }
    return i;
}

/* ---------------- Per-line gap buffer ---------------- */

static size_t line_len_raw(const Line *ln) {
    return ln->cap - (ln->gap_end - ln->gap_start);
}

static int line_init(Line *ln, const char *src, size_t len) {
    size_t cap = len + 16;
    if (cap < LINE_MIN_CAP) cap = LINE_MIN_CAP;
    char *data = (char *)malloc(cap + 1);
    if (!data) return -1;
    if (len > 0 && src) {
        memcpy(data, src, len);
    }
    data[len] = '\0';
    ln->data = data;
    ln->cap = cap;
    ln->gap_start = len;
    ln->gap_end = cap;
    return 0;
}

static void line_free(Line *ln) {
    free(ln->data);
    ln->data = NULL;
    ln->cap = 0;
    ln->gap_start = 0;
    ln->gap_end = 0;
}

static void line_move_gap(Line *ln, size_t pos) {
    size_t len = line_len_raw(ln);
    if (pos > len) pos = len;
    if (pos == ln->gap_start) return;
    if (pos < ln->gap_start) {
        size_t delta = ln->gap_start - pos;
        memmove(ln->data + ln->gap_end - delta, ln->data + pos, delta);
        ln->gap_start -= delta;
        ln->gap_end -= delta;
    } else {
        size_t delta = pos - ln->gap_start;
        memmove(ln->data + ln->gap_start, ln->data + ln->gap_end, delta);
        ln->gap_start += delta;
        ln->gap_end += delta;
    }
}

static int line_ensure_gap(Line *ln, size_t need) {
    size_t gap = ln->gap_end - ln->gap_start;
    if (gap >= need) return 0;
    size_t len = line_len_raw(ln);
    size_t new_cap = ln->cap * 2;
    if (new_cap < len + need + 16) {
        new_cap = len + need + 16;
    }
    char *nd = (char *)malloc(new_cap + 1);
    if (!nd) return -1;
    size_t tail = ln->cap - ln->gap_end;
    if (ln->gap_start > 0) {
        memcpy(nd, ln->data, ln->gap_start);
    }
    if (tail > 0) {
        memcpy(nd + new_cap - tail, ln->data + ln->gap_end, tail);
    }
    free(ln->data);
    ln->data = nd;
    ln->gap_end = new_cap - tail;
    ln->cap = new_cap;
    return 0;
}

static const char *line_cstr_mut(Line *ln, size_t *len_out) {
    size_t len = line_len_raw(ln);
    line_move_gap(ln, len);
    ln->data[len] = '\0';
    if (len_out) *len_out = len;
    return ln->data;
}

static char *dup_bytes(const char *s, size_t len) {
    char *p = (char *)malloc(len + 1);
    if (!p) return NULL;
    if (len > 0 && s) memcpy(p, s, len);
    p[len] = '\0';
    return p;
}

/* ---------------- Undo helpers ---------------- */

static void undo_op_free(UndoOp *op) {
    free(op->old_text);
    free(op->new_text);
    op->old_text = NULL;
    op->new_text = NULL;
}

static void undo_truncate_redo(Buffer *b) {
    while (b->undo_len > b->undo_pos) {
        b->undo_len--;
        undo_op_free(&b->undo[b->undo_len]);
    }
    if (b->saved_undo_pos > b->undo_pos) {
        /* Saved state is unreachable after diverging history. */
        b->saved_undo_pos = (size_t)-1;
    }
}

static void undo_push(Buffer *b, UndoKind kind, size_t row,
                      const char *old_s, size_t old_l,
                      const char *new_s, size_t new_l,
                      size_t before_row, size_t before_col) {
    if (!b->recording_undo) return;
    undo_truncate_redo(b);

    if (b->undo_len >= UNDO_MAX_OPS) {
        size_t drop = UNDO_MAX_OPS / 4;
        for (size_t i = 0; i < drop; i++) {
            undo_op_free(&b->undo[i]);
        }
        memmove(b->undo, b->undo + drop, (b->undo_len - drop) * sizeof(UndoOp));
        b->undo_len -= drop;
        b->undo_pos = b->undo_len;
        if (b->saved_undo_pos != (size_t)-1) {
            b->saved_undo_pos = (b->saved_undo_pos >= drop) ? (b->saved_undo_pos - drop) : (size_t)-1;
        }
    }

    if (b->undo_len == b->undo_cap) {
        size_t ncap = (b->undo_cap == 0) ? 64 : b->undo_cap * 2;
        UndoOp *nu = (UndoOp *)realloc(b->undo, ncap * sizeof(UndoOp));
        if (!nu) return;
        b->undo = nu;
        b->undo_cap = ncap;
    }

    UndoOp *op = &b->undo[b->undo_len++];
    memset(op, 0, sizeof(*op));
    op->kind = kind;
    op->group_id = (b->current_group != 0) ? b->current_group : (++b->next_group);
    op->row = row;
    op->before_row = before_row;
    op->before_col = before_col;
    op->after_row = before_row;
    op->after_col = before_col;
    if (old_s) op->old_text = dup_bytes(old_s, old_l);
    op->old_len = old_l;
    if (new_s) op->new_text = dup_bytes(new_s, new_l);
    op->new_len = new_l;
    b->undo_pos = b->undo_len;
    b->modified = 1;
}

static void sync_modified_flag(Buffer *b) {
    if (b->saved_undo_pos == b->undo_pos) {
        b->modified = 0;
    } else {
        b->modified = 1;
    }
}

void buf_undo_begin_group(Buffer *b, size_t cursor_row, size_t cursor_col) {
    (void)cursor_row;
    (void)cursor_col;
    b->current_group = ++b->next_group;
}

void buf_undo_end_group(Buffer *b, size_t cursor_row, size_t cursor_col) {
    if (b->current_group != 0 && b->undo_pos > 0) {
        size_t idx = b->undo_pos;
        while (idx > 0 && b->undo[idx - 1].group_id == b->current_group) {
            b->undo[idx - 1].after_row = cursor_row;
            b->undo[idx - 1].after_col = cursor_col;
            idx--;
        }
    }
    b->current_group = 0;
}

/* ---------------- Low-level array helpers ---------------- */

static int buf_ensure_line_cap(Buffer *b, size_t need) {
    if (b->line_cap >= need) return 0;
    size_t ncap = (b->line_cap == 0) ? 32 : b->line_cap * 2;
    while (ncap < need) ncap *= 2;
    Line *nl = (Line *)realloc(b->lines, ncap * sizeof(Line));
    if (!nl) return -1;
    b->lines = nl;
    b->line_cap = ncap;
    return 0;
}

static int buf_raw_insert_line(Buffer *b, size_t row, const char *text, size_t len) {
    if (row > b->line_count) row = b->line_count;
    if (buf_ensure_line_cap(b, b->line_count + 1) != 0) return -1;
    if (row < b->line_count) {
        memmove(&b->lines[row + 1], &b->lines[row], (b->line_count - row) * sizeof(Line));
    }
    if (line_init(&b->lines[row], text, len) != 0) {
        if (row < b->line_count) {
            memmove(&b->lines[row], &b->lines[row + 1], (b->line_count - row) * sizeof(Line));
        }
        return -1;
    }
    b->line_count++;
    return 0;
}

static void buf_raw_delete_line(Buffer *b, size_t row) {
    if (row >= b->line_count) return;
    line_free(&b->lines[row]);
    if (row + 1 < b->line_count) {
        memmove(&b->lines[row], &b->lines[row + 1], (b->line_count - row - 1) * sizeof(Line));
    }
    b->line_count--;
}

static int buf_raw_replace_line(Buffer *b, size_t row, const char *text, size_t len) {
    if (row >= b->line_count) return -1;
    Line nl;
    if (line_init(&nl, text, len) != 0) return -1;
    line_free(&b->lines[row]);
    b->lines[row] = nl;
    return 0;
}

/* ---------------- Undo / Redo execution ---------------- */

int buf_undo(Buffer *b, size_t *row_out, size_t *col_out) {
    if (b->undo_pos == 0) return 0;
    uint32_t gid = b->undo[b->undo_pos - 1].group_id;
    size_t target_r = 0, target_c = 0;

    while (b->undo_pos > 0 && b->undo[b->undo_pos - 1].group_id == gid) {
        UndoOp *op = &b->undo[--b->undo_pos];
        target_r = op->before_row;
        target_c = op->before_col;
        switch (op->kind) {
            case UNDO_SET_LINE:
                buf_raw_replace_line(b, op->row, op->old_text ? op->old_text : "", op->old_len);
                break;
            case UNDO_INSERT_LINE:
                buf_raw_delete_line(b, op->row);
                break;
            case UNDO_DELETE_LINE:
                buf_raw_insert_line(b, op->row, op->old_text ? op->old_text : "", op->old_len);
                break;
        }
    }
    if (b->line_count == 0) {
        buf_raw_insert_line(b, 0, "", 0);
    }
    if (target_r >= b->line_count) target_r = b->line_count - 1;
    size_t llen = buf_line_len(b, target_r);
    if (target_c > llen) target_c = llen;
    if (row_out) *row_out = target_r;
    if (col_out) *col_out = target_c;
    sync_modified_flag(b);
    return 1;
}

int buf_redo(Buffer *b, size_t *row_out, size_t *col_out) {
    if (b->undo_pos >= b->undo_len) return 0;
    uint32_t gid = b->undo[b->undo_pos].group_id;
    size_t target_r = 0, target_c = 0;

    while (b->undo_pos < b->undo_len && b->undo[b->undo_pos].group_id == gid) {
        UndoOp *op = &b->undo[b->undo_pos++];
        target_r = op->after_row;
        target_c = op->after_col;
        switch (op->kind) {
            case UNDO_SET_LINE:
                buf_raw_replace_line(b, op->row, op->new_text ? op->new_text : "", op->new_len);
                break;
            case UNDO_INSERT_LINE:
                buf_raw_insert_line(b, op->row, op->new_text ? op->new_text : "", op->new_len);
                break;
            case UNDO_DELETE_LINE:
                buf_raw_delete_line(b, op->row);
                break;
        }
    }
    if (b->line_count == 0) {
        buf_raw_insert_line(b, 0, "", 0);
    }
    if (target_r >= b->line_count) target_r = b->line_count - 1;
    size_t llen = buf_line_len(b, target_r);
    if (target_c > llen) target_c = llen;
    if (row_out) *row_out = target_r;
    if (col_out) *col_out = target_c;
    sync_modified_flag(b);
    return 1;
}

/* ---------------- Public buffer API ---------------- */

int buf_init(Buffer *b) {
    memset(b, 0, sizeof(*b));
    b->eol = EOL_LF;
    b->recording_undo = 1;
    b->saved_undo_pos = 0;
    return buf_raw_insert_line(b, 0, "", 0);
}

static void buf_reset_undo(Buffer *b) {
    for (size_t i = 0; i < b->undo_len; i++) {
        undo_op_free(&b->undo[i]);
    }
    free(b->undo);
    b->undo = NULL;
    b->undo_len = 0;
    b->undo_cap = 0;
    b->undo_pos = 0;
    b->current_group = 0;
    b->next_group = 0;
    b->saved_undo_pos = 0;
}

void buf_free(Buffer *b) {
    for (size_t i = 0; i < b->line_count; i++) {
        line_free(&b->lines[i]);
    }
    free(b->lines);
    b->lines = NULL;
    b->line_count = 0;
    b->line_cap = 0;
    free(b->path);
    b->path = NULL;
    buf_reset_undo(b);
}

int buf_clear(Buffer *b) {
    for (size_t i = 0; i < b->line_count; i++) {
        line_free(&b->lines[i]);
    }
    b->line_count = 0;
    b->eol = EOL_LF;
    b->modified = 0;
    buf_reset_undo(b);
    return buf_raw_insert_line(b, 0, "", 0);
}

int buf_set_path(Buffer *b, const char *path) {
    char *np = path ? dup_bytes(path, strlen(path)) : NULL;
    if (path && !np) return -1;
    free(b->path);
    b->path = np;
    return 0;
}

size_t buf_line_len(const Buffer *b, size_t row) {
    if (row >= b->line_count) return 0;
    return line_len_raw(&b->lines[row]);
}

const char *buf_line_cstr(Buffer *b, size_t row, size_t *len_out) {
    if (row >= b->line_count) {
        if (len_out) *len_out = 0;
        return "";
    }
    return line_cstr_mut(&b->lines[row], len_out);
}

static int buf_ingest_bytes(Buffer *b, const char *data, size_t size) {
    for (size_t i = 0; i < b->line_count; i++) {
        line_free(&b->lines[i]);
    }
    b->line_count = 0;
    b->eol = EOL_LF;
    buf_reset_undo(b);

    size_t crlf_count = 0;
    size_t lf_count = 0;
    size_t start = 0;

    for (size_t i = 0; i < size; i++) {
        if (data[i] == '\n') {
            size_t end = i;
            if (end > start && data[end - 1] == '\r') {
                end--;
                crlf_count++;
            } else {
                lf_count++;
            }
            if (buf_raw_insert_line(b, b->line_count, data + start, end - start) != 0) {
                return -1;
            }
            start = i + 1;
        }
    }
    if (start < size || b->line_count == 0) {
        size_t end = size;
        if (end > start && data[end - 1] == '\r') {
            end--;
        }
        if (buf_raw_insert_line(b, b->line_count, data + start, end - start) != 0) {
            return -1;
        }
    }
    if (crlf_count > 0 && crlf_count >= lf_count) {
        b->eol = EOL_CRLF;
    } else {
        b->eol = EOL_LF;
    }
    b->modified = 0;
    return 0;
}

int buf_load(Buffer *b, const char *path, char *err, size_t err_cap) {
    if (!path || !path[0]) {
        if (err && err_cap) snprintf(err, err_cap, "empty path");
        return -1;
    }
    if (buf_set_path(b, path) != 0) {
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }

#ifdef _WIN32
    int fd = _open(path, _O_RDONLY | _O_BINARY);
    if (fd < 0) {
        if (errno == ENOENT) {
            buf_clear(b);
            return 1; /* New file */
        }
        if (err && err_cap) snprintf(err, err_cap, "open failed: %s", strerror(errno));
        return -1;
    }
    struct _stat st;
    if (_fstat(fd, &st) != 0) {
        int e = errno;
        _close(fd);
        if (err && err_cap) snprintf(err, err_cap, "stat failed: %s", strerror(e));
        return -1;
    }
    size_t sz = (st.st_size > 0) ? (size_t)st.st_size : 0;
    char *mem = (sz > 0) ? (char *)malloc(sz) : NULL;
    if (sz > 0 && !mem) {
        _close(fd);
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }
    size_t got = 0;
    while (got < sz) {
        int n = _read(fd, mem + got, (unsigned int)(sz - got));
        if (n <= 0) break;
        got += (size_t)n;
    }
    _close(fd);
    int rc = buf_ingest_bytes(b, mem ? mem : "", got);
    free(mem);
    if (rc != 0) {
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }
    return 0;
#else
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) {
            (void)buf_clear(b);
            return 1; /* New file */
        }
        if (err && err_cap) snprintf(err, err_cap, "open failed: %s", strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        int e = errno;
        close(fd);
        if (err && err_cap) snprintf(err, err_cap, "stat failed: %s", strerror(e));
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        close(fd);
        if (err && err_cap) snprintf(err, err_cap, "is a directory");
        return -1;
    }
    size_t sz = (st.st_size > 0) ? (size_t)st.st_size : 0;
    if (sz == 0) {
        close(fd);
        return buf_ingest_bytes(b, "", 0);
    }

    void *mapped = mmap(NULL, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mapped != MAP_FAILED) {
        int rc = buf_ingest_bytes(b, (const char *)mapped, sz);
        munmap(mapped, sz);
        close(fd);
        if (rc != 0) {
            if (err && err_cap) snprintf(err, err_cap, "out of memory");
            return -1;
        }
        return 0;
    }

    /* Fallback to read() if mmap unavailable on special filesystem. */
    char *mem = (char *)malloc(sz);
    if (!mem) {
        close(fd);
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }
    size_t got = 0;
    while (got < sz) {
        ssize_t n = read(fd, mem + got, sz - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            free(mem);
            close(fd);
            if (err && err_cap) snprintf(err, err_cap, "read failed: %s", strerror(errno));
            return -1;
        }
        if (n == 0) break;
        got += (size_t)n;
    }
    close(fd);
    int rc = buf_ingest_bytes(b, mem, got);
    free(mem);
    if (rc != 0) {
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }
    return 0;
#endif
}

static int write_all_fd(int fd, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        int n = _write(fd, data + sent, (unsigned int)(len - sent));
        if (n <= 0) return -1;
        sent += (size_t)n;
#else
        ssize_t n = write(fd, data + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        sent += (size_t)n;
#endif
    }
    return 0;
}

int buf_save(Buffer *b, const char *path, char *err, size_t err_cap) {
    const char *target = (path && path[0]) ? path : b->path;
    if (!target || !target[0]) {
        if (err && err_cap) snprintf(err, err_cap, "no file name");
        return -1;
    }

    size_t tlen = strlen(target);
    const char *slash = strrchr(target, '/');
#ifdef _WIN32
    const char *bslash = strrchr(target, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
#endif
    size_t dir_len = slash ? (size_t)(slash - target + 1) : 0;
    const char *base = slash ? slash + 1 : target;
    if (!base[0]) {
        if (err && err_cap) snprintf(err, err_cap, "is a directory");
        return -1;
    }

    size_t tmp_cap = tlen + 64;
    char *tmp_path = (char *)malloc(tmp_cap);
    char *dir_path = (char *)malloc(dir_len + 2);
    if (!tmp_path || !dir_path) {
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }
    if (dir_len > 0) {
        memcpy(dir_path, target, dir_len);
        dir_path[dir_len] = '\0';
    } else {
        dir_path[0] = '.';
        dir_path[1] = '\0';
    }

    const char *eol = (b->eol == EOL_CRLF) ? "\r\n" : "\n";
    size_t eol_len = (b->eol == EOL_CRLF) ? 2 : 1;

    /* Preserve original file permissions if the target already exists. */
#ifdef _WIN32
    static unsigned long s_tmp_seq = 0;
    int fd = -1;
    for (int attempt = 0; attempt < 32; attempt++) {
        snprintf(tmp_path, tmp_cap, "%.*s.ipp_tmp_%lu_%lu_%s", (int)dir_len, target,
                 (unsigned long)GetCurrentProcessId(), ++s_tmp_seq, base);
        fd = _open(tmp_path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd < 0) {
        if (err && err_cap) snprintf(err, err_cap, "tmp open failed: %s", strerror(errno));
        free(tmp_path);
        free(dir_path);
        return -1;
    }
#else
    struct stat st;
    mode_t mode = 0644;
    if (stat(target, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            free(tmp_path);
            free(dir_path);
            if (err && err_cap) snprintf(err, err_cap, "is a directory");
            return -1;
        }
        if (S_ISREG(st.st_mode)) {
            mode = st.st_mode & 0777;
        }
    }
    snprintf(tmp_path, tmp_cap, "%.*s.ipp_tmp_%s_XXXXXX", (int)dir_len, target, base);
    int fd = mkstemp(tmp_path);
    if (fd < 0) {
        if (err && err_cap) snprintf(err, err_cap, "mkstemp failed: %s", strerror(errno));
        free(tmp_path);
        free(dir_path);
        return -1;
    }
    (void)fchmod(fd, mode);
#endif

    char out_chunk[16384];
    size_t chunk_len = 0;
    int write_ok = 1;

    for (size_t i = 0; i < b->line_count && write_ok; i++) {
        size_t llen = 0;
        const char *lstr = line_cstr_mut(&b->lines[i], &llen);
        if (llen > sizeof(out_chunk) - eol_len) {
            if (chunk_len > 0 && write_all_fd(fd, out_chunk, chunk_len) != 0) {
                write_ok = 0;
                break;
            }
            chunk_len = 0;
            if (write_all_fd(fd, lstr, llen) != 0 ||
                write_all_fd(fd, eol, eol_len) != 0) {
                write_ok = 0;
                break;
            }
            continue;
        }
        if (chunk_len + llen + eol_len > sizeof(out_chunk)) {
            if (write_all_fd(fd, out_chunk, chunk_len) != 0) {
                write_ok = 0;
                break;
            }
            chunk_len = 0;
        }
        if (llen > 0) {
            memcpy(out_chunk + chunk_len, lstr, llen);
            chunk_len += llen;
        }
        memcpy(out_chunk + chunk_len, eol, eol_len);
        chunk_len += eol_len;
    }
    if (write_ok && chunk_len > 0) {
        if (write_all_fd(fd, out_chunk, chunk_len) != 0) {
            write_ok = 0;
        }
    }

    if (!write_ok) {
        int e = errno;
#ifdef _WIN32
        _close(fd);
        _unlink(tmp_path);
#else
        close(fd);
        unlink(tmp_path);
#endif
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "write failed: %s", strerror(e));
        return -1;
    }

#ifdef _WIN32
    if (_commit(fd) != 0 || _close(fd) != 0) {
        int e = errno;
        _unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "commit failed: %s", strerror(e));
        return -1;
    }
    if (!MoveFileExA(tmp_path, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        _unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "atomic rename failed");
        return -1;
    }
#else
    if (fsync(fd) != 0) {
        int e = errno;
        close(fd);
        unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "fsync failed: %s", strerror(e));
        return -1;
    }
    if (close(fd) != 0) {
        int e = errno;
        unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "close failed: %s", strerror(e));
        return -1;
    }
    if (rename(tmp_path, target) != 0) {
        int e = errno;
        unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        if (err && err_cap) snprintf(err, err_cap, "rename failed: %s", strerror(e));
        return -1;
    }
    int dfd = open(dir_path, O_RDONLY);
    if (dfd >= 0) {
        (void)fsync(dfd);
        close(dfd);
    }
#endif

    free(tmp_path);
    free(dir_path);

    if (path && path[0] && (!b->path || strcmp(b->path, path) != 0)) {
        (void)buf_set_path(b, path);
    }
    b->saved_undo_pos = b->undo_pos;
    b->modified = 0;
    return 0;
}

/* ---------------- Editing primitives ---------------- */

int buf_insert_bytes(Buffer *b, size_t row, size_t col, const char *src, size_t len,
                     size_t cur_row, size_t cur_col) {
    if (row >= b->line_count || len == 0) return 0;
    Line *ln = &b->lines[row];
    size_t old_len = 0;
    const char *old_s = line_cstr_mut(ln, &old_len);
    if (col > old_len) col = old_len;

    char *old_copy = b->recording_undo ? dup_bytes(old_s, old_len) : NULL;

    line_move_gap(ln, col);
    if (line_ensure_gap(ln, len) != 0) {
        free(old_copy);
        return -1;
    }
    memcpy(ln->data + ln->gap_start, src, len);
    ln->gap_start += len;

    if (b->recording_undo) {
        size_t new_len = 0;
        const char *new_s = line_cstr_mut(ln, &new_len);
        undo_push(b, UNDO_SET_LINE, row, old_copy, old_len, new_s, new_len, cur_row, cur_col);
        free(old_copy);
    }
    return 0;
}

int buf_delete_range(Buffer *b, size_t row, size_t start_col, size_t end_col,
                     size_t cur_row, size_t cur_col) {
    if (row >= b->line_count || end_col <= start_col) return 0;
    Line *ln = &b->lines[row];
    size_t old_len = 0;
    const char *old_s = line_cstr_mut(ln, &old_len);
    if (start_col >= old_len) return 0;
    if (end_col > old_len) end_col = old_len;

    char *old_copy = b->recording_undo ? dup_bytes(old_s, old_len) : NULL;

    line_move_gap(ln, end_col);
    ln->gap_start = start_col;

    if (b->recording_undo) {
        size_t new_len = 0;
        const char *new_s = line_cstr_mut(ln, &new_len);
        undo_push(b, UNDO_SET_LINE, row, old_copy, old_len, new_s, new_len, cur_row, cur_col);
        free(old_copy);
    }
    return 0;
}

int buf_insert_line(Buffer *b, size_t row, const char *text, size_t len,
                    size_t cur_row, size_t cur_col) {
    if (row > b->line_count) row = b->line_count;
    if (buf_raw_insert_line(b, row, text ? text : "", len) != 0) return -1;
    undo_push(b, UNDO_INSERT_LINE, row, NULL, 0, text ? text : "", len, cur_row, cur_col);
    return 0;
}

int buf_delete_line(Buffer *b, size_t row, size_t cur_row, size_t cur_col) {
    if (row >= b->line_count) return 0;
    size_t old_len = 0;
    const char *old_s = line_cstr_mut(&b->lines[row], &old_len);
    char *old_copy = b->recording_undo ? dup_bytes(old_s, old_len) : NULL;

    buf_raw_delete_line(b, row);
    undo_push(b, UNDO_DELETE_LINE, row, old_copy, old_len, NULL, 0, cur_row, cur_col);
    free(old_copy);

    if (b->line_count == 0) {
        if (buf_raw_insert_line(b, 0, "", 0) != 0) return -1;
        undo_push(b, UNDO_INSERT_LINE, 0, NULL, 0, "", 0, cur_row, cur_col);
    }
    return 0;
}

int buf_replace_line(Buffer *b, size_t row, const char *text, size_t len,
                     size_t cur_row, size_t cur_col) {
    if (row >= b->line_count) return -1;
    size_t old_len = 0;
    const char *old_s = line_cstr_mut(&b->lines[row], &old_len);
    char *old_copy = b->recording_undo ? dup_bytes(old_s, old_len) : NULL;

    if (buf_raw_replace_line(b, row, text ? text : "", len) != 0) {
        free(old_copy);
        return -1;
    }
    undo_push(b, UNDO_SET_LINE, row, old_copy, old_len, text ? text : "", len, cur_row, cur_col);
    free(old_copy);
    return 0;
}

int buf_split_line(Buffer *b, size_t row, size_t col, size_t cur_row, size_t cur_col) {
    if (row >= b->line_count) return -1;
    size_t llen = 0;
    const char *lstr = line_cstr_mut(&b->lines[row], &llen);
    if (col > llen) col = llen;

    char *tail = dup_bytes(lstr + col, llen - col);
    size_t tail_len = llen - col;
    if (!tail) return -1;

    if (buf_delete_range(b, row, col, llen, cur_row, cur_col) != 0) {
        free(tail);
        return -1;
    }
    int rc = buf_insert_line(b, row + 1, tail, tail_len, cur_row, cur_col);
    free(tail);
    return rc;
}

int buf_join_next_line(Buffer *b, size_t row, size_t *join_col_out,
                       size_t cur_row, size_t cur_col) {
    if (row + 1 >= b->line_count) return 0;
    size_t len0 = buf_line_len(b, row);
    size_t len1 = 0;
    const char *s1 = line_cstr_mut(&b->lines[row + 1], &len1);
    char *copy1 = dup_bytes(s1, len1);
    if (!copy1) return -1;

    if (join_col_out) *join_col_out = len0;
    if (len1 > 0) {
        if (buf_insert_bytes(b, row, len0, copy1, len1, cur_row, cur_col) != 0) {
            free(copy1);
            return -1;
        }
    }
    free(copy1);
    return buf_delete_line(b, row + 1, cur_row, cur_col);
}

char *buf_extract_range(Buffer *b, size_t r0, size_t c0, size_t r1, size_t c1, size_t *out_len) {
    if (r0 > r1 || (r0 == r1 && c0 > c1)) {
        size_t tr = r0, tc = c0;
        r0 = r1; c0 = c1;
        r1 = tr; c1 = tc;
    }
    if (b->line_count == 0) {
        if (out_len) *out_len = 0;
        return dup_bytes("", 0);
    }
    if (r1 >= b->line_count) r1 = b->line_count - 1;

    size_t total = 0;
    for (size_t r = r0; r <= r1; r++) {
        size_t llen = buf_line_len(b, r);
        size_t s = (r == r0) ? c0 : 0;
        size_t e = (r == r1) ? c1 : llen;
        if (s > llen) s = llen;
        if (e > llen) e = llen;
        if (e > s) total += (e - s);
        if (r < r1) total += 1;
    }

    char *out = (char *)malloc(total + 1);
    if (!out) return NULL;
    size_t pos = 0;
    for (size_t r = r0; r <= r1; r++) {
        size_t llen = 0;
        const char *ls = line_cstr_mut(&b->lines[r], &llen);
        size_t s = (r == r0) ? c0 : 0;
        size_t e = (r == r1) ? c1 : llen;
        if (s > llen) s = llen;
        if (e > llen) e = llen;
        if (e > s) {
            memcpy(out + pos, ls + s, e - s);
            pos += (e - s);
        }
        if (r < r1) {
            out[pos++] = '\n';
        }
    }
    out[pos] = '\0';
    if (out_len) *out_len = pos;
    return out;
}
