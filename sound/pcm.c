/* ZWZ.DOS.Enhanced.Core - recorded sound (from Shadow Sorcerer Enhanced's
 * Amiga music). GPL-3.0-or-later. */
#include "pcm.h"
#include <stdlib.h>
#include <string.h>
#ifdef CORE_OGG
#define STB_VORBIS_NO_PUSHDATA_API
#include "../third_party/stb_vorbis.c"
#endif

int pcm_load_ogg(PcmSound *s, const char *path) {
    memset(s, 0, sizeof *s);
#ifdef CORE_OGG
    int ch = 0, rate = 0; short *pcm = NULL;
    int frames = stb_vorbis_decode_filename(path, &ch, &rate, &pcm);
    if (frames <= 0 || !pcm || ch < 1 || ch > 2 || rate <= 0) { free(pcm); return -1; }
    s->pcm = pcm; s->frames = frames; s->ch = ch; s->rate = rate;
    return 0;
#else
    (void)path;
    return -1;
#endif
}
void pcm_free(PcmSound *s) { free(s->pcm); memset(s, 0, sizeof *s); }

void pcm_start(PcmVoice *v, const PcmSound *s, int out_rate, int loop, int volume) {
    v->s = s && s->pcm && s->frames > 0 ? s : NULL;
    v->pos = 0; v->loop = loop; v->volume = volume;
    v->step = v->s ? (double)s->rate / (out_rate > 0 ? out_rate : 44100) : 1.0;
}

void pcm_frame(PcmVoice *v, int *l, int *r) {
    const PcmSound *s = v->s;
    if (!s) return;
    int k = (int)v->pos;
    if (k >= s->frames) {
        if (!v->loop) { v->s = NULL; return; }
        v->pos -= s->frames; k = (int)v->pos;
    }
    const short *p = s->pcm;
    int ch = s->ch, k1 = k + 1 < s->frames ? k + 1 : k;
    double f = v->pos - k;
    int a0 = p[k * ch], a1 = p[k1 * ch];
    int b0 = ch == 2 ? p[k * ch + 1] : a0, b1 = ch == 2 ? p[k1 * ch + 1] : a1;
    *l += (int)((a0 + (a1 - a0) * f) * v->volume / 100);
    *r += (int)((b0 + (b1 - b0) * f) * v->volume / 100);
    v->pos += v->step;
}

void pcm_mix(PcmVoice *v, int32_t *mix, int n) {
    for (int i = 0; i < n && v->s; i++) {
        int l = 0, r = 0;
        pcm_frame(v, &l, &r);
        mix[i * 2] += l; mix[i * 2 + 1] += r;
    }
}
