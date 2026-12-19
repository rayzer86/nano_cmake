#ifndef NANO_COMPAT_CURSES_H
#define NANO_COMPAT_CURSES_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Se till att termbox2 körs med 24-bitars TrueColor och UTF-8 */
#define TB_OPT_ATTR_W 32
#include "termbox2.h"
#define wcwidth(wc) tb_wcwidth((uint32_t)(wc))

/* Grundläggande curses-typer */
typedef uint32_t chtype;
typedef uint64_t attr_t;

typedef struct {
    int beg_y, beg_x;
    int max_y, max_x;
    int cur_y, cur_x;
    uintattr_t fg;
    uintattr_t bg;
    attr_t attrs;
    bool keypad_enabled;
    bool nodelay_enabled;
} NANO_WIN;

#define WINDOW NANO_WIN
#define curscr stdscr

extern WINDOW* stdscr;
extern int LINES;
extern int COLS;
extern int COLORS;
extern int COLOR_PAIRS;

/* Returkoder */
#define ERR (-1)
#define OK (0)
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

/* Färgkonstanter */
enum {
    COLOR_BLACK = 0,
    COLOR_RED = 1,
    COLOR_GREEN = 2,
    COLOR_YELLOW = 3,
    COLOR_BLUE = 4,
    COLOR_MAGENTA = 5,
    COLOR_CYAN = 6,
    COLOR_WHITE = 7,
};
enum {
    A_NORMAL = 0U,
    /* chtype keeps the glyph in one byte; UTF-8 text is drawn through waddstr(). */
    A_CHARTEXT = 0x000000FFU,
    A_ATTRIBUTES = 0x7FFF0000U,
    A_BOLD = (1U << 26),
    A_UNDERLINE = (1U << 27),
    A_REVERSE = (1U << 28),
    A_BLINK = (1U << 29),
    A_DIM = (1U << 30),
    A_STANDOUT = A_REVERSE,
    A_ITALIC = (1U << 25),
};

/* Färgpar packas in i bit 16..31 av attr_t */
#define COLOR_PAIR(n) (((attr_t)(n) & 0x1FFU) << 16)
#define PAIR_NUMBER(a) ((int)(((a) >> 16) & 0x1FFU))
/* Curses tangentkonstanter som nano förväntar sig */
#define KEY_MIN 0x101
#define KEY_BREAK 0x101
#define KEY_DOWN 0x102
#define KEY_UP 0x103
#define KEY_LEFT 0x104
#define KEY_RIGHT 0x105
#define KEY_HOME 0x106
#define KEY_BACKSPACE 0x107
#define KEY_F0 0x108
#define KEY_F(n) (KEY_F0 + (n))
enum {
    KEY_DC = 0x14A,
    KEY_IC = 0x14B,
    KEY_EOL = 0x14F,
    KEY_SF = 0x150,
    KEY_SR = 0x151,
    KEY_NPAGE = 0x152,
    KEY_PPAGE = 0x153,
    KEY_ENTER = 0x157,
    KEY_A1 = 0x15C,
    KEY_A3 = 0x15D,
    KEY_B2 = 0x15E,
    KEY_C1 = 0x15F,
    KEY_C3 = 0x160,
    KEY_BTAB = 0x161,
    KEY_BEG = 0x162,
    KEY_CANCEL = 0x163,
    KEY_END = 0x168,
    KEY_SBEG = 0x17A,
    KEY_SCANCEL = 0x17B,
    KEY_SDC = 0x17F,
    KEY_SEND = 0x182,
    KEY_SHOME = 0x187,
    KEY_SIC = 0x188,
    KEY_SLEFT = 0x189,
    KEY_SNEXT = 0x18C,
    KEY_SRIGHT = 0x192,
    KEY_SSAVE = 0x194,
    KEY_SSUSPEND = 0x195,
    KEY_SUSPEND = 0x197,
    KEY_MOUSE = 0x199,
    KEY_RESIZE = 0x19A,
};

/* Mus-konstanter som nano använder i nano.c & winio.c */
#define BUTTON1_RELEASED 0x0001L
#define BUTTON1_PRESSED 0x0002L
#define BUTTON1_CLICKED 0x0004L
#define BUTTON1_DOUBLE_CLICKED 0x0008L
#define BUTTON1_TRIPLE_CLICKED 0x0010L
#define BUTTON4_PRESSED 0x10000L
#define BUTTON5_PRESSED 0x200000L
#define ALL_MOUSE_EVENTS 0x0FFFFFFFL
#define REPORT_MOUSE_POSITION 0x10000000L

typedef unsigned long mmask_t;

typedef struct {
    short id;
    int x, y, z;
    mmask_t bstate;
} MEVENT;

/* Initiering & Fönsterhantering */
WINDOW* initscr(void);
int endwin(void);
bool isendwin(void);
WINDOW* newwin(int nlines, int ncols, int begin_y, int begin_x);
int delwin(WINDOW* win);
int wrefresh(WINDOW* win);
int wnoutrefresh(WINDOW* win);
int doupdate(void);
int wredrawln(WINDOW* win, int beg_line, int num_lines);

/* Markör & Rensning */
int curs_set(int visibility);
int wmove(WINDOW* win, int y, int x);
int wclrtoeol(WINDOW* win);

/* Utskrift */
int waddch(WINDOW* win, chtype ch);
int mvwaddch(WINDOW* win, int y, int x, chtype ch);
int waddnstr(WINDOW* win, const char* str, int n);
int waddstr(WINDOW* win, const char* str);
int mvwaddnstr(WINDOW* win, int y, int x, const char* str, int n);
int mvwaddstr(WINDOW* win, int y, int x, const char* str);
int wprintw(WINDOW* win, const char* fmt, ...);
int mvwprintw(WINDOW* win, int y, int x, const char* fmt, ...);

/* Attribut & Färger */
bool has_colors(void);
int start_color(void);
int use_default_colors(void);
int init_pair(short pair, short f, short b);
int wattron(WINDOW* win, attr_t attrs);
int wattroff(WINDOW* win, attr_t attrs);
void compat_set_rgb_pair(short pair, uint32_t fg_rgb, bool fg_default, bool fg_is_rgb,
    uint32_t bg_rgb, bool bg_default, bool bg_is_rgb);

/* Terminal & Input */
int raw(void);
int nonl(void);
int noecho(void);
int keypad(WINDOW* win, bool bf);
int nodelay(WINDOW* win, bool bf);
int beep(void);
int napms(int ms);
int ungetch(int ch);
int wgetch(WINDOW* win);
void compat_handle_resize(void);
int halfdelay(int tenths);
int scrollok(WINDOW* win, bool bf);
int wscrl(WINDOW* win, int n);

/* Mus */
mmask_t mousemask(mmask_t newmask, mmask_t* oldmask);
int mouseinterval(int erval);
int getmouse(MEVENT* event);
bool wmouse_trafo(const WINDOW* win, int* pY, int* pX, bool to_screen);
bool wenclose(const WINDOW* win, int y, int x);

#endif
