/* ZWZ.DOS.Enhanced.Core - what the frontend offers to game code (the game
 * profile's hooks). In the headless test runner these do nothing (status
 * text goes to stderr). GPL-3.0-or-later. */
#ifndef ZWZ_HOST_H
#define ZWZ_HOST_H
#include <stddef.h>
#include "config.h"

/* a short message in the title bar for a few seconds */
void host_status(const char *msg);
/* set key= in [section] of the ini file (kept on the next start) */
void host_ini_set(const char *section, const char *key, const char *value);
/* press (down = 1) or release a key of the emulated keyboard (XT scancode,
 * 0x100 + code for an extended key) */
void host_send_key(int xt, int down);
/* the settings as read from the ini file (the frontend's own copy) */
Config *host_config(void);
/* write the title bar again (after GameInfo.title would say something else) */
void host_title(void);
/* mouse buttons (bits 1 left, 2 right, 4 middle) the game profile holds,
 * on top of those of the mouse and the gamepad */
void host_mouse_buttons(int buttons);
/* 1 while a gamepad button set to 'layer' is held */
int host_pad_layer(void);
/* switch between the EGA and the VGA monitor of the CRT shader (Ctrl+F1),
 * saved in the ini file */
void host_toggle_monitor(void);
/* GameInfo.mouse_absolute: put the Windows pointer at this place of the
 * picture (0..1), e.g. after the game profile moved the game's pointer */
void host_warp_pointer(double fx, double fy);
/* the path of a file next to the program (where the ini file is) */
void host_path(const char *name, char *out, size_t n);
/* set key= in [section] of such a file (created when missing) */
void host_ini_set_file(const char *name, const char *section, const char *key, const char *value);

#endif
