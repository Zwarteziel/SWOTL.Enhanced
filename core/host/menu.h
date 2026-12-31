/* ZWZ.DOS.Enhanced.Core - the settings menu: a DOS text screen (80 x 25,
 * code page 437) over the game, with the settings of the ini file on tabs.
 * GPL-3.0-or-later.
 *
 * Every setting is one MenuItem. Those the core carries out itself (shader,
 * volume, dead zone ...) are in menu.c; a game has a table of its own
 * settings in its own repository (GameInfo.menu, ended by an empty item), so
 * a change in a game needs no change here. The menu takes the values, and
 * the defaults, from what the program writes in its ini file, and passes a
 * new value to the function that reads that file: a game that has ini_read
 * and ini_write needs only the table. */
#ifndef ZWZ_MENU_H
#define ZWZ_MENU_H
#include <stdio.h>
#include <stdint.h>

/* MenuItem.flags */
enum {
    MENU_RESTART = 1,    /* works after a restart: marked with * */
    MENU_BAR = 2,        /* a number of 0-100 shown with a bar */
    MENU_HIDE = 4,       /* in a game's table: leave out the core's item with this section and key */
    MENU_KEY = 8,        /* what a button does: choices, or a key pressed after Enter */
    MENU_AXIS = 16,      /* an axis of the joystick: a number, -1 = none, or the axis moved after Enter */
    MENU_PAGE = 32       /* opens a page of its own (key = the page) */
};

/* The pages behind the tab Input: the tabs of their items. */
#define MENU_PAD "Input/Controller"
#define MENU_LAYER "Input/Second layer"
#define MENU_STICK "Input/Joystick"

/* One setting. A game's item with the section and key of one of the core's
 * takes its place (another tab, other choices, another text). */
typedef struct MenuItem {
    const char *tab;       /* "Display", "Graphics", "Sound", "Input", "Gameplay", "System", or a tab of the game's own */
    const char *section;   /* in the ini file, e.g. "game" */
    const char *key;
    const char *label;     /* at most 22 characters: it is a heading on the right too */
    const char *choices;   /* "1=on|0=off": value in the ini file = text in the menu (at most 14 characters),
                            * in the order of the right arrow; NULL = a number */
    double min, max, step; /* a number */
    const char *unit;      /* after a number, e.g. "%", or NULL */
    int flags;             /* MENU_* */
    const char *help;      /* one or two sentences: ten lines of 22 characters */
    const char *after;     /* the key of the line to stand under, on the same tab; NULL = after those of the core */
} MenuItem;

#define MENU_ONOFF "0=off|1=on"

/* what this game and this PC have, for the core's own items (menu_has) */
enum { MENU_HAS_GL = 1, MENU_HAS_HIRES = 2 };

/* what the frontend passes on from keyboard, gamepad and stick */
enum { MENU_UP = 1, MENU_DOWN, MENU_LEFT, MENU_RIGHT, MENU_NEXT, MENU_FIRST, MENU_LAST,
       MENU_TAB, MENU_TAB_BACK, MENU_DEFAULT, MENU_CLEAR };

#define MENU_W 640
#define MENU_H 400

/* set: carry out a new value and keep it for the ini file */
void menu_init(void (*set)(const char *section, const char *key, const char *value));
/* items that this PC or game does not have stay out of sight */
void menu_has(int has);
/* the values (or, defaults = 1, the default values) from the text of an ini file */
void menu_values(FILE *f, int defaults);
/* the values at the start of the program, for "after a restart" */
void menu_started(void);
int menu_needs_restart(void);   /* 1 = a setting with MENU_RESTART differs from the start */
void menu_do(int what);
void menu_pad(int used);        /* 1 = the last line names the buttons of a gamepad */
/* the devices: name (NULL = not connected), and how many buttons and axes a
 * joystick has; list: the joysticks to choose from, as MenuItem.choices */
void menu_pad_device(const char *name);
void menu_stick_device(const char *name, int buttons, int axes, const char *list);
const char *menu_page(void);    /* MENU_PAD ..., or "" on a tab */
int menu_back(void);            /* leaves a page or stops waiting for a key; 0 = there was none: close the menu */
void menu_goto(const char *section, const char *key);   /* to this line of the open page */
/* waiting for a key (MENU_KEY) or an axis (MENU_AXIS) to be given to the
 * chosen line, or 0; menu_bind gives it, e.g. "ALT+P" or "3" */
int menu_waits(void);
void menu_bind(const char *value);
void menu_opened(void);         /* the menu opens: the notes (GameInfo.menu_note) are asked for again */
/* the mouse at x,y of the picture (0..639, 0..399): click 0 = moved, 1 = left button, 2 = right button; wheel in lines */
void menu_mouse(int x, int y, int click, int wheel);
/* draws the menu, 640 x 400 pixels 0xAABBGGRR, transparent where the game shows */
void menu_draw(uint32_t *rgba);

/* the menu's own settings, section [menu] */
void menu_ini_read(const char *key, const char *value);
void menu_ini_write(FILE *f);

int menu_hint(void);            /* the line at the start of the game about Ctrl+M: 1 = show it */
const uint8_t *menu_font(int ch);   /* 16 lines of a character, 8 x 16 */

/* for tests: the first item whose text does not fit, or NULL */
const char *menu_check(void);

#endif
