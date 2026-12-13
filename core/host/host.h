/* ZWZ.DOS.Enhanced.Core - what the frontend offers to game code (the game
 * profile's hooks). In the headless test runner these do nothing (status
 * text goes to stderr). GPL-3.0-or-later. */
#ifndef ZWZ_HOST_H
#define ZWZ_HOST_H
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

#endif
