/* ZWZ.DOS.Enhanced.Core - OPL3 music: plays MIDI (a Standard MIDI file, or
 * messages as they come, as a synthesizer in place of an MT-32) on an
 * emulated OPL3 of its own with an instrument set made for it: stereo,
 * layered/detuned voices, 18 channels, plus a small stereo reverb. The
 * instruments follow the MT-32's program numbers and drum keys; a game can
 * replace them (oplmus_set_instrument / oplmus_set_drum). From Shadow
 * Sorcerer Enhanced, whose instruments are the default set.
 * GPL-3.0-or-later. */
#include "oplmus.h"
#include "midi.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- patches */
typedef OplmusPatch Patch;
typedef struct { uint8_t avekm, ksltl, ardr, slrr, wave; } Op;
#define SETOP(dst, src) memcpy(&(dst), &(src), sizeof(Op))

/* Our own instruments, designed for this player. Indexed by the MT-32
 * program number the sequence selects; unknown programs fall back to
 * P_DEFAULT. */
enum { P_DEFAULT = 128 };
static Patch patches[129];

static void def(int prog, Op m, Op c, int fb, int cnt, int tr, int layer, int det) {
    Patch *p = &patches[prog];
    SETOP(p->mod, m); SETOP(p->car, c);
    p->fbcnt = (uint8_t)((fb << 1) | cnt);
    p->transpose = (int8_t)tr; p->layer = (uint8_t)layer; p->detune = (int8_t)det;
}
#define OP(a, k, ad, sr, w) ((Op){a, k, ad, sr, w})

static void init_patches(void) {
    /* Voicing aims at a dark, heroic orchestral sound: modulators kept low
     * (few upper harmonics), heavy parts doubled an octave lower.
     * layer: 0 single voice, 1 detuned pair (L/R), 2 voice + octave below,
     * 3 detuned pair + octave below. */
    /* default: warm round lead */
    def(P_DEFAULT, OP(0x21,0x22,0x72,0x14,0), OP(0x21,0x00,0x73,0x15,0), 3,0, 0,1,5);
    /* 12 Pipe organ: additive 8' + 4', with a 16' below */
    def(12, OP(0x21,0x0C,0xF0,0x05,0), OP(0x22,0x10,0xF0,0x05,0), 1,1, 0,3,3);
    /* 24/25 Synth brass, voiced as a dark brass section */
    def(24, OP(0x21,0x1C,0x74,0x14,0), OP(0x21,0x00,0x73,0x15,0), 4,0, 0,3,6);
    def(25, OP(0x21,0x1E,0x64,0x14,0), OP(0x21,0x00,0x63,0x16,0), 4,0, 0,3,6);
    /* 26: brass section chords (single voice, for our own pieces) */
    def(26, OP(0x21,0x20,0x64,0x14,0), OP(0x21,0x00,0x63,0x16,0), 4,0, 0,0,0);
    /* 32 Fantasy: soft, dark bell pad */
    def(32, OP(0x23,0x26,0xC2,0x24,0), OP(0x21,0x00,0x73,0x25,0), 1,0, 0,1,5);
    /* 48 Strings: low section, slow bow */
    def(48, OP(0x61,0x22,0x52,0x13,0), OP(0x61,0x00,0x42,0x15,0), 3,0, 0,3,8);
    /* 49: string pad for chords (detuned pair, no octave) */
    def(49, OP(0x61,0x24,0x52,0x13,0), OP(0x61,0x00,0x42,0x15,0), 3,0, 0,1,7);
    /* 56: contrabass / low strings, single voice */
    def(56, OP(0x21,0x1E,0x73,0x14,0), OP(0x21,0x00,0x63,0x16,0), 3,0, 0,0,0);
    /* 53: dreamy voice: soft sine-like tone, slow swell, vibrato,
     * wide detuned pair */
    def(53, OP(0x61,0x2E,0x43,0x13,0), OP(0x61,0x00,0x33,0x14,0), 1,0, 0,1,9);
    /* 73: low wooden flute (alto flute): breathy onset, soft vibrato */
    def(73, OP(0x62,0x2A,0x86,0x15,0), OP(0x61,0x00,0x65,0x15,0), 6,0, 0,1,4);
    /* 38: dark, punchy FM pluck (driving ostinatos) */
    def(38, OP(0x01,0x16,0xF6,0x46,0), OP(0x01,0x00,0xF7,0x58,0), 5,0, 0,2,0);
    /* 61: bright brass lead (trumpets), for fast passages */
    def(61, OP(0x21,0x16,0xA5,0x15,0), OP(0x21,0x00,0x95,0x16,0), 5,0, 0,1,6);
    /* 51 Pizzicato, used as the bass line: round, deep pluck */
    def(51, OP(0x01,0x24,0xF5,0x36,0), OP(0x01,0x00,0xF4,0x35,0), 2,0, 0,2,0);
    /* 58 Harp: dark, long */
    def(58, OP(0x01,0x2A,0xF3,0x35,0), OP(0x01,0x00,0xF2,0x34,0), 1,0, 0,1,4);
    /* 75 Pan pipes: breathy, hollow */
    def(75, OP(0x62,0x30,0x76,0x16,0), OP(0x61,0x00,0x65,0x16,0), 6,0, 0,1,4);
    /* 76 Sax: dark reed */
    def(76, OP(0x21,0x20,0x75,0x15,0), OP(0x21,0x00,0x64,0x16,0), 4,0, 0,0,0);
    /* 83 English horn: nasal but soft */
    def(83, OP(0x22,0x24,0x75,0x15,0), OP(0x61,0x00,0x64,0x16,0), 3,0, 0,1,4);
    /* 92/93 French horns: big and round, octave below for weight */
    def(92, OP(0x21,0x22,0x63,0x16,0), OP(0x21,0x00,0x53,0x16,0), 3,0, 0,3,5);
    def(93, OP(0x21,0x24,0x63,0x16,0), OP(0x21,0x00,0x53,0x17,0), 3,0, 0,3,5);
    /* 112 Timpani: low boom, soft mallet */
    def(112, OP(0x00,0x18,0xF4,0x24,0), OP(0x00,0x00,0xF3,0x23,0), 1,0, 0,2,0);
    /* 117 Taiko: very deep hit */
    def(117, OP(0x00,0x14,0xF6,0x35,0), OP(0x00,0x00,0xF4,0x34,0), 2,0, -12,0,0);
    /* 122 Orchestra hit: dark brass stab with octave below */
    def(122, OP(0x21,0x16,0xF4,0x35,0), OP(0x21,0x00,0xF3,0x25,0), 5,0, 0,3,8);
    for (int i = 0; i < 128; i++)
        if (!patches[i].car.ardr) patches[i] = patches[P_DEFAULT];
}

/* drums: MIDI key -> patch with fixed pitch */
/* rbit != 0: played on the OPL rhythm section (real noise generator):
 * 0x08 snare, 0x01 hi-hat, 0x02 cymbal; rop is that operator's setting */
typedef struct { Patch p; uint8_t pan; /* 0 L 1 both 2 R */ uint8_t rbit; Op rop; } Drum;
#define RHYTHM_VOICE(v) ((v) >= 6 && (v) <= 8)
static Drum drums[128];
static int have_drums[128];

static void defd(int key, Op m, Op c, int fb, int cnt, int note, int pan) {
    Drum *d = &drums[key];
    SETOP(d->p.mod, m); SETOP(d->p.car, c); d->p.fbcnt = (uint8_t)((fb << 1) | cnt);
    d->p.fixnote = (uint8_t)note; d->pan = (uint8_t)pan;
    have_drums[key] = 1;
}

static void defr(int key, int rbit, Op op) {
    Drum *d = &drums[key];
    memset(d, 0, sizeof *d);
    d->rbit = (uint8_t)rbit; SETOP(d->rop, op);
    have_drums[key] = 1;
}

static void init_drums(void) {
    Op kick_m = OP(0x00,0x0B,0xF8,0x6A,0), kick_c = OP(0x00,0x00,0xF6,0x68,0);
    defd(35, kick_m, kick_c, 6,0, 30, 1);
    defd(36, kick_m, kick_c, 6,0, 33, 1);
    /* snare / field drum: additive, noise (modulator with full feedback)
     * plus a short low body tone, so it sounds like skin, not metal */
    Op sn_m = OP(0x0F,0x00,0xF6,0x66,0), sn_c = OP(0x00,0x00,0xF8,0x88,0);
    defd(37, OP(0x0F,0x0C,0xF9,0x99,0), OP(0x00,0x0C,0xF9,0xA9,0), 7,1, 60, 1);
    defd(38, sn_m, sn_c, 7,1, 50, 1);
    defd(39, sn_m, OP(0x00,0x08,0xF8,0x88,0), 7,1, 55, 2);
    defd(40, sn_m, sn_c, 7,1, 52, 1);
    Op hh_m = OP(0x0F,0x00,0xF8,0x58,0), hh_c = OP(0x0F,0x02,0xF8,0x58,0);
    defd(42, hh_m, hh_c, 7,0, 84, 2);
    defd(44, hh_m, hh_c, 7,0, 84, 2);
    defd(46, hh_m, OP(0x0F,0x0C,0xF7,0x86,0), 7,0, 84, 2);
    Op tom_m = OP(0x00,0x1A,0xF6,0x46,0), tom_c = OP(0x00,0x00,0xF5,0x45,0);
    static const int toms[][2] = {{41,40},{43,43},{45,47},{47,50},{48,53},{50,57}};
    for (int i = 0; i < 6; i++) defd(toms[i][0], tom_m, tom_c, 1,0, toms[i][1], i < 3 ? 0 : 2);
    Op cy_m = OP(0x0F,0x00,0xF2,0x03,0), cy_c = OP(0x0E,0x08,0xF2,0x24,0);
    defd(49, cy_m, cy_c, 7,0, 79, 0);
    defd(51, cy_m, OP(0x0E,0x10,0xF4,0x46,0), 7,0, 86, 2);
    defd(52, cy_m, cy_c, 7,0, 76, 2);
    defd(55, cy_m, cy_c, 7,0, 82, 0);
    defd(57, cy_m, cy_c, 7,0, 80, 2);
    defd(53, cy_m, OP(0x0E,0x10,0xF4,0x46,0), 7,0, 90, 2);
    /* snares, hi-hats and cymbals on the rhythm section's noise generator */
    defr(38, 0x08, OP(0x00,0x00,0xF7,0x67,0));
    defr(40, 0x08, OP(0x00,0x00,0xF8,0x78,0));
    defr(37, 0x08, OP(0x00,0x08,0xFA,0xAA,0));
    defr(39, 0x08, OP(0x00,0x02,0xF8,0x88,0));
    defr(42, 0x01, OP(0x00,0x00,0xF9,0x79,0));
    defr(44, 0x01, OP(0x00,0x00,0xF9,0x79,0));
    defr(46, 0x01, OP(0x00,0x00,0xF6,0x56,0));
    defr(49, 0x02, OP(0x00,0x00,0xF3,0x14,0));
    defr(57, 0x02, OP(0x00,0x00,0xF3,0x14,0));
    defr(51, 0x02, OP(0x00,0x04,0xF5,0x35,0));
    defr(52, 0x02, OP(0x00,0x00,0xF3,0x14,0));
    defr(55, 0x02, OP(0x00,0x02,0xF4,0x25,0));
    defr(53, 0x02, OP(0x00,0x04,0xF5,0x45,0));
    /* timbales / misc percussion: high toms */
    for (int k = 54; k <= 70; k++)
        if (!have_drums[k]) defd(k, tom_m, OP(0x00,0x04,0xF7,0x57,0), 1,0, k - 6, (k & 1) ? 0 : 2);
    /* the game's sound effects: rhythm keys above the drum kit, as the
     * MT-32 driver sends them (CM-32L effect sounds there) */
    defd(78, OP(0x0F,0x00,0xF6,0x56,0), OP(0x00,0x00,0xF5,0x56,0), 7,0, 40, 1);   /* hurt, death */
    defd(80, OP(0x0F,0x04,0xFA,0x9A,0), OP(0x01,0x00,0xF9,0x89,0), 7,0, 64, 1);   /* arrow hit */
    defd(86, OP(0x47,0x18,0xF3,0x34,0), OP(0x61,0x00,0x83,0x34,0), 2,0, 84, 1);   /* spell cast */
    defd(96, OP(0x2F,0x00,0x84,0x45,0), OP(0x00,0x00,0x75,0x45,0), 7,0, 48, 1);   /* fireball */
    defd(98, OP(0x01,0x20,0xFA,0xAA,0), OP(0x01,0x08,0xFA,0xAA,0), 1,0, 91, 1);   /* menu */
    defd(99, OP(0x0F,0x00,0xF3,0x23,0), OP(0x00,0x00,0xF3,0x23,0), 7,0, 28, 1);   /* explosion */
    for (int k = 27; k < 88; k++)
        if (!have_drums[k]) defd(k, sn_m, sn_c, 7,0, 60, 1);
}

/* ---------------------------------------------------------------- sequence */
typedef struct Ev { uint32_t tick; uint8_t st, d1, d2; uint32_t tempo; } Ev;

static int rd_vlq(const uint8_t *p, int len, int *i, uint32_t *out) {
    uint32_t v = 0;
    for (int n = 0; n < 4; n++) {
        if (*i >= len) return -1;
        uint8_t b = p[(*i)++];
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80)) { *out = v; return 0; }
    }
    return -1;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0]<<24 | p[1]<<16 | p[2]<<8 | p[3]; }

static int ev_cmp(const void *a, const void *b) {
    const Ev *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    /* note-offs first at equal ticks */
    int ox = (x->st & 0xF0) == 0x80 || ((x->st & 0xF0) == 0x90 && !x->d2);
    int oy = (y->st & 0xF0) == 0x80 || ((y->st & 0xF0) == 0x90 && !y->d2);
    return oy - ox;
}

static int parse_smf(OplMusic *m, const uint8_t *p, int len) {
    if (len < 14 || memcmp(p, "MThd", 4)) return -1;
    int ntrk = p[10] << 8 | p[11];
    m->tpb = p[12] << 8 | p[13];
    if (m->tpb <= 0 || (m->tpb & 0x8000)) return -1;
    int pos = 8 + (int)be32(p + 4);
    int cap = 1024, n = 0;
    Ev *ev = malloc(sizeof(Ev) * cap);
    for (int t = 0; t < ntrk && pos + 8 <= len; t++) {
        if (memcmp(p + pos, "MTrk", 4)) break;
        int tl = (int)be32(p + pos + 4), i = pos + 8, end = pos + 8 + tl;
        if (end > len) end = len;
        uint32_t tick = 0; uint8_t run = 0;
        while (i < end) {
            uint32_t dt;
            if (rd_vlq(p, end, &i, &dt)) break;
            tick += dt;
            uint8_t st = p[i];
            if (st & 0x80) i++; else st = run;
            if (st == 0xFF) {
                uint8_t type = p[i++]; uint32_t l;
                if (rd_vlq(p, end, &i, &l)) break;
                if (type == 0x51 && l == 3) {
                    if (n == cap) ev = realloc(ev, sizeof(Ev) * (cap *= 2));
                    ev[n++] = (Ev){tick, 0xFF, 0, 0, (uint32_t)(p[i]<<16 | p[i+1]<<8 | p[i+2])};
                }
                if (type == 0x2F) { i += l; break; }
                i += l; continue;
            }
            if (st == 0xF0 || st == 0xF7) { uint32_t l; if (rd_vlq(p, end, &i, &l)) break; i += l; continue; }
            run = st;
            int two = (st & 0xF0) != 0xC0 && (st & 0xF0) != 0xD0;
            uint8_t d1 = p[i++], d2 = two ? p[i++] : 0;
            if (n == cap) ev = realloc(ev, sizeof(Ev) * (cap *= 2));
            ev[n++] = (Ev){tick, st, d1, d2, 0};
        }
        pos = end;
    }
    qsort(ev, n, sizeof(Ev), ev_cmp);
    free(m->ev);
    m->ev = ev; m->nev = n;
    return 0;
}

/* ---------------------------------------------------------------- voices */
static const uint8_t opoff[9] = {0,1,2,8,9,10,16,17,18};

static void wr(OplMusic *m, int reg, int v) { OPL3_WriteReg(&m->chip, (uint16_t)reg, (uint8_t)v); }
static int chbase(int ch) { return ch < 9 ? 0 : 0x100; }

static void set_freq(OplMusic *m, int v, int keyon) {
    Voice *vo = &m->v[v];
    double note = vo->pitch + m->ch[vo->midich].bend * m->bend_range / 8192.0;
    double f = 440.0 * pow(2.0, (note - 69.0) / 12.0 + vo->cents / 1200.0);
    int block = 0; double fn = f * (1 << 20) / 49716.0;
    while (fn >= 1024.0 && block < 7) { fn /= 2; block++; }
    int fnum = (int)(fn + 0.5); if (fnum > 1023) fnum = 1023;
    int c = v % 9, b = chbase(v);
    wr(m, b + 0xA0 + c, fnum & 0xFF);
    wr(m, b + 0xB0 + c, (keyon ? 0x20 : 0) | block << 2 | fnum >> 8);
}

static void set_level(OplMusic *m, int v) {
    Voice *vo = &m->v[v];
    const Patch *p = &vo->patch;
    double amp = vo->gain * (vo->vel / 127.0) * (m->ch[vo->midich].vol / 127.0) * (m->ch[vo->midich].expr / 127.0);
    /* a layered note sounds as one voice per side */
    int att = amp <= 0.001 ? 63 : (int)(-40.0 * log10(amp) / 0.75 + 0.5);
    int c = v % 9, b = chbase(v);
    int tl = (p->car.ksltl & 0x3F) + att; if (tl > 63) tl = 63;
    wr(m, b + 0x43 + opoff[c], (p->car.ksltl & 0xC0) | tl);
    if (p->fbcnt & 1) { /* additive: modulator is audible too */
        int tm = (p->mod.ksltl & 0x3F) + att; if (tm > 63) tm = 63;
        wr(m, b + 0x40 + opoff[c], (p->mod.ksltl & 0xC0) | tm);
    }
}

static void load_patch(OplMusic *m, int v, const Patch *p, int panbits) {
    int c = v % 9, b = chbase(v), o = opoff[c];
    wr(m, b + 0x20 + o, p->mod.avekm); wr(m, b + 0x23 + o, p->car.avekm);
    wr(m, b + 0x40 + o, p->mod.ksltl); wr(m, b + 0x43 + o, p->car.ksltl);
    wr(m, b + 0x60 + o, p->mod.ardr);  wr(m, b + 0x63 + o, p->car.ardr);
    wr(m, b + 0x80 + o, p->mod.slrr);  wr(m, b + 0x83 + o, p->car.slrr);
    wr(m, b + 0xE0 + o, p->mod.wave);  wr(m, b + 0xE3 + o, p->car.wave);
    wr(m, b + 0xC0 + c, panbits | (p->fbcnt & 0x0F));
}

static void voice_off(OplMusic *m, int v) {
    Voice *vo = &m->v[v];
    if (!vo->on) return;
    vo->on = 0; vo->released = m->clock++;
    int c = v % 9, b = chbase(v);
    set_freq(m, v, 0);
    (void)c; (void)b;
}

static int alloc_voice(OplMusic *m) {
    int best = -1; uint32_t bt = UINT32_MAX;
    for (int v = 0; v < OPLMUS_VOICES; v++)
        if (!RHYTHM_VOICE(v) && !m->v[v].on && m->v[v].released < bt) { bt = m->v[v].released; best = v; }
    if (best >= 0) return best;
    /* steal the oldest layer voice, else the oldest voice */
    for (int pass = 0; pass < 2 && best < 0; pass++)
        for (int v = 0; v < OPLMUS_VOICES; v++)
            if (!RHYTHM_VOICE(v) && (pass || m->v[v].layer) && m->v[v].started < bt) { bt = m->v[v].started; best = v; }
#ifdef STEALDBG
    { extern int steals; steals++; }
#endif
    voice_off(m, best);
    return best;
}

static int free_voices(OplMusic *m) {
    int n = 0;
    for (int v = 0; v < OPLMUS_VOICES; v++) n += !RHYTHM_VOICE(v) && !m->v[v].on;
    return n;
}

static int pan_bits(int pan) {
    /* MIDI pan 0..127 (0 = left); OPL3 can only route each channel to L, R or both */
    if (pan < 40) return 0x10;
    if (pan > 88) return 0x20;
    return 0x30;
}

static void start_voice(OplMusic *m, int ch, int key, int vel, const Patch *p, double pitch,
                        int cents, int panbits, int layer, float gain) {
    int v = alloc_voice(m);
    Voice *vo = &m->v[v];
    vo->gain = gain;
    vo->on = 1; vo->midich = (uint8_t)ch; vo->key = (uint8_t)key; vo->vel = (uint8_t)vel;
    vo->patch = *p; vo->pitch = pitch; vo->cents = cents; vo->layer = (uint8_t)layer;
    vo->started = m->clock++;
    load_patch(m, v, p, panbits);
    set_level(m, v);
    set_freq(m, v, 0);
    set_freq(m, v, 1);
}

static void note_on(OplMusic *m, int ch, int key, int vel) {
    MidiCh *mc = &m->ch[ch];
    if (ch == 9) {
        if (!have_drums[key]) return;
        const Drum *d = &drums[key];
        if (d->rbit) {
            static const uint8_t rop_off[16] = {[0x08] = 0x14, [0x01] = 0x11, [0x02] = 0x15};
            int o = rop_off[d->rbit];
            double amp = (vel / 127.0) * (mc->vol / 127.0) * (mc->expr / 127.0);
            int att = amp <= 0.001 ? 63 : (int)(-40.0 * log10(amp) / 0.75 + 0.5);
            int tl = (d->rop.ksltl & 0x3F) + att; if (tl > 63) tl = 63;
            wr(m, 0x20 + o, d->rop.avekm); wr(m, 0x40 + o, (d->rop.ksltl & 0xC0) | tl);
            wr(m, 0x60 + o, d->rop.ardr); wr(m, 0x80 + o, d->rop.slrr); wr(m, 0xE0 + o, d->rop.wave);
            m->rhythm &= ~d->rbit; wr(m, 0xBD, 0x20 | m->rhythm);
            m->rhythm |= d->rbit;  wr(m, 0xBD, 0x20 | m->rhythm);
            return;
        }
        int pb = d->pan == 0 ? 0x10 : d->pan == 2 ? 0x20 : 0x30;
        start_voice(m, ch, key, vel, &d->p, d->p.fixnote, 0, pb, 0, 1.0f);
        return;
    }
    const Patch *p = &patches[mc->prog < 128 ? mc->prog : P_DEFAULT];
    double pitch = key + p->transpose;
    int pb = pan_bits(mc->pan), fv = free_voices(m);
    int pair = (p->layer & 1) && fv >= 4, sub = (p->layer & 2) && fv >= (pair ? 5 : 3);
    if (pair) {
        /* two voices, detuned against each other, one per side, with the
         * MIDI pan deciding the balance */
        start_voice(m, ch, key, vel, p, pitch, -p->detune, pb == 0x20 ? 0x30 : 0x10, 1, 1.0f);
        start_voice(m, ch, key, vel, p, pitch, p->detune, pb == 0x10 ? 0x30 : 0x20, 1, 1.0f);
    } else {
        start_voice(m, ch, key, vel, p, pitch, 0, pb, 0, 1.0f);
    }
    /* the same note an octave lower, softer, in the middle: weight */
    if (sub && pitch >= 36) start_voice(m, ch, key, vel, p, pitch - 12, 0, 0x30, 1, 0.5f);
}

static void note_off(OplMusic *m, int ch, int key) {
    for (int v = 0; v < OPLMUS_VOICES; v++)
        if (m->v[v].on && m->v[v].midich == ch && m->v[v].key == key) voice_off(m, v);
}

static void do_event(OplMusic *m, const Ev *e) {
    if (e->st == 0xFF) { m->tempo = e->tempo; return; }
    if (m->ext) {
        uint8_t msg[3] = {e->st, e->d1, e->d2};
        int t = e->st & 0xF0, n = t == 0xC0 || t == 0xD0 ? 2 : 3;
        m->ext(m->ext_ctx, msg, n);
        return;
    }
    int ch = e->st & 0x0F;
    MidiCh *mc = &m->ch[ch];
    switch (e->st & 0xF0) {
    case 0x80: note_off(m, ch, e->d1); break;
    case 0x90: if (e->d2) note_on(m, ch, e->d1, e->d2); else note_off(m, ch, e->d1); break;
    case 0xB0:
        if (e->d1 == 7 || e->d1 == 11) {
            if (e->d1 == 7) mc->vol = e->d2; else mc->expr = e->d2;
            for (int v = 0; v < OPLMUS_VOICES; v++)
                if (m->v[v].on && m->v[v].midich == ch) set_level(m, v);
        } else if (e->d1 == 10) mc->pan = e->d2;
        else if (e->d1 == 123 || e->d1 == 120)
            for (int v = 0; v < OPLMUS_VOICES; v++) if (m->v[v].midich == ch) voice_off(m, v);
        break;
    case 0xC0: mc->prog = e->d1; break;
    case 0xE0:
        mc->bend = ((e->d2 << 7) | e->d1) - 8192;
        for (int v = 0; v < OPLMUS_VOICES; v++)
            if (m->v[v].on && m->v[v].midich == ch) set_freq(m, v, 1);
        break;
    }
}

/* ---------------------------------------------------------------- reverb */
/* small Schroeder/Freeverb-style stereo reverb */
static const int comb_len[4] = {1116, 1188, 1277, 1356}, ap_len[2] = {556, 441};

static void reverb_init(Reverb *r, int rate) {
    double s = rate / 44100.0;
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < 4; i++) {
            r->cl[c][i] = (int)((comb_len[i] + c * 23) * s);
            r->comb[c][i] = calloc(r->cl[c][i], sizeof(float));
            r->ci[c][i] = 0; r->lp[c][i] = 0;
        }
        for (int i = 0; i < 2; i++) {
            r->al[c][i] = (int)((ap_len[i] + c * 23) * s);
            r->ap[c][i] = calloc(r->al[c][i], sizeof(float));
            r->ai[c][i] = 0;
        }
    }
}
static void reverb_free(Reverb *r) {
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < 4; i++) free(r->comb[c][i]);
        for (int i = 0; i < 2; i++) free(r->ap[c][i]);
    }
}
static float reverb_tick(Reverb *r, int c, float in) {
    float out = 0;
    for (int i = 0; i < 4; i++) {
        float *buf = r->comb[c][i]; int *ix = &r->ci[c][i];
        float y = buf[*ix];
        r->lp[c][i] = y * 0.55f + r->lp[c][i] * 0.45f;
        buf[*ix] = in + r->lp[c][i] * 0.84f;
        if (++*ix >= r->cl[c][i]) *ix = 0;
        out += y;
    }
    for (int i = 0; i < 2; i++) {
        float *buf = r->ap[c][i]; int *ix = &r->ai[c][i];
        float b = buf[*ix];
        buf[*ix] = out + b * 0.5f;
        out = b - out;
        if (++*ix >= r->al[c][i]) *ix = 0;
    }
    return out * 0.25f;
}

/* ---------------------------------------------------------------- API */
static int inited;

static void chip_init(OplMusic *m);
OplMusic *oplmus_open(int rate) {
    if (!inited) { init_patches(); init_drums(); inited = 1; }
    OplMusic *m = calloc(1, sizeof *m);
    m->rate = rate;
    m->bend_range = 12; /* MT-32 default bender range */
    m->reverb_mix = 0.28f;
    m->fade = 1.0f;
    m->gain = 2.0f;
    m->tilt_k = 1.0f - expf(-2.0f * 3.14159265f * 4500.0f / rate);
    reverb_init(&m->rev, rate);
    chip_init(m);
    return m;
}

/* a clean chip, voices and reverb: nothing of the last piece rings on into the next */
static void chip_init(OplMusic *m) {
    OPL3_Reset(&m->chip, (uint32_t)m->rate);
    memset(m->v, 0, sizeof m->v);
    m->rhythm = 0;
    m->tilt[0] = m->tilt[1] = 0;
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < 4; i++) { memset(m->rev.comb[c][i], 0, sizeof(float) * (size_t)m->rev.cl[c][i]); m->rev.lp[c][i] = 0; }
        for (int i = 0; i < 2; i++) memset(m->rev.ap[c][i], 0, sizeof(float) * (size_t)m->rev.al[c][i]);
    }
    wr(m, 0x105, 1);   /* OPL3 mode */
    wr(m, 0x104, 0);   /* all 2-op */
    wr(m, 0x01, 0x20); /* waveform select (OPL2 compat bit) */
    /* rhythm section on channels 6-8 of the first bank: its noise makes
     * snares and cymbals sound like skin and metal instead of a beep */
    wr(m, 0xBD, 0x20);
    for (int c = 6; c <= 8; c++) wr(m, 0xC0 + c, 0x30);
    wr(m, 0xA7, 0x58); wr(m, 0xB7, 0x0D); /* snare / hi-hat tone */
    wr(m, 0xA8, 0x01); wr(m, 0xB8, 0x15); /* cymbal tone */
}

void oplmus_close(OplMusic *m) {
    if (!m) return;
    reverb_free(&m->rev);
    free(m->ev);
    free(m);
}

int oplmus_play(OplMusic *m, const uint8_t *smf, int len, int loop) {
    oplmus_stop(m);
    if (!m->ext) chip_init(m);
    if (parse_smf(m, smf, len)) return -1;
    for (int c = 0; c < 16; c++)
        m->ch[c] = (MidiCh){.prog = 0, .vol = 100, .expr = 127, .pan = 64, .bend = 0};
    m->tempo = 500000; m->pos = 0; m->tick = 0; m->tickfrac = 0;
    m->loop = loop; m->playing = 1;
    m->fade = 1.0f; m->fade_step = 0;
    return 0;
}

void oplmus_live(OplMusic *m) {
    for (int c = 0; c < 16; c++)
        m->ch[c] = (MidiCh){.prog = 0, .vol = 100, .expr = 127, .pan = 64, .bend = 0};
    m->playing = 0;
}

void oplmus_midi(OplMusic *m, const uint8_t *msg, int len) {
    if (len < 2 || msg[0] < 0x80 || msg[0] >= 0xF0) return;
    Ev e = {0, msg[0], msg[1], len > 2 ? msg[2] : 0, 0};
    do_event(m, &e);
}

void oplmus_fade(OplMusic *m, double seconds) {
    if (!m->playing) return;
    m->fade_step = seconds > 0 ? (float)(1.0 / (seconds * m->rate)) : 1.0f;
}

void oplmus_stop(OplMusic *m) {
    m->fade_step = 0;
    if (m->ext && m->playing)
        for (int c = 0; c < 16; c++) {   /* all notes off, sustain off */
            uint8_t a[3] = {(uint8_t)(0xB0 | c), 123, 0}, b[3] = {(uint8_t)(0xB0 | c), 64, 0};
            m->ext(m->ext_ctx, a, 3); m->ext(m->ext_ctx, b, 3);
        }
    for (int v = 0; v < OPLMUS_VOICES; v++) voice_off(m, v);
    m->playing = 0;
}

int oplmus_playing(const OplMusic *m) { return m->playing; }
float oplmus_level(const OplMusic *m) { return m->playing ? (m->fade > 0 ? m->fade : 0) : 0; }

void oplmus_render(OplMusic *m, int16_t *out, int n) {
    int16_t buf[2 * 256];
    while (n > 0) {
        /* advance the sequencer in 1 ms-ish steps */
        int chunk = n < 64 ? n : 64;
        if (m->playing) {
            double ticks_per_sample = m->tpb * 1e6 / (m->tempo * (double)m->rate);
            m->tickfrac += ticks_per_sample * chunk;
            while (m->tickfrac >= 1.0) { m->tick++; m->tickfrac -= 1.0; }
            while (m->pos < m->nev && m->ev[m->pos].tick <= m->tick) do_event(m, &m->ev[m->pos++]);
            if (m->pos >= m->nev) {
                if (m->loop) { m->pos = 0; m->tick = 0; m->tickfrac = 0; }
                else m->playing = 0;
            }
        }
        if (m->ext) memset(buf, 0, sizeof buf);
        else OPL3_GenerateStream(&m->chip, buf, (uint32_t)chunk);
        for (int i = 0; i < chunk && !m->ext; i++) {
            for (int c = 0; c < 2; c++) {
                float dry = buf[2 * i + c];
                /* gentle low-pass: take the edge off the FM top end */
                m->tilt[c] += (dry - m->tilt[c]) * m->tilt_k;
                dry = m->tilt[c];
                float wet = reverb_tick(&m->rev, c, dry);
                float o = m->fade * (dry * (1.0f - m->reverb_mix * 0.5f) + wet * m->reverb_mix * 2.0f) * m->gain;
                if (o > 32767) o = 32767;
                if (o < -32768) o = -32768;
                out[2 * i + c] = (int16_t)o;
            }
        }
        if (m->fade_step > 0) {
            m->fade -= m->fade_step * chunk;
            if (m->fade <= 0) oplmus_stop(m);
        }
        if (m->ext) memset(out, 0, sizeof(int16_t) * 2 * (size_t)chunk);
        out += 2 * chunk; n -= chunk;
    }
}

double oplmus_smf_seconds(const uint8_t *smf, int len) {
    OplMusic tmp; memset(&tmp, 0, sizeof tmp);
    if (parse_smf(&tmp, smf, len) || !tmp.nev) { free(tmp.ev); return 0; }
    double us = 0; uint32_t tempo = 500000, last = 0;
    for (int i = 0; i < tmp.nev; i++) {
        us += (double)(tmp.ev[i].tick - last) * tempo / tmp.tpb; last = tmp.ev[i].tick;
        if (tmp.ev[i].st == 0xFF) tempo = tmp.ev[i].tempo;
    }
    free(tmp.ev);
    return us / 1e6;
}

/* ---------------------------------------------------------------- instruments */
void oplmus_set_instrument(int prog, const OplmusPatch *p) {
    if (!inited) { init_patches(); init_drums(); inited = 1; }
    if (prog >= 0 && prog < 128 && p) patches[prog] = *p;
}
void oplmus_set_drum(int key, const OplmusPatch *p, int pan) {
    if (!inited) { init_patches(); init_drums(); inited = 1; }
    if (key < 0 || key > 127 || !p) return;
    memset(&drums[key], 0, sizeof drums[key]);
    drums[key].p = *p; drums[key].pan = (uint8_t)pan; have_drums[key] = 1;
}

/* ---------------------------------------------------------------- as a MIDI synthesizer */
static void os_msg(void *ctx, const uint8_t *msg, int len, double t_us) { (void)t_us; oplmus_midi((OplMusic *)ctx, msg, len); }
static void os_render(void *ctx, int32_t *mix, int n, int vol) {
    OplMusic *m = ctx;
    int16_t buf[2 * 256];
    while (n > 0) {
        int k = n > 256 ? 256 : n;
        int was = m->playing; m->playing = 0;   /* live: no sequence of its own */
        oplmus_render(m, buf, k);
        m->playing = was;
        for (int i = 0; i < k * 2; i++) mix[i] += buf[i] * vol / 100;
        mix += k * 2; n -= k;
    }
}
static void os_close(void *ctx) { oplmus_close((OplMusic *)ctx); }
Synth *oplmus_open_synth(int rate) {
    static const SynthGame g = {os_msg, os_render, os_close};
    OplMusic *m = oplmus_open(rate);
    oplmus_live(m);
    return synth_open_game(&g, m, "OPL3 music (our own instruments)", rate);
}
