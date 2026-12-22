/* ZWZ.DOS.Enhanced.Core - recorded music streamed from a file (MP3, with
 * dr_mp3), for recordings of a game's other versions (BloodNet's Amiga
 * soundtrack). Decoded while it plays (a few minutes of music need no
 * memory), at the output rate, repeated: a recording that holds a song more
 * than once (or once and a fade-out) loops at a given length, refined to the
 * sample where the music matches its start, so the repeat is seamless.
 * Built in with CORE_SOUND="mp3". GPL-3.0-or-later (dr_mp3: public domain
 * or MIT-0). */
#ifndef ZWZ_STREAM_H
#define ZWZ_STREAM_H
#include <stdint.h>

typedef struct StreamPlayer StreamPlayer;

/* a player at the output rate; NULL when MP3 is not built in */
StreamPlayer *stream_open(int rate);
void stream_close(StreamPlayer *p);
/* start a file from its beginning; 0 = playing. loop_ms: the length of the
 * song in the recording, from where its sound starts (0 = the whole file
 * repeats) */
int stream_play(StreamPlayer *p, const char *path, int loop_ms);
void stream_restart(StreamPlayer *p);   /* from the beginning again */
void stream_stop(StreamPlayer *p);      /* closes the file */
int stream_playing(const StreamPlayer *p);
/* add n stereo frames to mix at gain_percent */
void stream_render(StreamPlayer *p, int32_t *mix, int n, int gain_percent);
/* 0 = a file the player can play */
int stream_test(const char *path);
#endif
