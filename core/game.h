/* Lucasfilm WW2 Air Combat core - what each game gives the core.
 * GPL-3.0-or-later.
 *
 * The core (CPU, BIOS/DOS, PC hardware, frontend, CRT shaders) is the same
 * for Battlehawks 1942, Their Finest Hour and Secret Weapons of the
 * Luftwaffe. Each game repository defines one GameInfo called GAME, with
 * its name, its program, its command line and optional hooks into the
 * emulated machine. Every hook may be NULL. */
#ifndef LWAC_GAME_H
#define LWAC_GAME_H
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include "cpu.h"
#include "config.h"
#include "menu.h"

struct Machine;

/* Optional high-resolution 3D view (see SWOTL Enhanced, hires.c). The core
 * calls these from the CPU hooks it owns; 'v' is what create() returned. */
typedef struct GameView {
    void *(*create)(void);
    void (*destroy)(void *v);
    /* about once per emulated second: find the game's routines */
    int (*scan)(void *v, struct Machine *m, int in_3d);
    void (*detach)(void *v, struct Machine *m);
    void (*present)(void *v, struct Machine *m, CPU *c);      /* cpu.watch_hook */
    /* when the frame-present routine has returned (the frame is on the
     * screen); the core also holds the frame rate there */
    void (*present_done)(void *v, struct Machine *m, CPU *c); /* cpu.ret_hook */
    void (*breakpoint)(void *v, struct Machine *m, CPU *c);   /* cpu.bp_hook */
    void (*data_write)(void *v, struct Machine *m, CPU *c, uint32_t a); /* cpu.sh_hook */
    int (*compose)(void *v, struct Machine *m, int n, uint32_t *out);
    void (*debug)(void *v, struct Machine *m, FILE *out);
    const char *(*state)(void *v);
} GameView;

typedef struct GameInfo {
    const char *name;         /* "Their Finest Hour Enhanced": window title, messages */
    const char *short_name;   /* "tfh": tfh-enhanced.ini, tfh-rec-0001.avi, tfh0001.bmp */
    /* window icon: RGBA pixels (0xAARRGGBB), largest first, sizes in icon_size
     * (0 ends the list); NULL = none (Windows also takes the .exe's icon) */
    /* keys for the look-around views of the right stick and the hat, by
     * direction: right, up-right, up, up-left, left, down-left, down,
     * down-right, then forward (scancodes); NULL = the numeric keypad */
    const int *look_keys;
    /* called when the look-around direction of the right stick or the hat
     * changes: dir 1-8 as above (1 = right ... 8 = down-right) or 0 =
     * forward, key = the view key the core is about to send; returns the
     * key to send instead (0 = none), e.g. for a view the game itself does
     * not have. NULL = send key as it is. */
    int (*look)(struct Machine *m, int dir, int key);
    const uint32_t *const *icon;
    const int *icon_size;
    const char *exe[4];       /* the game's program, tried in this order; NULL ends */
    const char *files_hint;   /* what the game folder holds, for the "not found" message */
    const char *original;     /* "Their Finest Hour (1989)", for the ini file */
    int ega_monitor;          /* monitor=auto: 1 = EGA monitor, 0 = VGA monitor */
    const char *args_example; /* example for args= in the ini file */
    /* PAD_ACTION games: the ini comment lines for sound= ("; " in front of
     * each, "\n" after each); NULL = a short general one */
    const char *sound_help;
    /* PAD_ACTION games where sound= is only on or off: written as on/off
     * (else 1 is written as adlib) */
    int sound_on_off;
    /* ini comment lines for mips= and for frame_rate= (each "; ...\n");
     * NULL = the core's, written for the flight games */
    const char *mips_help, *fps_help;
    /* PAD_ACTION games: extra ini comment lines for [gamepad] (each "; ...\n")
     * and the end of the first comment line of [gamepad_layer]; NULL = none */
    const char *pad_help, *pad_layer_help;
    /* default emulated CPU speed (mips=) in million instructions per second;
     * 0 = the core default (40). The 1988/1989 games run per frame, so their
     * speed follows the CPU speed: they get the speed of their machines. */
    double default_mips;
    /* a changed default: an ini file written by a version before mips_since
     * ("0.2.32") that still has mips=mips_before (the old default) gets
     * default_mips, once. Any other value is the player's own and stays.
     * NULL = none */
    double mips_before;
    const char *mips_since;
    /* the same for a setting of the game's own: called once when the ini file
     * was written by another version, before it is written again; from = that
     * version, 1.2.3 as 1002003, 0 = not known. NULL = none */
    void (*ini_older)(int from);
    /* default frame_rate=: frames per second held in the 3D view (the CPU
     * runs up to 3x faster in heavy scenes and waits in light ones), so a
     * game that runs per frame keeps its speed when the screen gets busy;
     * 0 = off */
    double default_fps;
    /* 1 = the game moves by the clock, not per frame (it is only smoother
     * with more frames): frame_rate then only makes the picture move evenly,
     * frame_pacing may use any rate that divides the monitor's refresh rate
     * (not only one within 12% of frame_rate), and Ctrl+F11/F12 keep
     * adjusting the CPU speed */
    int fps_by_clock;
    /* 1 = also a game that runs per frame gets its frames on the screen at
     * even refreshes (with frame_pacing=on): a frame that took a little longer
     * than the others does not shift by a refresh. The frame rate stays the
     * same; a frame may be shown up to one refresh later. Games with
     * fps_by_clock always have this */
    int even_frames;
    /* 1 = the game waits for the vertical retrace once per frame (as many
     * action games do): frame_rate then sets the emulated monitor's refresh
     * rate instead of holding the frame-present routine, and the CPU sleeps
     * through the wait. 0 = frame_rate holds the frame-present routine in
     * the 3D view (cpu.watch_lin). */
    int frame_by_retrace;
    /* the processor of the 8086/286 interpreter: CPU_286 (0, the default) or
     * CPU_8086 for the quirks of an XT's 8088. Games built with CORE_CPU=386
     * have the 386 (core.sh). */
    int cpu_model;
    /* 1 = the game calibrates the joystick at start (centre, upper left, lower
     * right, each confirmed with the button) and the core answers that for
     * the player; 2 = the same with the centre once more at the end; 0 = the
     * game does not, and the stick is passed on as is. A profile can also
     * set machine.joy_autocal itself when it sees the game ask. */
    int joy_autocal;
    /* 1 = the game's menus are driven by the joystick (move to step through
     * the choices, button to select): in menus the gamepad and flight stick
     * go to the joystick port, as in flight. 0 = in menus they drive the
     * mouse pointer and buttons 1/2 click (games with a pointer). */
    int menu_joystick;
    /* how the gamepad drives the game: PAD_FLIGHT = left stick is the
     * joystick (in menus with a pointer: the mouse pointer), triggers tap
     * keys or work the rudder, right stick looks around; PAD_ACTION (games
     * played on the keyboard) = left stick is the arrow keys, right stick
     * the mouse pointer, the triggers are buttons like the others ('lt' and
     * 'rt', also in [gamepad_layer]) */
    int pad_style;
    /* 1 = the mouse pointer in the window is the game's pointer (games that
     * draw a pointer and use the driver's position): no capture, the system
     * pointer is hidden over the picture. 0 = the mouse is captured and moves
     * the game's pointer by relative motion. */
    int mouse_absolute;
    /* games without a pointer of their own whose menus the profile makes
     * clickable: mouse_menu = 1 while the pointer of the system points at the
     * picture; it is then free and visible, and its place (0..1) and buttons
     * (1 left, 2 right, 4 middle) go to mouse_at, not to the game. 0 = as
     * without these (captured by a click). NULL = none. */
    int (*mouse_menu)(const struct Machine *m);
    void (*mouse_at)(struct Machine *m, double fx, double fy, int buttons);
    /* how often audio_tick runs, per second of sound; 0 = 1000 */
    double audio_tick_hz;
    /* Ctrl+F11 / Ctrl+F12 change frame_rate by this many frames per second;
     * 0 = 10% */
    double fps_step;

    void (*defaults)(Config *c);
    /* the machine is set up (speed, frame rate, sound): the profile applies
     * its own settings to it. Also in the test runner. NULL = none. */
    void (*start)(struct Machine *m, const Config *c);
    /* monitor=auto: 1 = EGA monitor, 0 = VGA monitor, asked for every frame
     * (e.g. VGA once the game has set VGA colours); NULL = ega_monitor */
    int (*monitor_ega)(struct Machine *m);
    /* the characters of the DOS text screens: 16 = VGA (9 x 16, a picture of
     * 720 x 400), 14 = EGA (8 x 14, 640 x 350), 8 = CGA (8 x 8, 640 x 200);
     * 0 = those of the monitor the game is mostly played with */
    int text_lines;
    /* game-specific lines of the [game] section of the ini file */
    void (*ini_write)(FILE *f, const Config *c);
    /* a key of the ini file the core does not know (any section but the
     * gamepad and joystick ones, so that the settings of an older ini file
     * of the game carry over); 1 = known key */
    int (*ini_read)(Config *c, const char *key, const char *value);
    /* the game's command line; joy = a joystick is offered to the game */
    void (*build_args)(const Config *c, int joy, char *out, size_t n);
    /* keys typed for the player at start-up, e.g. the answer to a graphics
     * menu: up to 15 scancodes (0 ends), each pressed and released after
     * 'startup_delay_ms' of emulated time and then 300 ms apart. joy = a
     * joystick is offered to the game. The automatic joystick calibration
     * (joy_autocal) starts after these keys. */
    void (*startup_keys)(const Config *c, int joy, uint8_t *codes);
    double startup_delay_ms;
    /* a short note for the status line when a key is pressed (once), or NULL */
    const char *(*key_note)(const Config *c, int scancode, int in_3d);

    /* frontend hooks (see host/host.h for what game code may call):
     * key: every key event before the core handles it (sdl = SDL_Scancode,
     *   mods = SDL_Keymod); return 1 when the game profile used it.
     * pad: every gamepad button (SDL_GamepadButton) before the core's
     *   mapping; return 1 when used.
     * paused: 1 = do not run the emulation now (e.g. a screen of the game
     *   profile's own is open); the picture still updates.
     * frame: once per frame of the main loop, after the emulation ran.
     * title: extra text for the title bar (written into buf, "" = none). */
    int (*key)(struct Machine *m, int sdl, int down, int repeat, int mods);
    int (*pad)(struct Machine *m, int button, int down);
    /* PAD_ACTION: 1 = the left stick drives the mouse pointer now instead of
     * being the arrow keys (e.g. on a menu or map with a pointer), asked
     * for every frame. NULL = always the arrow keys. */
    int (*stick_pointer)(struct Machine *m);
    int (*paused)(struct Machine *m);
    void (*frame)(struct Machine *m);
    void (*title)(struct Machine *m, char *buf, size_t n);
    /* a picture of the game profile's own instead of the game's (e.g. a
     * journal): called first in every machine_render; return 1 with rgba,
     * w and h filled in to show it. NULL = none. */
    int (*overlay)(struct Machine *m, uint32_t *rgba, int *w, int *h);

    /* machine hooks */
    void (*scan)(struct Machine *m);    /* about once per emulated second */
    /* touches up the finished picture of the 3D view (0xAABBGGRR pixels),
     * when Machine.post_fx is on (ini sky_bands=1); NULL = none */
    void (*post_render)(struct Machine *m, uint32_t *rgba, int w, int h);
    /* 1 = call post_render in the 3D view also when Machine.post_fx is off
     * (the profile looks at post_fx itself), e.g. for ground dots drawn in
     * the picture; 0 = only with post_fx */
    int post_always;
    /* the 16-colour modes (EGA 0Dh/0Eh/10h, VGA 12h): called for every frame
     * shown with the colour number (0-15) of every pixel in ci, and the 16
     * colours (0xAABBGGRR) the game set in pal, which the profile may change
     * before they are applied (colours per area or screen, a flash of
     * lightning); it may also recognise the screen from ci. NULL = none. */
    void (*palette)(struct Machine *m, uint32_t pal[16], const uint32_t *ci, int w, int h);
    const char *post_help;   /* ini comment for sky_bands= */
    /* the profile draws ground dots (pc/dots.h) when Machine.ground_dots is
     * on (ini ground_dots=1, an addition, off by default); the comment for
     * that ini line, NULL = the game has none */
    const char *dots_help;
    /* the usual distance between those dots in feet, for the ini line
     * ground_dots_spacing (then in Machine.dots_spacing); 0 = no such line */
    int dots_spacing;
    /* called when the game starts putting a finished frame on the screen
     * (the frame-present routine): to note state that belongs to that
     * frame, e.g. for post_render; NULL = none */
    void (*frame_shown)(struct Machine *m);
    int (*throttle)(struct Machine *m); /* player's throttle 0-255 as the game holds it, or -1 */
    /* called before the instruction at machine.cpu.hook_lin[k], which the
     * profile sets (e.g. from scan once it found the routine); it may change
     * registers and ip. NULL = no address hooks (no cost). */
    void (*addr_hook)(struct Machine *m, int k);
    /* the game ran into F1 E0..F1 EF, an instruction the profile has put into
     * its code (n = 0..15): unlike an address hook it costs nothing elsewhere */
    void (*trap)(struct Machine *m, int n);
    /* sound: audio_tick runs once per millisecond of generated sound, in
     * step with it (e.g. sound effects made of FM notes, written with
     * machine_opl_write); speaker_to_opl replaces the core's way of playing
     * the PC speaker on the AdLib (speaker=adlib): called when the game
     * changes the speaker (pit = 1: the timer 2 pitch, 0: the gate).
     * NULL = none / the core's own. */
    void (*audio_tick)(struct Machine *m);
    /* DOS and BIOS: int_event runs after the core served INT 10h, 21h or
     * 33h (ax = AX as the game called it; the game's registers are in
     * machine.cpu); file_event runs after a file was opened, created, read
     * or written (path as the game gave it; requested and done in bytes
     * for reads and writes). NULL = none. */
    void (*int_event)(struct Machine *m, int intno, uint16_t ax);
    void (*file_event)(struct Machine *m, int kind, const char *path, unsigned requested, unsigned done);
    /* DOS set-up: dos_setup runs once the machine is made, before the
     * program is loaded (to mount a CD image, set an overlay folder, switch
     * on EMS: see machine_mount_cd and the functions next to it).
     * mcb_first: the segment of the first memory block (0 = 019Fh; it sets
     * where the program lands). env_paras: size of the first program's
     * environment in paragraphs (0 = 20h, -1 = just big enough). blaster:
     * the BLASTER variable (NULL = "A220 I7 D1 T3"). mouse_cb_regs: may
     * change the registers the game's mouse event handler gets (INT 33h/0Ch;
     * the core loads AX = condition, BX = buttons, CX/DX = position,
     * SI/DI = motion in mickeys). NULL / 0 = the core's defaults. */
    void (*dos_setup)(struct Machine *m);
    uint16_t mcb_first;
    int env_paras;
    const char *blaster;
    void (*mouse_cb_regs)(struct Machine *m);
    /* sound of the game's own, mixed in step with the emulation: audio_mix
     * adds n stereo frames to mix (once per block, after the MIDI synth);
     * audio_frame adds to (or changes) each output frame before it is
     * clipped. NULL = none. */
    void (*audio_mix)(struct Machine *m, int32_t *mix, int n);
    void (*audio_frame)(struct Machine *m, int *l, int *r);
    /* program_loaded: a program was loaded (the first one, and each one
     * started with EXEC), its file name without folder (e.g. "GAME.EXE")
     * and its load segment (PSP + 10h). midi_filter: sees each MIDI message
     * before the synthesizer, and may change it; 0 = leave it out.
     * NULL = none. */
    void (*program_loaded)(struct Machine *m, const char *name, uint16_t load_seg);
    int (*midi_filter)(struct Machine *m, uint8_t *msg, int len);
    /* scan_display: 1 = the picture is the monitor's (machine.c): the page
     * shown is taken at the retrace and its lines are read in bands as the
     * beam passes them, so a game that draws in the page being shown is
     * seen as on a real PC (and nothing tears). display_band: after each
     * band (lines y0..y1-1, band 1..bands) of the monitor's picture, with
     * machine.disp_start the page it shows. render_over: draws over each
     * finished picture (panels of the game profile's own). NULL / 0 = none. */
    int scan_display;
    void (*display_band)(struct Machine *m, int y0, int y1, int band, int bands);
    void (*render_over)(struct Machine *m, uint32_t *rgba, int w, int h);
    /* key_filter: each key of the emulated keyboard (XT scancode) before the
     * game gets it; 1 = taken (the game does not see it). buttons_filter:
     * the mouse buttons (bits 1 left, 2 right, 4 middle) before the driver
     * sees them; returns the buttons the game gets. tick: in the run loop
     * before each slice of emulation; 1 = stop this machine_run here.
     * NULL = none. */
    int (*key_filter)(struct Machine *m, int scancode, int ext, int down);
    int (*buttons_filter)(struct Machine *m, int buttons);
    int (*tick)(struct Machine *m);
    /* 1 = the mouse's motion counters (mickeys) follow the position on the
     * 320x200 screen, one per pixel, so that a game that moves its own
     * pointer by them keeps it under the Windows pointer; the event handler
     * of BloodNet's mouse code (also in Shadow Sorcerer) is recognised and
     * gets the distance from its pointer to the Windows pointer. 0 = two
     * mickeys per pixel of the driver's 640-wide range. */
    int mouse_screen;
    /* the time an I/O read and write take on the ISA bus, in microseconds
     * (about 1 and 0.5 on a 386/486): games whose sound drivers wait for the
     * AdLib by reading its status port need it, or the waits are too short
     * for the chip (notes are not struck again). 0 = no time. */
    double io_read_us, io_write_us;
    void (*speaker_to_opl)(struct Machine *m, int pit);
    const GameView *view;               /* NULL: no high-resolution 3D view */
    /* a sound source of the game's own (music, effects) on a stream of its
     * own, filled by SDL's audio thread as the sound card asks for more, so
     * that a busy moment in the main thread cannot interrupt it; NULL = none */
    const struct GameAudio *audio;
    const char *view_help;              /* ini comment lines for hires= (with "; ") */

    /* the settings menu (host/menu.h, Ctrl+M): the game's own settings, ended
     * by an empty item; NULL = only those of the core.
     * menu_changed: a setting was changed in the menu; the new value has been
     *   read (ini_read) and the game is held. For what else has to happen, such
     *   as colours to be set again. NULL = nothing.
     * menu_theme: the colours a new player gets: "amber" (NULL), "green",
     *   "white", "ice" or "custom".
     * menu_custom: the game's own colours for "custom", which the player can
     *   change: "window=#102030 title=yellow ..." (the names of custom_... in
     *   the ini file, without custom_); what is left out is as amber. */
    const MenuItem *menu;
    void (*menu_changed)(struct Machine *m, const char *section, const char *key);
    const char *menu_theme, *menu_custom;
    /* what a button of the gamepad or joystick can do in this game, for the
     * menu: "O=Engine on/off|joy1=Fire|ALT+P=Pause ..." (values as in
     * [gamepad]); NULL = a short general list */
    const char *menu_actions;
    /* a few words after a setting with this value, e.g. "ROM: found", at most
     * 22 characters; asked for when the menu opens and when the value changes.
     * NULL = nothing to say */
    const char *(*menu_note)(const char *section, const char *key, const char *value);
    /* an analog rudder (axis_rudder, or triggers set to RUDDER), -1 left to 1
     * right, for a game that has no rudder keys as SWOTL's (F5 to F9): 1 =
     * done. NULL = the core presses those keys */
    int (*rudder)(struct Machine *m, float r);
} GameInfo;

/* GameInfo.pad_style */
enum { PAD_FLIGHT = 0, PAD_ACTION };

/* GameInfo.file_event kinds */
/* FILE_CLOSED: the last handle of a file closed; requested = bytes read
 * from it in all, done = bytes written to it in all */
enum { FILE_OPENED = 1, FILE_CREATED, FILE_READ, FILE_WRITTEN, FILE_CLOSED };

/* A game's own sound source (GameInfo.audio). create runs once at start-up;
 * update runs in the main thread after every machine_run (to pass on what
 * the emulation decided, e.g. "the music is wanted"); render runs in the
 * audio thread and writes interleaved stereo 16-bit samples. update and
 * render run in different threads: share only atomics between them. */
typedef struct GameAudio {
    void *(*create)(int rate);
    void (*update)(void *src, struct Machine *m);
    void (*render)(void *src, int16_t *out, int frames);
} GameAudio;

extern const GameInfo GAME;

#endif
