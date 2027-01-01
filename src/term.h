#ifndef IPP_TERM_H
#define IPP_TERM_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    KEY_NONE = 0,
    KEY_CHAR,
    KEY_ENTER,
    KEY_BACKSPACE,
    KEY_DELETE,
    KEY_TAB,
    KEY_ESC,
    KEY_ARROW_UP,
    KEY_ARROW_DOWN,
    KEY_ARROW_LEFT,
    KEY_ARROW_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_CTRL_C,
    KEY_CTRL_D,
    KEY_CTRL_F,
    KEY_CTRL_G,
    KEY_CTRL_L,
    KEY_CTRL_N,
    KEY_CTRL_P,
    KEY_CTRL_Q,
    KEY_CTRL_R,
    KEY_CTRL_S,
    KEY_CTRL_U,
    KEY_CTRL_W,
    KEY_MOUSE,
    KEY_PASTE_BEGIN,
    KEY_PASTE_END,
    KEY_RESIZE
} KeyType;

typedef enum {
    MOUSE_NONE = 0,
    MOUSE_PRESS,
    MOUSE_RELEASE,
    MOUSE_DRAG,
    MOUSE_WHEEL_UP,
    MOUSE_WHEEL_DOWN
} MouseAction;

typedef enum {
    CURSOR_SHAPE_BLOCK = 2,
    CURSOR_SHAPE_UNDERLINE = 4,
    CURSOR_SHAPE_BAR = 6
} CursorShape;

typedef enum {
    COLOR_MODE_256 = 0,
    COLOR_MODE_TRUECOLOR = 1
} ColorMode;

typedef struct {
    KeyType type;
    uint32_t ch;
    int alt;
    MouseAction mouse_action;
    int mouse_btn;
    int mouse_row;
    int mouse_col;
} TermEvent;

int term_init(void);
void term_restore(void);
int term_is_tty(void);
int term_get_size(int *rows, int *cols);
int term_check_resize(void);
int term_poll_event(int timeout_ms, TermEvent *ev);
int term_write_all(const char *buf, size_t len);
int term_osc52_copy(const char *text, size_t len);
ColorMode term_detect_color_mode(void);
uint64_t term_now_ns(void);

#endif
