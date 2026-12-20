/* ZWZ.DOS.Enhanced.Core - tracker modules with libxmp (from BloodNet
 * Enhanced's Amiga music). GPL-3.0-or-later. */
#include "mod.h"
#include <stdlib.h>
#include <string.h>
#ifdef CORE_MOD
#include <xmp.h>
#endif

struct ModPlayer {
    int rate, loaded, playing;
#ifdef CORE_MOD
    xmp_context x;
#endif
};

#ifdef CORE_MOD
ModPlayer *mod_open(int rate) {
    ModPlayer *p = calloc(1, sizeof *p);
    p->rate = rate;
    p->x = xmp_create_context();
    return p;
}
void mod_close(ModPlayer *p) {
    if (!p) return;
    mod_stop(p);
    xmp_free_context(p->x);
    free(p);
}
void mod_stop(ModPlayer *p) {
    if (!p) return;
    if (p->loaded) { xmp_end_player(p->x); xmp_release_module(p->x); p->loaded = 0; }
    p->playing = 0;
}
int mod_play(ModPlayer *p, const char *path, int separation) {
    if (!p) return -1;
    mod_stop(p);
    if (xmp_load_module(p->x, path) != 0) return -1;
    if (xmp_start_player(p->x, p->rate, 0) != 0) { xmp_release_module(p->x); return -1; }
    xmp_set_player(p->x, XMP_PLAYER_INTERP, XMP_INTERP_SPLINE);
    xmp_set_player(p->x, XMP_PLAYER_MIX, separation < 0 ? 0 : separation > 100 ? 100 : separation);
    p->loaded = 1; p->playing = 1;
    return 0;
}
void mod_restart(ModPlayer *p) { if (p && p->loaded) { xmp_restart_module(p->x); p->playing = 1; } }
int mod_playing(const ModPlayer *p) { return p && p->playing; }
void mod_render(ModPlayer *p, int32_t *mix, int n, int gain) {
    if (!p || !p->playing) return;
    static short buf[8192 * 2];
    while (n > 0) {
        int k = n > 8192 ? 8192 : n;
        if (xmp_play_buffer(p->x, buf, k * 4, 0) != 0) { p->playing = 0; return; }
        for (int i = 0; i < k * 2; i++) mix[i] += buf[i] * gain / 100;
        mix += k * 2; n -= k;
    }
}
int mod_info(const char *path, int *len, int *pat, int *ms) {
    if (xmp_test_module(path, NULL) != 0) return -1;
    xmp_context x = xmp_create_context();
    if (xmp_load_module(x, path) != 0) { xmp_free_context(x); return -1; }
    struct xmp_module_info mi; xmp_get_module_info(x, &mi);
    if (len) *len = mi.mod->len;
    if (pat) *pat = mi.mod->pat;
    if (ms) *ms = mi.seq_data[0].duration;
    xmp_release_module(x);
    xmp_free_context(x);
    return 0;
}
#else
ModPlayer *mod_open(int rate) { (void)rate; return NULL; }
void mod_close(ModPlayer *p) { (void)p; }
int mod_play(ModPlayer *p, const char *path, int separation) { (void)p; (void)path; (void)separation; return -1; }
void mod_restart(ModPlayer *p) { (void)p; }
void mod_stop(ModPlayer *p) { (void)p; }
int mod_playing(const ModPlayer *p) { (void)p; return 0; }
void mod_render(ModPlayer *p, int32_t *mix, int n, int gain) { (void)p; (void)mix; (void)n; (void)gain; }
int mod_info(const char *path, int *len, int *pat, int *ms) { (void)path; (void)len; (void)pat; (void)ms; return -1; }
#endif
