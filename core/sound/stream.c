/* ZWZ.DOS.Enhanced.Core - recorded music streamed from a file (see
 * stream.h). GPL-3.0-or-later. */
#include "stream.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef CORE_MP3
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO_WIDE
#include "../third_party/dr_mp3.h"

#define HEAD_S   1.0          /* the start, kept decoded: the loop jumps there */
#define WIN      32768        /* frames decoded ahead / behind */
#define SEARCH_S 0.025        /* the loop point is refined within +-25 ms */
#define MATCH    2048         /* frames compared for that */

struct StreamPlayer {
    int rate, loaded, playing;
    drmp3 mp3;
    int ch, src_rate;
    short *head; int64_t head_n;           /* frames 0 .. head_n-1, interleaved stereo */
    short win[WIN * 2]; int64_t win_base; int win_n;   /* frames win_base .. +win_n-1 */
    int eof; int64_t file_end;             /* the last frame + 1, once known */
    int64_t start;                         /* where the sound starts */
    int64_t loop_nom, loop_end;            /* the loop's nominal / refined end; 0 = whole file */
    double pos, step;                      /* playback position in source frames */
};

static int read_frames(StreamPlayer *p, short *dst, int n) {
    if (p->ch == 2) return (int)drmp3_read_pcm_frames_s16(&p->mp3, (drmp3_uint64)n, dst);
    static short mono[4096];
    int got = 0;
    while (got < n) {
        int k = n - got > 4096 ? 4096 : n - got;
        int r = (int)drmp3_read_pcm_frames_s16(&p->mp3, (drmp3_uint64)k, mono);
        for (int i = 0; i < r; i++) dst[(got + i) * 2] = dst[(got + i) * 2 + 1] = mono[i];
        got += r;
        if (r < k) break;
    }
    return got;
}

/* the decoder at frame f (just after the head): the window starts empty there */
static void decoder_to(StreamPlayer *p, int64_t f) {
    drmp3_seek_to_pcm_frame(&p->mp3, (drmp3_uint64)f);
    p->win_base = f; p->win_n = 0; p->eof = 0;
}

/* frames up to 'upto' (exclusive) decoded into the window, keeping 'keep' */
static void fill(StreamPlayer *p, int64_t upto, int64_t keep) {
    while (!p->eof && p->win_base + p->win_n < upto) {
        if (p->win_n == WIN) {   /* drop what is no longer needed */
            int64_t drop = keep - p->win_base;
            if (drop > WIN / 2) drop = WIN / 2;
            if (drop <= 0) return;
            memmove(p->win, p->win + drop * 2, (size_t)(p->win_n - drop) * 2 * sizeof(short));
            p->win_base += drop; p->win_n -= (int)drop;
        }
        int want = WIN - p->win_n; if (want > 4096) want = 4096;
        int got = read_frames(p, p->win + p->win_n * 2, want);
        p->win_n += got;
        if (got < want) { p->eof = 1; p->file_end = p->win_base + p->win_n; }
    }
}

/* the loop's end: where the recording best matches its start */
static void refine(StreamPlayer *p) {
    int64_t r = (int64_t)(SEARCH_S * p->src_rate);
    int64_t lo = p->loop_nom - r, hi = p->loop_nom + r;
    if (lo - p->win_base < 0 || hi + MATCH > p->win_base + p->win_n || p->start + MATCH > p->head_n) { p->loop_end = p->loop_nom; return; }
    double best = -1; int64_t bk = p->loop_nom;
    const short *h = p->head + p->start * 2;
    for (int64_t k = lo; k <= hi; k++) {
        const short *w = p->win + (k - p->win_base) * 2;
        double xy = 0, xx = 0, yy = 0;
        for (int j = 0; j < MATCH * 2; j += 2) {
            double x = h[j] + h[j + 1], y = w[j] + w[j + 1];
            xy += x * y; xx += x * x; yy += y * y;
        }
        double c = xy / sqrt(xx * yy + 1);
        if (c > best) { best = c; bk = k; }
    }
    p->loop_end = bk;
}

static int frame_at(StreamPlayer *p, int64_t i, int *l, int *r) {
    if (i < p->head_n) { *l = p->head[i * 2]; *r = p->head[i * 2 + 1]; return 1; }
    fill(p, i + 1, (int64_t)p->pos - 4);
    if (i < p->win_base || i >= p->win_base + p->win_n) return 0;
    *l = p->win[(i - p->win_base) * 2]; *r = p->win[(i - p->win_base) * 2 + 1];
    return 1;
}

StreamPlayer *stream_open(int rate) { StreamPlayer *p = calloc(1, sizeof *p); p->rate = rate; return p; }
void stream_close(StreamPlayer *p) { if (p) { stream_stop(p); free(p); } }
void stream_stop(StreamPlayer *p) {
    if (!p) return;
    if (p->loaded) { drmp3_uninit(&p->mp3); free(p->head); p->head = NULL; p->loaded = 0; }
    p->playing = 0;
}
int stream_test(const char *path) {
    drmp3 m;
    if (!drmp3_init_file(&m, path, NULL)) return -1;
    short t[1152 * 2]; int ok = drmp3_read_pcm_frames_s16(&m, 1152, t) > 0;
    drmp3_uninit(&m);
    return ok ? 0 : -1;
}
int stream_play(StreamPlayer *p, const char *path, int loop_ms) {
    if (!p) return -1;
    stream_stop(p);
    if (!drmp3_init_file(&p->mp3, path, NULL)) return -1;
    p->ch = (int)p->mp3.channels; p->src_rate = (int)p->mp3.sampleRate;
    if (p->ch < 1 || p->ch > 2 || p->src_rate <= 0) { drmp3_uninit(&p->mp3); return -1; }
    p->loaded = 1;
    /* the head: the first second (more if the sound starts late) */
    int64_t cap = (int64_t)(p->src_rate * (HEAD_S + 10));
    p->head = malloc((size_t)cap * 2 * sizeof(short));
    p->head_n = 0; p->start = -1; p->eof = 0; p->file_end = 0;
    while (p->head_n < cap) {
        int want = 4096; if (p->head_n + want > cap) want = (int)(cap - p->head_n);
        int got = read_frames(p, p->head + p->head_n * 2, want);
        if (p->start < 0)
            for (int i = 0; i < got; i++)
                if (abs(p->head[(p->head_n + i) * 2]) > 300 || abs(p->head[(p->head_n + i) * 2 + 1]) > 300) { p->start = p->head_n + i; break; }
        p->head_n += got;
        if (got < want) { p->eof = 1; p->file_end = p->head_n; break; }
        if (p->start >= 0 && p->head_n >= p->start + (int64_t)(p->src_rate * HEAD_S)) break;
    }
    if (p->start < 0) p->start = 0;
    p->win_base = p->head_n; p->win_n = 0;
    p->loop_nom = loop_ms > 0 ? p->start + (int64_t)loop_ms * p->src_rate / 1000 : 0;
    p->loop_end = 0;
    p->pos = 0; p->step = (double)p->src_rate / (p->rate > 0 ? p->rate : 44100);
    p->playing = 1;
    return 0;
}
void stream_restart(StreamPlayer *p) {
    if (!p || !p->loaded) return;
    p->pos = 0; p->playing = 1;
    if (!(p->win_base == p->head_n && p->win_n > 0)) decoder_to(p, p->head_n);
}
int stream_playing(const StreamPlayer *p) { return p && p->playing; }
void stream_render(StreamPlayer *p, int32_t *mix, int n, int gain) {
    if (!p || !p->playing) return;
    for (int i = 0; i < n; i++) {
        /* the loop: refined once the recording around its end is decoded */
        if (p->loop_nom && !p->loop_end) {
            int64_t need = p->loop_nom + (int64_t)(SEARCH_S * p->src_rate) + MATCH;
            if (p->pos + (double)p->src_rate * 0.5 > (double)p->loop_nom) {   /* close to it: decode there */
                fill(p, need, (int64_t)p->pos - 4);
                if (p->win_base + p->win_n >= need || p->eof) {
                    if (p->eof && p->file_end < need) p->loop_nom = 0;   /* the recording is shorter: whole file */
                    else refine(p);
                }
            }
        }
        if (p->loop_end && p->pos >= (double)p->loop_end) {
            p->pos = (double)p->start + (p->pos - (double)p->loop_end);
            decoder_to(p, p->head_n);
        }
        int64_t k = (int64_t)p->pos;
        double f = p->pos - (double)k;
        int l0, r0, l1, r1;
        if (!frame_at(p, k, &l0, &r0)) {   /* the end of the file: again from the beginning */
            p->pos = 0; decoder_to(p, p->head_n);
            if (!frame_at(p, 0, &l0, &r0)) { p->playing = 0; return; }
            k = 0; f = 0;
        }
        if (!frame_at(p, k + 1, &l1, &r1)) { l1 = l0; r1 = r0; }
        mix[i * 2]     += (int32_t)((l0 + (l1 - l0) * f) * gain / 100);
        mix[i * 2 + 1] += (int32_t)((r0 + (r1 - r0) * f) * gain / 100);
        p->pos += p->step;
    }
}
#else
StreamPlayer *stream_open(int rate) { (void)rate; return NULL; }
void stream_close(StreamPlayer *p) { (void)p; }
int stream_play(StreamPlayer *p, const char *path, int loop_ms) { (void)p; (void)path; (void)loop_ms; return -1; }
void stream_restart(StreamPlayer *p) { (void)p; }
void stream_stop(StreamPlayer *p) { (void)p; }
int stream_playing(const StreamPlayer *p) { (void)p; return 0; }
void stream_render(StreamPlayer *p, int32_t *mix, int n, int gain) { (void)p; (void)mix; (void)n; (void)gain; }
int stream_test(const char *path) { (void)path; return -1; }
#endif
