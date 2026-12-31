/* Lucasfilm WW2 Air Combat core - SDL3 frontend.
 * Runs the original files of one of the games (see game.h: GAME) in a
 * purpose-built PC emulation layer, with modern display scaling, CRT
 * shaders, gamepad and flight stick support and OPL2 music.
 * GPL-3.0-or-later. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "machine.h"
#include "hle.h"
#include "recorder.h"
#include "crt_gl.h"
#include "config.h"
#include "game.h"
#include "host.h"
#include "menu.h"
#include "midi.h"
#include "version.h"   /* APP_VERSION, from the game repository */

#define APP_NAME GAME.name
static char INI_NAME[64];   /* "<short>-enhanced.ini" */

/* ------------------------------------------------------------------ config */

static const char *pad_names[] = {
    "a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick",
    "lb", "rb", "dpad_up", "dpad_down", "dpad_left", "dpad_right", NULL};
/* PAD_ACTION: the triggers are buttons 'lt' and 'rt' too, at these numbers */
enum { PB_LT = 26, PB_RT = 27 };

static void config_defaults(Config *cfg) {
    memset(cfg, 0, sizeof *cfg);
    cfg->mips = 40;
    cfg->width = 1280; cfg->height = 960;
    cfg->scale_mode = 2;
    cfg->shader = SHADER_CRT_AUTO;
    cfg->aspect = 1;
    cfg->sound = 1;
    cfg->joystick = -1;
    cfg->detail = 5;
    cfg->advanced = 0;
    cfg->volume = 80;
    cfg->deadzone = 0.12f;
    cfg->stick_curve = 1.0f;
    cfg->kb_flight = 1;
    cfg->kb_ramp = 0.25f;
    cfg->kb_return = 0.12f;
    cfg->stick_range = 1.0f;
    cfg->mouse_speed = 1.0f;
    cfg->key_rate = 30;
    cfg->key_delay = 250;
    cfg->rstick_views = 1;
    cfg->stk_ax_x = 0; cfg->stk_ax_y = 1; cfg->stk_ax_thr = 2; cfg->stk_ax_rud = -1;
    cfg->stk_hat_views = 1;
    cfg->stk_deadzone = 0.05f;
    strcpy(cfg->stk[0], "joy1");
    strcpy(cfg->stk[1], "joy2");
    strcpy(cfg->stk[2], "ENTER");
    strcpy(cfg->stk[3], "KP2/KP8");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_SOUTH], "joy1");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_EAST], "joy2");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_WEST], "ENTER");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_NORTH], "KP2/KP8");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_BACK], "ESC");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_START], "ALT+P");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER], "F5/F9");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER], "F8/F9");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_DPAD_UP], "F");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_DPAD_DOWN], "L");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_DPAD_LEFT], "M");
    strcpy(cfg->pad[SDL_GAMEPAD_BUTTON_DPAD_RIGHT], "C");
    strcpy(cfg->pad_lt, "MINUS");
    strcpy(cfg->pad_rt, "PLUS");
    cfg->monitor = -1;
    if (GAME.default_mips > 0) cfg->mips = GAME.default_mips;
    cfg->frame_rate = GAME.default_fps;
    cfg->frame_pacing = 1;
    cfg->sky_bands = 1;
    cfg->ground_dots_sea = 1;
    cfg->ground_dots_spacing = GAME.dots_spacing;
    cfg->pointer_speed = 1.0f;
    if (GAME.defaults) GAME.defaults(cfg);
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static int shader_from_str(const char *v) {
    if (!SDL_strcasecmp(v, "crt-auto") || !SDL_strcasecmp(v, "crt") || !strcmp(v, "1")) return SHADER_CRT_AUTO;
    if (!SDL_strcasecmp(v, "crt-1080p")) return SHADER_CRT_1080P;
    if (!SDL_strcasecmp(v, "crt-1440p")) return SHADER_CRT_1440P;
    if (!SDL_strcasecmp(v, "crt-4k")) return SHADER_CRT_4K;
    return SHADER_NONE;
}
static const char *shader_to_str(int sh) {
    switch (sh) {
    case SHADER_CRT_AUTO: return "crt-auto";
    case SHADER_CRT_1080P: return "crt-1080p";
    case SHADER_CRT_1440P: return "crt-1440p";
    case SHADER_CRT_4K: return "crt-4k";
    default: return "none";
    }
}

/* Writes the complete ini file, with an explanation for every setting and the
 * values in cfg. Used for a new ini file, and to bring the ini file of an
 * older version up to date (new settings, current comments). */
static void config_text(FILE *f, const Config *c) {
    fprintf(f,
        "; %s v" APP_VERSION " settings\n"
        "; Lines starting with ; are comments.\n\n"
        "[game]\n"
        "; Folder with the original %s files. Empty = the folder this program is in.\n"
        "gamedir=%s\n"
        "%s",
        APP_NAME, GAME.original, c->gamedir, GAME.mips_help ? "" :
        "; Emulated CPU speed in million instructions per second (Ctrl+F11 / Ctrl+F12\n"
        "; adjust it and save it here). About 3 is a fast 286 AT (DOSBox's default\n"
        "; of 3000 cycles), 20 a fast 486. The speed is lowered automatically when\n"
        "; your PC cannot keep up.\n");
    if (GAME.mips_help) fputs(GAME.mips_help, f);
    else if (GAME.default_mips > 0)
        fprintf(f, "; This game runs per frame: a faster CPU makes the whole game faster, not\n"
                   "; only smoother. Default for this game: %g\n", GAME.default_mips);
    else
        fprintf(f, "; Higher gives a smoother 3D view.\n");
    fprintf(f, "mips=%g\n", c->mips);
    if (GAME.default_fps > 0 && GAME.fps_help && GAME.fps_by_clock)
        fprintf(f, "%sframe_rate=%g\n"
                   "; Fit the frame rate to the monitor, so that every frame stays on the\n"
                   "; screen equally long and the picture moves evenly: the nearest rate that\n"
                   "; divides the refresh rate and fits the game's own timer, which then runs\n"
                   "; up to 2%% faster or slower so that every frame lasts the same number of\n"
                   "; its ticks (60 on 60 and 120 Hz, 48 on 144 Hz). When the game cannot draw\n"
                   "; that many (a busy sky), a lower rate until it can again.\n"
                   "; on = as above. off = keep to frame_rate where it does not fit the\n"
                   "; monitor: 60 on 144 Hz, every frame the same number of ticks, but on the\n"
                   "; screen for 2 and 3 refreshes by turns; no difference on 60 and 120 Hz.\n"
                   "; Ctrl+R switches it\n"
                   "frame_pacing=%s\n", GAME.fps_help, c->frame_rate, c->frame_pacing ? "on" : "off");
    else if (GAME.default_fps > 0 && GAME.fps_help)
        fprintf(f, "%sframe_rate=%g\n"
                   "; Fit the frame rate to the monitor, so that every frame stays on the\n"
                   "; screen equally long and the picture moves evenly: the nearest rate that\n"
                   "; divides the refresh rate (144 Hz: 28.8 fps, 60 or 120 Hz: 30, 165 Hz:\n"
                   "; 27.5). When no such rate lies within 12%% of frame_rate, frame_rate is\n"
                   "; kept. on or off (off: exactly frame_rate)\n"
                   "frame_pacing=%s\n", GAME.fps_help, c->frame_rate, c->frame_pacing ? "on" : "off");
    else if (GAME.default_fps > 0)
        fprintf(f, "; Frames per second held in the flight view (Ctrl+F11 / Ctrl+F12 adjust it\n"
                   "; and save it here). The game slows down when many planes and bullets are\n"
                   "; on screen; with a frame rate set, the CPU then runs up to 3x faster and\n"
                   "; the game keeps its speed. 0 = off (the speed follows the CPU, as in\n"
                   "; DOSBox). Default for this game: %g\n"
                   "frame_rate=%g\n"
                   "; Fit the frame rate to the monitor, so that every frame stays on the\n"
                   "; screen equally long and the view moves evenly: the nearest rate that\n"
                   "; divides the refresh rate (144 Hz: 28.8 fps, 60 or 120 Hz: 30, 165 Hz:\n"
                   "; 27.5). When no such rate lies within 12%% of frame_rate (30 on a 75 Hz\n"
                   "; monitor), frame_rate is kept. on or off (off: exactly frame_rate)\n"
                   "frame_pacing=%s\n", GAME.default_fps, c->frame_rate, c->frame_pacing ? "on" : "off");
    if (GAME.ini_write) GAME.ini_write(f, c);
    if (GAME.pad_style == PAD_ACTION) {
        fprintf(f, "%s"
            "sound=%s\n"
            "; Volume 0-100\n"
            "volume=%d\n"
            "; Key repeat while a key is held. 30 per second after 250 ms is the fast\n"
            "; typematic setting of most 386/486 BIOSes; 10.9 and 500 the slow default.\n"
            "key_repeat_rate=%g\n"
            "key_repeat_delay=%g\n"
            "; Expert: pass your own command line to the game instead (e.g. %s)\n"
            "args=%s\n\n",
            GAME.sound_help ? GAME.sound_help : "; Sound: 1 (or adlib) = AdLib, speaker = PC speaker, 0 = off\n",
            GAME.sound_on_off ? (c->sound ? "on" : "off") : c->sound == 2 ? "sb" : c->sound == 3 ? "speaker" : (c->sound ? "adlib" : "off"), c->volume,
            c->key_rate, c->key_delay, GAME.args_example ? GAME.args_example : "", c->args);
    } else fprintf(f,
        "; Joystick: auto (on when a gamepad or joystick is connected at start, or\n"
        "; with keyboard_flight=stick), on, off\n"
        "joystick=%s\n"
        "; Music and sound: 1 (or adlib) = AdLib, speaker = PC speaker, 0 = off (as\n"
        "; the game offers). Where the game has a Sound Blaster option: sb.\n"
        "sound=%s\n"
        "; PC speaker sounds: pc = as the PC speaker (square wave), adlib = played\n"
        "; with a softer FM instrument on the AdLib (for games that only have\n"
        "; speaker sound, such as Battlehawks), tandy = the Tandy 1000 sound chip\n"
        "; (Battlehawks: switches on the game's own, never released Tandy sound)\n"
        "speaker=%s\n"
        "; Volume 0-100\n"
        "volume=%d\n"
        "; Flying with the arrow keys: stick = the arrows move a smooth virtual\n"
        "; joystick (responsive, like a gamepad); classic = the arrows go to the game\n"
        "; as key presses, as on the original PC (one control step per key repeat).\n"
        "keyboard_flight=%s\n"
        "; stick mode: seconds to full deflection while held, and back to centre\n"
        "keyboard_stick_ramp=%g\n"
        "keyboard_stick_return=%g\n"
        "; Key repeat while a key is held (classic mode and all other keys). 30 per\n"
        "; second after 250 ms is the fast typematic setting of most 386/486 BIOSes and\n"
        "; what DOSBox gives on Windows; 10.9 and 500 is the slow power-on default.\n"
        "key_repeat_rate=%g\n"
        "key_repeat_delay=%g\n"
        "; Diagnostic keys, for testing: Ctrl+F5 (recording), Ctrl+F3 (source view of\n"
        "; the high-resolution 3D view) and Ctrl+F2 (steady strip below the horizon).\n"
        "; 0 = off (these keys go to the game), 1 = on\n"
        "diagnostic_keys=%d\n"
        "; Expert: pass your own command line to the game instead (e.g. %s)\n"
        "args=%s\n\n",
        c->joystick < 0 ? "auto" : (c->joystick ? "on" : "off"),
        c->sound == 2 ? "sb" : c->sound == 3 ? "speaker" : (c->sound ? "1" : "0"), c->speaker == 2 ? "tandy" : (c->speaker ? "adlib" : "pc"), c->volume,
        c->kb_flight ? "stick" : "classic", c->kb_ramp, c->kb_return,
        c->key_rate, c->key_delay, c->diag_keys, GAME.args_example ? GAME.args_example : "", c->args);
    char wp[16], ms[160] = "";
    if (c->white_point > 0) snprintf(wp, sizeof wp, "%d", c->white_point); else snprintf(wp, sizeof wp, "auto");
    if (!GAME.mouse_absolute)
        snprintf(ms, sizeof ms, "; mouse speed multiplier (the mouse is captured when you click in the window)\nmouse_speed=%g\n", c->mouse_speed);
    fprintf(f,
        "[display]\n"
        "; Start in full screen: 0 or 1 (Alt+Enter or F11 switches)\n"
        "fullscreen=%d\n"
        "; Window size in pixels\n"
        "width=%d\n"
        "height=%d\n"
        "; shader: crt-auto = CRT monitor emulation as in DOSBox Staging 0.83 (picks\n"
        "; the variant that fits the window or screen: 720p (EGA only), 1080p, 1440p\n"
        "; or 4K; small windows get plain 'scale' instead); crt-1080p, crt-1440p,\n"
        "; crt-4k = always that variant; none = no CRT effect. Ctrl+F6 switches\n"
        "; between crt-auto and none. Needs OpenGL 3.3.\n"
        "shader=%s\n"
        "; monitor for the CRT shader: ega = an EGA monitor (one picture line per\n"
        "; scanline, EGA colours), vga = a VGA monitor (double scan), auto = as the\n"
        "; game was %s. Ctrl+F1 switches.\n"
        "monitor=%s\n"
        "; colour of white with the CRT shader, in kelvin: auto = as the monitor\n"
        "; (VGA 7800, EGA 9300: slightly blue, as on a monitor of the time), or a\n"
        "; number such as 6500 for neutral colours (as without the shader)\n"
        "white_point=%s\n"
        "; renderer: opengl (needed for the shader) or sdl (Direct3D on Windows, no shader)\n"
        "renderer=%s\n"
        "; scale (without CRT shader): sharp (crisp pixels, smooth edges), nearest\n"
        "; (blocky), linear (soft)\n"
        "scale=%s\n"
        "; aspect: 1 = original 4:3 monitor shape, 0 = square pixels (16:10)\n"
        "aspect=%d\n"
        "; integer (without CRT shader): 1 = only whole-number scale factors\n"
        "integer=%d\n"
        "%s"
        "; show speed, frame rate and CPU speed in the picture (Ctrl+F9 toggles);\n"
        "; they are always in the title bar\n"
        "show_fps=%d\n",
        c->fullscreen, c->width, c->height, shader_to_str(c->shader),
        GAME.monitor_ega ? "shown with: a VGA monitor once it uses VGA colours" : GAME.ega_monitor ? "mostly played (ega)" : "mostly played (vga)",
        c->monitor < 0 ? "auto" : (c->monitor ? "ega" : "vga"), wp,
        c->renderer_sdl ? "sdl" : "opengl",
        c->scale_mode == 0 ? "nearest" : (c->scale_mode == 1 ? "linear" : "sharp"),
        c->aspect, c->integer_only, ms, c->show_fps);
    if (GAME.view) fprintf(f, "%shires=%d\n", GAME.view_help ? GAME.view_help : "", c->hires);
    if (GAME.post_render) fprintf(f, "%ssky_bands=%d\n", GAME.post_help ? GAME.post_help : "", c->sky_bands);
    if (GAME.dots_help) {
        fprintf(f, "%sground_dots=%d\n", GAME.dots_help, c->ground_dots);
        fprintf(f, "; Ground dots in a neat grid (0, default) or scattered at random around it (1)\nground_dots_randomize=%d\n", c->ground_dots_randomize);
        if (GAME.dots_spacing) fprintf(f, "; The distance between the ground dots in feet, 80 to 2000 (default %d): higher =\n; fewer dots, further apart\nground_dots_spacing=%d\n", GAME.dots_spacing, c->ground_dots_spacing);
        fprintf(f, "; Ground dots on the sea and other water too (1, default), or only on land (0)\nground_dots_sea=%d\n", c->ground_dots_sea);
    }
    fprintf(f, "\n");
    if (GAME.pad_style == PAD_ACTION) {
        /* games played on the keyboard: buttons are keys, the triggers too */
        static const int ord[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
            SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PB_LT, PB_RT,
            SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
            SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
        fprintf(f, "[gamepad]\n"
            "; The left stick works as the arrow keys%s; the right stick moves the mouse pointer.\n"
            "; Values: a key (A-Z, 0-9, F1-F12, UP, DOWN, LEFT, RIGHT, PGUP, PGDN, HOME,\n"
            "; END, ENTER, SPACE, ESC, TAB, BACKSPACE, or CTRL, ALT or SHIFT on its own,\n"
            "; held with what the stick does), optionally with CTRL+, ALT+ or SHIFT+ in front; 'click' (left mouse button at the pointer), 'rclick'\n"
            "; (right mouse button), 'layer' (hold for the second layer of buttons, see\n"
            "; [gamepad_layer]) or 'none'.\n%s", GAME.stick_pointer ? " (on screens with a\n; pointer it moves the pointer)" : "", GAME.pad_help ? GAME.pad_help : "");
        for (size_t i = 0; i < sizeof ord / sizeof ord[0]; i++) {
            int b = ord[i];
            const char *v = b == PB_LT ? c->pad_lt : b == PB_RT ? c->pad_rt : c->pad[b];
            fprintf(f, "%s=%s\n", b == PB_LT ? "lt" : b == PB_RT ? "rt" : pad_names[b], v[0] ? v : "none");
        }
        fprintf(f, "; dead zone of the sticks, 0.1 - 0.8\n"
                   "deadzone=%g\n"
                   "; speed of the mouse pointer on the right stick\n"
                   "pointer_speed=%g\n\n"
                   "[gamepad_layer]\n"
                   "; Buttons while the 'layer' button is held.%s\n", c->deadzone, c->pointer_speed,
                   GAME.pad_layer_help ? GAME.pad_layer_help : "");
        for (size_t i = 0; i < sizeof ord / sizeof ord[0]; i++) {
            int b = ord[i];
            const char *main_v = b == PB_LT ? c->pad_lt : b == PB_RT ? c->pad_rt : c->pad[b];
            if (!SDL_strcasecmp(main_v, "layer")) continue;
            fprintf(f, "%s=%s\n", b == PB_LT ? "lt" : b == PB_RT ? "rt" : pad_names[b], c->pad_layer[b][0] ? c->pad_layer[b] : "none");
        }
        return;
    }
    fprintf(f,
        "[gamepad]\n"
        "; Left stick = joystick. Right stick = look around (the views on the keypad or number keys).\n"
        "; Values: joy1..joy4 (joystick buttons) or a key: A-Z, 0-9, F1-F12, KP0-KP9,\n"
        "; ENTER, SPACE, ESC, TAB, PLUS, MINUS, UP, DOWN, LEFT, RIGHT, with optional\n"
        "; ALT+ / CTRL+ / SHIFT+ prefix. KEY1/KEY2 = press KEY1, send KEY2 on release.\n");
    static const int order[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
        SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_DPAD_UP,
        SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
        SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    for (size_t i = 0; i < sizeof order / sizeof order[0]; i++) {
        int b = order[i];
        if (b >= SDL_GAMEPAD_BUTTON_GUIDE && b <= SDL_GAMEPAD_BUTTON_RIGHT_STICK && !c->pad[b][0]) continue;
        fprintf(f, "%s=%s\n", pad_names[b], c->pad[b]);
    }
    fprintf(f,
        "; Triggers. A key (e.g. PLUS): repeated presses while pulled, faster when\n"
        "; pulled further (throttle). KEY1/KEY2: held like a button. RUDDER: analog\n"
        "; rudder, LT left and RT right (needs advanced=1); a slight pull gives a\n"
        "; little rudder. To use the triggers for the rudder and the bumpers for the\n"
        "; throttle: lt=RUDDER, rt=RUDDER, lb=MINUS, rb=PLUS.\n"
        "lt=%s\n"
        "rt=%s\n"
        "; right stick looks around in flight: 0 or 1\n"
        "rightstick_views=%d\n"
        "deadzone=%g\n"
        "; Response curve of the left stick in flight. 1.0 = linear, the same as an\n"
        "; original PC joystick. Higher values (e.g. 1.5 - 2.5) give finer control around the\n"
        "; centre and still full deflection at the edge. Ctrl+F7 / Ctrl+F8 adjust it\n"
        "; while playing and save it here.\n"
        "stick_curve=%g\n"
        "; Deflection at full stick, 0.3 - 1.0 (lower = gentler maximum input)\n"
        "stick_range=%g\n",
        c->pad_lt, c->pad_rt, c->rstick_views, c->deadzone, c->stick_curve, c->stick_range);
    {
        int any = 0;
        for (int b = 0; b < 32 && pad_names[b]; b++) if (c->pad_layer[b][0]) any = 1;
        if (any) {
            fprintf(f, "\n[gamepad_layer]\n"
                       "; Buttons while a button set to 'layer' is held (values as in [gamepad]).\n");
            for (size_t i = 0; i < sizeof order / sizeof order[0]; i++)
                if (c->pad_layer[order[i]][0]) fprintf(f, "%s=%s\n", pad_names[order[i]], c->pad_layer[order[i]]);
        }
    }
    fprintf(f,
        "\n[joystick]\n"
        "; A flight stick or any other joystick that is not a gamepad (for example a\n"
        "; CH Flightstick Pro or a Thrustmaster stick). It works next to a gamepad.\n"
        "; stick_curve and stick_range from [gamepad] apply to it too.\n"
        "; Axes are numbered from 0 (the window shows how many a stick has when it is\n"
        "; connected); -1 = not used.\n"
        "; Which joystick: empty = the first one that is not a gamepad, or part of\n"
        "; its name (e.g. device=CH), or device=none to use no joystick.\n"
        "device=%s\n"
        "axis_x=%d\n"
        "axis_y=%d\n"
        "; Throttle lever or wheel: sets the game's throttle (the + and - keys). The\n"
        "; game's own throttle is left alone until you move the lever.\n"
        "axis_throttle=%d\n"
        "; 1 = full throttle at the other end of the lever\n"
        "throttle_invert=%d\n"
        "; Analog rudder (pedals or a twist grip; needs advanced=1)\n"
        "axis_rudder=%d\n"
        "deadzone=%g\n"
        "; Hat switch looks around in flight (the game's view keys): 0 or 1\n"
        "hat_views=%d\n"
        "; Buttons, numbered from 1 to 32. Same values as for the gamepad buttons. In menus\n"
        "; button 1 and 2 click the mouse, as A and B on a gamepad.\n",
        c->stk_device, c->stk_ax_x, c->stk_ax_y, c->stk_ax_thr, c->stk_thr_invert, c->stk_ax_rud, c->stk_deadzone, c->stk_hat_views);
    for (int i = 0; i < STK_BUTTONS; i++) if (i < 6 || c->stk[i][0]) fprintf(f, "button%d=%s\n", i + 1, c->stk[i]);
}
static void config_write(const char *path, const Config *c) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    config_text(f, c);
    menu_ini_write(f);
    fclose(f);
}

/* one line of the ini file: also how the settings menu passes on a new value */
static void config_set(Config *cfg, const char *section, const char *k, const char *v) {
    if (!strcmp(section, "menu")) { menu_ini_read(k, v); return; }
    /* a section of an older ini file of the game ([sound], [controls]):
     * its keys as those of [game] */
    int other = strcmp(section, "display") && strcmp(section, "gamepad") && strcmp(section, "gamepad_layer") && strcmp(section, "joystick");
    if (other) {
        if (!strcmp(k, "gamedir")) snprintf(cfg->gamedir, sizeof cfg->gamedir, "%s", v);
        else if (!strcmp(k, "frame_pacing")) cfg->frame_pacing = !strcmp(v, "on") || !strcmp(v, "1");
        else if (!strcmp(k, "frame_rate")) { cfg->frame_rate = atof(v); if (cfg->frame_rate < 0) cfg->frame_rate = 0; if (cfg->frame_rate > 200) cfg->frame_rate = 200; }
        else if (!strcmp(k, "mips")) { cfg->mips = atof(v); if (cfg->mips < 0.5) cfg->mips = 0.5; if (cfg->mips > 400) cfg->mips = 400; }
        else if (GAME.ini_read && GAME.ini_read(cfg, k, v)) { /* game-specific */ }
        else if (!strcmp(k, "joystick")) cfg->joystick = !strcmp(v, "on") || !strcmp(v, "1") ? 1 : (!strcmp(v, "off") || !strcmp(v, "0") ? 0 : -1);
        else if (!strcmp(k, "sound")) cfg->sound = !SDL_strcasecmp(v, "sb") || !SDL_strcasecmp(v, "soundblaster") ? 2 : !SDL_strcasecmp(v, "adlib") ? 1 : !SDL_strcasecmp(v, "speaker") || !SDL_strcasecmp(v, "pc") || !SDL_strcasecmp(v, "pcspeaker") ? 3 : !SDL_strcasecmp(v, "off") ? 0 : !SDL_strcasecmp(v, "on") ? 1 : atoi(v);
        else if (!strcmp(k, "volume")) cfg->volume = atoi(v);
        else if (!strcmp(k, "speaker")) cfg->speaker = !SDL_strcasecmp(v, "tandy") ? 2 : (!SDL_strcasecmp(v, "adlib") || !SDL_strcasecmp(v, "fm") ? 1 : 0);
        else if (!strcmp(k, "args")) snprintf(cfg->args, sizeof cfg->args, "%s", v);
        else if (!strcmp(k, "diagnostic_keys")) cfg->diag_keys = atoi(v) != 0;
        else if (!strcmp(k, "keyboard_flight")) cfg->kb_flight = !SDL_strcasecmp(v, "classic") || !strcmp(v, "0") ? 0 : 1;
        else if (!strcmp(k, "keyboard_stick_ramp")) { cfg->kb_ramp = (float)atof(v); if (cfg->kb_ramp < 0.05f) cfg->kb_ramp = 0.05f; if (cfg->kb_ramp > 3) cfg->kb_ramp = 3; }
        else if (!strcmp(k, "keyboard_stick_return")) { cfg->kb_return = (float)atof(v); if (cfg->kb_return < 0.02f) cfg->kb_return = 0.02f; if (cfg->kb_return > 3) cfg->kb_return = 3; }
        else if (!strcmp(k, "key_repeat_rate")) { cfg->key_rate = atof(v); if (cfg->key_rate < 2) cfg->key_rate = 2; if (cfg->key_rate > 30) cfg->key_rate = 30; }
        else if (!strcmp(k, "key_repeat_delay")) { cfg->key_delay = atof(v); if (cfg->key_delay < 250) cfg->key_delay = 250; if (cfg->key_delay > 1000) cfg->key_delay = 1000; }
    } else if (!strcmp(section, "display")) {
        if (!strcmp(k, "fullscreen")) cfg->fullscreen = atoi(v);
        else if (!strcmp(k, "width")) cfg->width = atoi(v);
        else if (!strcmp(k, "height")) cfg->height = atoi(v);
        else if (!strcmp(k, "scale")) cfg->scale_mode = !strcmp(v, "nearest") ? 0 : (!strcmp(v, "linear") ? 1 : 2);
        else if (!strcmp(k, "aspect")) cfg->aspect = atoi(v);
        else if (!strcmp(k, "integer")) cfg->integer_only = atoi(v);
        else if (!strcmp(k, "mouse_speed")) cfg->mouse_speed = (float)atof(v);
        else if (!strcmp(k, "show_fps")) cfg->show_fps = atoi(v);
        else if (!strcmp(k, "sky_bands")) cfg->sky_bands = atoi(v);
        else if (!strcmp(k, "ground_dots")) cfg->ground_dots = atoi(v);
        else if (!strcmp(k, "ground_dots_randomize")) cfg->ground_dots_randomize = atoi(v);
        else if (!strcmp(k, "ground_dots_spacing") && GAME.dots_spacing) { int n = atoi(v); cfg->ground_dots_spacing = n <= 0 ? GAME.dots_spacing : n < 80 ? 80 : n > 2000 ? 2000 : n; }
        else if (!strcmp(k, "ground_dots_sea")) cfg->ground_dots_sea = atoi(v);
        else if (!strcmp(k, "shader")) cfg->shader = shader_from_str(v);
        else if (!strcmp(k, "monitor")) cfg->monitor = !SDL_strcasecmp(v, "ega") ? 1 : (!SDL_strcasecmp(v, "vga") ? 0 : -1);
        else if (!strcmp(k, "renderer")) cfg->renderer_sdl = !SDL_strcasecmp(v, "sdl");
        else if (!strcmp(k, "hires")) { int n = atoi(v); cfg->hires = n <= 0 ? 0 : (n == 1 ? 4 : (n > 4 ? 4 : n)); }
        else if (!strcmp(k, "white_point")) { cfg->white_point = SDL_strcasecmp(v, "auto") ? atoi(v) : 0; if (cfg->white_point < 0) cfg->white_point = 0; if (cfg->white_point > 20000) cfg->white_point = 20000; }
        else if (GAME.ini_read) GAME.ini_read(cfg, k, v);
    } else if (!strcmp(section, "gamepad_layer")) {
        if (!strcmp(k, "lt")) snprintf(cfg->pad_layer[PB_LT], sizeof cfg->pad_layer[PB_LT], "%s", v);
        else if (!strcmp(k, "rt")) snprintf(cfg->pad_layer[PB_RT], sizeof cfg->pad_layer[PB_RT], "%s", v);
        else for (int i = 0; pad_names[i]; i++) if (!strcmp(k, pad_names[i])) snprintf(cfg->pad_layer[i], sizeof cfg->pad_layer[i], "%s", v);
    } else if (!strcmp(section, "gamepad")) {
        if (!strcmp(k, "lt")) snprintf(cfg->pad_lt, sizeof cfg->pad_lt, "%s", v);
        else if (!strcmp(k, "rt")) snprintf(cfg->pad_rt, sizeof cfg->pad_rt, "%s", v);
        else if (!strcmp(k, "deadzone")) cfg->deadzone = (float)atof(v);
        else if (!strcmp(k, "stick_curve")) cfg->stick_curve = (float)atof(v);
        else if (!strcmp(k, "stick_range")) cfg->stick_range = (float)atof(v);
        else if (!strcmp(k, "rightstick_views")) cfg->rstick_views = atoi(v);
        else if (!strcmp(k, "pointer_speed")) { cfg->pointer_speed = (float)atof(v); if (cfg->pointer_speed < 0.1f) cfg->pointer_speed = 0.1f; if (cfg->pointer_speed > 5) cfg->pointer_speed = 5; }
        else for (int i = 0; pad_names[i]; i++) if (!strcmp(k, pad_names[i])) snprintf(cfg->pad[i], sizeof cfg->pad[i], "%s", v);
    } else if (!strcmp(section, "joystick")) {
        if (!strcmp(k, "device")) snprintf(cfg->stk_device, sizeof cfg->stk_device, "%s", v);
        else if (!strcmp(k, "axis_x")) cfg->stk_ax_x = atoi(v);
        else if (!strcmp(k, "axis_y")) cfg->stk_ax_y = atoi(v);
        else if (!strcmp(k, "axis_throttle")) cfg->stk_ax_thr = *v ? atoi(v) : -1;
        else if (!strcmp(k, "axis_rudder")) cfg->stk_ax_rud = *v ? atoi(v) : -1;
        else if (!strcmp(k, "throttle_invert")) cfg->stk_thr_invert = atoi(v);
        else if (!strcmp(k, "deadzone")) cfg->stk_deadzone = (float)atof(v);
        else if (!strcmp(k, "hat_views")) cfg->stk_hat_views = atoi(v);
        else if (!strncmp(k, "button", 6)) { int b = atoi(k + 6); if (b >= 1 && b <= STK_BUTTONS) snprintf(cfg->stk[b - 1], sizeof cfg->stk[b - 1], "%s", v); }
    }
}

static void config_load(Config *cfg, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { config_write(path, cfg); return; }
    char line[512], section[32] = "";
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == ';' || *s == '#') continue;
        if (*s == '[') { snprintf(section, sizeof section, "%s", s + 1); char *e = strchr(section, ']'); if (e) *e = 0; continue; }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        config_set(cfg, section, k, v);
    }
    fclose(f);
}

/* ------------------------------------------------------------------ keys */
/* SDL scancode -> XT set 1 (bit 8 = E0 extended) */
static int sdl_to_xt(SDL_Scancode sc) {
    switch (sc) {
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_1: return 0x02; case SDL_SCANCODE_2: return 0x03; case SDL_SCANCODE_3: return 0x04;
    case SDL_SCANCODE_4: return 0x05; case SDL_SCANCODE_5: return 0x06; case SDL_SCANCODE_6: return 0x07;
    case SDL_SCANCODE_7: return 0x08; case SDL_SCANCODE_8: return 0x09; case SDL_SCANCODE_9: return 0x0A;
    case SDL_SCANCODE_0: return 0x0B; case SDL_SCANCODE_MINUS: return 0x0C; case SDL_SCANCODE_EQUALS: return 0x0D;
    case SDL_SCANCODE_BACKSPACE: return 0x0E; case SDL_SCANCODE_TAB: return 0x0F;
    case SDL_SCANCODE_Q: return 0x10; case SDL_SCANCODE_W: return 0x11; case SDL_SCANCODE_E: return 0x12;
    case SDL_SCANCODE_R: return 0x13; case SDL_SCANCODE_T: return 0x14; case SDL_SCANCODE_Y: return 0x15;
    case SDL_SCANCODE_U: return 0x16; case SDL_SCANCODE_I: return 0x17; case SDL_SCANCODE_O: return 0x18;
    case SDL_SCANCODE_P: return 0x19; case SDL_SCANCODE_LEFTBRACKET: return 0x1A; case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
    case SDL_SCANCODE_RETURN: return 0x1C; case SDL_SCANCODE_LCTRL: return 0x1D;
    case SDL_SCANCODE_A: return 0x1E; case SDL_SCANCODE_S: return 0x1F; case SDL_SCANCODE_D: return 0x20;
    case SDL_SCANCODE_F: return 0x21; case SDL_SCANCODE_G: return 0x22; case SDL_SCANCODE_H: return 0x23;
    case SDL_SCANCODE_J: return 0x24; case SDL_SCANCODE_K: return 0x25; case SDL_SCANCODE_L: return 0x26;
    case SDL_SCANCODE_SEMICOLON: return 0x27; case SDL_SCANCODE_APOSTROPHE: return 0x28; case SDL_SCANCODE_GRAVE: return 0x29;
    case SDL_SCANCODE_LSHIFT: return 0x2A; case SDL_SCANCODE_BACKSLASH: return 0x2B;
    case SDL_SCANCODE_Z: return 0x2C; case SDL_SCANCODE_X: return 0x2D; case SDL_SCANCODE_C: return 0x2E;
    case SDL_SCANCODE_V: return 0x2F; case SDL_SCANCODE_B: return 0x30; case SDL_SCANCODE_N: return 0x31;
    case SDL_SCANCODE_M: return 0x32; case SDL_SCANCODE_COMMA: return 0x33; case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35; case SDL_SCANCODE_RSHIFT: return 0x36; case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
    case SDL_SCANCODE_LALT: return 0x38; case SDL_SCANCODE_SPACE: return 0x39; case SDL_SCANCODE_CAPSLOCK: return 0x3A;
    case SDL_SCANCODE_F1: return 0x3B; case SDL_SCANCODE_F2: return 0x3C; case SDL_SCANCODE_F3: return 0x3D;
    case SDL_SCANCODE_F4: return 0x3E; case SDL_SCANCODE_F5: return 0x3F; case SDL_SCANCODE_F6: return 0x40;
    case SDL_SCANCODE_F7: return 0x41; case SDL_SCANCODE_F8: return 0x42; case SDL_SCANCODE_F9: return 0x43;
    case SDL_SCANCODE_F10: return 0x44; case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45; case SDL_SCANCODE_SCROLLLOCK: return 0x46;
    case SDL_SCANCODE_KP_7: return 0x47; case SDL_SCANCODE_KP_8: return 0x48; case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_MINUS: return 0x4A; case SDL_SCANCODE_KP_4: return 0x4B; case SDL_SCANCODE_KP_5: return 0x4C;
    case SDL_SCANCODE_KP_6: return 0x4D; case SDL_SCANCODE_KP_PLUS: return 0x4E; case SDL_SCANCODE_KP_1: return 0x4F;
    case SDL_SCANCODE_KP_2: return 0x50; case SDL_SCANCODE_KP_3: return 0x51; case SDL_SCANCODE_KP_0: return 0x52;
    case SDL_SCANCODE_KP_PERIOD: return 0x53; case SDL_SCANCODE_F11: return 0x57; case SDL_SCANCODE_F12: return 0x58;
    case SDL_SCANCODE_KP_ENTER: return 0x11C; case SDL_SCANCODE_RCTRL: return 0x11D; case SDL_SCANCODE_KP_DIVIDE: return 0x135;
    case SDL_SCANCODE_RALT: return 0x138; case SDL_SCANCODE_HOME: return 0x147; case SDL_SCANCODE_UP: return 0x148;
    case SDL_SCANCODE_PAGEUP: return 0x149; case SDL_SCANCODE_LEFT: return 0x14B; case SDL_SCANCODE_RIGHT: return 0x14D;
    case SDL_SCANCODE_END: return 0x14F; case SDL_SCANCODE_DOWN: return 0x150; case SDL_SCANCODE_PAGEDOWN: return 0x151;
    case SDL_SCANCODE_INSERT: return 0x152; case SDL_SCANCODE_DELETE: return 0x153;
    default: return 0;
    }
}

typedef struct { int mods; int key; int release_key; int joy; int release_mods; int rudder; int layer; int mouse; } Action;

static const struct { const char *name; int code; } key_names[] = {
        {"ESC", 0x01}, {"ENTER", 0x1C}, {"RETURN", 0x1C}, {"SPACE", 0x39}, {"TAB", 0x0F}, {"BACKSPACE", 0x0E},
        {"MINUS", 0x4A}, {"PLUS", 0x4E}, {"EQUALS", 0x0D}, {"COMMA", 0x33}, {"PERIOD", 0x34}, {"SLASH", 0x35},
        {"UP", 0x148}, {"DOWN", 0x150}, {"LEFT", 0x14B}, {"RIGHT", 0x14D},
        {"PGUP", 0x149}, {"PGDN", 0x151}, {"PAGEUP", 0x149}, {"PAGEDOWN", 0x151}, {"HOME", 0x147}, {"END", 0x14F},
        {"INSERT", 0x152}, {"DELETE", 0x153},
        {"CTRL", 0x1D}, {"ALT", 0x38}, {"SHIFT", 0x2A},   /* held on their own, e.g. with the stick's arrows */
        {"KP0", 0x52}, {"KP1", 0x4F}, {"KP2", 0x50}, {"KP3", 0x51}, {"KP4", 0x4B}, {"KP5", 0x4C},
        {"KP6", 0x4D}, {"KP7", 0x47}, {"KP8", 0x48}, {"KP9", 0x49}, {"KPPLUS", 0x4E}, {"KPMINUS", 0x4A},
        {"F1", 0x3B}, {"F2", 0x3C}, {"F3", 0x3D}, {"F4", 0x3E}, {"F5", 0x3F}, {"F6", 0x40}, {"F7", 0x41},
        {"F8", 0x42}, {"F9", 0x43}, {"F10", 0x44}, {"F11", 0x57}, {"F12", 0x58}, {NULL, 0}};
static const char key_row[] = "\x1b" "1234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./";
static int key_by_name(const char *n) {
    for (int i = 0; key_names[i].name; i++) if (!SDL_strcasecmp(key_names[i].name, n)) return key_names[i].code;
    if (strlen(n) == 1) {
        const char *row = key_row;
        char ch = (char)tolower((unsigned char)n[0]);
        for (int i = 0; i < 0x35; i++) if (row[i] == ch && ch) return i + 1;
    }
    return 0;
}

/* the name of a key for the ini file; "" = it has none */
static void name_of_key(int code, char *out, size_t n) {
    for (int i = 0; key_names[i].name; i++) if (key_names[i].code == code) { snprintf(out, n, "%s", key_names[i].name); return; }
    char ch = code >= 1 && code <= 0x35 ? key_row[code - 1] : 0;
    snprintf(out, n, "%c", ch > ' ' ? toupper((unsigned char)ch) : 0);
}
static void parse_one(const char *s, int *mods, int *key, int *joy) {
    char buf[32]; snprintf(buf, sizeof buf, "%s", s);
    char *p = buf;
    *mods = 0; *key = 0; *joy = 0;
    for (;;) {
        if (!SDL_strncasecmp(p, "ALT+", 4)) { *mods |= 1; p += 4; }
        else if (!SDL_strncasecmp(p, "CTRL+", 5)) { *mods |= 2; p += 5; }
        else if (!SDL_strncasecmp(p, "SHIFT+", 6)) { *mods |= 4; p += 6; }
        else break;
    }
    if (!SDL_strncasecmp(p, "joy", 3)) { *joy = atoi(p + 3); return; }
    *key = key_by_name(p);
}

static Action parse_action(const char *s) {
    Action a; memset(&a, 0, sizeof a);
    if (!SDL_strcasecmp(s, "RUDDER")) { a.rudder = 1; return a; } /* analog rudder (triggers) */
    if (!SDL_strcasecmp(s, "layer")) { a.layer = 1; return a; }  /* hold for [gamepad_layer] */
    if (!SDL_strcasecmp(s, "click")) { a.mouse = 1; return a; }  /* left mouse button */
    if (!SDL_strcasecmp(s, "rclick")) { a.mouse = 2; return a; } /* right mouse button */
    if (!s[0] || !SDL_strcasecmp(s, "none")) return a;
    char buf[32]; snprintf(buf, sizeof buf, "%s", s);
    char *slash = strchr(buf, '/');
    if (slash && slash != buf) {
        *slash = 0;
        int j; parse_one(slash + 1, &a.release_mods, &a.release_key, &j);
    }
    parse_one(buf, &a.mods, &a.key, &a.joy);
    return a;
}

/* ------------------------------------------------------------------ app */
typedef struct {
    Config cfg;
    Machine *m;
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex, *sharp;
    int tex_w, tex_h, sharp_k;
    SDL_AudioStream *audio;      /* the emulated PC's sound, filled by the main loop */
    SDL_AudioStream *src_audio;  /* the game's own sound source (GameInfo.audio), filled by SDL's audio thread */
    void *src;
    SDL_Gamepad *pad;
    Action pad_act[32], lt_act, rt_act;
    Action pad_layer_act[32];  /* [gamepad_layer]: while a 'layer' button is held */
    Action pad_held[32];       /* the action a held button started (its release ends it) */
    int layer_held;
    int mouse_bits[3];         /* mouse buttons held by the mouse, the gamepad or stick, the game profile */
    int stick_keys[4];         /* PAD_ACTION: arrow keys held by the left stick (L R U D) */
    int mod_arrow;             /* PAD_ACTION: actions held that are a modifier + an arrow key */
    double pad_last_ms;
    int monitor_ega;           /* the monitor in use, -1 = not set yet */
    int joy_buttons;
    uint8_t pad_route[32]; /* where a held pad button went: 0 none, 1 mouse, 2 its action */
    int view_dir;          /* direction of the right stick or hat + 1 (1 = centre, 0 = not yet seen) */
    int rs_view, hat_view; /* view asked for by the right stick / the hat, 0 = none */
    SDL_Joystick *stick;   /* flight stick (a joystick that is not a gamepad) */
    SDL_JoystickID stick_id;
    Action stk_act[STK_BUTTONS];
    uint8_t stk_route[STK_BUTTONS], stk_held[STK_BUTTONS];
    float stk_x, stk_y; int stk_ok;
    SDL_Joystick *cand[4]; int ncand; Uint64 cand_t0[4]; float cand_rest[4][8]; /* joysticks not moved yet */
    float thr_lever; int thr_seen, thr_active, thr_wait, thr_expect, thr_open; double thr_next, thr_ref, thr_miss, thr_tap;
    double lt_next, rt_next;
    int lt_down, rt_down;
    int rudder_state;      /* rudder sent to the game: -2 hard left .. 0 centre .. 2 hard right */
    int rudder_hint_shown;
    SDL_FRect dst;
    uint32_t *frame;
    int paused_focus;
    char base[1024];
    char status[128];
    Uint64 status_until;
    int captured;
    float mouse_fx, mouse_fy;
    int pointing, recapture, point_btn; Uint64 pointer_ms; /* GameInfo.mouse_menu; when the pointer last moved */
    double fps;            /* 3D frames per second, -1 = not in 3D */
    char ini_path[1200];
    int game_joy;          /* game was started with joystick enabled */
    Recorder rec; int recording; Uint64 rec_start, rec_next; char rec_name[64];
    char args[128];
    int kb_held[4], kb_taken[4]; /* left, right, up, down */
    float kb_x, kb_y;
    float pad_x, pad_y; int pad_ok;
    uint64_t fps_frames;
    double tempo;          /* emulated time / real time over the last second */
    double tempo_emu0;
    int tempo_paused;
    Uint64 fps_t0;
    CrtGL *gl;             /* OpenGL presentation (CRT shaders); NULL = SDL renderer */
    const char *shader_name;
    int frames_presented;
    uint32_t *hframe;      /* high-resolution picture, up to 1280x800 */
    int hires_told;        /* "not supported" message shown */
    double refresh;        /* monitor refresh rate (Hz), 0 unknown */
    int pace_n;            /* monitor frames per game frame, 0 = no pacing */
    int pace_kmore;        /* the same in timer ticks per frame (frame_pacing=off) */
    int pace_fits;         /* frame_rate itself fits the monitor: frame_pacing on and off are the same */
    int pace_more;         /* of which added because the game cannot keep up (fps_by_clock) */
    double pace_rate;      /* frame rate given to the machine */
    double pace_wall, pace_emu, pace_avg;
    double top_mips;       /* the CPU speed for now, see speed_reserve */
    double sr_run; uint64_t sr_ic;
    Uint64 refresh_check;
    int refresh_told;      /* refresh rate for which "frame pacing off" was shown */
    char gl_error[512];
    int menu;              /* the settings menu is open: the game is held */
    int menu_capture;      /* the mouse was captured before */
    int menu_save;         /* 1 = changed since the ini file was written */
    char menu_key[SDL_SCANCODE_COUNT];   /* keys pressed in the menu: the game does not see them let go either */
    int menu_dir; Uint64 menu_next;      /* direction held on the gamepad or stick, and when it repeats */
    unsigned menu_stick_btn;             /* buttons of the stick held */
    int menu_trig;                       /* triggers held: 1 left, 2 right */
    int menu_waited; float menu_rest[16]; /* waiting for an axis: where they were */
    SDL_FRect menu_at;     /* where the menu is in the window, in pixels */
    SDL_Texture *menu_tex; /* SDL renderer */
    Uint64 hello_until;    /* the line at the start about the menu; 0 = not shown yet */
} App;

/* SDL's audio thread asks for more of the game's own sound: make exactly that much */
static void SDLCALL src_feed(void *ud, SDL_AudioStream *st, int additional, int total) {
    (void)total;
    int16_t buf[1024 * 2];
    int frames = (additional + 3) / 4;
    while (frames > 0) {
        int n = frames < 1024 ? frames : 1024;
        GAME.audio->render(ud, buf, n);
        SDL_PutAudioStreamData(st, buf, n * 4);
        frames -= n;
    }
}

static void send_key(App *a, int code, int down) {
    if (!code) return;
    machine_key(a->m, code & 0xFF, (code & 0x100) != 0, down);
}
static void send_mods(App *a, int mods, int down) {
    if (mods & 2) send_key(a, 0x1D, down);
    if (mods & 1) send_key(a, 0x38, down);
    if (mods & 4) send_key(a, 0x2A, down);
}
static void tap(App *a, int mods, int key) {
    send_mods(a, mods, 1);
    send_key(a, key, 1);
    send_key(a, key, 0);
    send_mods(a, mods, 0);
}

/* the mouse buttons the game sees: those of the mouse (src 0), of the
 * gamepad and stick (1) and those the game profile holds (2) together */
static void mouse_bits(App *a, int src, int bits, int down) {
    if (down) a->mouse_bits[src] |= bits; else a->mouse_bits[src] &= ~bits;
    machine_mouse_buttons(a->m, a->mouse_bits[0] | a->mouse_bits[1] | a->mouse_bits[2]);
}

static const int arrow_codes[4] = {0x14B, 0x14D, 0x148, 0x150}; /* L R U D */
static int is_arrow(int k) { return k == 0x148 || k == 0x150 || k == 0x14B || k == 0x14D; }
/* PAD_ACTION: while a button holds a modifier + arrow key (an attack in
 * Blade Warrior: Ctrl + arrow), the arrows the left stick holds are let go,
 * so that the game sees exactly that combination */
static void stick_keys_pause(App *a, int pause) {
    for (int i = 0; i < 4; i++) if (a->stick_keys[i]) send_key(a, arrow_codes[i], !pause);
}

static void do_action(App *a, Action *act, int down) {
    if (act->mouse) { mouse_bits(a, 1, act->mouse, down); return; }
    if (GAME.pad_style == PAD_ACTION && act->mods && is_arrow(act->key) && !act->release_key) {
        if (down) { if (!a->mod_arrow++) stick_keys_pause(a, 1); }
        else {
            send_key(a, act->key, 0); send_mods(a, act->mods, 0);
            if (a->mod_arrow > 0 && !--a->mod_arrow) stick_keys_pause(a, 0);
            return;
        }
    }
    if (act->joy) {
        int bit = 1 << (act->joy - 1);
        if (down) a->joy_buttons |= bit; else a->joy_buttons &= ~bit;
        return;
    }
    if (down) {
        send_mods(a, act->mods, 1);
        send_key(a, act->key, 1);
        if (act->release_key) { send_key(a, act->key, 0); send_mods(a, act->mods, 0); }
    } else {
        if (act->release_key) tap(a, act->release_mods, act->release_key);
        else { send_key(a, act->key, 0); send_mods(a, act->mods, 0); }
    }
}

static void update_layout(App *a) {
    if (a->gl) return; /* computed for every frame in crtgl_frame */
    int ww, wh;
    SDL_GetRenderOutputSize(a->ren, &ww, &wh);
    double src_w = 320, src_h = a->cfg.aspect ? 240 : 200;
    if (a->tex_h <= 400 && a->tex_w >= 640 && a->tex_w <= 720) { src_w = 640; src_h = a->cfg.aspect ? 480 : 400; }
    double s = SDL_min(ww / src_w, wh / src_h);
    if (a->cfg.integer_only && s >= 1) s = SDL_floor(s);
    a->dst.w = (float)(src_w * s); a->dst.h = (float)(src_h * s);
    a->dst.x = (float)((ww - a->dst.w) / 2); a->dst.y = (float)((wh - a->dst.h) / 2);
}

static void update_title(App *a) {
    char title[256];
    int n = snprintf(title, sizeof title, "%s v" APP_VERSION, APP_NAME);
    if (a->tempo > 0) n += snprintf(title + n, sizeof title - n, "  |  speed %.0f%%", a->tempo * 100);
    if (a->fps >= 0) n += snprintf(title + n, sizeof title - n, "  |  fps %.0f", a->fps);
    else n += snprintf(title + n, sizeof title - n, "  |  fps -");
    n += snprintf(title + n, sizeof title - n, "  |  CPU %.3g MIPS", a->m ? (a->m->phase_ips > 0 ? a->m->phase_ips : a->m->ips) : a->cfg.mips);
    if (GAME.title && a->m) {
        char extra[128] = "";
        GAME.title(a->m, extra, sizeof extra);
        if (extra[0]) n += snprintf(title + n, sizeof title - n, "  |  %s", extra);
    }
    if (a->status[0]) snprintf(title + n, sizeof title - n, "  |  %s", a->status);
    SDL_SetWindowTitle(a->win, title);
}

/* Frame pacing: the frame rate as used is frame_rate, or with frame_pacing
 * the nearest rate that divides the monitor's refresh rate, so that every
 * game frame stays on the screen for the same number of refreshes. Only when
 * the main loop runs at the refresh rate (vsync), else frame_rate as is. */
static void set_status(App *a, const char *msg);
/* the frame rate as the game gets it: the emulated monitor's refresh rate
 * (frame_by_retrace) or a hold of the frame-present routine */
static void set_game_rate(App *a, double r) {
    if (GAME.frame_by_retrace) machine_set_retrace(a->m, r, 1);
    else machine_set_frame_rate(a->m, r);
}
/* frame_pacing=off, for a game that moves by the clock: where frame_rate does
 * not fit the monitor (60 on 144 Hz) it is kept, and every frame still lasts
 * the same whole number of the game's timer ticks (the timer at most 2%
 * faster or slower). So the world moves by even steps; only the time a frame
 * stays on the screen varies, 2 and 3 refreshes by turns. Returns 0 where
 * frame_rate fits the monitor (then as "on") or no number of ticks fits it. */
static int apply_rate_ticks(App *a) {
    a->pace_fits = 0;
    double want = a->cfg.frame_rate;
    if (!GAME.fps_by_clock || want <= 0) return 0;
    if (a->refresh >= 30) {
        int n = (int)(a->refresh / want + 0.5);
        a->pace_fits = n >= 1 && fabs(a->refresh / n / want - 1.0) <= 0.03;
    }
    if (a->cfg.frame_pacing || a->pace_fits || !machine_in_3d(a->m)) return 0;
    double th = machine_timer_hz(a->m);
    int k0 = (int)(th / want + 0.5);
    if (th <= 30 || k0 < 1 || fabs(k0 * want / th - 1.0) > 0.02) return 0;
    double scale = k0 * want / th, tick = 1e6 / (th * scale), w = machine_pace_work(a->m);
    /* a tick more per frame while the game cannot draw them in time (60, 48, 40) */
    int k = k0 + a->pace_kmore, need = w > 0 ? (int)ceil(w * 1.05 / tick) : 0, cap = (int)(th / 15);
    if (need > k) k = need;
    else if (k > k0 && w > 0 && w * 1.2 <= (k - 1) * tick) k--;
    if (k > cap) k = cap;
    if (k < k0) k = k0;
    a->pace_kmore = k - k0;
    /* the emulation still advances by whole refreshes (with vsync) */
    a->pace_n = a->refresh >= 30 && a->pace_avg > 0.7 / a->refresh ? 1 : 0;
    machine_set_tick_lock(a->m, scale, k);
    double r = th * scale / k;
    if (r != a->pace_rate) { a->pace_rate = r; set_game_rate(a, r); }
    return 1;
}
static void apply_rate(App *a) {
    a->pace_n = 0;
    if (apply_rate_ticks(a)) { machine_set_show_lock(a->m, 0, 0, 0); return; }
    if ((a->cfg.frame_pacing || a->pace_fits) && a->cfg.frame_rate > 0 && a->refresh >= 30 && a->pace_avg > 0.7 / a->refresh) {
        /* the number of refreshes per frame that comes closest to frame_rate;
         * more than 12% off (e.g. 30 fps on a 75 Hz monitor: 25 or 37.5) would
         * change the speed of a game that runs per frame too much, so then
         * frame_rate is kept as it is */
        int n = (int)(a->refresh / a->cfg.frame_rate + 0.5);
        if (n < 1) n = 1;
        double off = fabs(a->refresh / n / a->cfg.frame_rate - 1.0);
        if (off <= 0.12 || GAME.fps_by_clock) a->pace_n = n;   /* 27 on 60 Hz (30) and 30 on 100 Hz (33.3) are 11% off */
        if (!a->pace_n && a->refresh_told != (int)a->refresh) {
            char msg[128];
            snprintf(msg, sizeof msg, "Frame pacing off: no frame rate near %g fits %.0f Hz", a->cfg.frame_rate, a->refresh);
            set_status(a, msg);
            a->refresh_told = (int)a->refresh;
        }
    }
    /* a game that moves by the clock and cannot draw its frames that fast
     * (a busy sky at the CPU speed set) gets a lower rate that still divides
     * the refresh rate: every frame stays on the screen equally long, and
     * the picture moves evenly, if less often. Back up when the frames fit
     * again with room to spare. */
    if (GAME.fps_by_clock && a->pace_n) {
        double w = machine_pace_work(a->m), step = 1e6 / a->refresh;
        /* one frame in ten a little late is better than a much lower rate */
        int cur = a->pace_n + a->pace_more, need = w > 0 ? (int)ceil(w * 0.9 / step) : 0;
        if (need > cur) cur = need;
        else if (cur > a->pace_n && w > 0 && w * 1.05 <= (cur - 1) * step) cur--;
        int cap = (int)(a->refresh / 15);
        if (cap < a->pace_n) cap = a->pace_n;
        if (cur > cap) cur = cap;
        if (cur < a->pace_n) cur = a->pace_n;
        a->pace_more = cur - a->pace_n;
        a->pace_n = cur;
    }
    /* Such a game counts the time in ticks of its own timer (SWOTL: 237 Hz).
     * At 72 frames per second that is 3.3 ticks per frame: 3, 3 and 4 by
     * turns, and the world moves by uneven steps (the fields tremble). So
     * the rate goes to one with a whole number of ticks per frame, with the
     * timer at most 2% faster or slower to make it fit exactly (60 frames,
     * 4 ticks at 240 Hz; 48 on 144 Hz, 5 ticks), and the frames are locked
     * to the ticks. No such rate within two steps: as before, unlocked. */
    int lock = 0; double scale = 1.0;
    if (GAME.fps_by_clock && a->pace_n && machine_in_3d(a->m)) {
        double th = machine_timer_hz(a->m);
        for (int n = a->pace_n; n <= a->pace_n + 2 && th > 30; n++) {
            double fps = a->refresh / n;
            int k = (int)(th / fps + 0.5);
            if (k < 1) continue;
            double sc = k * fps / th;
            if (fabs(sc - 1.0) <= 0.02) { a->pace_n = n; lock = k; scale = sc; break; }
        }
    }
    machine_set_tick_lock(a->m, scale, lock);
    double r = a->pace_n ? a->refresh / a->pace_n : a->cfg.frame_rate;
    if (r != a->pace_rate) { a->pace_rate = r; set_game_rate(a, r); }
    /* and every frame on the screen equally long, whatever the work it took */
    machine_set_show_lock(a->m, a->refresh > 0 ? 1e6 / a->refresh : 0, (GAME.fps_by_clock ? lock : GAME.even_frames) ? a->pace_n : 0,
                          GAME.fps_by_clock && a->cfg.hires && a->pace_n > 1);
}
/* A game that moves by the clock may use a faster CPU than the ini file says
 * when a busy sky asks for it: rather that than half the frames (on a monitor
 * of 144 Hz the next even rate below 48 is 24). As much as this computer can
 * emulate and still show every refresh; called once a second. */
static void speed_reserve(App *a) {
    double ns = 0, top = a->cfg.mips;
    uint64_t ic = a->m->cpu.icount;
    if (ic > a->sr_ic + 5000000) ns = a->sr_run * 1e9 / (double)(ic - a->sr_ic);
    a->sr_run = 0; a->sr_ic = ic;
    if (GAME.fps_by_clock && a->pace_n && a->cfg.frame_rate > 0 && ns > 0 && machine_in_3d(a->m)) {
        double period = (a->pace_n - a->pace_more > 0 ? (int)(a->refresh / a->cfg.frame_rate + 0.5) : a->pace_n) * 1e6 / a->refresh;
        if (period < 1e6 / a->refresh) period = 1e6 / a->refresh;
        double w = machine_pace_work(a->m), need = w * a->m->ips / (0.85 * period), can = 900.0 / ns;
        if (can > a->cfg.mips * 1.5) can = a->cfg.mips * 1.5;
        if (need > can) need = can;
        if (need > top) top = need;
        if (top < a->top_mips * 0.97) top = a->top_mips * 0.97;   /* down again slowly */
    }
    if (top > a->top_mips && a->m->ips >= a->top_mips * 0.99) machine_set_speed(a->m, top);
    a->top_mips = top;
    if (a->m->ips > top) machine_set_speed(a->m, top);
}
static void check_refresh(App *a) {
    SDL_DisplayID d = SDL_GetDisplayForWindow(a->win);
    const SDL_DisplayMode *dm = d ? SDL_GetCurrentDisplayMode(d) : NULL;
    a->refresh = dm ? dm->refresh_rate : 0;
    speed_reserve(a);
    apply_rate(a);
}

static void set_status(App *a, const char *msg) {
    snprintf(a->status, sizeof a->status, "%s", msg);
    a->status_until = SDL_GetTicks() + 2500;
    update_title(a);
}

/* ------------------------------------------------------------------ host API (host.h) */
static void ini_set(const char *path, const char *section, const char *key, const char *value);
static App *the_app;
void host_status(const char *msg) { if (the_app) set_status(the_app, msg); }
void host_ini_set(const char *section, const char *key, const char *value) { if (the_app) ini_set(the_app->ini_path, section, key, value); }
void host_send_key(int xt, int down) { if (the_app) send_key(the_app, xt, down); }
Config *host_config(void) { return the_app ? &the_app->cfg : NULL; }
void host_title(void) { if (the_app) update_title(the_app); }
static void mouse_bits(App *a, int src, int bits, int down);
void host_mouse_buttons(int buttons) {
    if (!the_app) return;
    mouse_bits(the_app, 2, 7, 0);
    mouse_bits(the_app, 2, buttons, 1);
}
int host_pad_layer(void) { return the_app && the_app->layer_held; }
void host_toggle_monitor(void) {
    App *a = the_app;
    if (!a) return;
    a->cfg.monitor = !a->monitor_ega;
    a->monitor_ega = a->cfg.monitor;
    if (a->gl) crtgl_set_monitor(a->gl, a->cfg.monitor);
    ini_set(a->ini_path, "display", "monitor", a->cfg.monitor ? "ega" : "vga");
    a->shader_name = NULL;
    set_status(a, a->cfg.monitor ? "EGA monitor (saved)" : "VGA monitor (saved)");
}
void host_warp_pointer(double fx, double fy) {
    App *a = the_app;
    if (!a || !GAME.mouse_absolute || a->dst.w <= 0 || !(SDL_GetWindowFlags(a->win) & SDL_WINDOW_MOUSE_FOCUS)) return;
    float d = SDL_GetWindowPixelDensity(a->win);
    if (d <= 0) d = 1;
    SDL_WarpMouseInWindow(a->win, (float)((a->dst.x + fx * a->dst.w) / d), (float)((a->dst.y + fy * a->dst.h) / d));
}
void host_path(const char *name, char *out, size_t n) { snprintf(out, n, "%s%s", the_app ? the_app->base : "", name); }
void host_ini_set_file(const char *name, const char *section, const char *key, const char *value) {
    char p[1300]; host_path(name, p, sizeof p);
    ini_set(p, section, key, value);
}

/* GameInfo.mouse_menu: the pointer is free in the menus and as before outside
 * them; it goes away when it lies still */
static void point_at(App *a, float mx, float my) {
    if (a->dst.w <= 0 || a->dst.h <= 0) return;
    float d = SDL_GetWindowPixelDensity(a->win);
    double fx = (mx * d - a->dst.x) / a->dst.w, fy = (my * d - a->dst.y) / a->dst.h;
    int in = fx >= 0 && fx < 1 && fy >= 0 && fy < 1;
    if (!in) { fx = fx < 0 ? 0 : fx > 0.9999 ? 0.9999 : fx; fy = fy < 0 ? 0 : fy > 0.9999 ? 0.9999 : fy; }
    GAME.mouse_at(a->m, fx, fy, in ? a->point_btn : 0);
}
static void pointer_look(App *a) {
    if (!GAME.mouse_menu) return;
    int on = GAME.mouse_menu(a->m);
    if (on != a->pointing) {
        a->pointing = on;
        a->point_btn = 0;
        if (on) { a->recapture = a->captured; mouse_bits(a, 0, 7, 0); }
        a->captured = !on && (a->recapture || a->cfg.fullscreen) && (SDL_GetWindowFlags(a->win) & SDL_WINDOW_INPUT_FOCUS);
        SDL_SetWindowRelativeMouseMode(a->win, a->captured);
    }
    if (a->captured) return;
    if (SDL_GetTicks() > a->pointer_ms + 3000) SDL_HideCursor(); else SDL_ShowCursor();
}

static void set_capture(App *a, int on) {
    if (a->menu) { a->menu_capture = on; return; }   /* once the menu closes */
    if (a->pointing) return;
    if (GAME.mouse_absolute) return;   /* the pointer in the window is the game's */
    if (on == a->captured) return;
    a->captured = on;
    SDL_SetWindowRelativeMouseMode(a->win, on);
    if (on) set_status(a, "Mouse captured - Ctrl+F10 releases it");
}

/* a line of text over the picture, in the characters of the settings menu
 * (8 x 16), as large as the window asks for. line 0, 1 ... from the top; at
 * the left, or right = 1 at the right */
static void text_box(App *a, int line, int right, const char *txt, uint32_t col) {
    enum { MAXC = 160, TW = MAXC * 8 + 8, TH = 20 };
    static uint32_t buf[TW * TH];
    int n = (int)strlen(txt), ow, oh;
    if (n > MAXC) n = MAXC;
    int bw = n * 8 + 8;
    for (int i = 0; i < bw * TH; i++) buf[i] = 0xC8000000u; /* black, alpha 200 */
    for (int c = 0; c < n; c++) {
        const uint8_t *g = menu_font((uint8_t)txt[c]);
        for (int yy = 0; yy < 16; yy++) for (int xx = 0; xx < 8; xx++) if (g[yy] & (0x80 >> xx)) buf[(2 + yy) * bw + 4 + c * 8 + xx] = col;
    }
    if (a->gl) crtgl_output_size(a->gl, &ow, &oh); else SDL_GetRenderOutputSize(a->ren, &ow, &oh);
    /* 16 x 32 pixels on a screen of 1440 lines, in steps of a quarter */
    float k = SDL_floorf(oh / 720.0f * 4 + 0.5f) / 4;
    if (k < 1) k = 1;
    if (bw * k > ow - 16) k = SDL_max((ow - 16) / (float)bw, 0.5f);
    int w = (int)(bw * k), h = (int)(TH * k), x = right ? ow - w - 8 : 8, y = 8 + line * (h + 4), smooth = k != SDL_floorf(k);
    if (a->gl) { crtgl_overlay_to(a->gl, buf, bw, TH, x, y, w, h, smooth); return; }
    static SDL_Texture *tex;
    if (!tex) {
        tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, TW, TH);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    }
    SDL_Rect part = {0, 0, bw, TH};
    SDL_FRect from = {0, 0, (float)bw, TH}, to = {(float)x, (float)y, (float)w, (float)h};
    SDL_SetTextureScaleMode(tex, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    SDL_UpdateTexture(tex, &part, buf, bw * 4);
    SDL_RenderTexture(a->ren, tex, &from, &to);
}

/* the messages over the picture: at the start how to open the menu, below it
 * what there is to report, and at the right the frame rate */
static int hello(App *a) {
    if (a->menu || !menu_hint()) a->hello_until = 1;
    if (!a->hello_until) a->hello_until = SDL_GetTicks() + 8000;
    return SDL_GetTicks() < a->hello_until;
}
static void messages(App *a) {
    int line = 0;
    if (hello(a)) text_box(a, line++, 0, "Press Ctrl+M for the enhanced settings menu", 0xFF78E6FFu);
    if (a->status[0] && SDL_GetTicks() < a->status_until) text_box(a, line, 0, a->status, 0xFF78E6FFu);
    else if (a->status[0]) { a->status[0] = 0; update_title(a); }
    if (a->cfg.show_fps) {
        char txt[96];
        if (a->fps >= 0) snprintf(txt, sizeof txt, "speed %.0f%%  fps %.0f  CPU %.3g MIPS", a->tempo * 100, a->fps, a->m->ips);
        else snprintf(txt, sizeof txt, "speed %.0f%%  fps -  CPU %.3g MIPS", a->tempo * 100, a->m->ips);
        text_box(a, 0, 1, txt, 0xFFA0FFA0u);
    }
}

#ifdef CORE_DIAG_TIMING
/* a diagnostic build: where the time of each refresh goes, summed up in
 * timing-summary.log every ten seconds of flight */
static double dg_compose, dg_draw, dg_swap;
#include <cpuid.h>
static double dg_now(void) { return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); }
static int dg_cmp(const void *x, const void *y) { double p = *(const double *)x, q = *(const double *)y; return p < q ? -1 : p > q; }
static void dg_loop(App *a, double dt, double run) {
    static uint64_t ic0; static double runsum;
    static FILE *f; static double v[5][8192], t0; static int n, missed, sec;
    static uint64_t f0; static uint32_t s0[8], r0[8];
    Machine *m = a->m;
    if (!machine_in_3d(m)) { n = 0; return; }
    double now = dg_now();
    if (!f) {
        char p[1200]; snprintf(p, sizeof p, "%stiming-summary.log", a->base); f = fopen(p, "w");
        if (!f) return;
        int w = 0, h = 0; SDL_GetWindowSizeInPixels(a->win, &w, &h);
        fprintf(f, "%s %s, refresh %.2f Hz, window %dx%d, %d cores, sse4.1 %d avx2 %d, %s\n", GAME.name, APP_VERSION, a->refresh, w, h,
                SDL_GetNumLogicalCPUCores(), SDL_HasSSE41(), SDL_HasAVX2(), a->gl ? crtgl_info(a->gl) : "sdl");
        fprintf(f, "frame_rate %g frame_pacing %d hires %d shader %s mips %g dots %d\n", a->cfg.frame_rate, a->cfg.frame_pacing, a->cfg.hires, shader_to_str(a->cfg.shader), a->cfg.mips, a->cfg.ground_dots);
        unsigned id[13] = {0};
        for (unsigned k = 0; k < 3; k++) __get_cpuid(0x80000002u + k, &id[k * 4], &id[k * 4 + 1], &id[k * 4 + 2], &id[k * 4 + 3]);
        fprintf(f, "%s\n", (char *)id);
        fprintf(f, "times in ms per refresh: median/95%%/max\n");
    }
    if (!n) { t0 = now; missed = 0; ic0 = m->cpu.icount; runsum = 0; f0 = machine_frames(m); memcpy(s0, m->show_gaps, sizeof s0); memcpy(r0, m->ready_gaps, sizeof r0); }
    if (n < 8192) {
        v[0][n] = dt * 1000; v[1][n] = run * 1000; v[2][n] = dg_compose; v[3][n] = dg_draw; v[4][n] = dg_swap; n++;
        if (n > 1 && a->refresh > 0 && dt * a->refresh > 1.5) missed++;
    }
    if (n > 1) runsum += run;
    if (now - t0 < 10000) return;
    fprintf(f, "%4d s: fps %.1f of %.1f, refreshes %d missed %d, mips %.0f, work95 %.1f |", sec += 10, (double)(machine_frames(m) - f0) * 1000 / (now - t0), a->pace_rate, n, missed, m->ips, machine_pace_work(m) / 1000);
    static const char *nm[5] = {"loop", "emulation", "compose", "draw", "swap"};
    for (int k = 0; k < 5; k++) { qsort(v[k], (size_t)n, sizeof(double), dg_cmp); fprintf(f, " %s %.1f/%.1f/%.1f", nm[k], v[k][n / 2], v[k][n * 95 / 100], v[k][n - 1]); }
    fprintf(f, " | ns/instr %.1f", runsum * 1e9 / (double)(m->cpu.icount - ic0 + 1));
    fprintf(f, " | shown after");
    for (int k = 0; k < 8; k++) if (m->show_gaps[k] - s0[k]) fprintf(f, " %d:%u", k, m->show_gaps[k] - s0[k]);
    fprintf(f, " | ready after");
    for (int k = 0; k < 8; k++) if (m->ready_gaps[k] - r0[k]) fprintf(f, " %d:%u", k, m->ready_gaps[k] - r0[k]);
    fprintf(f, "\n"); fflush(f);
    n = 0;
}
#endif

/* the settings menu lies over the finished picture, after the CRT shader, so
 * its characters stay sharp: whole pixels where the window has room */
static uint32_t *menu_picture(App *a, int *smooth) {
    static uint32_t buf[MENU_W * MENU_H];
    int ow, oh;
    if (a->gl) crtgl_output_size(a->gl, &ow, &oh); else SDL_GetRenderOutputSize(a->ren, &ow, &oh);
    /* it may stick out of the picture a little, not out of the window */
    float s = SDL_min(SDL_min((float)ow / MENU_W, (float)oh / MENU_H), a->dst.w * 1.1f / MENU_W), n = SDL_floorf(s);
    *smooth = n < s * 0.8f;   /* a whole number would be much too small */
    if (!*smooth) s = n;
    a->menu_at.w = SDL_floorf(MENU_W * s); a->menu_at.h = SDL_floorf(MENU_H * s);
    a->menu_at.x = SDL_floorf(a->dst.x + (a->dst.w - a->menu_at.w) / 2);
    a->menu_at.y = SDL_floorf(a->dst.y + (a->dst.h - a->menu_at.h) / 2);
    menu_draw(buf);
    return buf;
}

static void present_gl(App *a, const uint32_t *img, int w, int h) {
#ifdef CORE_DIAG_TIMING
    double dg0 = dg_now();
#endif
    int shader = a->cfg.shader;
    const char *nm = crtgl_frame(a->gl, img, w, h, img == a->hframe, shader, a->cfg.scale_mode,
                                 a->cfg.aspect, a->cfg.integer_only, &a->dst);
    static int last_hi;
    int hi = img == a->hframe;
    if (nm[0] && nm != a->shader_name) {
        /* not when only the 3D view switched between resolutions */
        if (a->shader_name && shader != SHADER_NONE && hi == last_hi && !hello(a)) {
            char msg[96]; snprintf(msg, sizeof msg, "Display: %s", nm);
            set_status(a, msg);
        }
        a->shader_name = nm;
    }
    last_hi = hi;
    if (a->menu) {
        int smooth;
        const uint32_t *p = menu_picture(a, &smooth);
        crtgl_overlay_to(a->gl, p, MENU_W, MENU_H, (int)a->menu_at.x, (int)a->menu_at.y, (int)a->menu_at.w, (int)a->menu_at.h, smooth);
    }
    messages(a);
    a->frames_presented++;
    const char *gs = getenv("LWAC_DEBUG_GLSHOT");
    if (gs && a->frames_presented > 3 && a->m->time_us >= atof(gs) * 1e6) { /* emulated seconds */
        /* test hook: save the window contents once */
        static int done;
        if (!done) {
            int ww, wh; crtgl_output_size(a->gl, &ww, &wh);
            uint8_t *px = malloc((size_t)ww * wh * 4);
            crtgl_read(a->gl, px, ww, wh);
            char fn[1200]; snprintf(fn, sizeof fn, "%sglshot.ppm", a->base);
            FILE *f = fopen(fn, "wb");
            if (f) {
                fprintf(f, "P6 %d %d 255\n", ww, wh);
                for (int i = 0; i < ww * wh; i++) fwrite(px + i * 4, 1, 3, f);
                fclose(f);
            }
            free(px);
            fprintf(stderr, "[glshot] %dx%d %s (%s)\n", ww, wh, nm, crtgl_info(a->gl));
            done = 1;
        }
    }
#ifdef CORE_DIAG_TIMING
    double dg1 = dg_now(); dg_draw = dg1 - dg0;
#endif
    crtgl_swap(a->gl);
#ifdef CORE_DIAG_TIMING
    dg_swap = dg_now() - dg1;
#endif
}

static void present(App *a) {
    int w, h;
    if (!machine_render(a->m, a->frame, &w, &h)) return;
    const uint32_t *img = a->frame;
    if (a->cfg.hires && a->hframe) {
        /* keep the last high-resolution picture over a short gap (a frame
         * that could not be redrawn), so the picture does not jump between
         * resolutions */
        static Uint64 last_ok;
        Uint64 now = SDL_GetTicks();
#ifdef CORE_DIAG_TIMING
        double dg0 = dg_now();
#endif
        a->m->hires_keep = 1;   /* nothing else draws in hframe */
        if (machine_render_hires(a->m, a->cfg.hires, a->hframe)) last_ok = now;
#ifdef CORE_DIAG_TIMING
        dg_compose = dg_now() - dg0;
#endif
        if (last_ok && now - last_ok < 250) { img = a->hframe; w = 320 * a->cfg.hires; h = 200 * a->cfg.hires; }
    }
    {   /* test hook: save the presented pictures, "<emulated s>,<count>" */
        static const char *seq; static int seq_n = -1;
        if (seq_n < 0) { seq = getenv("LWAC_DEBUG_SEQ"); seq_n = seq ? atoi(strchr(seq, ',') ? strchr(seq, ',') + 1 : "0") : 0; }
        static int seq_i;
        if (seq && seq_i < seq_n && a->m->time_us >= atof(seq) * 1e6) {
            char fn[1300]; snprintf(fn, sizeof fn, "%sseq%03d.ppm", a->base, seq_i++);
            FILE *f = fopen(fn, "wb");
            if (f) {
                fprintf(f, "P6 %d %d 255\n", w, h);
                for (int i = 0; i < w * h; i++) { uint32_t p = img[i]; fputc(p & 255, f); fputc((p >> 8) & 255, f); fputc((p >> 16) & 255, f); }
                fclose(f);
            }
        }
    }
    if (a->gl) { present_gl(a, img, w, h); return; }
    if (!a->tex || w != a->tex_w || h != a->tex_h) {
        if (a->tex) SDL_DestroyTexture(a->tex);
        if (a->sharp) { SDL_DestroyTexture(a->sharp); a->sharp = NULL; }
        a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureScaleMode(a->tex, a->cfg.scale_mode == 1 ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        a->tex_w = w; a->tex_h = h;
        update_layout(a);
    }
    SDL_UpdateTexture(a->tex, NULL, img, w * 4);
    SDL_SetRenderDrawColor(a->ren, 0, 0, 0, 255);
    SDL_RenderClear(a->ren);
    if (a->cfg.scale_mode == 2) {
        /* sharp: integer prescale with nearest, then linear to the final size */
        int k = (int)SDL_ceil(SDL_max(a->dst.w / w, a->dst.h / h));
        if (k < 1) k = 1;
        if (k > 8) k = 8;
        if (!a->sharp || a->sharp_k != k) {
            if (a->sharp) SDL_DestroyTexture(a->sharp);
            a->sharp = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, w * k, h * k);
            SDL_SetTextureScaleMode(a->sharp, SDL_SCALEMODE_LINEAR);
            a->sharp_k = k;
        }
        SDL_SetRenderTarget(a->ren, a->sharp);
        SDL_RenderTexture(a->ren, a->tex, NULL, NULL);
        SDL_SetRenderTarget(a->ren, NULL);
        SDL_RenderTexture(a->ren, a->sharp, NULL, &a->dst);
    } else {
        SDL_RenderTexture(a->ren, a->tex, NULL, &a->dst);
    }
    if (a->menu) {
        int smooth;
        const uint32_t *p = menu_picture(a, &smooth);
        if (!a->menu_tex) {
            a->menu_tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, MENU_W, MENU_H);
            SDL_SetTextureBlendMode(a->menu_tex, SDL_BLENDMODE_BLEND);
        }
        SDL_SetTextureScaleMode(a->menu_tex, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        SDL_UpdateTexture(a->menu_tex, NULL, p, MENU_W * 4);
        SDL_RenderTexture(a->ren, a->menu_tex, NULL, &a->menu_at);
    }
    messages(a);
    SDL_RenderPresent(a->ren);
}

/* ---- diagnostic recording (Ctrl+F5) ---- */
static void rec_text(uint32_t *buf, int x, int y, const char *t, uint32_t col) {
    const uint8_t *font = machine_font8x8();
    for (; *t; t++, x += 6)
        for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 6; xx++) {
                int px = x + xx, py = y + yy;
                if (px < 0 || px >= 320 || py < 0 || py >= 200) continue;
                if (font[(uint8_t)*t * 8 + yy] & (0x80 >> xx)) buf[py * 320 + px] = col;
                else if (yy < 8) buf[py * 320 + px] = 0xFF000000u;
            }
}

static void rec_toggle(App *a) {
    if (a->recording) {
        rec_close(&a->rec);
        a->recording = 0;
        char msg[128]; snprintf(msg, sizeof msg, "Recording saved: %s.avi / .log", a->rec_name);
        set_status(a, msg);
        return;
    }
    char avi[1300], logp[1300];
    for (int i = 1; i < 10000; i++) {
        snprintf(a->rec_name, sizeof a->rec_name, "%s-rec-%04d", GAME.short_name, i);
        snprintf(avi, sizeof avi, "%s%s.avi", a->base, a->rec_name);
        FILE *f = fopen(avi, "rb");
        if (f) { fclose(f); continue; }
        break;
    }
    snprintf(logp, sizeof logp, "%s%s.log", a->base, a->rec_name);
    if (rec_open(&a->rec, avi, logp, 320, 200, 30)) { set_status(a, "Could not start recording"); return; }
    a->recording = 1;
    a->rec_start = a->rec_next = SDL_GetTicks();
    if (a->rec.log) {
        fprintf(a->rec.log, "%s v" APP_VERSION " diagnostic recording\n", APP_NAME);
        fprintf(a->rec.log, "args=%s renderer=%s video=%s shader=%s display=%s\n", a->args, a->gl ? crtgl_info(a->gl) : SDL_GetRendererName(a->ren), SDL_GetCurrentVideoDriver(),
                shader_to_str(a->cfg.shader), a->shader_name ? a->shader_name : "-");
        fprintf(a->rec.log, "keyboard_flight=%d ramp=%.3f return=%.3f key_rate=%.1f key_delay=%.0f mips=%.1f joystick_cfg=%d game_joy=%d pad=%s stick=%s\n",
                a->cfg.kb_flight, a->cfg.kb_ramp, a->cfg.kb_return, a->cfg.key_rate, a->cfg.key_delay, a->cfg.mips, a->cfg.joystick, a->game_joy,
                a->pad ? SDL_GetGamepadName(a->pad) : "none", a->stick ? SDL_GetJoystickName(a->stick) : "none");
        fprintf(a->rec.log, "frame real_ms emu_ms ips fps tempo in3d mouse kbLRUD kb_x kb_y pad_ok pad_x pad_y joy_x joy_y joy_btn joy_polls\n");
    }
    set_status(a, "Recording (Ctrl+F5 stops, max 60 s)");
}

static void rec_tick(App *a) {
    if (!a->recording) return;
    Uint64 now = SDL_GetTicks();
    if (now - a->rec_start > 60000 || a->rec.frames >= 60 * 30) { rec_toggle(a); return; }
    while (now >= a->rec_next && a->rec.frames < 60 * 30) {
        static uint32_t buf[640 * 480], out[320 * 200];
        int w, h;
        machine_render(a->m, buf, &w, &h);
        for (int y = 0; y < 200; y++)
            for (int x = 0; x < 320; x++)
                out[y * 320 + x] = buf[(y * h / 200) * w + x * w / 320];
        char txt[96];
        snprintf(txt, sizeof txt, "%c%c%c%c x%+.2f y%+.2f %s %.0f%%",
                 a->kb_held[0] ? 'L' : '-', a->kb_held[1] ? 'R' : '-', a->kb_held[2] ? 'U' : '-', a->kb_held[3] ? 'D' : '-',
                 a->m->joy_axis[0], a->m->joy_axis[1], machine_in_3d(a->m) ? "3D" : "menu", a->tempo * 100);
        rec_text(out, 2, 2, txt, 0xFF40FF40u);
        rec_frame(&a->rec, out);
        if (a->rec.log)
            fprintf(a->rec.log, "%u %llu %.0f %.1f %.1f %.2f %d %d %d%d%d%d %.2f %.2f %d %.2f %.2f %.2f %.2f %d %llu\n",
                    a->rec.frames - 1, (unsigned long long)(now - a->rec_start), a->m->time_us / 1000.0, a->m->ips, a->fps, a->tempo,
                    machine_in_3d(a->m), machine_mouse_active(a->m), a->kb_held[0], a->kb_held[1], a->kb_held[2], a->kb_held[3],
                    a->kb_x, a->kb_y, a->pad_ok, a->pad_x, a->pad_y, a->m->joy_axis[0], a->m->joy_axis[1], a->m->joy_buttons,
                    (unsigned long long)a->m->joy_triggers);
        a->rec_next += 33;
        /* after a stall, continue from now instead of writing a burst of frames */
        if (a->rec_next + 500 < now) a->rec_next = now + 33;
    }
}

static void screenshot(App *a) {
    int w, h;
    machine_render(a->m, a->frame, &w, &h);
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ABGR8888, a->frame, w * 4);
    if (!s) return;
    char fn[1200];
    for (int i = 1; i < 10000; i++) {
        snprintf(fn, sizeof fn, "%s%s%04d.bmp", a->base, GAME.short_name, i);
        FILE *f = fopen(fn, "rb");
        if (f) { fclose(f); continue; }
        break;
    }
    SDL_SaveBMP(s, fn);
    SDL_DestroySurface(s);
    set_status(a, "Screenshot saved");
}

static void open_first_pad(App *a) {
    if (a->pad) return;
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    if (ids && n > 0) {
        a->pad = SDL_OpenGamepad(ids[0]);
        if (a->pad) {
            char msg[128];
            snprintf(msg, sizeof msg, "Gamepad: %s", SDL_GetGamepadName(a->pad));
            set_status(a, msg);
        }
    }
    SDL_free(ids);
}

static float axis(App *a, SDL_GamepadAxis ax) {
    float v = SDL_GetGamepadAxis(a->pad, ax) / 32767.0f;
    if (v > 1) v = 1; if (v < -1) v = -1;
    float dz = a->cfg.deadzone;
    if (SDL_fabsf(v) < dz) return 0;
    return (v > 0 ? 1 : -1) * (SDL_fabsf(v) - dz) / (1 - dz);
}

/* response curve for the flight stick: applied to the distance from the
 * centre so diagonal moves keep their direction */
static void stick_shape(App *a, float *x, float *y) {
    float r = SDL_sqrtf(*x * *x + *y * *y);
    if (r < 1e-6f) return;
    float rc = r > 1 ? 1 : r;
    float shaped = SDL_powf(rc, a->cfg.stick_curve) * a->cfg.stick_range;
    *x = *x / r * shaped * (r > 1 ? r : 1);
    *y = *y / r * shaped * (r > 1 ? r : 1);
    if (*x > 1) *x = 1; if (*x < -1) *x = -1;
    if (*y > 1) *y = 1; if (*y < -1) *y = -1;
}

/* change one key in the ini file, keeping everything else */
static void ini_set(const char *path, const char *section, const char *key, const char *value) {
    FILE *f = fopen(path, "r");
    static char buf[65536]; size_t n = 0;
    if (f) { n = fread(buf, 1, sizeof buf - 1, f); fclose(f); }
    buf[n] = 0;
    static char out[70000]; size_t o = 0;
    char cur[64] = ""; int done = 0, in_sec = 0;
    char *line = buf;
    while (*line) {
        char *nl = strchr(line, '\n');
        size_t len = nl ? (size_t)(nl - line + 1) : strlen(line);
        char tmp[512]; size_t tl = len < sizeof tmp - 1 ? len : sizeof tmp - 1;
        memcpy(tmp, line, tl); tmp[tl] = 0;
        char *t = trim(tmp);
        if (*t == '[') {
            if (in_sec && !done) { o += (size_t)snprintf(out + o, sizeof out - o, "%s=%s\n", key, value); done = 1; }
            snprintf(cur, sizeof cur, "%s", t + 1); char *e = strchr(cur, ']'); if (e) *e = 0;
            in_sec = !SDL_strcasecmp(cur, section);
        } else if (in_sec && !done) {
            char *eq = strchr(t, '=');
            if (eq && *t != ';') {
                *eq = 0;
                if (!SDL_strcasecmp(trim(t), key)) {
                    o += (size_t)snprintf(out + o, sizeof out - o, "%s=%s\n", key, value); done = 1;
                    line += len; continue;
                }
            }
        }
        if (o + len < sizeof out) { memcpy(out + o, line, len); o += len; }
        line += len;
    }
    if (!done) {
        if (!in_sec) o += (size_t)snprintf(out + o, sizeof out - o, "%s[%s]\n", (o && out[o - 1] != '\n') ? "\n" : "", section);
        o += (size_t)snprintf(out + o, sizeof out - o, "%s=%s\n", key, value);
    }
    f = fopen(path, "w");
    if (f) { fwrite(out, 1, o, f); fclose(f); }
}

static void key_note(App *a, int xt);

/* A and B click the mouse in menus and on the map, and are the fire buttons in
 * flight. A release must go where the press went: leaving the map with A used
 * to leave the mouse button held (or the joystick button), and the aircraft
 * kept firing back in the cockpit. */
/* in a menu where the gamepad and flight stick drive the mouse pointer */
static int pointer_menu(App *a) { return !GAME.menu_joystick && !machine_in_3d(a->m); }

static void pad_button(App *a, int btn, int down) {
    if (btn < 0 || btn >= 32) return;
    if (GAME.pad && GAME.pad(a->m, btn, down)) return;
    int route;
    if (down) {
        if (a->pad_route[btn]) return; /* already held */
        route = (GAME.pad_style == PAD_FLIGHT && pointer_menu(a) && (btn == SDL_GAMEPAD_BUTTON_SOUTH || btn == SDL_GAMEPAD_BUTTON_EAST)) ? 1 : 2;
        a->pad_route[btn] = (uint8_t)route;
    } else {
        route = a->pad_route[btn];
        a->pad_route[btn] = 0;
        if (!route) return;
    }
    if (route == 1) {
        mouse_bits(a, 1, btn == SDL_GAMEPAD_BUTTON_SOUTH ? 1 : 2, down);
    } else {
        if (a->pad_act[btn].layer) { a->layer_held = down; return; }
        /* while a layer button is held, its [gamepad_layer] action (if any);
         * the release ends the action the press started */
        if (down) {
            const Action *l = &a->pad_layer_act[btn];
            int has = l->key || l->joy || l->mouse || l->rudder;
            a->pad_held[btn] = a->layer_held && has ? *l : a->pad_act[btn];
        }
        Action *act = &a->pad_held[btn];
        if (down) key_note(a, act->key);
        do_action(a, act, down);
    }
}

/* The games only have rudder keys (SWOTL: F5 hard left, F6 partial left, F9
 * centre, F7 partial right, F8 hard right; with advanced flight controls).
 * Measured in a P-51B over 6 s: partial rudder turns about 4 degrees, hard
 * rudder about 76. An analog trigger is therefore turned into key presses:
 * a slight pull gives partial rudder, further pulls switch between centre
 * and hard rudder ten times a second with a duty cycle that follows the
 * trigger (25% gives about 7 degrees, 50% about 23), and a full pull gives
 * hard rudder. */
/* a note from the game profile for a key (e.g. "Rudder needs advanced=1"), once */
static void key_note(App *a, int xt) {
    if (!GAME.key_note || !xt || a->rudder_hint_shown) return;
    const char *n = GAME.key_note(&a->cfg, xt, machine_in_3d(a->m));
    if (!n) return;
    a->rudder_hint_shown = 1;
    set_status(a, n);
}

static void update_rudder(App *a, float r, double now_ms, int menu) {
    if (GAME.rudder && GAME.rudder(a->m, menu ? 0 : r)) return;
    if (menu) return; /* not in flight: leave the rudder as it is */
    const double period = 100.0;
    float s = r < 0 ? -r : r;
    int dir = r < 0 ? -1 : 1, want;
    if (s < 0.08f) want = 0;
    else if (s < 0.25f) want = 1;
    else if (s > 0.95f) want = 2;
    else want = SDL_fmod(now_ms, period) < s * period ? 2 : 0;
    int state = want * dir;
    if (state == a->rudder_state) return;
    if (state) key_note(a, 0x3F);
    /* partial rudder steps from the current position, so centre first */
    if (state == 1 || state == -1) tap(a, 0, 0x43);
    static const int keys[5] = {0x3F, 0x40, 0x43, 0x41, 0x42}; /* F5 F6 F9 F7 F8 */
    tap(a, 0, keys[state + 2]);
    a->rudder_state = state;
}

/* A trigger set to a key: repeated presses while pulled (throttle). Set to
 * KEY1/KEY2, it holds like a button: KEY1 when pulled, KEY2 when let go. */
static void trigger(App *a, Action *act, float v, double *next, int *down, double now_ms) {
    if (act->rudder || (!act->key && !act->joy)) return;
    if (act->release_key || act->joy) {
        int d = v > 0.3f;
        if (d != *down) { *down = d; do_action(a, act, d); }
        return;
    }
    if (v > 0.3f) {
        if (now_ms >= *next) { tap(a, act->mods, act->key); *next = now_ms + 1000.0 / (a->cfg.key_rate * (0.5 + 0.5 * v)); }
    } else *next = 0;
}

/* release everything the gamepad still holds (gamepad unplugged) */
static void pad_release_all(App *a) {
    for (int b = 0; b < 32; b++) if (a->pad_route[b]) pad_button(a, b, 0);
    for (int i = 0; i < 4; i++) if (a->stick_keys[i]) { if (!a->mod_arrow) send_key(a, arrow_codes[i], 0); a->stick_keys[i] = 0; }
    a->mod_arrow = 0; a->layer_held = 0;
}

static void poll_gamepad_action(App *a, double now_ms) {
    double dt = a->pad_last_ms > 0 ? (now_ms - a->pad_last_ms) / 1000.0 : 0;
    if (dt > 0.25) dt = 0.25;
    a->pad_last_ms = now_ms;
    /* left stick = arrow keys, with a little hysteresis; mostly sideways
     * gives no up or down (in Blade Warrior walking would otherwise catch
     * or pick up), mostly up or down no sideways */
    float x = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.0f;
    float y = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.0f;
    /* on a screen with a pointer (GameInfo.stick_pointer) the left stick
     * moves the pointer, as the right stick always does */
    int lpointer = GAME.stick_pointer && GAME.stick_pointer(a->m);
    float on = a->cfg.deadzone + 0.1f, off = a->cfg.deadzone;
    int want[4];
    want[0] = x < -(a->stick_keys[0] ? off : on);
    want[1] = x > (a->stick_keys[1] ? off : on);
    want[2] = y < -(a->stick_keys[2] ? off : on);
    want[3] = y > (a->stick_keys[3] ? off : on);
    if (SDL_fabsf(x) > 2.0f * SDL_fabsf(y)) want[2] = want[3] = 0;
    if (SDL_fabsf(y) > 2.0f * SDL_fabsf(x)) want[0] = want[1] = 0;
    if (lpointer) want[0] = want[1] = want[2] = want[3] = 0;
    for (int i = 0; i < 4; i++)
        if (want[i] != a->stick_keys[i]) {
            a->stick_keys[i] = want[i];
            if (!a->mod_arrow) send_key(a, arrow_codes[i], want[i]);
        }
    /* triggers as buttons */
    float lt = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.0f;
    float rt = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.0f;
    int ld = a->pad_route[PB_LT] ? lt > 0.3f : lt > 0.5f, rd = a->pad_route[PB_RT] ? rt > 0.3f : rt > 0.5f;
    if (ld != (a->pad_route[PB_LT] != 0)) pad_button(a, PB_LT, ld);
    if (rd != (a->pad_route[PB_RT] != 0)) pad_button(a, PB_RT, rd);
    /* right stick = mouse pointer: one screen width per second at full
     * deflection, finer near the centre */
    for (int s = 0; s < 2; s++) {
        float rx, ry;
        if (s == 0) { rx = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_RIGHTX) / 32767.0f; ry = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_RIGHTY) / 32767.0f; }
        else if (lpointer) { rx = x; ry = y; }
        else break;
        const float dz = s == 0 ? 0.15f : (a->cfg.deadzone < 0.15f ? 0.15f : a->cfg.deadzone);
        float mag = SDL_sqrtf(rx * rx + ry * ry);
        if (mag <= dz) continue;
        float k = ((mag > 1 ? 1 : mag) - dz) / (1 - dz); k *= k;
        float sp = 320.0f * a->cfg.pointer_speed * (float)dt;
        a->mouse_fx += rx / mag * k * sp * 2;   /* the driver counts 640 across */
        a->mouse_fy += ry / mag * k * sp;
    }
    {
        int dx = (int)a->mouse_fx, dy = (int)a->mouse_fy;
        a->mouse_fx -= dx; a->mouse_fy -= dy;
        if (dx || dy) machine_mouse_move(a->m, dx, dy);
    }
}

/* look-around keys by direction: R, UR, up, UL, L, DL, D, DR, then forward;
 * the numeric keypad unless the game has its own (GameInfo.look_keys) */
static const int keypad_look[9] = {0x4D, 0x49, 0x4C, 0x47, 0x4B, 0x4F, 0x50, 0x51, 0x48};

static void poll_gamepad(App *a, double now_ms) {
    a->pad_ok = 0;
    if (!a->pad) return;
    if (GAME.pad_style == PAD_ACTION) { poll_gamepad_action(a, now_ms); return; }
    float x = axis(a, SDL_GAMEPAD_AXIS_LEFTX), y = axis(a, SDL_GAMEPAD_AXIS_LEFTY);
    int menu = !machine_in_3d(a->m);
    if (pointer_menu(a)) {
        /* in menus the left stick drives the mouse pointer */
        a->mouse_fx += x * 4.0f; a->mouse_fy += y * 3.0f;
        int dx = (int)a->mouse_fx, dy = (int)a->mouse_fy;
        a->mouse_fx -= dx; a->mouse_fy -= dy;
        if (dx || dy) machine_mouse_move(a->m, dx, dy);
    } else {
        stick_shape(a, &x, &y);
        a->pad_x = x; a->pad_y = y; a->pad_ok = 1;
    }
    /* triggers: repeated taps while held */
    float lt = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.0f;
    float rt = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.0f;
    trigger(a, &a->lt_act, lt, &a->lt_next, &a->lt_down, now_ms);
    trigger(a, &a->rt_act, rt, &a->rt_next, &a->rt_down, now_ms);
    /* analog rudder on the trigger(s) set to RUDDER: LT left, RT right */
    float rud = (a->rt_act.rudder ? rt : 0.0f) - (a->lt_act.rudder ? lt : 0.0f);
    if (a->lt_act.rudder || a->rt_act.rudder) update_rudder(a, rud, now_ms, menu);
    /* right stick: views */
    a->rs_view = 0;
    if (a->cfg.rstick_views && !menu) {
        float rx = axis(a, SDL_GAMEPAD_AXIS_RIGHTX), ry = axis(a, SDL_GAMEPAD_AXIS_RIGHTY);
        float mag = SDL_sqrtf(rx * rx + ry * ry);
        if (mag > 0.6f) {
            float ang = SDL_atan2f(-ry, rx) * 180.0f / SDL_PI_F; /* 0 = right, 90 = up */
            if (ang < 0) ang += 360;
            a->rs_view = 1 + ((int)((ang + 22.5f) / 45.0f) & 7);   /* direction 1-8 */
        }
    }
}

/* The look-around view: the hat of a flight stick, else the right stick of
 * a gamepad, else forward. A view key is only sent when the direction changes. */
static void update_view(App *a) {
    int used = (a->pad && a->cfg.rstick_views) || (a->stick && a->cfg.stk_hat_views);
    if (!used || !machine_in_3d(a->m)) return;
    const int *keys = GAME.look_keys ? GAME.look_keys : keypad_look;
    int d = a->hat_view ? a->hat_view : a->rs_view;          /* direction 1-8, 0 = forward */
    int dir = keys[d ? d - 1 : 8];
    /* on every move to another direction, even when it gives the same key
     * (forward on up and on centre), so that pushing the stick up brings
     * back the forward view after a view chosen on the keyboard */
    if (d + 1 != a->view_dir) {
        if (a->view_dir) {
            int k = GAME.look ? GAME.look(a->m, d, dir) : dir;
            if (k) tap(a, 0, k);
        }
        a->view_dir = d + 1;
    }
}

/* ------------------------------------------------------------------ flight stick */
static void stick_release_all(App *a);

static void use_stick(App *a, SDL_Joystick *j) {
    a->stick = j;
    a->stick_id = SDL_GetJoystickID(j);
    a->thr_seen = a->thr_active = a->thr_open = 0;
    memset(a->stk_held, 0, sizeof a->stk_held);
    const char *name = SDL_GetJoystickName(j);
    char msg[128];
    snprintf(msg, sizeof msg, "Joystick: %s (%d axes, %d buttons, %d hats)", name ? name : "?",
             SDL_GetNumJoystickAxes(j), SDL_GetNumJoystickButtons(j), SDL_GetNumJoystickHats(j));
    set_status(a, msg);
}

/* Opens every joystick that is not a gamepad as a candidate. Some devices
 * that are no flight stick at all (RGB controllers, virtual devices)
 * present themselves as a joystick, sometimes with an axis stuck at one end,
 * so the candidate that is moved first (or whose button is pressed) becomes
 * the stick; until then none has any effect. */
static void open_sticks(App *a) {
    if (a->stick || !SDL_strcasecmp(a->cfg.stk_device, "none")) return;
    int n = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; ids && i < n && a->ncand < 4; i++) {
        if (SDL_IsGamepad(ids[i])) continue; /* gamepads have their own layout */
        int known = 0;
        for (int c = 0; c < a->ncand; c++) if (SDL_GetJoystickID(a->cand[c]) == ids[i]) known = 1;
        if (known) continue;
        const char *nm = SDL_GetJoystickNameForID(ids[i]);
        if (a->cfg.stk_device[0] && (!nm || !SDL_strcasestr(nm, a->cfg.stk_device))) continue;
        SDL_Joystick *j = SDL_OpenJoystick(ids[i]);
        if (!j) continue;
        if (SDL_GetNumJoystickAxes(j) < 2) { SDL_CloseJoystick(j); continue; }
        a->cand[a->ncand] = j;
        a->cand_t0[a->ncand] = SDL_GetTicks();
        a->ncand++;
    }
    SDL_free(ids);
    if (a->ncand == 1) {
        char msg[128];
        snprintf(msg, sizeof msg, "Joystick found: %s", SDL_GetJoystickName(a->cand[0]) ? SDL_GetJoystickName(a->cand[0]) : "?");
        set_status(a, msg);
    }
}

static void close_stick(App *a, SDL_JoystickID which) {
    if (a->stick && which == a->stick_id) {
        stick_release_all(a);
        SDL_CloseJoystick(a->stick); a->stick = NULL;
        set_status(a, "Joystick disconnected");
        open_sticks(a);
        return;
    }
    for (int c = 0; c < a->ncand; c++)
        if (SDL_GetJoystickID(a->cand[c]) == which) {
            SDL_CloseJoystick(a->cand[c]);
            a->cand[c] = a->cand[--a->ncand];
            a->cand_t0[c] = a->cand_t0[a->ncand];
            return;
        }
}

/* the first candidate that is moved or whose button is pressed */
static void choose_stick(App *a) {
    Uint64 now = SDL_GetTicks();
    for (int c = 0; c < a->ncand; c++) {
        SDL_Joystick *j = a->cand[c];
        int na = SDL_GetNumJoystickAxes(j); if (na > 8) na = 8;
        int rest = now - a->cand_t0[c] < 300, moved = 0;
        for (int i = 0; i < na; i++) {
            float v = SDL_GetJoystickAxis(j, i) / 32767.0f;
            if (rest) a->cand_rest[c][i] = v; /* rest position */
            else if (SDL_fabsf(v - a->cand_rest[c][i]) > 0.15f) moved = 1;
        }
        if (rest) continue;
        int nb = SDL_GetNumJoystickButtons(j);
        for (int b = 0; b < nb && b < STK_BUTTONS; b++) if (SDL_GetJoystickButton(j, b)) moved = 1;
        if (moved) {
            for (int o = 0; o < a->ncand; o++) if (o != c) SDL_CloseJoystick(a->cand[o]);
            a->ncand = 0;
            use_stick(a, j);
            int t = a->cfg.stk_ax_thr;
            if (t >= 0 && t < na) {
                /* the lever's rest position, so that the move that chose this stick counts */
                float v = a->cfg.stk_thr_invert ? -a->cand_rest[c][t] : a->cand_rest[c][t];
                a->thr_lever = (1.0f - v) * 0.5f; a->thr_ref = a->thr_lever; a->thr_seen = 1;
            }
            return;
        }
    }
}

/* an axis of the flight stick, -1..1, or 0 when it does not exist */
static float stk_axis_raw(App *a, int ax) {
    if (ax < 0 || ax >= SDL_GetNumJoystickAxes(a->stick)) return 0;
    float v = SDL_GetJoystickAxis(a->stick, ax) / 32767.0f;
    return v > 1 ? 1 : (v < -1 ? -1 : v);
}
static float stk_axis(App *a, int ax) {
    float v = stk_axis_raw(a, ax), dz = a->cfg.stk_deadzone;
    if (SDL_fabsf(v) < dz) return 0;
    return (v > 0 ? 1 : -1) * (SDL_fabsf(v) - dz) / (1 - dz);
}

/* Buttons 1 and 2 click the mouse in menus, as A and B on a gamepad; a
 * release goes where the press went. */
static void stick_button(App *a, int b, int down) {
    int route;
    if (down) {
        if (a->stk_route[b]) return;
        route = (pointer_menu(a) && b < 2) ? 1 : 2;
        a->stk_route[b] = (uint8_t)route;
    } else {
        route = a->stk_route[b];
        a->stk_route[b] = 0;
        if (!route) return;
    }
    if (route == 1) {
        mouse_bits(a, 1, b == 0 ? 1 : 2, down);
    } else {
        int k = a->stk_act[b].key;
        if (down) key_note(a, k);
        do_action(a, &a->stk_act[b], down);
    }
}

static void stick_release_all(App *a) {
    for (int b = 0; b < STK_BUTTONS; b++) { if (a->stk_route[b]) stick_button(a, b, 0); a->stk_held[b] = 0; }
    if (GAME.rudder) GAME.rudder(a->m, 0);
}

/* The throttle lever sets the game's throttle with the + and - keys (keypad),
 * one step of 8 out of 255 per press. The game's throttle is read back, and
 * new presses are only sent once the previous ones have arrived, so the
 * throttle never overshoots. Should the game's throttle not be found, the lever's
 * movement is sent as key presses instead. Nothing happens until the lever is
 * moved, so the game's own throttle at the start of a flight, and the + and -
 * keys, keep working. */
static void stick_throttle(App *a, double now_ms) {
    float v = stk_axis_raw(a, a->cfg.stk_ax_thr);
    if (a->cfg.stk_thr_invert) v = -v;
    float lever = (1.0f - v) * 0.5f; /* 0 = idle, 1 = full; most levers give -1 when pushed forward */
    if (!a->thr_seen) { a->thr_lever = lever; a->thr_ref = lever; a->thr_seen = 1; a->thr_active = 0; return; }
    if (SDL_fabsf(lever - a->thr_lever) > 0.02f) {
        a->thr_lever = lever;
        if (!a->thr_active) { a->thr_active = 1; a->thr_wait = -1; }
    }
    if (!a->thr_active || now_ms < a->thr_next) return;
    int target = (int)(lever * 255.0f + 0.5f);
    int cur = a->thr_open ? -1 : machine_throttle(a->m);
    if (cur >= 0) {
        a->thr_miss = 0;
        if (a->thr_wait >= 0 && cur != a->thr_expect && now_ms < a->thr_tap + 400.0) return; /* keys still on their way */
        if (a->thr_wait >= 0 && cur == a->thr_wait) {
            /* not one of the key presses arrived: work without reading the
             * game's throttle back */
            a->thr_open = 1; a->thr_ref = cur / 255.0;
            return;
        }
        int d = target - cur;
        if (d > -6 && d < 6) { a->thr_active = 0; a->thr_wait = -1; return; }
        /* up to four presses at a time, then wait until they have arrived */
        int n = (d > 0 ? d : -d) / 8; if (n < 1) n = 1; if (n > 4) n = 4;
        for (int i = 0; i < n; i++) tap(a, 0, d > 0 ? 0x4E : 0x4A);
        int e = cur + (d > 0 ? 8 : -8) * n;
        a->thr_expect = e < 0 ? 0 : (e > 255 ? 255 : e);
        a->thr_wait = cur;
        a->thr_tap = now_ms;
        a->thr_next = now_ms + 30.0;
        return;
    }
    if (!a->thr_open) {
        /* the game's throttle is not (yet) found: give it a second */
        if (a->thr_miss <= 0) a->thr_miss = now_ms;
        if (now_ms - a->thr_miss < 1000.0) return;
        a->thr_open = 1;
    }
    /* open loop: one key press per 8/255 of lever travel; at the ends of the
     * lever a few presses more, so the game surely reaches idle or full */
    double step = 8.0 / 255.0;
    int end = lever > 0.98f ? 1 : (lever < 0.02f ? -1 : 0);
    double want = end > 0 ? 1.25 : (end < 0 ? -0.25 : lever);
    double diff = want - a->thr_ref;
    if (diff >= step) { tap(a, 0, 0x4E); a->thr_ref += step; }
    else if (diff <= -step) { tap(a, 0, 0x4A); a->thr_ref -= step; }
    else { if (end) a->thr_ref = lever; a->thr_active = 0; return; }
    a->thr_next = now_ms + 70.0; /* about one press per frame of the game */
}

static void poll_stick(App *a, double now_ms) {
    a->stk_ok = 0; a->hat_view = 0;
    if (!a->stick) choose_stick(a);
    if (!a->stick) return;
    int menu = !machine_in_3d(a->m);
    float x = stk_axis(a, a->cfg.stk_ax_x), y = stk_axis(a, a->cfg.stk_ax_y);
    if (pointer_menu(a)) {
        a->mouse_fx += x * 4.0f; a->mouse_fy += y * 3.0f;
        int dx = (int)a->mouse_fx, dy = (int)a->mouse_fy;
        a->mouse_fx -= dx; a->mouse_fy -= dy;
        if (dx || dy) machine_mouse_move(a->m, dx, dy);
    } else {
        stick_shape(a, &x, &y);
        a->stk_x = x; a->stk_y = y; a->stk_ok = 1;
    }
    int nb = SDL_GetNumJoystickButtons(a->stick);
    for (int b = 0; b < STK_BUTTONS && b < nb; b++) {
        int d = SDL_GetJoystickButton(a->stick, b) ? 1 : 0;
        if (d != a->stk_held[b]) { a->stk_held[b] = (uint8_t)d; stick_button(a, b, d); }
    }
    if (a->cfg.stk_ax_thr >= 0 && a->cfg.stk_ax_thr < SDL_GetNumJoystickAxes(a->stick)) {
        if (menu) { a->thr_seen = a->thr_open = 0; a->thr_miss = 0; } /* a new flight starts at the game's own throttle */
        else stick_throttle(a, now_ms);
    }
    if (a->cfg.stk_ax_rud >= 0) update_rudder(a, stk_axis(a, a->cfg.stk_ax_rud), now_ms, menu);
    if (a->cfg.stk_hat_views && !menu && SDL_GetNumJoystickHats(a->stick) > 0) {
        /* hat bits (up 1, right 2, down 4, left 8) -> direction 1-8 as the right stick */
        static const int hat_dir[16] = {
            0, /* centred */ 3, /* up */ 1, /* right */ 2, /* up-right */
            7, /* down */    0,          8, /* down-right */ 0,
            5, /* left */    4, /* up-left */ 0, 0,
            6, /* down-left */ 0, 0, 0};
        a->hat_view = hat_dir[SDL_GetJoystickHat(a->stick, 0) & 15];
    }
}

/* Arrow keys as a smooth virtual stick: deflection ramps up while a key is
 * held and springs back when released. Combined with the gamepad stick. */
static void update_stick(App *a, double dt) {
    float tx = (float)(a->kb_held[1] - a->kb_held[0]);
    float ty = (float)(a->kb_held[3] - a->kb_held[2]); /* up = forward = nose down */
    float *v[2] = {&a->kb_x, &a->kb_y};
    float t[2] = {tx, ty};
    for (int i = 0; i < 2; i++) {
        float cur = *v[i], tgt = t[i];
        float rate = (tgt != 0 && (cur * tgt >= 0)) ? 1.0f / a->cfg.kb_ramp : 1.0f / a->cfg.kb_return;
        float step = rate * (float)dt;
        if (cur < tgt) { cur += step; if (cur > tgt) cur = tgt; }
        else if (cur > tgt) { cur -= step; if (cur < tgt) cur = tgt; }
        *v[i] = cur;
    }
    float x = a->kb_x, y = a->kb_y;
    if (a->pad_ok) { x += a->pad_x; y += a->pad_y; }
    if (a->stk_ok) { x += a->stk_x; y += a->stk_y; }
    if (x > 1) x = 1; if (x < -1) x = -1;
    if (y > 1) y = 1; if (y < -1) y = -1;
    if (pointer_menu(a)) { x = 0; y = 0; }
    machine_joystick(a->m, x, y, -2, -2, a->joy_buttons);
}

static int arrow_index(SDL_Scancode sc) {
    switch (sc) {
    case SDL_SCANCODE_LEFT: return 0;
    case SDL_SCANCODE_RIGHT: return 1;
    case SDL_SCANCODE_UP: return 2;
    case SDL_SCANCODE_DOWN: return 3;
    default: return -1;
    }
}

/* In flight the arrow keys drive the virtual stick instead of reaching the
 * game. Returns 1 if the key was taken. */
static int handle_arrow(App *a, SDL_Scancode sc, int down) {
    int ai = arrow_index(sc);
    if (ai < 0) return 0;
    if (down && a->cfg.kb_flight && a->game_joy && machine_in_3d(a->m)) {
        a->kb_held[ai] = 1; a->kb_taken[ai] = 1; return 1;
    }
    if (!down && a->kb_taken[ai]) { a->kb_held[ai] = 0; a->kb_taken[ai] = 0; return 1; }
    return 0;
}

/* a folder with the game's first program (GAME.exe), its name in any case */
static int has_game(const char *dir) {
    int n = 0, found = 0;
    char **list = SDL_GlobDirectory(dir, NULL, SDL_GLOB_CASEINSENSITIVE, &n);
    for (int i = 0; list && i < n && !found; i++)
        for (int k = 0; k < 4 && GAME.exe[k] && !found; k++) if (!SDL_strcasecmp(list[i], GAME.exe[k])) found = 1;
    SDL_free(list);
    return found;
}
/* the game folder at or below root (at most "depth" levels down), shallow
 * folders first: lets the program sit in the top folder of a GOG or Steam
 * installation */
static int find_game_below(const char *root, int depth, char *out, size_t outsz) {
    if (has_game(root)) { snprintf(out, outsz, "%s", root); return 1; }
    if (depth <= 0) return 0;
    int n = 0, found = 0;
    char **list = SDL_GlobDirectory(root, NULL, 0, &n);
    for (int pass = 1; pass <= depth && !found; pass++)
        for (int i = 0; list && i < n && !found; i++) {
            char sub[1400]; SDL_PathInfo info;
            if (list[i][0] == '.' || list[i][0] == '_') continue;
            snprintf(sub, sizeof sub, "%s/%s", root, list[i]);
            if (!SDL_GetPathInfo(sub, &info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
            found = find_game_below(sub, pass - 1, out, outsz);
        }
    SDL_free(list);
    return found;
}

/* what the buttons do, from the settings */
static void parse_actions(App *a) {
    for (int i = 0; pad_names[i]; i++) { a->pad_act[i] = parse_action(a->cfg.pad[i]); a->pad_layer_act[i] = parse_action(a->cfg.pad_layer[i]); }
    a->lt_act = parse_action(a->cfg.pad_lt);
    a->rt_act = parse_action(a->cfg.pad_rt);
    a->pad_act[PB_LT] = a->lt_act; a->pad_act[PB_RT] = a->rt_act;
    a->pad_layer_act[PB_LT] = parse_action(a->cfg.pad_layer[PB_LT]);
    a->pad_layer_act[PB_RT] = parse_action(a->cfg.pad_layer[PB_RT]);
    for (int i = 0; i < STK_BUTTONS; i++) a->stk_act[i] = parse_action(a->cfg.stk[i]);
}

/* ------------------------------------------------------------------ settings menu */
/* the names of the devices, for the menu */
static void menu_devices(App *a) {
    menu_pad_device(a->pad ? SDL_GetGamepadName(a->pad) ? SDL_GetGamepadName(a->pad) : "gamepad" : NULL);
    char list[400] = "";
    size_t o = 0;
    int n = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; ids && i < n; i++) {
        const char *nm = SDL_IsGamepad(ids[i]) ? NULL : SDL_GetJoystickNameForID(ids[i]);
        if (!nm) continue;
        /* part of the name is enough for device=; no signs in it that the list uses */
        char part[41], line[64]; snprintf(part, sizeof part, "%.*s", (int)SDL_min(strcspn(nm, "|=;"), 40), nm);
        while (part[0] && part[strlen(part) - 1] == ' ') part[strlen(part) - 1] = 0;
        snprintf(line, sizeof line, "|%s=", part);
        if (!part[0] || strstr(list, line)) continue;
        if (o + strlen(line) + 16 > sizeof list) break;
        o += (size_t)snprintf(list + o, sizeof list - o, "%s%.14s", line, part);
    }
    SDL_free(ids);
    SDL_Joystick *j = a->stick ? a->stick : a->ncand ? a->cand[0] : NULL;
    const char *jn = j ? SDL_GetJoystickName(j) : NULL;
    menu_stick_device(j ? jn ? jn : "joystick" : NULL, j ? SDL_GetNumJoystickButtons(j) : 0, j ? SDL_GetNumJoystickAxes(j) : 0, list);
}

/* the settings as the program has them now, in the menu: written as the ini
 * file would be and read back, so that nothing has to be listed twice */
static void menu_read(App *a, int defaults) {
    char p[1300];
    const char *t = getenv("TEMP");
    if (t && *t) snprintf(p, sizeof p, "%s/%s-menu.tmp", t, GAME.short_name);
    else snprintf(p, sizeof p, "%s%s-menu.tmp", a->base, GAME.short_name);
    config_write(p, &a->cfg);
    FILE *f = fopen(p, "r");
    if (f) { menu_values(f, defaults); fclose(f); }
    remove(p);
}

/* what the menu changed, kept in the ini file (its comments stay) */
static struct { char section[16], key[40], value[48]; } menu_new[64];
static int menu_nnew;
static void menu_write(App *a) {
    for (int i = 0; i < menu_nnew; i++) ini_set(a->ini_path, menu_new[i].section, menu_new[i].key, menu_new[i].value);
    menu_nnew = 0;
}

/* a setting changed in the menu: read as from the ini file, and carried out */
static void menu_set(const char *section, const char *k, const char *v) {
    App *a = the_app;
    int i = 0;
    while (i < menu_nnew && (strcmp(menu_new[i].section, section) || strcmp(menu_new[i].key, k))) i++;
    if (i == 64) { menu_write(a); i = 0; }
    if (i == menu_nnew) menu_nnew++;
    snprintf(menu_new[i].section, sizeof menu_new[i].section, "%s", section);
    snprintf(menu_new[i].key, sizeof menu_new[i].key, "%s", k);
    snprintf(menu_new[i].value, sizeof menu_new[i].value, "%s", v);

    config_set(&a->cfg, section, k, v);
    if (!strcmp(section, "display")) {
        if (!strcmp(k, "fullscreen")) { SDL_SetWindowFullscreen(a->win, a->cfg.fullscreen); if (a->cfg.fullscreen) a->menu_capture = 1; }
        else if (!strcmp(k, "shader")) a->shader_name = NULL;
        else if (!strcmp(k, "monitor")) {
            a->monitor_ega = a->cfg.monitor < 0 ? (GAME.monitor_ega ? GAME.monitor_ega(a->m) != 0 : GAME.ega_monitor) : a->cfg.monitor;
            if (a->gl) crtgl_set_monitor(a->gl, a->monitor_ega);
            a->shader_name = NULL;
        } else if (!strcmp(k, "white_point")) { if (a->gl) crtgl_set_white_point(a->gl, (float)a->cfg.white_point); }
        else if (!strcmp(k, "scale")) { a->tex_w = 0; a->shader_name = NULL; }   /* the texture is made again */
        else if (!strcmp(k, "aspect") || !strcmp(k, "integer")) update_layout(a);
        else if (!strcmp(k, "hires")) { machine_set_hires(a->m, a->cfg.hires > 0); a->shader_name = NULL; a->hires_told = 0; }
        else if (!strcmp(k, "sky_bands")) a->m->post_fx = a->cfg.sky_bands;
        else if (!strncmp(k, "ground_dots", 11)) {
            a->m->ground_dots = a->cfg.ground_dots;
            a->m->dots_random = a->cfg.ground_dots_randomize;
            a->m->dots_no_sea = !a->cfg.ground_dots_sea;
            a->m->dots_spacing = a->cfg.ground_dots_spacing;
        }
    } else if (!strcmp(section, "game")) {
        if (!strcmp(k, "volume")) {
            if (a->audio) SDL_SetAudioStreamGain(a->audio, a->cfg.volume / 100.0f);
            if (a->src_audio) SDL_SetAudioStreamGain(a->src_audio, a->cfg.volume / 100.0f);
        } else if (!strcmp(k, "speaker")) { if (a->audio) machine_set_speaker_mode(a->m, a->cfg.speaker); }
        else if (!strcmp(k, "mips")) { a->m->ips = a->cfg.mips; update_title(a); }
        else if (!strcmp(k, "frame_rate") || !strcmp(k, "frame_pacing")) { a->pace_more = a->pace_kmore = 0; a->pace_rate = -1; apply_rate(a); }
        else if (!strcmp(k, "key_repeat_rate")) a->m->typ_rate_hz = a->cfg.key_rate;
        else if (!strcmp(k, "key_repeat_delay")) a->m->typ_delay_us = a->cfg.key_delay * 1000.0;
    } else if (!strcmp(section, "joystick") && !strcmp(k, "device")) {
        if (a->stick) { stick_release_all(a); SDL_CloseJoystick(a->stick); a->stick = NULL; }
        while (a->ncand) SDL_CloseJoystick(a->cand[--a->ncand]);
        open_sticks(a);
        menu_devices(a);
    } else {
        parse_actions(a);
        if (!strncmp(k, "axis_", 5)) { a->thr_seen = a->thr_active = a->thr_open = 0; if (GAME.rudder) GAME.rudder(a->m, 0); }
    }
    if (GAME.menu_changed) GAME.menu_changed(a->m, section, k);
}

/* the emulation stands still: the settings menu, or a screen of the game profile's own */
static int held(App *a) { return a->menu || (GAME.paused && GAME.paused(a->m)); }

static void menu_open(App *a) {
    if (a->menu) return;
    /* let go of everything the game holds */
    int n = 0; const bool *ks = SDL_GetKeyboardState(&n);
    for (int sc = 0; sc < n && sc < SDL_SCANCODE_COUNT; sc++) if (ks[sc]) {
        int xt = sdl_to_xt((SDL_Scancode)sc);
        if (GAME.key) GAME.key(a->m, sc, 0, 0, 0);
        if (xt) send_key(a, xt, 0);
        a->menu_key[sc] = 1;
    }
    memset(a->kb_held, 0, sizeof a->kb_held); memset(a->kb_taken, 0, sizeof a->kb_taken);
    a->kb_x = a->kb_y = 0;
    pad_release_all(a);
    if (a->stick) stick_release_all(a);
    if (a->lt_down) { a->lt_down = 0; do_action(a, &a->lt_act, 0); }
    if (a->rt_down) { a->rt_down = 0; do_action(a, &a->rt_act, 0); }
    a->joy_buttons = 0; a->pad_x = a->pad_y = 0;
    mouse_bits(a, 0, 7, 0); mouse_bits(a, 1, 7, 0);
    a->point_btn = 0;
    machine_joystick(a->m, 0, 0, -2, -2, 0);

    a->menu_capture = a->captured;
    a->captured = 0;
    SDL_SetWindowRelativeMouseMode(a->win, false);
    SDL_ShowCursor();
    if (a->audio) SDL_PauseAudioStreamDevice(a->audio);
    if (a->m->synth && synth_kind(a->m->synth) == SYNTH_PORT) synth_silence(a->m->synth, a->m->time_us);
    menu_read(a, 0);
    menu_devices(a);
    menu_opened();
    a->menu_dir = 0; a->menu_stick_btn = ~0u;
    a->menu = 1;
}
static void menu_close(App *a) {
    if (!a->menu) return;
    a->menu = 0;
    menu_write(a);
    if (a->audio) SDL_ResumeAudioStreamDevice(a->audio);
    if (a->menu_capture && !a->pointing && !GAME.mouse_absolute && (SDL_GetWindowFlags(a->win) & SDL_WINDOW_INPUT_FOCUS)) {
        a->captured = 1;
        SDL_SetWindowRelativeMouseMode(a->win, true);
    }
    a->pointer_ms = SDL_GetTicks();
    if (menu_needs_restart()) set_status(a, "Saved. Settings with * work after a restart of the game");
}

/* 1 = the menu used this key */
static int menu_keys(App *a, const SDL_KeyboardEvent *e) {
    SDL_Scancode sc = e->scancode;
    if (sc >= SDL_SCANCODE_COUNT) return 0;
    int mod_key = sc == SDL_SCANCODE_LCTRL || sc == SDL_SCANCODE_RCTRL || sc == SDL_SCANCODE_LALT || sc == SDL_SCANCODE_RALT || sc == SDL_SCANCODE_LSHIFT || sc == SDL_SCANCODE_RSHIFT;
    if (!e->down) {
        if (!a->menu_key[sc]) return a->menu;
        a->menu_key[sc] = 0;
        /* Ctrl, Alt or Shift let go with no other key pressed: that key itself */
        if (a->menu && menu_waits() == MENU_KEY && mod_key)
            menu_bind(sc == SDL_SCANCODE_LCTRL || sc == SDL_SCANCODE_RCTRL ? "CTRL" : sc == SDL_SCANCODE_LALT || sc == SDL_SCANCODE_RALT ? "ALT" : "SHIFT");
        return 1;
    }
    if (a->menu && menu_waits() && !e->repeat) {
        a->menu_key[sc] = 1;
        if (sc == SDL_SCANCODE_ESCAPE) menu_back();
        else if (menu_waits() == MENU_KEY && !mod_key) {
            char k[16], t[40];
            name_of_key(sdl_to_xt(sc), k, sizeof k);
            if (!k[0]) return 1;
            snprintf(t, sizeof t, "%s%s%s%s", e->mod & SDL_KMOD_CTRL ? "CTRL+" : "", e->mod & SDL_KMOD_ALT ? "ALT+" : "", e->mod & SDL_KMOD_SHIFT ? "SHIFT+" : "", k);
            menu_bind(t);
        }
        return 1;
    }
    if (e->repeat && a->menu_key[sc] && !a->menu) return 1;
    if (sc == SDL_SCANCODE_M && (e->mod & SDL_KMOD_CTRL) && !(e->mod & (SDL_KMOD_ALT | SDL_KMOD_SHIFT))) {
        if (!e->repeat) { if (a->menu) menu_close(a); else menu_open(a); }
        a->menu_key[sc] = 1;
        return 1;
    }
    if (!a->menu) return 0;
    /* full screen and the screenshot work as always */
    if (!(e->mod & SDL_KMOD_CTRL) && (sc == SDL_SCANCODE_F11 || sc == SDL_SCANCODE_F12)) return 0;
    if (sc == SDL_SCANCODE_RETURN && (e->mod & SDL_KMOD_ALT)) return 0;
    a->menu_key[sc] = 1;
    menu_pad(0);
    switch (sc) {
    case SDL_SCANCODE_UP: case SDL_SCANCODE_KP_8: menu_do(MENU_UP); break;
    case SDL_SCANCODE_DOWN: case SDL_SCANCODE_KP_2: menu_do(MENU_DOWN); break;
    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_KP_4: menu_do(MENU_LEFT); break;
    case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_KP_6: menu_do(MENU_RIGHT); break;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: if (!e->repeat) menu_do(MENU_NEXT); break;
    case SDL_SCANCODE_HOME: menu_do(MENU_FIRST); break;
    case SDL_SCANCODE_END: menu_do(MENU_LAST); break;
    case SDL_SCANCODE_TAB: menu_do(e->mod & SDL_KMOD_SHIFT ? MENU_TAB_BACK : MENU_TAB); break;
    case SDL_SCANCODE_PAGEDOWN: menu_do(MENU_TAB); break;
    case SDL_SCANCODE_PAGEUP: menu_do(MENU_TAB_BACK); break;
    case SDL_SCANCODE_DELETE: if (!e->repeat) menu_do(MENU_DEFAULT); break;
    case SDL_SCANCODE_BACKSPACE: if (!e->repeat) menu_do(MENU_CLEAR); break;
    case SDL_SCANCODE_ESCAPE: if (!menu_back()) menu_close(a); break;
    default: break;
    }
    return 1;
}

/* the mouse, in window coordinates */
static void menu_point(App *a, float mx, float my, int click, int wheel) {
    float d = SDL_GetWindowPixelDensity(a->win);
    if (a->menu_at.w <= 0 || a->menu_at.h <= 0) return;
    menu_mouse((int)SDL_floorf((mx * d - a->menu_at.x) * MENU_W / a->menu_at.w), (int)SDL_floorf((my * d - a->menu_at.y) * MENU_H / a->menu_at.h), click, wheel);
}

/* both sticks of the gamepad pressed in: the menu; in the menu its buttons.
 * 1 = the menu used this one */
static int menu_button(App *a, int b, int down) {
    if (down && a->pad && (b == SDL_GAMEPAD_BUTTON_LEFT_STICK || b == SDL_GAMEPAD_BUTTON_RIGHT_STICK) &&
        SDL_GetGamepadButton(a->pad, SDL_GAMEPAD_BUTTON_LEFT_STICK) && SDL_GetGamepadButton(a->pad, SDL_GAMEPAD_BUTTON_RIGHT_STICK)) {
        if (a->menu) menu_close(a); else { menu_open(a); menu_pad(1); }
        return 1;
    }
    if (!a->menu) return 0;
    if (!down) return 1;
    menu_pad(1);
    if (menu_waits()) { if (b == SDL_GAMEPAD_BUTTON_EAST) menu_back(); return 1; }
    if (strcmp(menu_page(), MENU_STICK) && menu_page()[0] && b != SDL_GAMEPAD_BUTTON_SOUTH && b != SDL_GAMEPAD_BUTTON_EAST &&
        !(b >= SDL_GAMEPAD_BUTTON_DPAD_UP && b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) {
        if (b < SDL_GAMEPAD_BUTTON_DPAD_UP) menu_goto(strcmp(menu_page(), MENU_LAYER) ? "gamepad" : "gamepad_layer", pad_names[b]);   /* to its line */
        return 1;
    }
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: menu_do(MENU_NEXT); break;
    case SDL_GAMEPAD_BUTTON_EAST: if (!menu_back()) menu_close(a); break;
    case SDL_GAMEPAD_BUTTON_WEST: menu_do(MENU_DEFAULT); break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: menu_do(MENU_TAB_BACK); break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: menu_do(MENU_TAB); break;
    default: break;   /* the d-pad: menu_poll, which repeats it */
    }
    return 1;
}

/* the d-pad, the left stick, and the hat and first two buttons of a flight stick */
static void menu_poll(App *a) {
    int dir = 0;
    if (a->pad) {
        int x = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFTY);
        if (SDL_GetGamepadButton(a->pad, SDL_GAMEPAD_BUTTON_DPAD_UP) || (y < -20000 && abs(y) > abs(x))) dir = MENU_UP;
        else if (SDL_GetGamepadButton(a->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || (y > 20000 && abs(y) > abs(x))) dir = MENU_DOWN;
        else if (SDL_GetGamepadButton(a->pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -20000) dir = MENU_LEFT;
        else if (SDL_GetGamepadButton(a->pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > 20000) dir = MENU_RIGHT;
        if (dir) menu_pad(1);
        int t = (SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000 ? 1 : 0) | (SDL_GetGamepadAxis(a->pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000 ? 2 : 0);
        if ((t & ~a->menu_trig) && menu_page()[0] && strcmp(menu_page(), MENU_STICK))
            menu_goto(strcmp(menu_page(), MENU_LAYER) ? "gamepad" : "gamepad_layer", (t & ~a->menu_trig) & 1 ? "lt" : "rt");
        a->menu_trig = t;
    }
    if (!a->stick && a->ncand) { choose_stick(a); if (a->stick) menu_devices(a); }
    if (a->stick) {
        Uint8 h = SDL_GetNumJoystickHats(a->stick) > 0 ? SDL_GetJoystickHat(a->stick, 0) : 0;
        if (!dir) dir = h & SDL_HAT_UP ? MENU_UP : h & SDL_HAT_DOWN ? MENU_DOWN : h & SDL_HAT_LEFT ? MENU_LEFT : h & SDL_HAT_RIGHT ? MENU_RIGHT : 0;
        unsigned b = 0, press;
        for (int i = 0; i < 32 && i < SDL_GetNumJoystickButtons(a->stick); i++) if (SDL_GetJoystickButton(a->stick, i)) b |= 1u << i;
        press = b & ~a->menu_stick_btn;
        a->menu_stick_btn = b;
        if (!strcmp(menu_page(), MENU_STICK)) {   /* to the line of the button pressed */
            for (int i = 0; i < 32; i++) if (press >> i & 1) { char k[12]; snprintf(k, sizeof k, "button%d", i + 1); menu_goto("joystick", k); }
        } else if (press & 1) menu_do(MENU_NEXT);
        else if ((press & 2) && !menu_back()) { menu_close(a); return; }
        /* waiting for an axis: the first one that goes far from where it was */
        int na = SDL_min(SDL_GetNumJoystickAxes(a->stick), 16), wait = menu_waits() == MENU_AXIS;
        for (int i = 0; i < na && wait; i++) {
            float v = SDL_GetJoystickAxis(a->stick, i) / 32767.0f;
            if (!a->menu_waited) a->menu_rest[i] = v;
            else if (SDL_fabsf(v - a->menu_rest[i]) > 0.5f) { char t[8]; snprintf(t, sizeof t, "%d", i); menu_bind(t); wait = 0; }
        }
        a->menu_waited = wait;
    }
    if (menu_waits()) dir = 0;
    Uint64 now = SDL_GetTicks();
    if (dir != a->menu_dir) { a->menu_dir = dir; a->menu_next = now + 400; if (dir) menu_do(dir); }
    else if (dir && now >= a->menu_next) { a->menu_next = now + 70; menu_do(dir); }
}

static void build_args(App *a, char *out, size_t n, int have_pad) {
    int joy = a->cfg.joystick < 0 ? (have_pad || a->cfg.kb_flight) : a->cfg.joystick;
    a->game_joy = joy;
    if (a->cfg.args[0]) { snprintf(out, n, "%s", a->cfg.args); return; }
    out[0] = 0;
    if (GAME.build_args) GAME.build_args(&a->cfg, joy, out, n);
}

/* "0.2.32" as one number to compare; 0 when there is none */
static int version_num(const char *s) {
    int a = 0, b = 0, c = 0;
    return sscanf(s, "%d.%d.%d", &a, &b, &c) == 3 ? a * 1000000 + b * 1000 + c : 0;
}

/* the version in the first line of an ini file ("; <name> v0.2.25 settings");
 * 0 when it has none (the first versions) */
static int ini_version(const char *line) {
    const char *e = strstr(line, " settings"), *v = NULL;
    for (const char *p = line; (p = strstr(p, " v")) && (!e || p < e); p += 2) v = p + 2;
    return v ? version_num(v) : 0;
}

int main(int argc, char **argv) {
    static App app;
    App *a = &app;
    the_app = a;
    config_defaults(&a->cfg);
    const char *bp = SDL_GetBasePath();
    snprintf(a->base, sizeof a->base, "%s", bp ? bp : "./");
    snprintf(INI_NAME, sizeof INI_NAME, "%s-enhanced.ini", GAME.short_name);
    char ini[1200];
    snprintf(ini, sizeof ini, "%s%s", a->base, INI_NAME);
    /* the menu takes the default values from what an ini file would say now */
    menu_init(menu_set);
    menu_read(a, 1);
    if (getenv("LWAC_MENU_CHECK")) { const char *e = menu_check(); fprintf(stderr, "[menu] %s\n", e ? e : "all texts fit"); }
    config_load(&a->cfg, ini);
    snprintf(a->ini_path, sizeof a->ini_path, "%s", ini);
    /* An ini file from an older version is rewritten in the current layout:
     * same values, new settings added, every setting with its explanation.
     * The old file is kept as <name>-enhanced.ini.bak. */
    {
        FILE *f = fopen(ini, "r");
        char first[128] = "";
        int exists = f != NULL;
        if (f) { if (!fgets(first, sizeof first, f)) first[0] = 0; fclose(f); }
        char want[160]; snprintf(want, sizeof want, "; %s v" APP_VERSION " settings", APP_NAME);
        size_t fl = strlen(first);
        while (fl && (first[fl - 1] == '\n' || first[fl - 1] == '\r')) first[--fl] = 0;
        if (exists && strcmp(first, want)) {
            /* 0.1.0 of the Battlehawks and TFH ports wrote the core default
             * mips=40, far too fast for these games */
            if (GAME.default_mips > 0 && strstr(first, " v0.1.0 settings") && a->cfg.mips == 40) a->cfg.mips = GAME.default_mips;
            if (GAME.mips_since && a->cfg.mips == GAME.mips_before && ini_version(first) < version_num(GAME.mips_since))
                a->cfg.mips = GAME.default_mips;
            if (GAME.ini_older) GAME.ini_older(ini_version(first));
            char bak[1300]; snprintf(bak, sizeof bak, "%s.bak", ini);
            remove(bak);
            rename(ini, bak);
            config_write(ini, &a->cfg);
        }
    }
    if (!machine_has_hires()) a->cfg.hires = 0;
    if (a->cfg.stick_curve < 1.0f) a->cfg.stick_curve = 1.0f;
    if (a->cfg.stick_curve > 3.0f) a->cfg.stick_curve = 3.0f;
    if (a->cfg.stick_range < 0.3f) a->cfg.stick_range = 0.3f;
    if (a->cfg.stick_range > 1.0f) a->cfg.stick_range = 1.0f;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fullscreen")) a->cfg.fullscreen = 1;
        else if (!strcmp(argv[i], "--window")) a->cfg.fullscreen = 0;
        else if (!strcmp(argv[i], "--gamedir") && i + 1 < argc) snprintf(a->cfg.gamedir, sizeof a->cfg.gamedir, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--mips") && i + 1 < argc) a->cfg.mips = atof(argv[++i]);
    }
    if (!a->cfg.gamedir[0]) {   /* the folder of this program, one of the three above it, or a
                                 * folder up to four levels below it (GOG / Steam top folder) */
        static const char *up[] = {"", "..", "../..", "../../.."};
        int ok = 0;
        snprintf(a->cfg.gamedir, sizeof a->cfg.gamedir, "%s", a->base);
        for (size_t k = 0; k < sizeof up / sizeof up[0] && !ok; k++) {
            char d[1300]; snprintf(d, sizeof d, "%s%s", a->base, up[k]);
            if (has_game(d)) { snprintf(a->cfg.gamedir, sizeof a->cfg.gamedir, "%s", d); ok = 1; }
        }
        if (!ok) {
            char b[1300], t[1300]; snprintf(b, sizeof b, "%s", a->base);
            size_t bl = strlen(b);
            while (bl > 1 && (b[bl - 1] == '/' || b[bl - 1] == '\\')) b[--bl] = 0;
            if (find_game_below(b, 4, t, sizeof t)) snprintf(a->cfg.gamedir, sizeof a->cfg.gamedir, "%s", t);
        }
    }
    size_t gl = strlen(a->cfg.gamedir);
    while (gl > 1 && (a->cfg.gamedir[gl - 1] == '/' || a->cfg.gamedir[gl - 1] == '\\')) a->cfg.gamedir[--gl] = 0;

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");

    /* check game files: the first program of GAME.exe that is there */
    const char *exe = NULL;
    for (int i = 0; i < 4 && GAME.exe[i] && !exe; i++) {
        char probe[1200];
        snprintf(probe, sizeof probe, "%s/%s", a->cfg.gamedir, GAME.exe[i]);
        FILE *f = fopen(probe, "rb");
        if (!f) {
            char low[64]; snprintf(low, sizeof low, "%s", GAME.exe[i]);
            for (char *p = low; *p; p++) *p = (char)tolower((unsigned char)*p);
            snprintf(probe, sizeof probe, "%s/%s", a->cfg.gamedir, low);
            f = fopen(probe, "rb");
        }
        if (f) { fclose(f); exe = GAME.exe[i]; }
    }
    if (!exe) {
        char msg[1600];
        snprintf(msg, sizeof msg,
            "The original game files were not found in:\n%s\n\n"
            "Put this program in the folder that contains %s%s, or set gamedir= in %s.",
            a->cfg.gamedir, GAME.exe[0], GAME.files_hint ? GAME.files_hint : "", INI_NAME);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, msg, NULL);
        return 1;
    }

    SDL_WindowFlags wflags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (!a->cfg.renderer_sdl) {
        /* OpenGL 3.3 for the CRT shaders; fall back to the SDL renderer */
        crtgl_set_attributes();
        char wt[160]; snprintf(wt, sizeof wt, "%s v" APP_VERSION, APP_NAME);
        a->win = SDL_CreateWindow(wt, a->cfg.width, a->cfg.height, wflags | SDL_WINDOW_OPENGL);
        if (a->win) {
            a->gl = crtgl_create(a->win, a->gl_error, sizeof a->gl_error);
            if (!a->gl) { SDL_DestroyWindow(a->win); a->win = NULL; }
        } else {
            snprintf(a->gl_error, sizeof a->gl_error, "no OpenGL window: %s", SDL_GetError());
        }
        char lp[1200]; snprintf(lp, sizeof lp, "%s%s-enhanced-gl.log", a->base, GAME.short_name);
        if (!a->gl) {
            FILE *lf = fopen(lp, "w");
            if (lf) { fprintf(lf, "%s v" APP_VERSION ": OpenGL not available, CRT shader off.\n%s\n", APP_NAME, a->gl_error); fclose(lf); }
        } else {
            remove(lp);
        }
    }
    if (!a->win) {
        char wt[160]; snprintf(wt, sizeof wt, "%s v" APP_VERSION, APP_NAME);
        a->win = SDL_CreateWindow(wt, a->cfg.width, a->cfg.height, wflags);
        if (!a->win) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, SDL_GetError(), NULL); return 1; }
        a->ren = SDL_CreateRenderer(a->win, NULL);
        if (!a->ren) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, SDL_GetError(), NULL); return 1; }
        SDL_SetRenderVSync(a->ren, 1);
    }
    if (GAME.icon && GAME.icon_size && GAME.icon_size[0]) {
        /* the largest image, with the smaller ones as alternatives (SDL picks per size) */
        SDL_Surface *ic = SDL_CreateSurfaceFrom(GAME.icon_size[0], GAME.icon_size[0], SDL_PIXELFORMAT_ARGB8888,
            (void *)GAME.icon[0], GAME.icon_size[0] * 4);
        for (int i = 1; ic && GAME.icon_size[i]; i++) {
            SDL_Surface *alt = SDL_CreateSurfaceFrom(GAME.icon_size[i], GAME.icon_size[i], SDL_PIXELFORMAT_ARGB8888,
                (void *)GAME.icon[i], GAME.icon_size[i] * 4);
            if (alt) { SDL_AddSurfaceAlternateImage(ic, alt); SDL_DestroySurface(alt); }
        }
        if (ic) { SDL_SetWindowIcon(a->win, ic); SDL_DestroySurface(ic); }
    }
    if (a->cfg.fullscreen) SDL_SetWindowFullscreen(a->win, true);

    parse_actions(a);
    open_first_pad(a);
    open_sticks(a);

    build_args(a, a->args, sizeof a->args, a->pad != NULL || a->ncand > 0);
    a->m = machine_create(a->cfg.gamedir, exe, a->args);
    if (!a->m) {
        char msg[256]; snprintf(msg, sizeof msg, "Could not start %s", exe);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, msg, NULL);
        return 1;
    }
    if (GAME.startup_keys && !a->cfg.args[0]) {
        uint8_t codes[16] = {0};
        GAME.startup_keys(&a->cfg, a->game_joy, codes);
        if (codes[0]) machine_queue_keys(a->m, codes, GAME.startup_delay_ms);
    }
    a->monitor_ega = a->cfg.monitor < 0 ? (GAME.monitor_ega ? GAME.monitor_ega(a->m) : GAME.ega_monitor) : a->cfg.monitor;
    if (a->gl) crtgl_set_monitor(a->gl, a->monitor_ega);
    if (a->gl && a->cfg.white_point > 0) crtgl_set_white_point(a->gl, (float)a->cfg.white_point);
    a->m->ips = a->cfg.mips;
    /* a game that moves by the clock gets a lower frame rate when it cannot
     * keep up, not a faster CPU (apply_rate) */
    if (GAME.fps_by_clock) a->m->pace_boost = 1.0;
    set_game_rate(a, a->cfg.frame_rate);
    a->pace_rate = a->cfg.frame_rate;
    a->m->post_fx = a->cfg.sky_bands;
    a->m->ground_dots = a->cfg.ground_dots;
    a->m->dots_random = a->cfg.ground_dots_randomize;
    a->m->dots_no_sea = !a->cfg.ground_dots_sea;
    a->m->dots_spacing = a->cfg.ground_dots_spacing;
    a->m->typ_rate_hz = a->cfg.key_rate;
    a->m->typ_delay_us = a->cfg.key_delay * 1000.0;
    a->frame = calloc(640 * 480, 4);
    a->hframe = calloc(1280 * 800, 4);
    machine_set_hires(a->m, a->cfg.hires > 0);
    a->fps = -1;
    a->fps_t0 = SDL_GetTicks();
    update_title(a);

    if (a->cfg.sound) {
        /* One device, one stream per source. SDL_OpenAudioDeviceStream is not
         * used: a device opened that way takes no second stream. */
        SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, 44100};
        SDL_AudioDeviceID dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        a->audio = dev ? SDL_CreateAudioStream(&spec, &spec) : NULL;
        if (a->audio && !SDL_BindAudioStream(dev, a->audio)) { SDL_DestroyAudioStream(a->audio); a->audio = NULL; }
        if (!a->audio && dev) SDL_CloseAudioDevice(dev);
        if (a->audio) {
            machine_set_audio_rate(a->m, 44100);
            machine_set_speaker_mode(a->m, a->cfg.speaker);
            SDL_SetAudioStreamGain(a->audio, a->cfg.volume / 100.0f);
            if (GAME.audio && GAME.audio->create && GAME.audio->render) {
                a->src = GAME.audio->create(44100);
                a->src_audio = a->src ? SDL_CreateAudioStream(&spec, &spec) : NULL;
                if (a->src_audio) {
                    SDL_SetAudioStreamGetCallback(a->src_audio, src_feed, a->src);
                    SDL_SetAudioStreamGain(a->src_audio, a->cfg.volume / 100.0f);
                    if (!SDL_BindAudioStream(dev, a->src_audio)) {
                        SDL_Log("game sound stream: %s", SDL_GetError());
                        SDL_DestroyAudioStream(a->src_audio); a->src_audio = NULL;
                    }
                }
            }
        }
    }

    if (GAME.start) GAME.start(a->m, &a->cfg);
    menu_has((a->gl ? MENU_HAS_GL : 0) | (machine_has_hires() ? MENU_HAS_HIRES : 0));
    menu_read(a, 0);
    menu_started();
    if (a->cfg.fullscreen) set_capture(a, 1);
    else if (!GAME.mouse_absolute && !GAME.mouse_menu) set_status(a, "Click in the window to use the mouse (Ctrl+F10 releases it)");
    if (!a->gl && !a->cfg.renderer_sdl && a->cfg.shader != SHADER_NONE)
        set_status(a, "OpenGL 3.3 not available: CRT shader off (see the -gl.log file)");
    Uint64 last = SDL_GetPerformanceCounter();
    double freq = (double)SDL_GetPerformanceFrequency();
    int running = 1;
    static int16_t abuf[8192 * 2];
    double load_avg = 0.5;
    double debug_after = getenv("LWAC_DEBUG_SHOT") ? atof(getenv("LWAC_DEBUG_SHOT")) : 0;
    /* test hook: scripted input in emulated time, lines "<ms> key <hex>" or
     * "<ms> joy <x> <y>" */
    struct { double t; int key; float x, y; } dbg_ev[64]; int dbg_n = 0, dbg_i = 0, dbg_up = 0; double dbg_up_t = 0;
    if (getenv("LWAC_DEBUG_SCRIPT")) {
        FILE *sf = fopen(getenv("LWAC_DEBUG_SCRIPT"), "r");
        char ln[128];
        while (sf && dbg_n < 64 && fgets(ln, sizeof ln, sf)) {
            double t; char cmd[16]; unsigned k; float x, y;
            if (sscanf(ln, "%lf %15s", &t, cmd) != 2) continue;
            if (!strcmp(cmd, "key") && sscanf(ln, "%*f %*s %x", &k) == 1) { dbg_ev[dbg_n].t = t; dbg_ev[dbg_n].key = (int)k | (strstr(ln, "ext") ? 0x100 : 0); dbg_n++; }
            else if (!strcmp(cmd, "joy") && sscanf(ln, "%*f %*s %f %f", &x, &y) == 2) { dbg_ev[dbg_n].t = t; dbg_ev[dbg_n].key = -1; dbg_ev[dbg_n].x = x; dbg_ev[dbg_n].y = y; dbg_n++; }
        }
        if (sf) fclose(sf);
    }
    while (running && !a->m->exited) {
        if (dbg_up && a->m->time_us / 1000 >= dbg_up_t) { machine_key(a->m, dbg_up & 0xFF, dbg_up >> 8, 0); dbg_up = 0; }
        if (dbg_i < dbg_n && !dbg_up && a->m->time_us / 1000 >= dbg_ev[dbg_i].t) {
            if (dbg_ev[dbg_i].key >= 0) { machine_key(a->m, dbg_ev[dbg_i].key & 0xFF, dbg_ev[dbg_i].key >> 8, 1); dbg_up = dbg_ev[dbg_i].key; dbg_up_t = a->m->time_us / 1000 + (dbg_ev[dbg_i].key >> 8 ? 600 : 80); }
            else machine_joystick(a->m, dbg_ev[dbg_i].x, dbg_ev[dbg_i].y, -2, -2, 0);
            dbg_i++;
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_EVENT_QUIT: running = 0; break;
            case SDL_EVENT_WINDOW_RESIZED: case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: update_layout(a); break;
            case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
                int down = e.type == SDL_EVENT_KEY_DOWN;
                SDL_Scancode sc = e.key.scancode;
                if (a->recording && a->rec.log)
                    fprintf(a->rec.log, "KEY t=%llu sc=%d (%s) %s repeat=%d mod=%04X in3d=%d\n", (unsigned long long)(SDL_GetTicks() - a->rec_start), (int)sc,
                            SDL_GetScancodeName(sc), down ? "down" : "up", e.key.repeat, e.key.mod, machine_in_3d(a->m));
                if (menu_keys(a, &e.key)) break;
                if (!a->menu && GAME.key && GAME.key(a->m, (int)sc, down, e.key.repeat, (int)e.key.mod)) break;
                if (!a->menu && a->cfg.diag_keys && sc == SDL_SCANCODE_F5 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) { rec_toggle(a); send_key(a, 0x1D, 0); }
                    break;
                }
                if (down && sc == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)) {
                    /* Alt+Enter: fullscreen toggle (release Alt in the game) */
                    a->cfg.fullscreen = !a->cfg.fullscreen;
                    SDL_SetWindowFullscreen(a->win, a->cfg.fullscreen);
                    if (a->cfg.fullscreen) set_capture(a, 1);
                    send_key(a, 0x38, 0);
                    break;
                }
                if (sc == SDL_SCANCODE_F11 && !(e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) { a->cfg.fullscreen = !a->cfg.fullscreen; SDL_SetWindowFullscreen(a->win, a->cfg.fullscreen); if (a->cfg.fullscreen) set_capture(a, 1); }
                    break;
                }
                if (sc == SDL_SCANCODE_F12 && !(e.key.mod & SDL_KMOD_CTRL)) { if (down && !e.key.repeat) screenshot(a); break; }
                if (sc == SDL_SCANCODE_F10 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) { set_capture(a, !a->captured); send_key(a, 0x1D, 0); }
                    break;
                }
                if ((sc == SDL_SCANCODE_F11 || sc == SDL_SCANCODE_F12) && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && a->cfg.frame_rate > 0 && !GAME.fps_by_clock) {
                        /* frames are paced: the frame rate is the game speed */
                        if (GAME.fps_step > 0) a->cfg.frame_rate += sc == SDL_SCANCODE_F12 ? GAME.fps_step : -GAME.fps_step;
                        else a->cfg.frame_rate = SDL_round(a->cfg.frame_rate * (sc == SDL_SCANCODE_F12 ? 1.1 : 1 / 1.1));
                        if (a->cfg.frame_rate < 5) a->cfg.frame_rate = 5;
                        if (a->cfg.frame_rate > 200) a->cfg.frame_rate = 200;
                        a->pace_rate = -1; apply_rate(a);
                        char v[32]; snprintf(v, sizeof v, "%g", a->cfg.frame_rate);
                        ini_set(a->ini_path, "game", "frame_rate", v);
                        char msg[64]; snprintf(msg, sizeof msg, GAME.frame_by_retrace ? "Speed: %g frames per second (saved)" : "Frame rate in flight: %g/s (saved)", a->cfg.frame_rate);
                        set_status(a, msg);
                    } else if (down) {
                        a->cfg.mips *= sc == SDL_SCANCODE_F12 ? 1.25 : 0.8;
                        if (a->cfg.mips < 0.5) a->cfg.mips = 0.5;
                        if (a->cfg.mips > 400) a->cfg.mips = 400;
                        a->cfg.mips = a->cfg.mips < 10 ? SDL_round(a->cfg.mips * 10) / 10 : SDL_round(a->cfg.mips);
                        a->m->ips = a->cfg.mips;
                        char v[32]; snprintf(v, sizeof v, "%g", a->cfg.mips);
                        ini_set(a->ini_path, "game", "mips", v);
                        char msg[64]; snprintf(msg, sizeof msg, "CPU speed: %g MIPS (saved)", a->cfg.mips);
                        set_status(a, msg);
                        update_title(a);
                    }
                    break;
                }
                if ((sc == SDL_SCANCODE_F7 || sc == SDL_SCANCODE_F8) && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down) {
                        float c = a->cfg.stick_curve + (sc == SDL_SCANCODE_F8 ? 0.25f : -0.25f);
                        if (c < 1.0f) c = 1.0f;
                        if (c > 3.0f) c = 3.0f;
                        a->cfg.stick_curve = c;
                        char v[16], msg[96];
                        snprintf(v, sizeof v, "%.2f", c);
                        ini_set(a->ini_path, "gamepad", "stick_curve", v);
                        snprintf(msg, sizeof msg, "Stick curve %.2f%s (saved)", c, c <= 1.0f ? " = linear, as original" : "");
                        set_status(a, msg);
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                if (sc == SDL_SCANCODE_F6 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) {
                        if (!a->gl) set_status(a, "The CRT shader needs OpenGL 3.3 (renderer=opengl)");
                        else {
                            a->cfg.shader = a->cfg.shader == SHADER_NONE ? SHADER_CRT_AUTO : SHADER_NONE;
                            ini_set(a->ini_path, "display", "shader", shader_to_str(a->cfg.shader));
                            a->shader_name = NULL;
                            set_status(a, a->cfg.shader != SHADER_NONE ? "CRT shader on: crt-auto (saved)" : "CRT shader off (saved)");
                        }
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                if (sc == SDL_SCANCODE_F1 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) { host_toggle_monitor(); send_key(a, 0x1D, 0); }
                    break;
                }
                if (sc == SDL_SCANCODE_F4 && (e.key.mod & SDL_KMOD_CTRL) && machine_has_hires()) {
                    if (down && !e.key.repeat) {
                        a->cfg.hires = a->cfg.hires ? 0 : 4;
                        machine_set_hires(a->m, a->cfg.hires > 0);
                        ini_set(a->ini_path, "display", "hires", a->cfg.hires ? "4" : "0");
                        a->shader_name = NULL;
                        a->hires_told = 0;
                        set_status(a, a->cfg.hires ? "High-resolution 3D on (saved)" : "High-resolution 3D off (saved)");
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                /* Ctrl+D: ground dots on/off (games that draw them) */
                if (sc == SDL_SCANCODE_D && (e.key.mod & SDL_KMOD_CTRL) && GAME.dots_help) {
                    if (down && !e.key.repeat) {
                        a->cfg.ground_dots = !a->cfg.ground_dots;
                        a->m->ground_dots = a->cfg.ground_dots;
                        ini_set(a->ini_path, "display", "ground_dots", a->cfg.ground_dots ? "1" : "0");
                        set_status(a, !a->cfg.ground_dots ? "Ground dots off (saved)" :
                                      a->cfg.hires || !GAME.view ? "Ground dots on (saved)" :
                                      "Ground dots on (saved; they show in the high-resolution 3D view, Ctrl+F4)");
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                if (sc == SDL_SCANCODE_R && (e.key.mod & SDL_KMOD_CTRL) && GAME.fps_by_clock && a->cfg.frame_rate > 0) {
                    /* evenly shown, or frame_rate where it does not fit the monitor */
                    if (down && !e.key.repeat) {
                        a->cfg.frame_pacing = !a->cfg.frame_pacing;
                        a->pace_more = a->pace_kmore = 0;
                        a->pace_rate = -1; apply_rate(a);
                        ini_set(a->ini_path, "game", "frame_pacing", a->cfg.frame_pacing ? "on" : "off");
                        set_status(a, a->cfg.frame_pacing ? "Frame pacing: on" : "Frame pacing: off");
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                if (a->cfg.diag_keys && sc == SDL_SCANCODE_F2 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) {
                        if (!a->cfg.hires) set_status(a, "The steady horizon strip needs the high-resolution 3D view (Ctrl+F4)");
                        else {
                            a->m->hires_hold = !a->m->hires_hold;
                            set_status(a, a->m->hires_hold ? "Steady strip below the horizon on" : "Steady strip below the horizon off");
                        }
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                if (a->cfg.diag_keys && sc == SDL_SCANCODE_F3 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) {
                        if (!a->cfg.hires) set_status(a, "The source view needs the high-resolution 3D view (Ctrl+F4)");
                        else {
                            a->m->hires_sources = !a->m->hires_sources;
                            set_status(a, a->m->hires_sources ? "Hi-res source view on (colours: see README)" : "Hi-res source view off");
                        }
                        send_key(a, 0x1D, 0);
                    }
                    break;
                }
                if (sc == SDL_SCANCODE_F9 && (e.key.mod & SDL_KMOD_CTRL)) {
                    if (down && !e.key.repeat) { a->cfg.show_fps = !a->cfg.show_fps; send_key(a, 0x1D, 0); }
                    break;
                }
                if (e.key.repeat) break; /* the emulated BIOS repeats held keys itself */
                if (handle_arrow(a, sc, down)) break;
                int xt = sdl_to_xt(sc);
                if (down) key_note(a, xt);
                if (xt) send_key(a, xt, down);
                break;
            }
            case SDL_EVENT_MOUSE_MOTION: {
                a->pointer_ms = SDL_GetTicks();
                if (a->menu) break;
                if (a->pointing) { point_at(a, e.motion.x, e.motion.y); break; }
                if (GAME.mouse_absolute) {
                    /* where the pointer is over the picture is where the game's is */
                    if (a->dst.w <= 0 || a->dst.h <= 0) break;
                    float d = SDL_GetWindowPixelDensity(a->win);
                    double fx = (e.motion.x * d - a->dst.x) / a->dst.w, fy = (e.motion.y * d - a->dst.y) / a->dst.h;
                    if (fx < 0) fx = 0; if (fx > 0.9999) fx = 0.9999;
                    if (fy < 0) fy = 0; if (fy > 0.9999) fy = 0.9999;
                    machine_mouse_abs(a->m, fx, fy);
                    break;
                }
                if (!a->captured) break;
                /* The game moves its own cursor by the driver's position deltas
                 * one driver unit per screen pixel), so feed relative motion scaled to the
                 * size of the picture on screen. */
                float scale = SDL_GetWindowPixelDensity(a->win);
                a->mouse_fx += e.motion.xrel * scale * 320.0f / a->dst.w * a->cfg.mouse_speed;
                a->mouse_fy += e.motion.yrel * scale * 200.0f / a->dst.h * a->cfg.mouse_speed;
                int dx = (int)a->mouse_fx, dy = (int)a->mouse_fy;
                a->mouse_fx -= dx; a->mouse_fy -= dy;
                if (dx || dy) machine_mouse_move(a->m, dx, dy);
                break;
            }
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if (a->menu) menu_write(a);
                set_capture(a, 0); memset(a->kb_held, 0, sizeof a->kb_held); memset(a->kb_taken, 0, sizeof a->kb_taken);
                if (GAME.pad_style == PAD_ACTION) pad_release_all(a);
                mouse_bits(a, 0, 7, 0);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (a->menu) menu_point(a, e.wheel.mouse_x, e.wheel.mouse_y, 0, e.wheel.y > 0 ? 1 : e.wheel.y < 0 ? -1 : 0);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
                a->pointer_ms = SDL_GetTicks();
                if (a->menu) {
                    int b = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 2 : 0;
                    menu_pad(0);
                    if (b && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) menu_point(a, e.button.x, e.button.y, b, 0);
                    break;
                }
                if (a->pointing) {
                    int b = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 2 : e.button.button == SDL_BUTTON_MIDDLE ? 4 : 0;
                    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) a->point_btn |= b; else a->point_btn &= ~b;
                    point_at(a, e.button.x, e.button.y);
                    break;
                }
                if (!a->captured && !GAME.mouse_absolute) {
                    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) set_capture(a, 1);
                    break;
                }
                int bit = e.button.button == SDL_BUTTON_LEFT ? 1 : (e.button.button == SDL_BUTTON_RIGHT ? 2 : (e.button.button == SDL_BUTTON_MIDDLE ? 4 : 0));
                mouse_bits(a, 0, bit, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED: open_first_pad(a); menu_devices(a); break;
            case SDL_EVENT_JOYSTICK_ADDED: open_sticks(a); menu_devices(a); break;
            case SDL_EVENT_JOYSTICK_REMOVED: close_stick(a, e.jdevice.which); menu_devices(a); break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (a->pad && SDL_GetGamepadID(a->pad) == e.gdevice.which) { pad_release_all(a); SDL_CloseGamepad(a->pad); a->pad = NULL; set_status(a, "Gamepad disconnected"); open_first_pad(a); menu_devices(a); }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                int down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                if (a->pad && e.gbutton.which != SDL_GetGamepadID(a->pad)) { if (a->menu) break; }
                else if (menu_button(a, e.gbutton.button, down)) break;
                pad_button(a, e.gbutton.button, down);
                break;
            }
            default: break;
            }
        }

        if (a->menu) {
            static int fs = -1;
            if (fs != a->cfg.fullscreen) { fs = a->cfg.fullscreen; menu_read(a, 0); }   /* F11 in the menu */
            SDL_ShowCursor();
        }
        else pointer_look(a);
        if (GAME.mouse_absolute && !a->menu) {
            /* the game draws its own pointer: hide the system one over the picture */
            float mx, my; SDL_GetMouseState(&mx, &my);
            float d = SDL_GetWindowPixelDensity(a->win);
            int over = (SDL_GetWindowFlags(a->win) & SDL_WINDOW_MOUSE_FOCUS) && mx * d >= a->dst.x && my * d >= a->dst.y &&
                       mx * d < a->dst.x + a->dst.w && my * d < a->dst.y + a->dst.h;
            if (over) SDL_HideCursor(); else SDL_ShowCursor();
        }
        if (a->cfg.monitor < 0 && GAME.monitor_ega) {   /* the monitor follows the game */
            int ega = GAME.monitor_ega(a->m) != 0;
            if (ega != a->monitor_ega) { a->monitor_ega = ega; if (a->gl) crtgl_set_monitor(a->gl, ega); a->shader_name = NULL; }
        }
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (now - last) / freq;
        last = now;
        if (dt > 0.25) dt = 0.25; /* catch up after slow frames; skip only real stalls */
        /* frame pacing: with vsync each loop is one monitor frame; advance the
         * emulation by exactly that, so that a game frame comes every n
         * monitor frames. The emulated clock is kept within 40 ms of the real
         * one by now and then running one step less or more. */
        a->pace_avg = a->pace_avg * 0.95 + dt * 0.05;
        if (SDL_GetTicks() >= a->refresh_check) { a->refresh_check = SDL_GetTicks() + 1000; check_refresh(a); }
        double edt = dt;
        if (a->pace_n) {
            double step = 1.0 / a->refresh;
            if (dt > 3 * step) {
                /* a stall: back to the clock at once, with what the emulation
                 * was ahead or behind. (Forgetting that let the lead of many
                 * small stalls add up: the game ran at up to 108% and the
                 * sound that was too much was thrown away, which crackled.) */
                edt = a->pace_wall + dt - a->pace_emu;
                if (edt < 0) edt = 0;
                a->pace_wall = a->pace_emu = 0;
            }
            else {
                a->pace_wall += dt;
                /* whole monitor frames since the last loop: one with vsync, more
                 * when the computer missed a refresh (then the emulation must
                 * keep up, or the sound runs dry and stutters) */
                int k = (int)(dt / step + 0.5); if (k < 1) k = 1;
                double ahead = a->pace_emu + k * step - a->pace_wall;
                edt = ahead > 0.04 ? (k - 1) * step : ahead < -0.04 ? (k + 1) * step : k * step;
                a->pace_emu += edt;
                if (a->pace_wall > 60) { a->pace_wall -= 60; a->pace_emu -= 60; }
            }
        }
        if (a->menu) menu_poll(a);
        else {
            poll_gamepad(a, now * 1000.0 / freq);
            poll_stick(a, now * 1000.0 / freq);
            update_view(a);
            update_stick(a, dt);
        }
        Uint64 t0 = SDL_GetPerformanceCounter();
        if (!held(a)) machine_run(a->m, edt * 1e6);
        if (GAME.frame) GAME.frame(a->m);
        if (a->src_audio && GAME.audio->update) GAME.audio->update(a->src, a->m);
        double spent = (SDL_GetPerformanceCounter() - t0) / freq;
        a->sr_run += spent;
        /* adaptive speed: keep emulation below ~80% of the frame budget */
        if (dt > 0.001) {
            double load = spent / dt;
            load_avg = load_avg * 0.9 + load * 0.1;
            double top = a->top_mips > a->cfg.mips ? a->top_mips : a->cfg.mips;
            if (load_avg > 0.85 && a->m->ips > 4) machine_set_speed(a->m, a->m->ips * 0.97);
            else if (load_avg < 0.6 && a->m->ips < top) machine_set_speed(a->m, a->m->ips * 1.01 > top ? top : a->m->ips * 1.01);
        }
        if (debug_after > 0 && SDL_GetTicks() > (Uint64)(debug_after * 1000)) {
            fprintf(stderr, "[debug] t=%.1fs emulated=%.1fs ips=%.1f load=%.2f mode=%02X\n", SDL_GetTicks() / 1000.0, a->m->time_us / 1e6, a->m->ips, load_avg, a->m->vmode);
            screenshot(a);
            debug_after = 0;
            if (getenv("LWAC_DEBUG_QUIT")) running = 0;
        }

        if (a->audio) {
            /* Keep about 110 ms of audio queued, which absorbs frame-time
             * jitter. The emulation follows the computer's clock and the
             * sound card its own, and stalls shift the queue: the sound plays
             * up to 0.5% faster or slower (not audible) to bring it back.
             * Silence comes in only after a real underrun (e.g. after the
             * window was dragged), sound is left out only above 200 ms. */
            const int bytes_per_ms = 44100 * 4 / 1000;
            int queued = SDL_GetAudioStreamQueued(a->audio);
            if (queued < 5 * bytes_per_ms) {
                static int16_t silence[44100 / 1000 * 100 * 2];
                SDL_PutAudioStreamData(a->audio, silence, sizeof silence);
                queued += (int)sizeof silence;
            }
            static double q_avg = 110;
            static float ratio = 1.0f;
            q_avg = q_avg * 0.99 + 0.01 * queued / bytes_per_ms;
            double adj = (q_avg - 110) * 0.0001;
            float want = (float)(1.0 + (adj > 0.005 ? 0.005 : adj < -0.005 ? -0.005 : adj));
            if (fabsf(want - ratio) >= 0.0005f) { ratio = want; SDL_SetAudioStreamFrequencyRatio(a->audio, ratio); }
            int n;
            while ((n = machine_audio_pull(a->m, abuf, 8192)) > 0) {
                if (queued < 200 * bytes_per_ms) {
                    SDL_PutAudioStreamData(a->audio, abuf, n * 4);
                    queued += n * 4;
                }
            }
        }
        /* 3D frame rate: count the game's own frame-present calls */
        Uint64 tnow = SDL_GetTicks();
        /* the speed leaves out the time a screen of the game profile's own
         * (a journal) holds the game */
        if (held(a)) { a->tempo_emu0 = a->m->time_us; a->tempo_paused = 1; }
        else if (a->tempo_paused) { a->tempo_paused = 0; a->tempo_emu0 = a->m->time_us; a->fps_t0 = tnow; a->fps_frames = machine_frames(a->m); }
        if (tnow - a->fps_t0 >= 1000) {
            uint64_t f = machine_frames(a->m);
            double fps = (f - a->fps_frames) * 1000.0 / (double)(tnow - a->fps_t0);
            a->fps = fps >= 1.0 ? fps : -1;
            a->tempo = (a->m->time_us - a->tempo_emu0) / 1000.0 / (double)(tnow - a->fps_t0);
            a->tempo_emu0 = a->m->time_us;
            a->fps_frames = f; a->fps_t0 = tnow;
            update_title(a);
            const char *hs = machine_hires_state(a->m);
            if (a->cfg.hires && !a->hires_told && !strcmp(hs, "game version not supported")) {
                set_status(a, "High-resolution 3D: not available for this game release");
                a->hires_told = 1;
            }
        }
        if (getenv("LWAC_DEBUG_REC")) { /* test hook: record from 8 s to 11 s */
            Uint64 tk = SDL_GetTicks();
            if (!a->recording && tk > 8000 && tk < 9000) rec_toggle(a);
            if (a->recording && tk > 11000) rec_toggle(a);
        }
        rec_tick(a);
#ifdef CORE_DIAG_TIMING
        Uint64 tp0 = SDL_GetPerformanceCounter();
#endif
        present(a);
#ifdef CORE_DIAG_TIMING
        dg_loop(a, dt, spent);
        {   /* a diagnostic build: slow loops and the state, in timing-diag.log */
            static FILE *df; static double emu_prev; static Uint64 n_loops;
            if (!df) { char p[1200]; snprintf(p, sizeof p, "%stiming-diag.log", a->base); df = fopen(p, "w");
                       if (df) fprintf(df, "wall_ms dt_ms run_ms present_ms emu_ms emu_step_ms ips load paused vmode audio_ms\n"); }
            double pres = (SDL_GetPerformanceCounter() - tp0) / freq;
            double emu_step = (a->m->time_us - emu_prev) / 1000.0; emu_prev = a->m->time_us;
            n_loops++;
            if (df && (dt > 0.020 || spent > 0.012 || pres > 0.012 || (n_loops % 500) == 0)) {
                int q = a->audio ? SDL_GetAudioStreamQueued(a->audio) / (44100 * 4 / 1000) : -1;
                fprintf(df, "%llu %.1f %.1f %.1f %.0f %.1f %.1f %.2f %d %02X %d\n", (unsigned long long)SDL_GetTicks(), dt * 1000, spent * 1000, pres * 1000,
                        a->m->time_us / 1000.0, emu_step, a->m->ips, load_avg, held(a), a->m->vmode, q);
                fflush(df);
            }
        }
#endif
        /* if vsync is not available, do not spin the CPU */
        double frame = (SDL_GetPerformanceCounter() - now) / freq;
        if (frame < 0.004) SDL_Delay(2);
    }
    menu_write(a);
    if (a->recording) rec_close(&a->rec);
    if (a->gl) crtgl_destroy(a->gl);
    machine_destroy(a->m);
    SDL_Quit();
    return 0;
}
