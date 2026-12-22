/* The core's players, without DOS: the OPL3 player with a MIDI file, a
 * module (libxmp) and an Ogg file (stb_vorbis). Prints a checksum of each
 * one's sound, or "none" when the engine or the file is not there.
 * players <file.mid> <file.mod> <file.ogg>. GPL-3.0-or-later. */
#include "oplmus.h"
#include "mod.h"
#include "pcm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv(const void *p, size_t n) {
    const uint8_t *b = p; uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
static uint8_t *slurp(const char *path, int *len) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n); if (fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(d); return NULL; }
    fclose(f); *len = (int)n; return d;
}
static int nonzero(const int32_t *a, int n) { for (int i = 0; i < n; i++) if (a[i]) return 1; return 0; }

int main(int argc, char **argv) {
    enum { RATE = 44100, N = RATE * 3 };
    static int16_t s16[N * 2]; static int32_t mix[N * 2];
    if (argc < 4) return 1;
    int len; uint8_t *mid = slurp(argv[1], &len);
    OplMusic *om = oplmus_open(RATE);
    if (mid && !oplmus_play(om, mid, len, 0)) {
        oplmus_render(om, s16, N);
        printf("oplmus %016llx (%.2f s)\n", (unsigned long long)fnv(s16, sizeof s16), oplmus_smf_seconds(mid, len));
    } else printf("oplmus none\n");
    oplmus_close(om);
    ModPlayer *mp = mod_open(RATE);
    memset(mix, 0, sizeof mix);
    if (mp && !mod_play(mp, argv[2], 70)) {
        int ml = 0, pat = 0, ms = 0;
        mod_info(argv[2], &ml, &pat, &ms);
        mod_render(mp, mix, N, 100);
        printf("mod %016llx (%d orders, %d patterns, %d ms, %s)\n", (unsigned long long)fnv(mix, sizeof mix), ml, pat, ms, nonzero(mix, N * 2) ? "heard" : "silent");
    } else printf("mod none\n");
    mod_close(mp);
    PcmSound s; PcmVoice v;
    memset(mix, 0, sizeof mix);
    if (!pcm_load_ogg(&s, argv[3])) {
        pcm_start(&v, &s, RATE, 0, 100);
        pcm_mix(&v, mix, N);
        printf("ogg %016llx (%d frames at %d Hz, %d ch)\n", (unsigned long long)fnv(mix, sizeof mix), s.frames, s.rate, s.ch);
        pcm_free(&s);
    } else printf("ogg none\n");
    return 0;
}
