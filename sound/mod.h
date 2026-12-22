/* ZWZ.DOS.Enhanced.Core - tracker modules (MOD, MED/OctaMED, S3M, XM, IT ...)
 * with libxmp, for music of a game's other versions (BloodNet's Amiga
 * music). Built in with CORE_SOUND="mod". GPL-3.0-or-later (libxmp: MIT). */
#ifndef ZWZ_MOD_H
#define ZWZ_MOD_H
#include <stdint.h>

typedef struct ModPlayer ModPlayer;

/* a player at the output rate; NULL when libxmp is not built in */
ModPlayer *mod_open(int rate);
void mod_close(ModPlayer *p);
/* load and start a module; 0 = playing. separation: stereo separation 0-100
 * (100 = hard left/right, as on an Amiga) */
int mod_play(ModPlayer *p, const char *path, int separation);
void mod_restart(ModPlayer *p);
void mod_stop(ModPlayer *p);
int mod_playing(const ModPlayer *p);
/* add n stereo frames to mix at gain_percent (until the module ends: it
 * plays once) */
void mod_render(ModPlayer *p, int32_t *mix, int n, int gain_percent);
/* what a file is, to recognise a module whatever it is called: 0 = a module,
 * with its order length, patterns and duration in ms; -1 = not a module */
int mod_info(const char *path, int *len, int *pat, int *ms);
#endif
