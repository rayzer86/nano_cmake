#include "lua_bridge.h"
#define TB_IMPL
#include "prototypes.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static void (*tb_orig_sigwinch)(int) = NULL;
static int input_timeout_ms = -1;
static int last_cur_x = 0;
static int last_cur_y = 0;

static uint16_t last_mouse_btn = 0;

WINDOW* stdscr = NULL;
int LINES = 24;
int COLS = 80;
int COLORS = 256;
int COLOR_PAIRS = 512;

typedef enum {
    COMPAT_COLOR_DEFAULT,
    COMPAT_COLOR_INDEXED,
    COMPAT_COLOR_RGB,
} compat_color_kind;

typedef struct {
    compat_color_kind fg_kind;
    compat_color_kind bg_kind;
    uint32_t fg;
    uint32_t bg;
} compat_pair_t;

static compat_pair_t color_pairs[512];
static bool cursor_visible = true;
static MEVENT last_mouse_event = { 0 };
static uint32_t xterm256_to_rgb(int idx)
{
    static const uint32_t base16[16] = {
        0x0C0C0C,
        0xC50F1F,
        0x13A10E,
        0xC19C00,
        0x3B78FF,
        0x881798,
        0x3A96DD,
        0xCCCCCC,
        0x767676,
        0xE74856,
        0x16C60C,
        0xF9F1A5,
        0x619CFF,
        0xB4009E,
        0x61D6D6,
        0xF2F2F2,
    };

    if (idx < 0) {
        return 0;
    }
    if (idx < 16) {
        return base16[idx];
    }
    if (idx < 232) {
        int c = idx - 16;
        int r = (c / 36) ? (((c / 36) * 40) + 55) : 0;
        int g = ((c / 6) % 6) ? ((((c / 6) % 6) * 40) + 55) : 0;
        int b = (c % 6) ? (((c % 6) * 40) + 55) : 0;
        return (uint32_t)((r << 16) | (g << 8) | b);
    }
    int gray = ((idx - 232) * 10) + 8;
    return (uint32_t)((gray << 16) | (gray << 8) | gray);
}

/* Enkel LIFO-buffert för ungetch() och flersiffriga UTF-8-sekvenser */
#define UNGET_MAX 128
static int unget_buf[UNGET_MAX];
static int unget_count = 0;

static uintattr_t map_indexed_color(compat_color_kind kind, uint32_t c)
{
    if (kind == COMPAT_COLOR_DEFAULT) {
        return TB_DEFAULT;
    }
    if (kind == COMPAT_COLOR_RGB) {
        /* Termbox2 reserves RGB value 0 for TB_DEFAULT, so use the nearest
           representable true-color black instead. */
        return (uintattr_t)(c == 0 ? 1 : c);
    }
    return (uintattr_t)xterm256_to_rgb((int)c);
}

static void apply_win_attrs(WINDOW* win, uintattr_t* out_fg, uintattr_t* out_bg)
{
    int pair = PAIR_NUMBER(win->attrs);
    compat_color_kind fg_kind = (pair > 0 && pair < 512) ? color_pairs[pair].fg_kind : COMPAT_COLOR_DEFAULT;
    compat_color_kind bg_kind = (pair > 0 && pair < 512) ? color_pairs[pair].bg_kind : COMPAT_COLOR_DEFAULT;
    uint32_t raw_fg = (pair > 0 && pair < 512) ? color_pairs[pair].fg : 0;
    uint32_t raw_bg = (pair > 0 && pair < 512) ? color_pairs[pair].bg : 0;

    /* Klassiskt curses-beteende: A_BOLD gör basfärgerna 0..7 ljusare (8..15) */
    if ((win->attrs & A_BOLD) && fg_kind == COMPAT_COLOR_INDEXED && raw_fg < 8) {
        raw_fg += 8;
    }

    uintattr_t fg = map_indexed_color(fg_kind, raw_fg);
    uintattr_t bg = map_indexed_color(bg_kind, raw_bg);

    if (win->attrs & A_REVERSE) {
        uintattr_t tmp = fg;
        fg = (bg == TB_DEFAULT) ? 0x0C0C0C : bg;
        bg = (tmp == TB_DEFAULT) ? 0xCCCCCC : tmp;
    }
    if (win->attrs & A_BOLD) {
        fg |= TB_BOLD;
    }
    if (win->attrs & A_UNDERLINE) {
        fg |= TB_UNDERLINE;
    }
    if (win->attrs & A_ITALIC) {
        fg |= TB_ITALIC;
    }

    *out_fg = fg;
    *out_bg = bg;
}

WINDOW* initscr(void)
{
    if (tb_init() != TB_OK) {
        return NULL;
    }
#ifdef _POSIX_C_SOURCE
    struct sigaction sa_tb = { 0 };
    if (sigaction(SIGWINCH, NULL, &sa_tb) == 0 && sa_tb.sa_handler != SIG_DFL && sa_tb.sa_handler != SIG_IGN) {
        tb_orig_sigwinch = sa_tb.sa_handler;
    }
#endif
    tb_set_output_mode(TB_OUTPUT_TRUECOLOR);
    tb_set_input_mode(TB_INPUT_ESC | TB_INPUT_MOUSE);
    LINES = tb_height();
    COLS = tb_width();

    for (int i = 0; i < 512; i++) {
        color_pairs[i].fg_kind = COMPAT_COLOR_DEFAULT;
        color_pairs[i].bg_kind = COMPAT_COLOR_DEFAULT;
        color_pairs[i].fg = 0;
        color_pairs[i].bg = 0;
    }

    stdscr = newwin(LINES, COLS, 0, 0);
    return stdscr;
}

int endwin(void)
{
    if (stdscr) {
        free(stdscr);
        stdscr = NULL;
    }
    tb_shutdown();
    return OK;
}
bool isendwin(void) { return (stdscr == NULL); }
WINDOW* newwin(int nlines, int ncols, int begin_y, int begin_x)
{
    WINDOW* w = calloc(1, sizeof(WINDOW));
    if (!w) {
        return NULL;
    }
    w->beg_y = begin_y;
    w->beg_x = begin_x;
    w->max_y = nlines;
    w->max_x = ncols;
    w->cur_y = 0;
    w->cur_x = 0;
    w->fg = TB_DEFAULT;
    w->bg = TB_DEFAULT;
    w->attrs = A_NORMAL;
    w->keypad_enabled = false;
    w->nodelay_enabled = false;
    return w;
}

int delwin(WINDOW* win)
{
    if (win && win != stdscr) {
        free(win);
    }
    return OK;
}
static bool in_render_hook = false;

static void run_lua_render_hook(void)
{
#ifdef ENABLE_LUA
    if (we_are_running && !in_render_hook) {
        in_render_hook = true;
        lua_trigger_event("on_render");
        in_render_hook = false;
    }
#endif
}

int wrefresh(WINDOW* win)
{
    if (win) {
        last_cur_x = win->beg_x + win->cur_x;
        last_cur_y = win->beg_y + win->cur_y;
        if (cursor_visible) {
            tb_set_cursor(last_cur_x, last_cur_y);
        }
    }
    run_lua_render_hook();
    tb_present();
    return OK;
}

int wnoutrefresh(WINDOW* win)
{
    if (win) {
        last_cur_x = win->beg_x + win->cur_x;
        last_cur_y = win->beg_y + win->cur_y;
        if (cursor_visible) {
            tb_set_cursor(last_cur_x, last_cur_y);
        }
    }
    return OK;
}

void compat_handle_resize(void)
{
    /* Kör termbox2:s interna SIGWINCH-handler så att global.back/front allokeras om till ny storlek */
    if (tb_orig_sigwinch) {
        tb_orig_sigwinch(SIGWINCH);
    }

    struct tb_event ev;
    while (tb_peek_event(&ev, 0) == TB_OK) {
        if (ev.type == TB_EVENT_RESIZE) {
            LINES = ev.h;
            COLS = ev.w;
        }
    }
    /* Fallback via ioctl ifall tb_peek_event redan konsumerats */
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0 && ws.ws_col > 0) {
        LINES = ws.ws_row;
        COLS = ws.ws_col;
    }
    tb_clear();
}

int doupdate(void)
{
    run_lua_render_hook();
    tb_present();
    return OK;
}

int wredrawln(WINDOW* win, int beg_line, int num_lines)
{
    (void)win;
    (void)beg_line;
    (void)num_lines;
    return OK;
}

int curs_set(int visibility)
{
    cursor_visible = (visibility > 0);
    if (!cursor_visible) {
        tb_hide_cursor();
    } else {
        tb_set_cursor(last_cur_x, last_cur_y);
    }
    tb_present();
    return OK;
}

int wmove(WINDOW* win, int y, int x)
{
    if (!win) {
        return ERR;
    }
    win->cur_y = y;
    win->cur_x = x;
    last_cur_x = win->beg_x + x;
    last_cur_y = win->beg_y + y;
    if (cursor_visible) {
        tb_set_cursor(last_cur_x, last_cur_y);
    }
    return OK;
}

int wclrtoeol(WINDOW* win)
{
    if (!win) {
        return ERR;
    }
    uintattr_t fg;
    uintattr_t bg;
    apply_win_attrs(win, &fg, &bg);

    for (int c = win->cur_x; c < win->max_x; c++) {
        tb_set_cell(win->beg_x + c, win->beg_y + win->cur_y, ' ', fg, bg);
    }
    return OK;
}

int waddch(WINDOW* win, const chtype ch)
{
    if (!win) {
        return ERR;
    }
    uint32_t uc = (uint32_t)(ch & A_CHARTEXT);
    attr_t saved_attrs = win->attrs;
    attr_t char_attrs = (attr_t)(ch & A_ATTRIBUTES);
    attr_t pair_mask = COLOR_PAIR(0x1FF);

    if (PAIR_NUMBER(char_attrs) != 0) {
        win->attrs = (win->attrs & ~pair_mask) | (char_attrs & pair_mask);
    }
    win->attrs |= char_attrs & ~pair_mask;

    uintattr_t fg;
    uintattr_t bg;
    apply_win_attrs(win, &fg, &bg);
    win->attrs = saved_attrs;

    if (win->cur_y >= 0 && win->cur_y < win->max_y && win->cur_x >= 0 && win->cur_x < win->max_x) {
        tb_set_cell(win->beg_x + win->cur_x, win->beg_y + win->cur_y, uc, fg, bg);
        win->cur_x++;
    }
    return OK;
}

int mvwaddch(WINDOW* win, int y, int x, const chtype ch)
{
    if (wmove(win, y, x) == ERR) {
        return ERR;
    }
    return waddch(win, ch);
}

int waddnstr(WINDOW* win, const char* str, int n)
{
    if (!win || !str) {
        return ERR;
    }

    uintattr_t fg;
    uintattr_t bg;
    apply_win_attrs(win, &fg, &bg);

    size_t max_bytes = (n < 0) ? strlen(str) : (size_t)n;
    size_t offset = 0;

    while (offset < max_bytes && str[offset] != '\0') {
        if (win->cur_x >= win->max_x || win->cur_y >= win->max_y) {
            break;
        }

        uint32_t uc = 0;
        int len = tb_utf8_char_to_unicode(&uc, str + offset);
        if (len <= 0) {
            /* Hoppa över trasig UTF-8-byte vid byte-trunkering istället för att rita '?' */
            offset++;
            continue;
        }
        if (offset + (size_t)len > max_bytes) {
            break;
        }

        int cw = tb_wcwidth(uc);
        if (cw < 1) {
            cw = 1;
        }
        if (win->cur_x + cw > win->max_x) {
            /* Fyll sista kolumnen med blanksteg så termbox2 aldrig skriver '' */
            tb_set_cell(win->beg_x + win->cur_x, win->beg_y + win->cur_y, ' ', fg, bg);
            win->cur_x++;
            break;
        }

        tb_set_cell(win->beg_x + win->cur_x, win->beg_y + win->cur_y, uc, fg, bg);
        win->cur_x += cw;
        offset += (size_t)len;
    }
    return OK;
}

int waddstr(WINDOW* win, const char* str) { return waddnstr(win, str, -1); }

int mvwaddnstr(WINDOW* win, int y, int x, const char* str, int n)
{
    if (wmove(win, y, x) == ERR) {
        return ERR;
    }
    return waddnstr(win, str, n);
}

int mvwaddstr(WINDOW* win, int y, int x, const char* str) { return mvwaddnstr(win, y, x, str, -1); }

static void format_bounded(char* buf, size_t size, const char* fmt, va_list ap)
{
    if (size == 0) {
        return;
    }
    char* formatted = NULL;
    int length = vasprintf(&formatted, fmt, ap);
    if (length < 0) {
        buf[0] = '\0';
        return;
    }
    size_t copy_length = (size_t)length < size - 1 ? (size_t)length : size - 1;
    for (size_t i = 0; i < copy_length; i++) {
        buf[i] = formatted[i];
    }
    buf[copy_length] = '\0';
    free(formatted);
}

int wprintw(WINDOW* win, const char* fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    format_bounded(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return waddstr(win, buf);
}

int mvwprintw(WINDOW* win, int y, int x, const char* fmt, ...)
{
    if (wmove(win, y, x) == ERR) {
        return ERR;
    }
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    format_bounded(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return waddstr(win, buf);
}

bool has_colors(void) { return true; }
int start_color(void) { return OK; }
int use_default_colors(void) { return OK; }

int init_pair(short pair, short f, short b)
{
    if (pair < 0 || pair >= 512) {
        return ERR;
    }
    color_pairs[pair].fg_kind = (f < 0) ? COMPAT_COLOR_DEFAULT : COMPAT_COLOR_INDEXED;
    color_pairs[pair].bg_kind = (b < 0) ? COMPAT_COLOR_DEFAULT : COMPAT_COLOR_INDEXED;
    color_pairs[pair].fg = (f < 0) ? 0 : (uint32_t)f;
    color_pairs[pair].bg = (b < 0) ? 0 : (uint32_t)b;
    return OK;
}

void compat_set_rgb_pair(short pair, uint32_t fg_rgb, bool fg_default, bool fg_is_rgb,
    uint32_t bg_rgb, bool bg_default, bool bg_is_rgb)
{
    if (pair < 0 || pair >= 512) {
        return;
    }
    if (fg_default) {
        color_pairs[pair].fg_kind = COMPAT_COLOR_DEFAULT;
        color_pairs[pair].fg = 0;
    } else if (fg_is_rgb) {
        color_pairs[pair].fg_kind = COMPAT_COLOR_RGB;
        color_pairs[pair].fg = fg_rgb & 0x00FFFFFFU;
    }
    if (bg_default) {
        color_pairs[pair].bg_kind = COMPAT_COLOR_DEFAULT;
        color_pairs[pair].bg = 0;
    } else if (bg_is_rgb) {
        color_pairs[pair].bg_kind = COMPAT_COLOR_RGB;
        color_pairs[pair].bg = bg_rgb & 0x00FFFFFFU;
    }
}

int wattron(WINDOW* win, attr_t attrs)
{
    if (!win) {
        return ERR;
    }
    win->attrs |= attrs;
    return OK;
}

int wattroff(WINDOW* win, attr_t attrs)
{
    if (!win) {
        return ERR;
    }
    win->attrs &= ~attrs;
    return OK;
}

/* Terminal- och input-inställningar */
int raw(void)
{
    input_timeout_ms = -1;
    return OK;
}

int halfdelay(int tenths)
{
    input_timeout_ms = (tenths > 0) ? (tenths * 100) : -1;
    return OK;
}

int scrollok(WINDOW* win, bool bf)
{
    (void)win;
    (void)bf;
    return OK;
}

static void wscrl_copy_row(WINDOW* win, struct tb_cell* buf, int total_w,
    int total_h, int dst_row, int src_row)
{
    int dst_y = win->beg_y + dst_row;
    int src_y = win->beg_y + src_row;
    if (dst_y < 0 || dst_y >= total_h || src_y < 0 || src_y >= total_h) {
        return;
    }
    for (int c = 0; c < win->max_x; c++) {
        int x = win->beg_x + c;
        if (x >= 0 && x < total_w) {
            buf[(dst_y * total_w) + x] = buf[(src_y * total_w) + x];
        }
    }
}

static void wscrl_clear_row(WINDOW* win, int row, uintattr_t fg, uintattr_t bg)
{
    for (int c = 0; c < win->max_x; c++) {
        tb_set_cell(win->beg_x + c, win->beg_y + row, ' ', fg, bg);
    }
}

static void wscrl_up(WINDOW* win, int n, struct tb_cell* buf, int total_w,
    int total_h, uintattr_t fg, uintattr_t bg)
{
    for (int r = 0; r < win->max_y - n; r++) {
        wscrl_copy_row(win, buf, total_w, total_h, r, r + n);
    }
    for (int r = win->max_y - n; r < win->max_y; r++) {
        if (r >= 0) {
            wscrl_clear_row(win, r, fg, bg);
        }
    }
}

static void wscrl_down(WINDOW* win, int shift, struct tb_cell* buf, int total_w,
    int total_h, uintattr_t fg, uintattr_t bg)
{
    for (int r = win->max_y - 1; r >= shift; r--) {
        wscrl_copy_row(win, buf, total_w, total_h, r, r - shift);
    }
    for (int r = 0; r < shift && r < win->max_y; r++) {
        wscrl_clear_row(win, r, fg, bg);
    }
}

int wscrl(WINDOW* win, int n)
{
    if (!win || n == 0) {
        return OK;
    }

    struct tb_cell* buf = global.back.cells;
    int total_w = tb_width();
    int total_h = tb_height();
    if (!buf || total_w <= 0 || total_h <= 0) {
        return ERR;
    }

    uintattr_t fg;
    uintattr_t bg;
    apply_win_attrs(win, &fg, &bg);

    if (n > 0) {
        wscrl_up(win, n, buf, total_w, total_h, fg, bg);
    } else {
        wscrl_down(win, -n, buf, total_w, total_h, fg, bg);
    }
    return OK;
}

int nonl(void) { return OK; }
int noecho(void) { return OK; }
int keypad(WINDOW* win, bool bf)
{
    if (win) {
        win->keypad_enabled = bf;
    }
    return OK;
}
int nodelay(WINDOW* win, bool bf)
{
    if (win) {
        win->nodelay_enabled = bf;
    }
    return OK;
}
int beep(void) { return OK; }

int napms(int ms)
{
    if (ms > 0) {
        struct timespec ts;
        ts.tv_sec = ms / 1000;
        ts.tv_nsec = (ms % 1000) * 1000000L;
        nanosleep(&ts, NULL);
    }
    return OK;
}

int ungetch(int ch)
{
    if (unget_count < UNGET_MAX) {
        unget_buf[unget_count++] = ch;
        return OK;
    }
    return ERR;
}

/* Hjälpfunktion för att skjuta in flera bytes i rätt ordning (FIFO via LIFO-stack) */
static void unget_bytes(const char* buf, int len)
{
    for (int i = len - 1; i >= 0; i--) {
        ungetch((unsigned char)buf[i]);
    }
}

/* Mappar termbox2-händelser till curses/nano-nyckelkoder */
static void prepare_input_render(WINDOW* win)
{
    if (!win || win->nodelay_enabled) {
        return;
    }
    last_cur_x = win->beg_x + win->cur_x;
    last_cur_y = win->beg_y + win->cur_y;
    if (cursor_visible) {
        tb_set_cursor(last_cur_x, last_cur_y);
    }
    run_lua_render_hook();
    tb_present();
}

static int poll_input_event(WINDOW* win, struct tb_event* ev)
{
    int res;
    /* När nano anropar waiting_keycodes() sätter den nodelay(win, TRUE).
     * Då måste vi polla icke-blockerande (0 ms) så att editorn inte fryser. */
    if (win && win->nodelay_enabled) {
        res = tb_peek_event(ev, 0);
    } else if (input_timeout_ms > 0) {
        res = tb_peek_event(ev, input_timeout_ms);
        input_timeout_ms = -1;
    } else {
        res = tb_poll_event(ev);
    }
    if (res != TB_OK) {
        if (res == TB_ERR_POLL && tb_last_errno() == EINTR) {
            return KEY_RESIZE;
        }
        return ERR;
    }
    return OK;
}

static int handle_mouse_event(const struct tb_event* ev)
{
    last_mouse_event.id = 0;
    last_mouse_event.x = ev->x;
    last_mouse_event.y = ev->y;
    last_mouse_event.z = 0;

    if (ev->key == TB_KEY_MOUSE_LEFT) {
        last_mouse_btn = TB_KEY_MOUSE_LEFT;
        last_mouse_event.bstate = BUTTON1_PRESSED;
    } else if (ev->key == TB_KEY_MOUSE_RELEASE) {
        if (last_mouse_btn != TB_KEY_MOUSE_LEFT) {
            return ERR;
        }
        last_mouse_btn = 0;
        last_mouse_event.bstate = BUTTON1_RELEASED;
    } else if (ev->key == TB_KEY_MOUSE_WHEEL_UP) {
        last_mouse_event.bstate = BUTTON4_PRESSED;
    } else if (ev->key == TB_KEY_MOUSE_WHEEL_DOWN) {
        last_mouse_event.bstate = BUTTON5_PRESSED;
    } else {
        last_mouse_btn = ev->key;
        return ERR;
    }
    return KEY_MOUSE;
}

static int consume_paste_marker(const char* prefix, int len)
{
    if (global.in.len < len || memcmp(global.in.buf, prefix, (size_t)len) != 0) {
        return ERR;
    }
    for (size_t i = 0; i < global.in.len - (size_t)len; ++i) {
        global.in.buf[i] = global.in.buf[i + (size_t)len];
    }
    global.in.len -= (size_t)len;
    return prefix[1] == '2' && prefix[2] == '0' && prefix[3] == '0'
        ? START_OF_PASTE
        : END_OF_PASTE;
}

static bool key_character(const struct tb_event* ev, int* result)
{
    if (ev->ch == '[' && (ev->mod & TB_MOD_ALT)) {
        int marker = consume_paste_marker("200~", 4);
        if (marker != ERR) {
            *result = marker;
            return true;
        }
        marker = consume_paste_marker("201~", 4);
        if (marker != ERR) {
            *result = marker;
            return true;
        }
    }
    if (ev->ch == 0) {
        return false;
    }
    char utf8[8];
    int len = tb_utf8_unicode_to_char(utf8, ev->ch);
    if (len <= 0) {
        return false;
    }
    if (ev->mod & TB_MOD_ALT) {
        unget_bytes(utf8, len);
        *result = 27;
    } else {
        if (len > 1) {
            unget_bytes(utf8 + 1, len - 1);
        }
        *result = (unsigned char)utf8[0];
    }
    return true;
}

static int map_modified_key(const struct tb_event* ev)
{
    bool ctrl = (ev->mod & TB_MOD_CTRL) != 0;
    bool alt = (ev->mod & TB_MOD_ALT) != 0;
    bool shift = (ev->mod & TB_MOD_SHIFT) != 0;

    if (ctrl && shift) {
        switch (ev->key) {
        case TB_KEY_ARROW_LEFT:
            return SHIFT_CONTROL_LEFT;
        case TB_KEY_ARROW_RIGHT:
            return SHIFT_CONTROL_RIGHT;
        case TB_KEY_ARROW_UP:
            return SHIFT_CONTROL_UP;
        case TB_KEY_ARROW_DOWN:
            return SHIFT_CONTROL_DOWN;
        case TB_KEY_HOME:
            return SHIFT_CONTROL_HOME;
        case TB_KEY_END:
            return SHIFT_CONTROL_END;
        case TB_KEY_DELETE:
            return CONTROL_SHIFT_DELETE;
        }
    }
    if (alt && shift) {
        switch (ev->key) {
        case TB_KEY_ARROW_LEFT:
            return SHIFT_ALT_LEFT;
        case TB_KEY_ARROW_RIGHT:
            return SHIFT_ALT_RIGHT;
        case TB_KEY_ARROW_UP:
            return SHIFT_ALT_UP;
        case TB_KEY_ARROW_DOWN:
            return SHIFT_ALT_DOWN;
        }
    }
    if (ctrl) {
        switch (ev->key) {
        case TB_KEY_ARROW_LEFT:
            return CONTROL_LEFT;
        case TB_KEY_ARROW_RIGHT:
            return CONTROL_RIGHT;
        case TB_KEY_ARROW_UP:
            return CONTROL_UP;
        case TB_KEY_ARROW_DOWN:
            return CONTROL_DOWN;
        case TB_KEY_HOME:
            return CONTROL_HOME;
        case TB_KEY_END:
            return CONTROL_END;
        case TB_KEY_DELETE:
            return CONTROL_DELETE;
        }
    }
    if (alt) {
        switch (ev->key) {
        case TB_KEY_ARROW_LEFT:
            return ALT_LEFT;
        case TB_KEY_ARROW_RIGHT:
            return ALT_RIGHT;
        case TB_KEY_ARROW_UP:
            return ALT_UP;
        case TB_KEY_ARROW_DOWN:
            return ALT_DOWN;
        case TB_KEY_HOME:
            return ALT_HOME;
        case TB_KEY_END:
            return ALT_END;
        case TB_KEY_PGUP:
            return ALT_PAGEUP;
        case TB_KEY_PGDN:
            return ALT_PAGEDOWN;
        case TB_KEY_INSERT:
            return ALT_INSERT;
        case TB_KEY_DELETE:
            return ALT_DELETE;
        }
    }
    if (shift) {
        switch (ev->key) {
        case TB_KEY_ARROW_UP:
            return SHIFT_UP;
        case TB_KEY_ARROW_DOWN:
            return SHIFT_DOWN;
        case TB_KEY_ARROW_LEFT:
            return KEY_SLEFT;
        case TB_KEY_ARROW_RIGHT:
            return KEY_SRIGHT;
        case TB_KEY_HOME:
            return KEY_SHOME;
        case TB_KEY_END:
            return KEY_SEND;
        case TB_KEY_DELETE:
            return KEY_SDC;
        case TB_KEY_TAB:
            return KEY_BTAB;
        }
    }
    return ERR;
}

static int map_basic_key(const struct tb_event* ev)
{
    switch (ev->key) {
    case TB_KEY_ARROW_UP:
        return KEY_UP;
    case TB_KEY_ARROW_DOWN:
        return KEY_DOWN;
    case TB_KEY_ARROW_LEFT:
        return KEY_LEFT;
    case TB_KEY_ARROW_RIGHT:
        return KEY_RIGHT;
    case TB_KEY_HOME:
        return KEY_HOME;
    case TB_KEY_END:
        return KEY_END;
    case TB_KEY_PGUP:
        return KEY_PPAGE;
    case TB_KEY_PGDN:
        return KEY_NPAGE;
    case TB_KEY_DELETE:
        return KEY_DC;
    case TB_KEY_INSERT:
        return KEY_IC;
    case TB_KEY_BACKSPACE:
    case TB_KEY_BACKSPACE2:
        return KEY_BACKSPACE;
    case TB_KEY_TAB:
        return '\t';
    case TB_KEY_ENTER:
        return '\r';
    case TB_KEY_ESC: {
        int marker = consume_paste_marker("[200~", 5);
        if (marker != ERR) {
            return marker;
        }
        marker = consume_paste_marker("[201~", 5);
        return marker != ERR ? marker : 27;
    }
    case TB_KEY_F1:
        return KEY_F(1);
    case TB_KEY_F2:
        return KEY_F(2);
    case TB_KEY_F3:
        return KEY_F(3);
    case TB_KEY_F4:
        return KEY_F(4);
    case TB_KEY_F5:
        return KEY_F(5);
    case TB_KEY_F6:
        return KEY_F(6);
    case TB_KEY_F7:
        return KEY_F(7);
    case TB_KEY_F8:
        return KEY_F(8);
    case TB_KEY_F9:
        return KEY_F(9);
    case TB_KEY_F10:
        return KEY_F(10);
    case TB_KEY_F11:
        return KEY_F(11);
    case TB_KEY_F12:
        return KEY_F(12);
    default:
        if (ev->key == START_OF_PASTE || ev->key == END_OF_PASTE) {
            return (int)ev->key;
        }
        /* Ctrl+A .. Ctrl+Z ligger på 1..26 i termbox2 precis som i nano */
        if (ev->key <= 0x1F) {
            return (int)ev->key;
        }
        return ERR;
    }
}

static int map_key_event(const struct tb_event* ev)
{
    int result;
    if (key_character(ev, &result)) {
        return result;
    }
    result = map_modified_key(ev);
    return result != ERR ? result : map_basic_key(ev);
}

int wgetch(WINDOW* win)
{
    prepare_input_render(win);
    if (unget_count > 0) {
        return unget_buf[--unget_count];
    }

    struct tb_event ev;
    int result = poll_input_event(win, &ev);
    if (result != OK) {
        return result;
    }
    if (ev.type == TB_EVENT_RESIZE) {
        LINES = ev.h;
        COLS = ev.w;
        return KEY_RESIZE;
    }
    if (ev.type == TB_EVENT_MOUSE) {
        return handle_mouse_event(&ev);
    }
    if (ev.type == TB_EVENT_KEY) {
        return map_key_event(&ev);
    }
    return ERR;
}

mmask_t mousemask(mmask_t newmask, mmask_t* oldmask)
{
    if (oldmask) {
        *oldmask = ALL_MOUSE_EVENTS;
    }
    if (newmask == 0) {
        tb_set_input_mode(TB_INPUT_ESC);
    } else {
        tb_set_input_mode(TB_INPUT_ESC | TB_INPUT_MOUSE);
    }
    return newmask;
}

int mouseinterval(int erval)
{
    (void)erval;
    return 50;
}
int getmouse(MEVENT* event)
{
    if (!event) {
        return ERR;
    }
    *event = last_mouse_event;
    return OK;
}
bool wmouse_trafo(const WINDOW* win, int* pY, int* pX, bool to_screen)
{
    if (!win || !pY || !pX) {
        return false;
    }
    if (to_screen) {
        *pY += win->beg_y;
        *pX += win->beg_x;
        return true;
    }
    if (*pY >= win->beg_y && *pY < win->beg_y + win->max_y && *pX >= win->beg_x && *pX < win->beg_x + win->max_x) {
        *pY -= win->beg_y;
        *pX -= win->beg_x;
        return true;
    }
    return false;
}
bool wenclose(const WINDOW* win, int y, int x)
{
    if (!win) {
        return false;
    }
    return (y >= win->beg_y && y < win->beg_y + win->max_y && x >= win->beg_x && x < win->beg_x + win->max_x) != 0;
}