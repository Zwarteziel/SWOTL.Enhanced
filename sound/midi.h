/* ZWZ.DOS.Enhanced.Core - where a game's MIDI music goes: an emulated MT-32
 * or CM-32L (Munt), an emulated Sound Canvas (Nuked-SC55), a real MIDI port
 * (Windows, e.g. a Roland UM-ONE to a real MT-32 or Sound Canvas), or a
 * synthesizer of the game's own (for instance the OPL3 player of
 * sound/oplmus.c, or modules that follow the music). From BloodNet and
 * Shadow Sorcerer Enhanced. GPL-3.0-or-later.
 *
 * Munt and Nuked-SC55 are built in only when the game asks for them in
 * core.sh (CORE_SOUND="mt32 sc55"); without them synth_open says so. */
#ifndef ZWZ_MIDI_H
#define ZWZ_MIDI_H
#include <stdint.h>

enum { SYNTH_NONE = 0, SYNTH_MT32EMU, SYNTH_SC55, SYNTH_PORT, SYNTH_GAME };

typedef struct Synth Synth;

/* a synthesizer of the game's own (SYNTH_GAME): msg and render as below;
 * close frees ctx (may be NULL) */
typedef struct {
    void (*msg)(void *ctx, const uint8_t *msg, int len, double t_us);
    void (*render)(void *ctx, int32_t *mix, int n, int volume_percent);
    void (*close)(void *ctx);
} SynthGame;

/* emulated MT-32: 0 = CM-32L ROMs when present (the LAPC-I most games were
 * written for), 1 = MT-32 ROMs when present */
void synth_set_mt32_model(int mt32);
/* emulated Sound Canvas: cut-off of the analog output filter (first order),
 * like the real unit and DOSBox Staging's default; 0 = off. Default 11000.
 * Set before synth_open. */
void synth_set_sc55_filter(int hz);
/* emulated Sound Canvas: the preferred ROM set when several are found
 * ("SC-55-v1.21", "SC-55mk2-v1.01" ...: DOSBox Staging's folder names) */
void synth_set_sc55_model(const char *model);
/* Opens a synthesizer. For SYNTH_MT32EMU and SYNTH_SC55 'arg' is the ROM
 * folder (the ROMs are recognised by their content: any file names, also in
 * its subfolders; sound/roms.h finds such a folder), for SYNTH_PORT (part of) the MIDI port's name. rev0: wait after
 * SysEx messages, for a real MT-32 of the first generation. NULL on failure,
 * with the reason in err. */
Synth *synth_open(int kind, const char *arg, int rate, int rev0, char *err, int errlen);
/* SYNTH_GAME: the game's own synthesizer, called with ctx */
Synth *synth_open_game(const SynthGame *g, void *ctx, const char *name, int rate);
void synth_close(Synth *s);
int synth_kind(const Synth *s);
const char *synth_name(const Synth *s);
void *synth_game_ctx(const Synth *s);
/* a complete MIDI message (short message or SysEx F0..F7), at emulated time t_us */
void synth_msg(Synth *s, const uint8_t *msg, int len, double t_us);
/* emulated synths: add n stereo frames at the output rate to mix */
void synth_render(Synth *s, int32_t *mix, int n, int volume_percent);
/* real ports: the emulated clock now corresponds to the wall clock now */
void synth_sync_clock(Synth *s, double t_us);
/* all notes off (when the program ends) */
void synth_silence(Synth *s, double t_us);
/* MIDI output ports of the system, for the log ("" if none) */
void synth_list_ports(char *out, int outsz);

#endif
