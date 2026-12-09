#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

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

extern WINDOW *stdscr;
extern int LINES;
extern int COLS;
extern int COLORS;
extern int COLOR_PAIRS;

/* Returkoder */
#define ERR (-1)
#define OK (0)
#define NCURSES_MOUSE_VERSION 2
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

/* Färgkonstanter */
#define COLOR_BLACK 0
#define COLOR_RED 1
#define COLOR_GREEN 2
#define COLOR_YELLOW 3
#define COLOR_BLUE 4
#define COLOR_MAGENTA 5
#define COLOR_CYAN 6
#define COLOR_WHITE 7

/* Attribut-bitar (ligger i övre bitarna av attr_t) */
#define A_NORMAL 0U
#define A_CHARTEXT 0x001FFFFFU
#define A_ATTRIBUTES 0x7FE00000U
#define A_BOLD (1U << 26)
#define A_UNDERLINE (1U << 27)
#define A_REVERSE (1U << 28)
#define A_BLINK (1U << 29)
#define A_DIM (1U << 30)
#define A_STANDOUT A_REVERSE
#define A_ITALIC (1U << 25)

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
#define KEY_DL 0x148
#define KEY_IL 0x149
#define KEY_DC 0x14A
#define KEY_IC 0x14B
#define KEY_EIC 0x14C
#define KEY_CLEAR 0x14D
#define KEY_EOS 0x14E
#define KEY_EOL 0x14F
#define KEY_SF 0x150
#define KEY_SR 0x151
#define KEY_NPAGE 0x152
#define KEY_PPAGE 0x153
#define KEY_STAB 0x154
#define KEY_CTAB 0x155
#define KEY_CATAB 0x156
#define KEY_ENTER 0x157
#define KEY_PRINT 0x15A
#define KEY_LL 0x15B
#define KEY_A1 0x15C
#define KEY_A3 0x15D
#define KEY_B2 0x15E
#define KEY_C1 0x15F
#define KEY_C3 0x160
#define KEY_BTAB 0x161
#define KEY_BEG 0x162
#define KEY_CANCEL 0x163
#define KEY_CLOSE 0x164
#define KEY_COMMAND 0x165
#define KEY_COPY 0x166
#define KEY_CREATE 0x167
#define KEY_END 0x168
#define KEY_EXIT 0x169
#define KEY_FIND 0x16A
#define KEY_HELP 0x16B
#define KEY_MARK 0x16C
#define KEY_MESSAGE 0x16D
#define KEY_MOVE 0x16E
#define KEY_NEXT 0x16F
#define KEY_OPEN 0x170
#define KEY_OPTIONS 0x171
#define KEY_PREVIOUS 0x172
#define KEY_REDO 0x173
#define KEY_REFERENCE 0x174
#define KEY_REFRESH 0x175
#define KEY_REPLACE 0x176
#define KEY_RESTART 0x177
#define KEY_RESUME 0x178
#define KEY_SAVE 0x179
#define KEY_SBEG 0x17A
#define KEY_SCANCEL 0x17B
#define KEY_SCOMMAND 0x17C
#define KEY_SCOPY 0x17D
#define KEY_SCREATE 0x17E
#define KEY_SDC 0x17F
#define KEY_SDL 0x180
#define KEY_SELECT 0x181
#define KEY_SEND 0x182
#define KEY_SEOL 0x183
#define KEY_SEXIT 0x184
#define KEY_SFIND 0x185
#define KEY_SHELP 0x186
#define KEY_SHOME 0x187
#define KEY_SIC 0x188
#define KEY_SLEFT 0x189
#define KEY_SMESSAGE 0x18A
#define KEY_SMOVE 0x18B
#define KEY_SNEXT 0x18C
#define KEY_SOPTIONS 0x18D
#define KEY_SPREVIOUS 0x18E
#define KEY_SPRINT 0x18F
#define KEY_SREDO 0x190
#define KEY_SREPLACE 0x191
#define KEY_SRIGHT 0x192
#define KEY_SRSUME 0x193
#define KEY_SSAVE 0x194
#define KEY_SSUSPEND 0x195
#define KEY_SUNDO 0x196
#define KEY_SUSPEND 0x197
#define KEY_UNDO 0x198
#define KEY_MOUSE 0x199
#define KEY_RESIZE 0x19A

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
WINDOW *initscr(void);
int endwin(void);
bool isendwin(void);
WINDOW *newwin(int nlines, int ncols, int begin_y, int begin_x);
int delwin(WINDOW *win);
int wrefresh(WINDOW *win);
int wnoutrefresh(WINDOW *win);
int doupdate(void);
int refresh(void);
int wredrawln(WINDOW *win, int beg_line, int num_lines);
int clearok(WINDOW *win, bool bf);

/* Markör & Rensning */
int curs_set(int visibility);
int wmove(WINDOW *win, int y, int x);
int werase(WINDOW *win);
int wclear(WINDOW *win);
int wclrtoeol(WINDOW *win);
int wclrtobot(WINDOW *win);
void getyx_impl(WINDOW *win, int *y, int *x);
void getmaxyx_impl(WINDOW *win, int *y, int *x);
#define getyx(win, y, x) getyx_impl((win), &(y), &(x))
#define getmaxyx(win, y, x) getmaxyx_impl((win), &(y), &(x))

/* Utskrift */
int waddch(WINDOW *win, const chtype ch);
int mvwaddch(WINDOW *win, int y, int x, const chtype ch);
int waddnstr(WINDOW *win, const char *str, int n);
int waddstr(WINDOW *win, const char *str);
int mvwaddnstr(WINDOW *win, int y, int x, const char *str, int n);
int mvwaddstr(WINDOW *win, int y, int x, const char *str);
int wprintw(WINDOW *win, const char *fmt, ...);
int mvwprintw(WINDOW *win, int y, int x, const char *fmt, ...);

/* Attribut & Färger */
bool has_colors(void);
int start_color(void);
int use_default_colors(void);
int init_pair(short pair, short f, short b);
int pair_content(short pair, short *f, short *b);
int wattron(WINDOW *win, attr_t attrs);
int wattroff(WINDOW *win, attr_t attrs);
int wattrset(WINDOW *win, attr_t attrs);
int wbkgdset(WINDOW *win, chtype ch);
uint32_t compat_index_to_rgb(short idx);
void compat_set_rgb_pair(short pair, uint32_t fg_rgb, bool fg_default, uint32_t bg_rgb, bool bg_default);

/* Terminal & Input */
int raw(void);
int nonl(void);
int noecho(void);
int keypad(WINDOW *win, bool bf);
int nodelay(WINDOW *win, bool bf);
int typeahead(int fd);
int set_escdelay(int size);
int beep(void);
int napms(int ms);
int ungetch(int ch);
int wgetch(WINDOW *win);
void compat_handle_resize(void);
int cbreak(void);
int halfdelay(int tenths);
int scrollok(WINDOW *win, bool bf);
int wscrl(WINDOW *win, int n);

/* Mus */
mmask_t mousemask(mmask_t newmask, mmask_t *oldmask);
int mouseinterval(int erval);
int getmouse(MEVENT *event);
bool wmouse_trafo(const WINDOW *win, int *pY, int *pX, bool to_screen);
bool wenclose(const WINDOW *win, int y, int x);

/* Terminfo / ncurses-tillägg som inte behövs med termbox2 */
static inline char *tigetstr(const char *capname)
{
	(void)capname;
	return (char *)-1;
}
static inline char *tgetstr(const char *id, char **area)
{
	(void)id;
	(void)area;
	return NULL;
}

static inline int key_defined(const char *definition)
{
	(void)definition;
	return 0;
}
static inline int define_key(const char *definition, int keycode)
{
	(void)definition;
	(void)keycode;
	return OK;
}
