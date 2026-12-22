/* ZWZ.DOS.Enhanced.Core - recorded sound: Ogg Vorbis files (stb_vorbis)
 * decoded into memory and played at the output rate, once or looping, for
 * music and effects of a game's other versions (Shadow Sorcerer's Amiga
 * music and samples). Ogg needs CORE_SOUND="ogg"; raw 16-bit samples work
 * without it. GPL-3.0-or-later (stb_vorbis: public domain). */
#ifndef ZWZ_PCM_H
#define ZWZ_PCM_H
#include <stdint.h>

typedef struct {
    short *pcm;          /* interleaved, ch channels */
    int frames, ch, rate;
} PcmSound;

/* 0 = decoded (free with pcm_free); -1 = cannot be read, or no Ogg support */
int pcm_load_ogg(PcmSound *s, const char *path);
void pcm_free(PcmSound *s);

/* a voice playing one sound */
typedef struct {
    const PcmSound *s;
    double pos, step;    /* in frames of the sound */
    int loop, volume;    /* volume in percent */
} PcmVoice;

void pcm_start(PcmVoice *v, const PcmSound *s, int out_rate, int loop, int volume);
static inline int pcm_active(const PcmVoice *v) { return v->s != 0; }
/* the next output frame added to l/r (linear interpolation); ends the voice
 * at the end of a sound that does not loop */
void pcm_frame(PcmVoice *v, int *l, int *r);
/* n frames added to an int32 stereo mix */
void pcm_mix(PcmVoice *v, int32_t *mix, int n);
#endif
