/* Game profile for the sound hardware test: a Sound Blaster Pro at 220h
 * (IRQ 7, DMA 1), an MPU-401, the OPL3's second bank, and the MIDI on the
 * OPL3 player (SNDTEST_SYNTH=opl, the default), Munt (mt32:<ROM folder>)
 * or Nuked-SC55 (sc55:<ROM folder>). GPL-3.0-or-later. */
#include "game.h"
#include "machine.h"
#include "oplmus.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void dos_setup(Machine *m) {
    machine_enable_sb(m, 0x220, 7, 1);
    machine_enable_mpu(m);
    machine_enable_opl3(m);
}
static void start(Machine *m, Config *c) {
    (void)c;
    const char *s = getenv("SNDTEST_SYNTH") ? getenv("SNDTEST_SYNTH") : "opl";
    char err[256] = "";
    Synth *syn = NULL;
    int rate = m->audio_rate > 0 ? (int)m->audio_rate : 44100;
    if (!strncmp(s, "mt32:", 5)) syn = synth_open(SYNTH_MT32EMU, s + 5, rate, 0, err, sizeof err);
    else if (!strncmp(s, "sc55:", 5)) syn = synth_open(SYNTH_SC55, s + 5, rate, 0, err, sizeof err);
    else syn = oplmus_open_synth(rate);
    if (!syn) fprintf(stderr, "synth: %s\n", err);
    else fprintf(stderr, "synth: %s\n", synth_name(syn));
    machine_set_synth(m, syn);
}
const GameInfo GAME = {
    .name = "Sound test", .short_name = "sndtest",
    .exe = {"SNDTEST.COM", NULL},
    .dos_setup = dos_setup, .start = start,
    .mcb_first = 0x00C0, .env_paras = -1,
};
