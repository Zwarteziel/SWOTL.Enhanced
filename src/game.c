/* SWOTL Enhanced - game profile for ZWZ.DOS.Enhanced.Core (see core/game.h).
 * GPL-3.0-or-later.
 *
 * Secret Weapons of the Luftwaffe (Lucasfilm Games, 1991), the 1991 release
 * and the later one in LucasArts Air Combat Classics. Command line:
 * SWOTL <graphics> <sound> <detail> <joystick> <advanced> <...> <colours>,
 * e.g. SWOTL V A 5 Y N Y 16: V = VGA, A = AdLib (S = Sound Blaster,
 * I = PC speaker, N = none), ground detail 1-5, joystick Y/N, advanced flight controls Y/N. */
#include <string.h>
#include <stdlib.h>
#include "game.h"
#include "machine.h"
#include "hires.h"
#include "light.h"
#include "host.h"
#include "sprites.h"
#include "icon.inc"

static void defaults(Config *c) { c->detail = 5; c->advanced = 0; }

/* SWOTL has two sets of pictures of each aircraft (AC/P51B.PAC and the half
 * size P51BS.PAC). The large ones only fit in expanded memory; without it the
 * game quietly draws near aircraft from the small ones, enlarged up to twice. */
static int ems = 1;
static void dos_setup(Machine *m) { if (ems) machine_enable_ems(m); }

static void ini_write(FILE *f, const Config *c) {
    fprintf(f,
        "; Ground detail 1-5\n"
        "detail=%d\n"
        "; Advanced flight controls: 0 or 1. The rudder (F5-F9, gamepad LB/RB or\n"
        "; lt/rt=RUDDER) only works with 1.\n"
        "advanced=%d\n"
        "; Expanded memory (EMS) for the game: 1 (default) or 0. With it the game loads\n"
        "; its large pictures of the aircraft, with twice the detail close by. Without\n"
        "; it, it only has room for the small ones, as on a PC with 640 KB\n"
        "ems=%d\n"
        "; Aircraft, smoke and explosions in the high-resolution 3D view (hires): 0 = as\n"
        "; the game draws them, 1 = at the high resolution, 2 = also with smooth edges\n"
        "; (default)\n"
        "hires_aircraft=%d\n"
        "; Time of day in the high-resolution 3D view (hires): 1 = the light follows the\n"
        "; clock of the mission, with dawn, day, dusk and night, a glow round the sun and\n"
        "; haze in the distance; 0 = the game's own colours at any hour (default).\n"
        "; Ctrl+T switches it. It only changes what you see\n"
        "time_of_day=%d\n",
        c->detail, c->advanced, ems, hires_aircraft, light_mode);
}

static int ini_read(Config *c, const char *k, const char *v) {
    if (!strcmp(k, "detail")) { c->detail = atoi(v); return 1; }
    if (!strcmp(k, "advanced")) { c->advanced = atoi(v); return 1; }
    if (!strcmp(k, "hires_aircraft")) { int n = atoi(v); hires_aircraft = n < 0 ? 0 : n > 2 ? 2 : n; return 1; }
    if (!strcmp(k, "time_of_day")) { light_mode = atoi(v) != 0; return 1; }
    if (!strcmp(k, "ems")) { ems = atoi(v) != 0; return 1; }
    return 0;
}

/* Ctrl+T: the light follows the mission clock, on / off */
static int key(Machine *m, int sdl, int down, int repeat, int mods) {
    if (sdl != 23 || !(mods & 0xC0) || (mods & 0x303)) return 0;   /* SDL_SCANCODE_T; SDL_KMOD_CTRL without Shift or Alt */
    if (!down || repeat) return 1;
    light_mode = !light_mode;
    host_ini_set("game", "time_of_day", light_mode ? "1" : "0");
    host_status(!light_mode ? "Time of day: off (the game's own colours)" :
                m->hires ? "Time of day: the light follows the mission clock" :
                "Time of day: on, shows in the high-resolution view (Ctrl+F4)");
    return 1;
}

static void build_args(const Config *c, int joy, char *out, size_t n) {
    int det = c->detail < 1 ? 1 : (c->detail > 5 ? 5 : c->detail);
    /* sound: A = AdLib, S = Sound Blaster (its FM part only), I = PC speaker
     * (sound effects, no music), N = none */
    char snd = c->sound == 2 ? 'S' : c->sound == 3 ? 'I' : c->sound ? 'A' : 'N';
    snprintf(out, n, "V %c %d %c %c Y 16", snd, det, joy ? 'Y' : 'N', c->advanced ? 'Y' : 'N');
}

/* SWOTL only has rudder keys, and only with advanced flight controls:
 * F5 hard left, F6 partial left, F9 centre, F7 partial right, F8 hard right. */
static int advanced(const Config *c) {
    if (c->args[0]) {   /* args= given: its fifth word */
        char t[5][16];
        int n = sscanf(c->args, "%15s %15s %15s %15s %15s", t[0], t[1], t[2], t[3], t[4]);
        return n >= 5 && (t[4][0] == 'Y' || t[4][0] == 'y');
    }
    return c->advanced;
}
static const char *key_note(const Config *c, int sc, int in_3d) {
    if (in_3d && sc >= 0x3F && sc <= 0x43 && !advanced(c)) return "Rudder needs advanced=1 in swotl-enhanced.ini";
    return NULL;
}

/* The VGA driver's frame-present routine (RTSVGA.OVL), whose calls the core
 * counts as frames (cpu.watch_lin, machine_in_3d): push bp; mov bp,sp;
 * push ds; mov cs:[xxxx],ds; mov word cs:[xxxx],0; push si; push di; cld.
 * The xxxx offsets differ between releases (1991: 330C/330E; Air Combat
 * Classics: 35DC/35DE). */
static const uint8_t present_sig[] = {0x55, 0x8B, 0xEC, 0x1E, 0x2E, 0x8C, 0x1E, 0x00, 0x00, 0x2E, 0xC7, 0x06, 0x00, 0x00, 0x00, 0x00, 0x56, 0x57, 0xFC};
static const uint8_t present_any[sizeof present_sig] = {0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0};

static int sig_match(const uint8_t *p, const uint8_t *sig, const uint8_t *any, size_t n) {
    for (size_t i = 0; i < n; i++) if (!any[i] && p[i] != sig[i]) return 0;
    return 1;
}

static void scan(Machine *m) {
    uint32_t w = m->cpu.watch_lin;
    if (w && sig_match(m->mem + w, present_sig, present_any, sizeof present_sig)) return;
    m->cpu.watch_lin = 0;
    for (uint32_t a = 0x500; a < 0xA0000 - sizeof present_sig; a++)
        if (m->mem[a] == 0x55 && sig_match(m->mem + a, present_sig, present_any, sizeof present_sig)) { m->cpu.watch_lin = a; break; }
}

/* SWOTL keeps the throttle of each engine as a word at DS:6BC0 + plane*8 +
 * engine*2 (the high byte counts in steps of 8 per key press, 0-255), and the
 * player's plane number at DS:BA22 (in the 1991 release 6B78 and B8D6). The
 * code that clears the throttles at the start of a flight, at the same place
 * in both releases, identifies the release and the code segment; the data
 * segment is the one the game runs with in that code. */
static int throttle(Machine *m) {
    static const struct { uint8_t sig[17]; uint16_t thr, plane; } rel[2] = {
        {{0xC7, 0x87, 0xC0, 0x6B, 0x00, 0x00, 0x8B, 0xDE, 0xD1, 0xE3, 0xD1, 0xE3, 0xC6, 0x81, 0xF8, 0x80, 0x00}, 0x6BC0, 0xBA22},
        {{0xC7, 0x87, 0x78, 0x6B, 0x00, 0x00, 0x8B, 0xDE, 0xD1, 0xE3, 0xD1, 0xE3, 0xC6, 0x81, 0xB2, 0x80, 0x00}, 0x6B78, 0xB8D6},
    };
    static uint16_t thr_cs, thr_ds;
    static int r;
    static double thr_scan_us;
    if (!machine_in_3d(m)) return -1;
    if (thr_cs && memcmp(m->mem + ((uint32_t)thr_cs << 4) + 0xD95A, rel[r].sig, sizeof rel[r].sig)) thr_cs = thr_ds = 0;
    if (!thr_cs) {
        if (m->time_us - thr_scan_us < 2e6 && thr_scan_us > 0) return -1;
        thr_scan_us = m->time_us;
        for (uint32_t seg = 0x100; seg < 0x9000 && !thr_cs; seg++)
            for (int i = 0; i < 2; i++)
                if (!memcmp(m->mem + (seg << 4) + 0xD95A, rel[i].sig, sizeof rel[i].sig)) { thr_cs = (uint16_t)seg; r = i; break; }
        if (!thr_cs) return -1;
    }
    if (m->cpu.s[CS] == thr_cs && m->cpu.s[DS] == m->cpu.s[SS]) thr_ds = m->cpu.s[DS]; /* DGROUP */
    if (!thr_ds) return -1;
    uint32_t ds = (uint32_t)thr_ds << 4;
    unsigned plane = m->mem[ds + rel[r].plane] | m->mem[ds + rel[r].plane + 1] << 8;
    if (plane >= 64) return -1;
    return m->mem[ds + rel[r].thr + 1 + plane * 8];
}

/* the high-resolution 3D view (hires.c) on the core's GameView hooks */
static void *v_create(void) { return hires_create(); }
static void v_destroy(void *v) { hires_destroy(v); }
static int v_scan(void *v, Machine *m, int in_3d) { return hires_scan(v, m, in_3d); }
static void v_detach(void *v, Machine *m) { hires_detach(v, m); }
static void v_present(void *v, Machine *m, CPU *c) { hires_present(v, m, c); }
static void v_present_done(void *v, Machine *m, CPU *c) { hires_present_done(v, m, c); }
static void v_breakpoint(void *v, Machine *m, CPU *c) { hires_breakpoint(v, m, c); }
static void v_data_write(void *v, Machine *m, CPU *c, uint32_t a) { hires_data_write(v, m, c, a); }
static int v_compose(void *v, Machine *m, int n, uint32_t *out) { return hires_compose(v, m, n, out); }
static void v_debug(void *v, Machine *m, FILE *out) { hires_debug(v, m, out); }
static const char *v_state(void *v) { return hires_state(v); }

static const GameView swotl_view = {
    v_create, v_destroy, v_scan, v_detach, v_present, v_present_done,
    v_breakpoint, v_data_write, v_compose, v_debug, v_state,
};

const GameInfo GAME = {
    .name = "SWOTL Enhanced",
    .short_name = "swotl",
    .icon = icon_px,
    .icon_size = icon_px_size,
    .exe = {"SWOTL.EXE", NULL},
    .files_hint = " and the FE, AC, CP, FX and MIS folders",
    .original = "Secret Weapons of the Luftwaffe (1991)",
    .ega_monitor = 0,
    .args_example = "V A 5 Y N Y 16",
    .defaults = defaults,
    .ini_write = ini_write,
    .ini_read = ini_read,
    .build_args = build_args,
    .dos_setup = dos_setup,
    .key_note = key_note,
    .key = key,
    .joy_autocal = 1,
    .scan = scan,
    .default_mips = 60,   /* 60 frames per second at detail 5 (40: not a quarter of the time) */
    .mips_before = 40, .mips_since = "0.2.32",
    .mips_help = "; Emulated CPU speed in million instructions per second (Ctrl+F11 / Ctrl+F12\n"
                 "; adjust it and save it here). About 20 is a fast 486. Higher gives a\n"
                 "; smoother 3D view, not a faster game. The speed is lowered automatically\n"
                 "; when your PC cannot keep up. Default: 60, enough for 60 frames per second\n"
                 "; at detail=5\n",
    .default_fps = 60,
    .fps_by_clock = 1,
    .fps_help = "; Frames per second in the flight view. SWOTL moves by the clock: the frame\n"
                "; rate does not change the speed of the game, only how evenly the picture\n"
                "; moves. Without it the game draws as many frames as the CPU allows (about\n"
                "; 90 at mips=40), and a 60 Hz monitor then shows one or two of them per\n"
                "; refresh by turns: the picture moves by uneven steps. 60 (default) gives\n"
                "; one frame per refresh on a 60 Hz monitor, two on 120 Hz. 0 = as many as\n"
                "; the CPU allows\n",
    .throttle = throttle,
    .view = &swotl_view,
    .view_help = "; hires (experimental): draw the 3D view (ground, roads, buildings,\n"
                 "; aircraft) at a\n"
                 "; higher resolution: 0 = off, 2, 3 or 4 = 640x400, 960x600 or 1280x800.\n"
                 "; The cockpit stays as the game draws it. For the\n"
                 "; release of 1991 and the later one (Air Combat Classics). With the CRT shader\n"
                 "; the picture goes through it as 400 lines, like the game on a VGA monitor.\n"
                 "; Ctrl+F4 switches between off and 4.\n",
    .dots_help = "; Ground dots (an addition, not in the original): points fixed on the ground\n; that show your height above it when flying low. Only with the high-resolution\n; 3D view. 1 = on, 0 = off (default). Ctrl+D switches them during the game\n",
    .dots_spacing = 120,
};
