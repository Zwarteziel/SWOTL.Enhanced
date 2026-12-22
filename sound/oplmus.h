/* ZWZ.DOS.Enhanced.Core - OPL3 music player for MIDI, with instruments of
 * its own (from Shadow Sorcerer Enhanced). GPL-3.0-or-later. */
#ifndef ZWZ_OPLMUS_H
#define ZWZ_OPLMUS_H
#include <stdint.h>
#include "../third_party/opl3.h"

#define OPLMUS_VOICES 18

typedef struct {
    uint8_t avekm, ksltl, ardr, slrr, wave;
} OplmusOp;

typedef struct { uint8_t prog, vol, expr, pan; int bend; } MidiCh;

typedef struct {
    struct { uint8_t avekm, ksltl, ardr, slrr, wave; } mod, car;
    uint8_t fbcnt; int8_t transpose; uint8_t layer; int8_t detune; uint8_t fixnote;
} OplmusPatch;

typedef struct {
    uint8_t on, midich, key, vel, layer;
    double pitch; int cents; float gain;
    uint32_t started, released;
    OplmusPatch patch;
} Voice;

typedef struct {
    float *comb[2][4]; int cl[2][4], ci[2][4]; float lp[2][4];
    float *ap[2][2]; int al[2][2], ai[2][2];
} Reverb;

typedef struct OplMusic {
    opl3_chip chip;
    int rate, tpb;
    uint32_t tempo, tick; double tickfrac;
    struct Ev *ev; int nev, pos;
    int loop, playing, bend_range;
    float reverb_mix, gain, tilt_k, tilt[2];
    float fade, fade_step;
    uint32_t clock;
    uint8_t rhythm;
    MidiCh ch[16];
    Voice v[OPLMUS_VOICES];
    Reverb rev;
    /* set: the MIDI messages go here (an MT-32) instead of to the OPL3 */
    void (*ext)(void *ctx, const uint8_t *msg, int len);
    void *ext_ctx;
} OplMusic;

OplMusic *oplmus_open(int rate);
void oplmus_close(OplMusic *m);
int oplmus_play(OplMusic *m, const uint8_t *smf, int len, int loop);
void oplmus_stop(OplMusic *m);
/* live use: MIDI messages as they come (a synth in place of an MT-32) */
void oplmus_live(OplMusic *m);
void oplmus_midi(OplMusic *m, const uint8_t *msg, int len);
/* fade the playing sequence out over 'seconds', then stop */
void oplmus_fade(OplMusic *m, double seconds);
int oplmus_playing(const OplMusic *m);
/* the fade level now, 0..1 (for an outside synth) */
float oplmus_level(const OplMusic *m);
void oplmus_render(OplMusic *m, int16_t *out, int n);
/* length of a Standard MIDI file in seconds */
double oplmus_smf_seconds(const uint8_t *smf, int len);
/* replace an instrument (MT-32 program number 0-127) or a drum (MIDI key on
 * channel 10, at the patch's fixnote; pan 0 left, 1 both, 2 right) */
void oplmus_set_instrument(int prog, const OplmusPatch *p);
void oplmus_set_drum(int key, const OplmusPatch *p, int pan);
/* the player as a MIDI synthesizer (sound/midi.h, SYNTH_GAME): the MPU-401's
 * MIDI played live on our instruments */
struct Synth;
struct Synth *oplmus_open_synth(int rate);
#endif
