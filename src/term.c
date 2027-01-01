#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "term.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_stdin = INVALID_HANDLE_VALUE;
static HANDLE g_stdout = INVALID_HANDLE_VALUE;
static DWORD g_orig_in_mode = 0;
static DWORD g_orig_out_mode = 0;
static int g_raw_active = 0;
static int g_resize_flag = 0;
static int g_last_rows = 24;
static int g_last_cols = 80;
static LARGE_INTEGER g_qpc_freq;

static int term_read_byte(unsigned char *out, int timeout_ms);

uint64_t term_now_ns(void) {
    if (g_qpc_freq.QuadPart == 0) {
        QueryPerformanceFrequency(&g_qpc_freq);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (uint64_t)((double)now.QuadPart * 1000000000.0 / (double)g_qpc_freq.QuadPart);
}

int term_is_tty(void) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    return h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode);
}

int term_write_all(const char *buf, size_t len) {
    if (len == 0) {
        return 0;
    }
    HANDLE h = (g_stdout != INVALID_HANDLE_VALUE) ? g_stdout : GetStdHandle(STD_OUTPUT_HANDLE);
    size_t sent = 0;
    while (sent < len) {
        DWORD written = 0;
        DWORD chunk = (len - sent > 0x7fffffffU) ? 0x7fffffffU : (DWORD)(len - sent);
        if (!WriteFile(h, buf + sent, chunk, &written, NULL)) {
            return -1;
        }
        sent += written;
    }
    return 0;
}

int term_get_size(int *rows, int *cols) {
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    HANDLE h = (g_stdout != INVALID_HANDLE_VALUE) ? g_stdout : GetStdHandle(STD_OUTPUT_HANDLE);
    int r = 24;
    int c = 80;
    if (GetConsoleScreenBufferInfo(h, &csbi)) {
        c = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        r = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    }
    if (r < 4) r = 4;
    if (c < 20) c = 20;
    if (rows) *rows = r;
    if (cols) *cols = c;
    return 0;
}

int term_check_resize(void) {
    int r = 24, c = 80;
    term_get_size(&r, &c);
    if (r != g_last_rows || c != g_last_cols) {
        g_last_rows = r;
        g_last_cols = c;
        g_resize_flag = 1;
    }
    int f = g_resize_flag;
    g_resize_flag = 0;
    return f;
}

void term_restore(void) {
    if (!g_raw_active) {
        return;
    }
    g_raw_active = 0;
    const char seq[] =
        "\x1b[?2004l"
        "\x1b[?1006l\x1b[?1002l\x1b[?1000l"
        "\x1b[0 q"
        "\x1b[?25h"
        "\x1b[?1049l";
    (void)term_write_all(seq, sizeof(seq) - 1);
    SetConsoleMode(g_stdin, g_orig_in_mode);
    SetConsoleMode(g_stdout, g_orig_out_mode);
}

int term_init(void) {
    g_stdin = GetStdHandle(STD_INPUT_HANDLE);
    g_stdout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!GetConsoleMode(g_stdin, &g_orig_in_mode) ||
        !GetConsoleMode(g_stdout, &g_orig_out_mode)) {
        return -1;
    }
    DWORD in_mode = g_orig_in_mode;
    in_mode &= ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
    in_mode |= ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_WINDOW_INPUT;
    DWORD out_mode = g_orig_out_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                     DISABLE_NEWLINE_AUTO_RETURN;
    if (!SetConsoleMode(g_stdin, in_mode) || !SetConsoleMode(g_stdout, out_mode)) {
        SetConsoleMode(g_stdin, g_orig_in_mode);
        SetConsoleMode(g_stdout, g_orig_out_mode);
        return -1;
    }
    g_raw_active = 1;
    atexit(term_restore);
    term_get_size(&g_last_rows, &g_last_cols);
    const char seq[] =
        "\x1b[?1049h"
        "\x1b[?25l"
        "\x1b[?1000h\x1b[?1002h\x1b[?1006h"
        "\x1b[?2004h"
        "\x1b[2 q"
        "\x1b[2J\x1b[H";
    return term_write_all(seq, sizeof(seq) - 1);
}

static unsigned char g_in_buf[512];
static size_t g_in_pos = 0;
static size_t g_in_len = 0;

static int term_read_byte(unsigned char *out, int timeout_ms) {
    if (g_in_pos < g_in_len) {
        *out = g_in_buf[g_in_pos++];
        return 1;
    }
    DWORD wait_ms = (timeout_ms < 0) ? INFINITE : (DWORD)timeout_ms;
    DWORD res = WaitForSingleObject(g_stdin, wait_ms);
    if (res != WAIT_OBJECT_0) {
        return 0;
    }
    INPUT_RECORD recs[64];
    DWORD nread = 0;
    if (!ReadConsoleInputA(g_stdin, recs, 64, &nread)) {
        return -1;
    }
    g_in_pos = 0;
    g_in_len = 0;
    for (DWORD i = 0; i < nread; i++) {
        if (recs[i].EventType == WINDOW_BUFFER_SIZE_EVENT) {
            g_resize_flag = 1;
        } else if (recs[i].EventType == KEY_EVENT && recs[i].Event.KeyEvent.bKeyDown) {
            CHAR ch = recs[i].Event.KeyEvent.uChar.AsciiChar;
            if (ch != 0 && g_in_len < sizeof(g_in_buf)) {
                g_in_buf[g_in_len++] = (unsigned char)ch;
            }
        }
    }
    if (g_in_pos < g_in_len) {
        *out = g_in_buf[g_in_pos++];
        return 1;
    }
    return 0;
}

#else /* POSIX (Linux / Termux) */

#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

static struct termios g_orig_termios;
static int g_raw_active = 0;
static volatile sig_atomic_t g_winch_flag = 0;
static volatile sig_atomic_t g_fatal_sig = 0;
static unsigned char g_in_buf[512];
static size_t g_in_pos = 0;
static size_t g_in_len = 0;

static void handle_sigwinch(int sig) {
    (void)sig;
    g_winch_flag = 1;
}

static void handle_fatal_sig(int sig) {
    g_fatal_sig = sig;
}

uint64_t term_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

int term_is_tty(void) {
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
}

int term_write_all(const char *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(STDOUT_FILENO, buf + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

int term_get_size(int *rows, int *cols) {
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    int r = 24;
    int c = 80;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0 && ws.ws_col > 0) {
        r = (int)ws.ws_row;
        c = (int)ws.ws_col;
    } else {
        const char *env_r = getenv("LINES");
        const char *env_c = getenv("COLUMNS");
        if (env_r) r = atoi(env_r);
        if (env_c) c = atoi(env_c);
    }
    if (r < 4) r = 4;
    if (c < 20) c = 20;
    if (rows) *rows = r;
    if (cols) *cols = c;
    return 0;
}

int term_check_resize(void) {
    if (g_winch_flag) {
        g_winch_flag = 0;
        return 1;
    }
    return 0;
}

void term_restore(void) {
    if (!g_raw_active) {
        return;
    }
    g_raw_active = 0;
    const char seq[] =
        "\x1b[?2004l"
        "\x1b[?1006l\x1b[?1002l\x1b[?1000l"
        "\x1b[0 q"
        "\x1b[?25h"
        "\x1b[?1049l";
    (void)term_write_all(seq, sizeof(seq) - 1);
    (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig_termios);
}

int term_init(void) {
    if (tcgetattr(STDIN_FILENO, &g_orig_termios) != 0) {
        return -1;
    }
    struct termios raw = g_orig_termios;
    raw.c_iflag &= (tcflag_t)~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= (tcflag_t)~(OPOST);
    raw.c_cflag |= (tcflag_t)(CS8);
    raw.c_lflag &= (tcflag_t)~(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
        return -1;
    }
    g_raw_active = 1;
    atexit(term_restore);

    struct sigaction sa_winch;
    memset(&sa_winch, 0, sizeof(sa_winch));
    sa_winch.sa_handler = handle_sigwinch;
    sigemptyset(&sa_winch.sa_mask);
    (void)sigaction(SIGWINCH, &sa_winch, NULL);

    struct sigaction sa_term;
    memset(&sa_term, 0, sizeof(sa_term));
    sa_term.sa_handler = handle_fatal_sig;
    sigemptyset(&sa_term.sa_mask);
    (void)sigaction(SIGTERM, &sa_term, NULL);
    (void)sigaction(SIGHUP, &sa_term, NULL);

    const char seq[] =
        "\x1b[?1049h"
        "\x1b[?25l"
        "\x1b[?1000h\x1b[?1002h\x1b[?1006h"
        "\x1b[?2004h"
        "\x1b[2 q"
        "\x1b[2J\x1b[H";
    return term_write_all(seq, sizeof(seq) - 1);
}

static int term_read_byte(unsigned char *out, int timeout_ms) {
    if (g_in_pos < g_in_len) {
        *out = g_in_buf[g_in_pos++];
        return 1;
    }
    if (g_fatal_sig) {
        term_restore();
        _exit(128 + (int)g_fatal_sig);
    }
    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;

    int rc = poll(&pfd, 1, timeout_ms);
    if (rc < 0) {
        if (errno == EINTR) {
            return 0;
        }
        return -1;
    }
    if (rc == 0 || !(pfd.revents & (POLLIN | POLLHUP | POLLERR))) {
        return 0;
    }
    ssize_t n = read(STDIN_FILENO, g_in_buf, sizeof(g_in_buf));
    if (n <= 0) {
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
            return 0;
        }
        return -1;
    }
    g_in_pos = 0;
    g_in_len = (size_t)n;
    *out = g_in_buf[g_in_pos++];
    return 1;
}

#endif /* _WIN32 */

ColorMode term_detect_color_mode(void) {
    const char *colorterm = getenv("COLORTERM");
    if (colorterm) {
        if (strstr(colorterm, "truecolor") || strstr(colorterm, "24bit")) {
            return COLOR_MODE_TRUECOLOR;
        }
    }
    const char *wt = getenv("WT_SESSION");
    if (wt && wt[0]) {
        return COLOR_MODE_TRUECOLOR;
    }
    const char *term = getenv("TERM");
    if (term && strstr(term, "256color")) {
        /* Most modern 256color terminals (including Termux/kitty/alacritty) support truecolor
           when COLORTERM is set; otherwise safely fall back to 256-color palette. */
        if (strstr(term, "direct") || strstr(term, "kitty") || strstr(term, "alacritty") ||
            strstr(term, "ghostty") || strstr(term, "wezterm")) {
            return COLOR_MODE_TRUECOLOR;
        }
        return COLOR_MODE_256;
    }
    if (term && (strstr(term, "direct") || strstr(term, "truecolor"))) {
        return COLOR_MODE_TRUECOLOR;
    }
    return COLOR_MODE_256;
}

static int parse_sgr_mouse(TermEvent *ev) {
    /* Reads "b;x;yM" or "b;x;ym" after "\x1b[<". */
    char buf[64];
    size_t len = 0;
    unsigned char ch = 0;
    while (len + 1 < sizeof(buf)) {
        if (term_read_byte(&ch, 20) <= 0) {
            return 0;
        }
        if (ch == 'M' || ch == 'm') {
            buf[len] = '\0';
            int btn = 0, col = 1, row = 1;
            if (sscanf(buf, "%d;%d;%d", &btn, &col, &row) != 3) {
                return 0;
            }
            ev->type = KEY_MOUSE;
            ev->mouse_col = (col > 0) ? (col - 1) : 0;
            ev->mouse_row = (row > 0) ? (row - 1) : 0;
            ev->mouse_btn = btn & 3;
            ev->alt = (btn & 8) ? 1 : 0;
            if (btn & 64) {
                ev->mouse_action = ((btn & 1) == 0) ? MOUSE_WHEEL_UP : MOUSE_WHEEL_DOWN;
            } else if (ch == 'm') {
                ev->mouse_action = MOUSE_RELEASE;
            } else if (btn & 32) {
                ev->mouse_action = MOUSE_DRAG;
            } else {
                ev->mouse_action = MOUSE_PRESS;
            }
            return 1;
        }
        buf[len++] = (char)ch;
    }
    return 0;
}

static int parse_csi_sequence(TermEvent *ev) {
    unsigned char ch = 0;
    if (term_read_byte(&ch, 25) <= 0) {
        return 0;
    }
    if (ch == '<') {
        return parse_sgr_mouse(ev);
    }
    char seq[32];
    size_t len = 0;
    seq[len++] = (char)ch;
    while (!((ch >= '@' && ch <= '~'))) {
        if (len + 1 >= sizeof(seq)) {
            return 0;
        }
        if (term_read_byte(&ch, 20) <= 0) {
            return 0;
        }
        seq[len++] = (char)ch;
    }
    seq[len] = '\0';

    /* Parse optional xterm modifier parameter (e.g. "1;3A" -> Alt+Up). */
    const char *semi = strchr(seq, ';');
    if (semi) {
        int mod = atoi(semi + 1);
        if (mod >= 2 && (((mod - 1) & 2) != 0 || ((mod - 1) & 8) != 0)) {
            ev->alt = 1;
        }
    }

    unsigned char final = (unsigned char)seq[len - 1];
    if (final == '~') {
        int code = atoi(seq);
        switch (code) {
            case 1:
            case 7:
                ev->type = KEY_HOME;
                return 1;
            case 3:
                ev->type = KEY_DELETE;
                return 1;
            case 4:
            case 8:
                ev->type = KEY_END;
                return 1;
            case 5:
                ev->type = KEY_PAGE_UP;
                return 1;
            case 6:
                ev->type = KEY_PAGE_DOWN;
                return 1;
            case 200:
                ev->type = KEY_PASTE_BEGIN;
                return 1;
            case 201:
                ev->type = KEY_PASTE_END;
                return 1;
            default:
                return 0;
        }
    }

    switch (final) {
        case 'A': ev->type = KEY_ARROW_UP; return 1;
        case 'B': ev->type = KEY_ARROW_DOWN; return 1;
        case 'C': ev->type = KEY_ARROW_RIGHT; return 1;
        case 'D': ev->type = KEY_ARROW_LEFT; return 1;
        case 'H': ev->type = KEY_HOME; return 1;
        case 'F': ev->type = KEY_END; return 1;
        default: return 0;
    }
}

static int decode_utf8_stream(unsigned char first, uint32_t *cp) {
    if (first < 0x80) {
        *cp = first;
        return 1;
    }
    int need = 0;
    uint32_t val = 0;
    if ((first & 0xE0) == 0xC0) {
        need = 1;
        val = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
        need = 2;
        val = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0) {
        need = 3;
        val = first & 0x07;
    } else {
        *cp = 0xFFFD;
        return 1;
    }
    for (int i = 0; i < need; i++) {
        unsigned char cont = 0;
        if (term_read_byte(&cont, 15) <= 0 || (cont & 0xC0) != 0x80) {
            *cp = 0xFFFD;
            return 1;
        }
        val = (val << 6) | (cont & 0x3F);
    }
    if ((need == 1 && val < 0x80) ||
        (need == 2 && val < 0x800) ||
        (need == 3 && (val < 0x10000 || val > 0x10FFFF)) ||
        (val >= 0xD800 && val <= 0xDFFF)) {
        *cp = 0xFFFD;
    } else {
        *cp = val;
    }
    return 1;
}

int term_poll_event(int timeout_ms, TermEvent *ev) {
    memset(ev, 0, sizeof(*ev));
    if (term_check_resize()) {
        ev->type = KEY_RESIZE;
        return 1;
    }

    unsigned char ch = 0;
    int rc = term_read_byte(&ch, timeout_ms);
    if (rc < 0) {
        return -1;
    }
    if (rc == 0) {
        if (term_check_resize()) {
            ev->type = KEY_RESIZE;
            return 1;
        }
        ev->type = KEY_NONE;
        return 0;
    }

    if (ch == 0x1B) {
        unsigned char next = 0;
        if (term_read_byte(&next, 25) <= 0) {
            ev->type = KEY_ESC;
            return 1;
        }
        if (next == '[') {
            if (parse_csi_sequence(ev)) {
                return 1;
            }
            ev->type = KEY_NONE;
            return 0;
        }
        if (next == 'O') {
            unsigned char ss3 = 0;
            if (term_read_byte(&ss3, 20) <= 0) {
                ev->type = KEY_ESC;
                return 1;
            }
            switch (ss3) {
                case 'A': ev->type = KEY_ARROW_UP; return 1;
                case 'B': ev->type = KEY_ARROW_DOWN; return 1;
                case 'C': ev->type = KEY_ARROW_RIGHT; return 1;
                case 'D': ev->type = KEY_ARROW_LEFT; return 1;
                case 'H': ev->type = KEY_HOME; return 1;
                case 'F': ev->type = KEY_END; return 1;
                default: ev->type = KEY_NONE; return 0;
            }
        }
        uint32_t cp = 0;
        decode_utf8_stream(next, &cp);
        ev->type = KEY_CHAR;
        ev->ch = cp;
        ev->alt = 1;
        return 1;
    }

    if (ch == '\r' || ch == '\n') {
        ev->type = KEY_ENTER;
        ev->ch = '\n';
        return 1;
    }
    if (ch == 127 || ch == 8) {
        ev->type = KEY_BACKSPACE;
        return 1;
    }
    if (ch == '\t') {
        ev->type = KEY_TAB;
        ev->ch = '\t';
        return 1;
    }
    if (ch < 32) {
        switch (ch) {
            case 3:  ev->type = KEY_CTRL_C; return 1;
            case 4:  ev->type = KEY_CTRL_D; return 1;
            case 6:  ev->type = KEY_CTRL_F; return 1;
            case 7:  ev->type = KEY_CTRL_G; return 1;
            case 12: ev->type = KEY_CTRL_L; return 1;
            case 14: ev->type = KEY_CTRL_N; return 1;
            case 16: ev->type = KEY_CTRL_P; return 1;
            case 17: ev->type = KEY_CTRL_Q; return 1;
            case 18: ev->type = KEY_CTRL_R; return 1;
            case 19: ev->type = KEY_CTRL_S; return 1;
            case 21: ev->type = KEY_CTRL_U; return 1;
            case 23: ev->type = KEY_CTRL_W; return 1;
            default: ev->type = KEY_NONE; return 0;
        }
    }

    uint32_t cp = 0;
    decode_utf8_stream(ch, &cp);
    ev->type = KEY_CHAR;
    ev->ch = cp;
    return 1;
}

int term_osc52_copy(const char *text, size_t len) {
    static const char B64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!text || len == 0 || !term_is_tty()) return 0;
    /* Cap payload safely to 64KB raw (~86KB base64) so terminal accepts it cleanly. */
    if (len > 65536) len = 65536;
    size_t b64_cap = ((len + 2) / 3) * 4;
    size_t total_cap = 8 + b64_cap + 2;
    char *buf = (char *)malloc(total_cap);
    if (!buf) return -1;

    size_t pos = 0;
    memcpy(buf + pos, "\x1b]52;c;", 7);
    pos += 7;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t a = (unsigned char)text[i];
        uint32_t b = (i + 1 < len) ? (unsigned char)text[i + 1] : 0;
        uint32_t c = (i + 2 < len) ? (unsigned char)text[i + 2] : 0;
        uint32_t triple = (a << 16) | (b << 8) | c;
        buf[pos++] = B64[(triple >> 18) & 0x3F];
        buf[pos++] = B64[(triple >> 12) & 0x3F];
        buf[pos++] = (i + 1 < len) ? B64[(triple >> 6) & 0x3F] : '=';
        buf[pos++] = (i + 2 < len) ? B64[triple & 0x3F] : '=';
    }
    buf[pos++] = '\x07';
    int rc = term_write_all(buf, pos);
    free(buf);
    return rc;
}
