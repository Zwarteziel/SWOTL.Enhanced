/* ZWZ.DOS.Enhanced.Core - the settings menu (see menu.h). No SDL in here: the
 * frontend passes on keys and mouse, and shows the picture. GPL-3.0-or-later. */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "game.h"
#include "menu.h"
#include "version.h"
#include "text_fonts.inc"

/* ------------------------------------------------------------ the core's settings */

/* which games have an item: */
enum { ALL = 0, GL = 1, HIRES = 2, FLIGHT = 4, ACTION = 8, FPS = 16, DOTS = 32, SPACING = 64, POST = 128, CAPTURE = 256 };
static char stick_list[512] = "=auto|none=none";
static const struct { int need; MenuItem i; } core_items[] = {
    {ALL, {"Display", "display", "fullscreen", "Full screen", MENU_ONOFF, .help =
        "Fill the whole screen. Alt+Enter or F11 does the same."}},
    {GL, {"Display", "display", "shader", "CRT shader", "none=off|crt-auto=auto|crt-1080p=1080p|crt-1440p=1440p|crt-4k=4K", .help =
        "The look of a CRT monitor, as in DOSBox Staging. auto takes the one that fits the window. Ctrl+F6 switches it."}},
    {GL, {"Display", "display", "monitor", "Monitor", "auto=auto|vga=VGA|ega=EGA", .help =
        "For the CRT shader. VGA draws every line twice, EGA once and in EGA colours. auto = as the game was mostly played. Ctrl+F1 switches it."}},
    {GL, {"Display", "display", "white_point", "White point", "auto=as monitor|6500=6500 K|7800=7800 K|9300=9300 K", .help =
        "The colour of white with the CRT shader. 6500 is neutral, higher is bluer."}},
    {ALL, {"Display", "display", "scale", "Scaling without CRT", "sharp=sharp|nearest=nearest|linear=linear", .help =
        "How the pixels are enlarged when the CRT shader is off."}},
    {ALL, {"Display", "display", "integer", "Enlarge without CRT", "0=to the window|1=whole steps", .help =
        "to the window = as large as fits. whole steps = 2x, 3x, 4x ..., so that every pixel is equally large, with a border around the picture."}},
    {ALL, {"Display", "display", "aspect", "4:3 picture", MENU_ONOFF, .help =
        "The shape of the original monitor. off = square pixels (16:10)."}},
    {ALL, {"Display", "display", "renderer", "Renderer", "opengl=OpenGL|sdl=SDL", .flags = MENU_RESTART, .help =
        "The CRT shader needs OpenGL. SDL uses Direct3D on Windows."}},
    {ALL, {"Display", "display", "show_fps", "Show the frame rate", MENU_ONOFF, .help =
        "Speed, frame rate and CPU speed in the picture. Ctrl+F9 switches it."}},

    {HIRES, {"Graphics", "display", "hires", "3D resolution", "0=original|2=640 x 400|3=960 x 600|4=1280 x 800", .help =
        "Draws the 3D view at a higher resolution. The cockpit stays as the game draws it. Ctrl+F4 switches it."}},
    {POST, {"Graphics", "display", "sky_bands", "Bands in the sky", MENU_ONOFF, .help =
        "Bands of colour in the sky of the 3D view."}},
    {DOTS, {"Graphics", "display", "ground_dots", "Ground dots", MENU_ONOFF, .help =
        "Points on the ground that show your height when flying low. Not in the original. Ctrl+D switches them."}},
    {DOTS, {"Graphics", "display", "ground_dots_randomize", "Dots scattered", MENU_ONOFF, .help =
        "off = the ground dots are in a neat grid, on = scattered around it."}},
    {SPACING, {"Graphics", "display", "ground_dots_spacing", "Dots distance", NULL, 80, 2000, 20, " ft", .help =
        "The distance between the ground dots. Higher is fewer dots."}},
    {DOTS, {"Graphics", "display", "ground_dots_sea", "Dots on water", MENU_ONOFF, .help =
        "Ground dots on the sea and other water too."}},
    {FPS, {"Graphics", "game", "frame_rate", "Frame rate", NULL, 0, 200, 1, " fps", .help =
        "Frames per second. In a game that runs per frame this is its speed too. 0 = as fast as the CPU speed allows."}},
    {FPS, {"Graphics", "game", "frame_pacing", "Fit to the monitor", "off=off|on=on", .help =
        "Fits the frame rate to the monitor, so that every frame stays on the screen equally long."}},

    {FLIGHT, {"Sound", "game", "sound", "Sound", "0=off|1=AdLib|speaker=PC speaker", .flags = MENU_RESTART, .help =
        "Music and sound, as the game offers them."}},
    {FLIGHT, {"Sound", "game", "speaker", "PC speaker as", "pc=PC speaker|adlib=AdLib|tandy=Tandy", .help =
        "What plays the sounds of the PC speaker: a square wave, a softer instrument, or the sound chip of the Tandy 1000."}},
    {ACTION, {"Sound", "game", "sound", "Sound", "off=off|adlib=on", .flags = MENU_RESTART, .help =
        "Music and sound."}},
    {ALL, {"Sound", "game", "volume", "Volume", NULL, 0, 100, 5, .flags = MENU_BAR, .help =
        "The volume of everything together. You hear it when the menu closes."}},

    {ALL, {"Input", "", MENU_PAD, "Controller", .flags = MENU_PAGE, .help =
        "What the buttons of the gamepad do, and its other settings."}},
    {ACTION, {"Input", "", MENU_LAYER, "Controller: 2nd layer", .flags = MENU_PAGE, .help =
        "What the buttons do while the button set to Second layer is held."}},
    {FLIGHT, {"Input", "", MENU_STICK, "Joystick", .flags = MENU_PAGE, .help =
        "What the buttons and axes of a flight stick do. It works next to a gamepad."}},
    {FLIGHT, {"Input", "game", "joystick", "Joystick in the game", "auto=auto|on=on|off=off", .flags = MENU_RESTART, .help =
        "auto = the game gets a joystick when one or a gamepad is connected at the start, or with the smooth arrow keys."}},
    {FLIGHT, {"Input", "game", "keyboard_flight", "Arrow keys", "stick=smooth stick|classic=classic", .help =
        "smooth stick = they move a virtual joystick. classic = the game gets them as keys, as on the original PC."}},
    {FLIGHT, {"Input", "game", "keyboard_stick_ramp", "Arrow keys: to full", NULL, .05, 3, .05, " s", .help =
        "Smooth stick: seconds to full deflection while a key is held."}},
    {FLIGHT, {"Input", "game", "keyboard_stick_return", "Arrow keys: to centre", NULL, .02, 3, .02, " s", .help =
        "Smooth stick: seconds back to the centre after a key is let go."}},
    {FLIGHT, {"Input", "gamepad", "stick_curve", "Stick curve", NULL, 1, 3, .25, .help =
        "1 = linear, as the original joystick. Higher gives finer control around the centre. For gamepad and joystick. Ctrl+F7 and Ctrl+F8 change it."}},
    {FLIGHT, {"Input", "gamepad", "stick_range", "Stick range", NULL, .3, 1, .05, .help =
        "The deflection with the stick fully over. Lower is gentler. For gamepad and joystick."}},
    {CAPTURE, {"Input", "display", "mouse_speed", "Mouse speed", NULL, .1, 5, .1, "x", .help =
        "The speed of the mouse in the game."}},
    {ALL, {"Input", "game", "key_repeat_rate", "Key repeat", NULL, 2, 30, 1, "/s", .help =
        "How often a key repeats while it is held. 30 is fast, 11 the slow setting of old PCs."}},
    {ALL, {"Input", "game", "key_repeat_delay", "Key repeat after", NULL, 250, 1000, 50, " ms", .help =
        "How long a key is held before it repeats."}},

    {FLIGHT, {MENU_PAD, "gamepad", "rightstick_views", "Right stick looks", MENU_ONOFF, .help =
        "The right stick of the gamepad looks around in flight."}},
    {ACTION, {MENU_PAD, "gamepad", "pointer_speed", "Pointer speed", NULL, .1, 5, .1, "x", .help =
        "The speed of the mouse pointer on the right stick."}},
    {ALL, {MENU_PAD, "gamepad", "deadzone", "Dead zone", NULL, 0, .8, .01, .help =
        "How far a stick of the gamepad moves before it counts."}},

    {FLIGHT, {MENU_STICK, "joystick", "device", "Which joystick", stick_list, .help =
        "auto = the first one that you move. Choose one by name when more are connected."}},
    {FLIGHT, {MENU_STICK, "joystick", "deadzone", "Dead zone", NULL, 0, .5, .01, .help =
        "How far a flight stick moves before it counts."}},
    {FLIGHT, {MENU_STICK, "joystick", "hat_views", "Hat looks around", MENU_ONOFF, .help =
        "The hat switch of a flight stick looks around in flight."}},
    {FLIGHT, {MENU_STICK, "joystick", "axis_x", "Left and right", NULL, -1, 15, 1, .flags = MENU_AXIS, .help =
        "Enter, then move the stick to the side."}},
    {FLIGHT, {MENU_STICK, "joystick", "axis_y", "Up and down", NULL, -1, 15, 1, .flags = MENU_AXIS, .help =
        "Enter, then move the stick forward or back."}},
    {FLIGHT, {MENU_STICK, "joystick", "axis_throttle", "Throttle", NULL, -1, 15, 1, .flags = MENU_AXIS, .help =
        "Enter, then move the lever. The throttle of the game stays as it is until you move the lever."}},
    {FLIGHT, {MENU_STICK, "joystick", "throttle_invert", "Reverse throttle", MENU_ONOFF, .help =
        "Full throttle at the other end of the lever of a flight stick."}},
    {FLIGHT, {MENU_STICK, "joystick", "axis_rudder", "Rudder", NULL, -1, 15, 1, .flags = MENU_AXIS, .help =
        "Enter, then twist the stick or press a pedal."}},

    {ALL, {"System", "game", "mips", "CPU speed", NULL, 1, 400, 1, " MIPS", .help =
        "The speed of the emulated processor, in million instructions a second. About 3 is a fast 286, 20 a fast 486."}},
};

/* ------------------------------------------------------------ colours */

enum { C_WINDOW, C_WINDOWLINE, C_TITLE, C_TITLEBACK, C_PANEL, C_LINE, C_TAB, C_TABON, C_TABBACK, C_TEXT, C_VALUE, C_SELECT, C_SELECTBACK, C_HEAD, NCOL };
static const struct { const char *key, *label, *help; } role[NCOL] = {
    {"window", "Window", "The background of the window."},
    {"window_line", "Window: line and keys", "The frame of the window, and the keys on its last line."},
    {"title", "Title", "The name of the game."},
    {"title_back", "Title: background", "Behind the name of the game."},
    {"panel", "Panel", "The background of the settings."},
    {"line", "Panel: line", "The frame around the settings."},
    {"tab", "Tabs", "The names of the other tabs."},
    {"tab_on", "Open tab", "The name of the open tab."},
    {"tab_back", "Open tab: background", "Behind the name of the open tab."},
    {"text", "Text", "The names of the settings and the explanation."},
    {"value", "Values", "The values of the settings."},
    {"select", "Chosen line", "The text of the line you are on."},
    {"select_back", "Chosen: background", "The bar on the line you are on."},
    {"head", "Heading", "The heading of the explanation."},
};
static const struct { const char *name; uint32_t rgb; } ega[16] = {
    {"black", 0x000000}, {"blue", 0x0000AA}, {"green", 0x00AA00}, {"cyan", 0x00AAAA}, {"red", 0xAA0000}, {"magenta", 0xAA00AA},
    {"brown", 0xAA5500}, {"lightgrey", 0xAAAAAA}, {"darkgrey", 0x555555}, {"lightblue", 0x5555FF}, {"lightgreen", 0x55FF55},
    {"lightcyan", 0x55FFFF}, {"lightred", 0xFF5555}, {"lightmagenta", 0xFF55FF}, {"yellow", 0xFFFF55}, {"white", 0xFFFFFF}};
#define EGA_CHOICES "black=black|blue=blue|green=green|cyan=cyan|red=red|magenta=magenta|brown=brown|lightgrey=light grey|" \
    "darkgrey=dark grey|lightblue=light blue|lightgreen=light green|lightcyan=light cyan|lightred=light red|" \
    "lightmagenta=light magenta|yellow=yellow|white=white"

enum { T_AMBER, T_PHOSPHOR, T_WHITE, T_ICE, T_CUSTOM, NTHEME };
static const char *const theme_name[NTHEME] = {"amber", "green", "white", "ice", "custom"};
#define THEME_CHOICES "amber=amber|green=green|white=white|ice=ice blue|custom=custom"
static uint32_t colour[NTHEME][NCOL] = {
    {0x160A00, 0xE08A00, 0xFFC24A, 0x160A00, 0x160A00, 0xE08A00, 0xE08A00, 0x160A00, 0xFFB52E, 0xFFA51A, 0xFFD079, 0x160A00, 0xFFB01F, 0xFFD079},
    {0x021004, 0x2FD84A, 0x8DFF9C, 0x021004, 0x021004, 0x2FD84A, 0x2FD84A, 0x021004, 0x6DFF80, 0x2FD84A, 0x8DFF9C, 0x021004, 0x4DF064, 0x8DFF9C},
    {0x0C0E12, 0xAEB6C0, 0xFFFFFF, 0x0C0E12, 0x0C0E12, 0xAEB6C0, 0xAEB6C0, 0x0C0E12, 0xF1F5FA, 0xCCD3DB, 0xFFFFFF, 0x0C0E12, 0xDFE6EE, 0xFFFFFF},
    {0x03141F, 0x3FB4D8, 0xB8F1FF, 0x03141F, 0x03141F, 0x3FB4D8, 0x3FB4D8, 0x03141F, 0x8FE6FF, 0x6FCFEC, 0xC9F5FF, 0x03141F, 0x7FDCF7, 0xFFFFFF},
};

static int theme = -1, opacity = 85, compact, dbl, hint = 1;   /* theme -1 = not set up yet */

static int colour_read(const char *v, uint32_t *c) {
    if (*v == '#') {
        char *e; unsigned long n = strtoul(v + 1, &e, 16);
        if (e != v + 7 || *e) return 0;
        *c = (uint32_t)n;
        return 1;
    }
    for (int i = 0; i < 16; i++) if (!strcasecmp(v, ega[i].name)) { *c = ega[i].rgb; return 1; }
    return 0;
}
static const char *colour_write(uint32_t c, char *t, size_t n) {
    for (int i = 0; i < 16; i++) if (ega[i].rgb == c) return ega[i].name;
    snprintf(t, n, "#%06x", c);
    return t;
}
static int theme_read(const char *v) {
    for (int i = 0; i < NTHEME; i++) if (!strcasecmp(v, theme_name[i])) return i;
    return T_AMBER;
}
static void theme_defaults(void) {
    if (theme >= 0) return;
    theme = GAME.menu_theme ? theme_read(GAME.menu_theme) : T_AMBER;
    memcpy(colour[T_CUSTOM], colour[T_AMBER], sizeof colour[0]);
    /* "window=#102030 title=yellow ..." */
    const char *p = GAME.menu_custom;
    while (p && *p) {
        char w[64]; size_t n = strcspn(p, " ");
        snprintf(w, sizeof w, "%.*s", (int)n, p);
        char *eq = strchr(w, '=');
        if (eq) { *eq = 0; for (int i = 0; i < NCOL; i++) if (!strcmp(w, role[i].key)) colour_read(eq + 1, &colour[T_CUSTOM][i]); }
        p += n; p += strspn(p, " ");
    }
}

void menu_ini_read(const char *k, const char *v) {
    theme_defaults();
    if (!strcmp(k, "theme")) theme = theme_read(v);
    else if (!strcmp(k, "opacity")) { opacity = atoi(v); if (opacity < 40) opacity = 40; if (opacity > 100) opacity = 100; }
    else if (!strcmp(k, "window")) compact = !strcasecmp(v, "compact");
    else if (!strcmp(k, "start_message")) hint = atoi(v) != 0;
    else if (!strcmp(k, "lines")) dbl = !strcasecmp(v, "double");
    else if (!strncmp(k, "custom_", 7)) { for (int i = 0; i < NCOL; i++) if (!strcmp(k + 7, role[i].key)) colour_read(v, &colour[T_CUSTOM][i]); }
}

void menu_ini_write(FILE *f) {
    theme_defaults();
    fprintf(f,
        "\n[menu]\n"
        "; The settings menu: Ctrl+M, or both sticks of a gamepad pressed in.\n"
        "; Colours: amber, green, white, ice or custom (the colours below)\n"
        "theme=%s\n"
        "; How much of the game shows behind the menu: 40 to 100 percent, 100 = nothing\n"
        "opacity=%d\n"
        "; framed = a window with the settings in a frame of their own, compact = one frame\n"
        "window=%s\n"
        "; Lines of the frames: single or double\n"
        "lines=%s\n"
        "; The line at the start of the game about Ctrl+M: 1 = on, 0 = off\n"
        "start_message=%d\n"
        "; The colours of theme=custom: black, blue, green, cyan, red, magenta, brown,\n"
        "; lightgrey, darkgrey, lightblue, lightgreen, lightcyan, lightred, lightmagenta,\n"
        "; yellow, white, or any other as #rrggbb\n", theme_name[theme], opacity, compact ? "compact" : "framed", dbl ? "double" : "single", hint);
    for (int i = 0; i < NCOL; i++) { char t[16]; fprintf(f, "custom_%s=%s\n", role[i].key, colour_write(colour[T_CUSTOM][i], t, sizeof t)); }
}

static const MenuItem own_items[] = {
    {"Menu", "menu", "theme", "Colours", THEME_CHOICES, .help = "The colours of this menu. With custom you choose them yourself, one by one."},
    {"Menu", "menu", "opacity", "Opacity", NULL, 40, 100, 5, "%", .help = "Lower shows more of the game behind the menu."},
    {"Menu", "menu", "window", "Layout", "framed=framed|compact=compact", .help = "A window with the settings in a frame of their own, or one small frame."},
    {"Menu", "menu", "lines", "Lines", "single=single|double=double", .help = "The lines of the frames."},
    {"Menu", "menu", "start_message", "Message at the start", MENU_ONOFF, .help = "The line at the start of the game that tells how to open this menu."},
};

/* ------------------------------------------------------------ buttons */

static const struct { const char *key, *label; } pad_button[] = {
    {"a", "A"}, {"b", "B"}, {"x", "X"}, {"y", "Y"}, {"lb", "LB"}, {"rb", "RB"}, {"lt", "LT"}, {"rt", "RT"}, {"back", "Back"}, {"start", "Start"},
    {"leftstick", "Left stick pressed"}, {"rightstick", "Right stick pressed"},
    {"dpad_up", "D-pad up"}, {"dpad_down", "D-pad down"}, {"dpad_left", "D-pad left"}, {"dpad_right", "D-pad right"}};
#define NPAD ((int)(sizeof pad_button / sizeof pad_button[0]))
#define NSTICK 32
static char trigger_actions[2048];
static const char *actions(void) {
    if (GAME.menu_actions) return GAME.menu_actions;
    if (GAME.pad_style == PAD_ACTION)
        return "click=Left click|rclick=Right click|layer=Second layer|UP=Up|DOWN=Down|LEFT=Left|RIGHT=Right|ENTER=Enter|SPACE=Space|ESC=Esc|TAB=Tab|none=nothing";
    return "joy1=Button 1|joy2=Button 2|PLUS=Throttle up|MINUS=Throttle down|ENTER=Enter|SPACE=Space|ESC=Esc|TAB=Tab|none=nothing";
}

/* ------------------------------------------------------------ the list */

#define MAXI 200
#define MAXT 13                                  /* tabs, then the pages */
static struct Line { MenuItem i; char val[48], def[48], start[48]; int need, has_def; char note[24], note_of[48]; int noted; } it[MAXI];
static int nit, has_now = GL | HIRES, tab, ntab, sel[MAXT], top[MAXT], pad_used;
static const char *tabs[MAXT];
static const char *const pages[] = {MENU_PAD, MENU_LAYER, MENU_STICK};
static int page = -1, waits;                     /* the page that is open; MENU_KEY or MENU_AXIS = waiting for one */
static char pad_name[64], stick_name[64];
static int stick_buttons = 6;
static int place(void) { return page < 0 ? tab : MAXT - 3 + page; }   /* the list shown, in sel and top */
static const char *place_name(void) { return page < 0 ? tabs[tab] : pages[page]; }
static void (*set_cb)(const char *, const char *, const char *);

static void add(const MenuItem *m, int need) {
    if (nit < MAXI) { memset(&it[nit], 0, sizeof it[0]); it[nit].i = *m; it[nit++].need = need; }
}
static int same(const MenuItem *a, const char *section, const char *key) { return !strcmp(a->section, section) && !strcmp(a->key, key); }
static int shown(int i) {
    if (!strcmp(it[i].i.section, "joystick") && !strncmp(it[i].i.key, "button", 6))
        return atoi(it[i].i.key + 6) <= stick_buttons || (it[i].val[0] && strcasecmp(it[i].val, "none"));
    return !(it[i].need & (GL | HIRES) & ~has_now) && (strncmp(it[i].i.key, "custom_", 7) || theme == T_CUSTOM);
}

void menu_has(int has) { has_now = has; }
void menu_init(void (*set)(const char *, const char *, const char *)) {
    set_cb = set; nit = 0; tab = 0;
    theme_defaults();
    int have = GL | (GAME.view ? HIRES : 0);
    have |= GAME.pad_style == PAD_ACTION ? ACTION : FLIGHT;
    if (GAME.default_fps > 0) have |= FPS;
    if (GAME.dots_help) have |= DOTS | (GAME.dots_spacing ? SPACING : 0);
    if (GAME.post_render) have |= POST;
    if (!GAME.mouse_absolute) have |= CAPTURE;
    for (size_t k = 0; k < sizeof core_items / sizeof core_items[0]; k++) {
        const MenuItem *m = &core_items[k].i;
        if (core_items[k].need & ~have) continue;
        const MenuItem *g = GAME.menu;
        while (g && g->key && !same(g, m->section, m->key)) g++;
        if (!g || !g->key) add(m, core_items[k].need);
        else if (!(g->flags & MENU_HIDE)) add(g, core_items[k].need);   /* the game's own, in the same place */
    }
    for (const MenuItem *g = GAME.menu; g && g->key; g++) {
        int there = (g->flags & MENU_HIDE) != 0;
        for (int i = 0; i < nit; i++) there |= same(&it[i].i, g->section, g->key);
        if (!there) add(g, ALL);
    }
    for (int i = 0; i < nit; i++) if (it[i].i.after) {   /* to its place, directly under another one */
        struct Line one = it[i];
        int to = 0;
        while (to < nit && (strcmp(it[to].i.key, one.i.after) || strcmp(it[to].i.tab, one.i.tab))) to++;
        it[i].i.after = NULL;
        if (to >= nit || to == i) continue;
        one.i.after = NULL;
        if (to < i) { memmove(&it[to + 2], &it[to + 1], (size_t)(i - to - 1) * sizeof it[0]); it[to + 1] = one; }
        else { memmove(&it[i], &it[i + 1], (size_t)(to - i) * sizeof it[0]); it[to] = one; i--; }
    }
    /* the buttons */
    snprintf(trigger_actions, sizeof trigger_actions, "%s%s", have & FLIGHT ? "RUDDER=Analog rudder|" : "", actions());
    for (int k = 0; k < NPAD; k++) {
        int trig = !strcmp(pad_button[k].key, "lt") || !strcmp(pad_button[k].key, "rt");
        MenuItem m = {MENU_PAD, "gamepad", pad_button[k].key, pad_button[k].label, trig ? trigger_actions : actions(), .flags = MENU_KEY};
        add(&m, ALL);
        if (have & ACTION) { m.tab = MENU_LAYER; m.section = "gamepad_layer"; m.choices = actions(); add(&m, ALL); }
    }
    static char bkey[NSTICK][12], blab[NSTICK][12];
    for (int k = 0; k < NSTICK && have & FLIGHT; k++) {
        snprintf(bkey[k], sizeof bkey[k], "button%d", k + 1); snprintf(blab[k], sizeof blab[k], "Button %d", k + 1);
        MenuItem m = {MENU_STICK, "joystick", bkey[k], blab[k], actions(), .flags = MENU_KEY};
        add(&m, ALL);
    }
    for (size_t k = 0; k < sizeof own_items / sizeof own_items[0]; k++) add(&own_items[k], ALL);
    static char keys[NCOL][32];
    for (int k = 0; k < NCOL; k++) {
        snprintf(keys[k], sizeof keys[k], "custom_%s", role[k].key);
        MenuItem m = {"Menu", "menu", keys[k], role[k].label, EGA_CHOICES, .help = role[k].help};
        add(&m, ALL);
    }
    /* the tabs: the usual ones, those of the game's own, then these two */
    static const char *const first[] = {"Display", "Graphics", "Sound", "Input", "Gameplay"}, *const last[] = {"System", "Menu"};
    ntab = 0;
    for (int k = 0; k < 5; k++) for (int i = 0; i < nit; i++) if (!strcmp(it[i].i.tab, first[k])) { tabs[ntab++] = first[k]; break; }
    for (int i = 0; i < nit; i++) {
        int known = strchr(it[i].i.tab, '/') || !strcmp(it[i].i.tab, last[0]) || !strcmp(it[i].i.tab, last[1]);
        for (int k = 0; k < ntab; k++) known |= !strcmp(it[i].i.tab, tabs[k]);
        if (!known && ntab < MAXT - 5) tabs[ntab++] = it[i].i.tab;
    }
    tabs[ntab++] = last[0]; tabs[ntab++] = last[1];
    memset(sel, 0, sizeof sel); memset(top, 0, sizeof top);
}

static char *strip(char *s) {
    s += strspn(s, " \t\r\n");
    size_t n = strlen(s);
    while (n && strchr(" \t\r\n", s[n - 1])) s[--n] = 0;
    return s;
}
void menu_values(FILE *f, int defaults) {
    char line[1400], section[32] = "";
    while (fgets(line, sizeof line, f)) {
        char *s = strip(line);
        if (*s == ';' || !*s) continue;
        if (*s == '[') { snprintf(section, sizeof section, "%.*s", (int)strcspn(s + 1, "]"), s + 1); continue; }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = strip(s), *v = strip(eq + 1);
        for (int i = 0; i < nit; i++) if (same(&it[i].i, section, k)) {
            snprintf(defaults ? it[i].def : it[i].val, sizeof it[i].val, "%s", v);
            if (defaults) it[i].has_def = 1;
        }
    }
    /* a button that the ini file leaves out or empty does nothing */
    for (int i = 0; i < nit; i++) if (it[i].i.flags & MENU_KEY) {
        char *p = defaults ? it[i].def : it[i].val;
        if (!*p) strcpy(p, "none");
        if (defaults) it[i].has_def = 1;
    }
}
void menu_started(void) { for (int i = 0; i < nit; i++) strcpy(it[i].start, it[i].val); }
int menu_needs_restart(void) {
    for (int i = 0; i < nit; i++) if ((it[i].i.flags & MENU_RESTART) && strcmp(it[i].val, it[i].start)) return 1;
    return 0;
}

/* choice n of an item: its value and its text; 0 = there is none */
static int choice(const MenuItem *m, int n, char *v, char *t, size_t size) {
    const char *p = m->choices;
    while (n-- && p) { p = strchr(p, '|'); if (p) p++; }
    if (!p) return 0;
    size_t len = strcspn(p, "|"), eq = strcspn(p, "=");
    if (v) snprintf(v, size, "%.*s", (int)(eq < len ? eq : len), p);
    if (t) snprintf(t, size, "%.*s", (int)(eq < len ? len - eq - 1 : len), eq < len ? p + eq + 1 : p);
    return 1;
}
static int which(const MenuItem *m, const char *val) {   /* -1 = none of the choices */
    char v[64];
    for (int n = 0; choice(m, n, v, NULL, sizeof v); n++) if (!strcasecmp(v, val)) return n;
    return -1;
}
/* \xFE and \xFA: the blocks and dots of a bar */
static void text_of(const MenuItem *m, const char *val, char *t, size_t size) {
    if (m->choices) {
        int n = which(m, val);
        if (n < 0 || !choice(m, n, NULL, t, size)) snprintf(t, size, "%s", val);
        return;
    }
    if (m->flags & MENU_AXIS) { if (atoi(val) < 0) snprintf(t, size, "none"); else snprintf(t, size, "axis %d", atoi(val)); return; }
    if (m->flags & MENU_BAR) {
        int n = (atoi(val) + 5) / 10; char b[11];
        for (int i = 0; i < 10; i++) b[i] = i < n ? '\xFE' : '\xFA';
        b[10] = 0;
        snprintf(t, size, "%s%4d", b, atoi(val));
        return;
    }
    snprintf(t, size, "%s%s", val, m->unit ? m->unit : "");
}

static int list(int *out) {
    int n = 0;
    for (int i = 0; i < nit; i++) if (!strcmp(it[i].i.tab, place_name()) && shown(i)) out[n++] = i;
    return n;
}

static int changed(int i) { return it[i].has_def && strcasecmp(it[i].val, it[i].def); }   /* not the default */

static void put_value(int i, const char *v) {
    if (!strcmp(it[i].val, v)) return;
    snprintf(it[i].val, sizeof it[i].val, "%s", v);
    if (set_cb) set_cb(it[i].i.section, it[i].i.key, it[i].val);
}
static void enter(int i);
static void change(int i, int d) {
    const MenuItem *m = &it[i].i;
    if (m->flags & MENU_PAGE) { if (d > 0) enter(i); return; }   /* the right arrow opens it too */
    char v[48];
    if (m->choices) {
        int count = 0, n = which(m, it[i].val);
        while (choice(m, count, NULL, NULL, 0)) count++;
        n = n < 0 ? (d > 0 ? 0 : count - 1) : (n + d + count) % count;
        choice(m, n, v, NULL, sizeof v);
    } else {
        /* to the next whole step, so that 47 becomes 50 or 45 */
        double x = atof(it[i].val), q = (x - m->min) / m->step, r = d > 0 ? (double)(long)(q + 1e-6) + 1 : (double)(long)(q + 1 - 1e-6) - 1;
        x = m->min + r * m->step;
        if (x < m->min) x = m->min;
        if (x > m->max) x = m->max;
        snprintf(v, sizeof v, "%.4g", x);
    }
    put_value(i, v);
}

#define ROWS 15
static void go(int n) {
    int l[MAXI], c = list(l), p = place();
    if (!c) return;
    if (n < 0) n = 0;
    if (n >= c) n = c - 1;
    sel[p] = n;
    if (n < top[p]) top[p] = n;
    if (n >= top[p] + ROWS) top[p] = n - ROWS + 1;
    if (top[p] > c - ROWS) top[p] = c > ROWS ? c - ROWS : 0;
}

/* Enter on a line */
static void enter(int i) {
    const MenuItem *m = &it[i].i;
    if (m->flags & MENU_PAGE) { for (int k = 0; k < 3; k++) if (!strcmp(pages[k], m->key)) page = k; go(sel[place()]); }
    else if (m->flags & (MENU_KEY | MENU_AXIS)) waits = m->flags & (MENU_KEY | MENU_AXIS);
    else if (m->choices) change(i, 1);
}
const char *menu_page(void) { return page < 0 ? "" : pages[page]; }
int menu_waits(void) { return waits; }
int menu_back(void) {
    if (waits) { waits = 0; return 1; }
    if (page < 0) return 0;
    page = -1;
    return 1;
}
void menu_bind(const char *v) {
    int l[MAXI], c = list(l);
    if (waits && sel[place()] < c) put_value(l[sel[place()]], v);
    waits = 0;
}
void menu_goto(const char *section, const char *key) {
    int l[MAXI], c = list(l);
    if (!waits) for (int n = 0; n < c; n++) if (same(&it[l[n]].i, section, key)) go(n);
}
void menu_pad_device(const char *name) { snprintf(pad_name, sizeof pad_name, "%s", name ? name : ""); }
void menu_stick_device(const char *name, int buttons, int axes, const char *list_) {
    (void)axes;
    snprintf(stick_name, sizeof stick_name, "%s", name ? name : "");
    stick_buttons = name && buttons > 0 ? buttons < NSTICK ? buttons : NSTICK : 6;
    snprintf(stick_list, sizeof stick_list, "=auto|none=none%s", list_ ? list_ : "");
}
void menu_opened(void) { page = -1; waits = 0; for (int i = 0; i < nit; i++) it[i].noted = 0; }

void menu_do(int what) {
    int l[MAXI], c = list(l), s = sel[place()];
    if (what == MENU_TAB || what == MENU_TAB_BACK) { waits = 0; page = -1; tab = (tab + (what == MENU_TAB ? 1 : ntab - 1)) % ntab; go(sel[tab]); return; }
    if (!c || waits) return;
    switch (what) {
    case MENU_UP: go(s ? s - 1 : c - 1); break;
    case MENU_DOWN: go(s < c - 1 ? s + 1 : 0); break;
    case MENU_FIRST: go(0); break;
    case MENU_LAST: go(c - 1); break;
    case MENU_LEFT: change(l[s], -1); break;
    case MENU_RIGHT: change(l[s], 1); break;
    case MENU_NEXT: enter(l[s]); break;
    case MENU_DEFAULT: if (it[l[s]].has_def) put_value(l[s], it[l[s]].def); break;
    case MENU_CLEAR: if (it[l[s]].i.flags & MENU_KEY) put_value(l[s], "none"); else if (it[l[s]].i.flags & MENU_AXIS) put_value(l[s], "-1"); break;
    }
    go(sel[place()]);   /* the list can have become shorter */
}
int menu_hint(void) { return hint; }
const uint8_t *menu_font(int ch) { return font_vga16[ch & 255]; }
void menu_pad(int used) { pad_used = used; }

/* ------------------------------------------------------------ the picture */

#define LX 4                                    /* the panel: columns 4 to 75, the explanation from 53 */
#define RX 75
#define SPLIT 51
#define LY (compact ? 4 : 5)                    /* the first line of the list */
#define TY (compact ? 2 : 3)                    /* the line with the tabs */

static uint32_t *px;
static uint32_t rgba(uint32_t c, int a) { return (uint32_t)a << 24 | (c & 0xFF) << 16 | (c & 0xFF00) | c >> 16; }

/* text at a column and line; solid = the background covers the game */
static void put(int x, int y, const char *s, int fg, int bg, int solid) {
    uint32_t f = rgba(colour[theme][fg], 255), b = rgba(colour[theme][bg], solid ? 255 : opacity * 255 / 100);
    for (; *s && x < 80; s++, x++) {
        const uint8_t *g = font_vga16[(uint8_t)*s];
        for (int r = 0; r < 16; r++) for (int k = 0; k < 8; k++) px[(y * 16 + r) * MENU_W + x * 8 + k] = g[r] & 0x80 >> k ? f : b;
    }
}
static void run(int x, int y, char ch, int n, int fg, int bg) {
    char t[81]; if (n > 80) n = 80; if (n <= 0) return;
    memset(t, ch, (size_t)n); t[n] = 0;
    put(x, y, t, fg, bg, 0);
}
static void frame(int x0, int y0, int x1, int y1, int fg, int bg) {
    /* corners and lines of code page 437, single and double */
    const char *c = dbl ? "\xC9\xCD\xBB\xBA\xC8\xBC" : "\xDA\xC4\xBF\xB3\xC0\xD9";
    char s[2] = {0};
#define AT(x, y, i) (s[0] = c[i], put(x, y, s, fg, bg, 0))
    AT(x0, y0, 0); run(x0 + 1, y0, c[1], x1 - x0 - 1, fg, bg); AT(x1, y0, 2);
    for (int y = y0 + 1; y < y1; y++) { AT(x0, y, 3); run(x0 + 1, y, ' ', x1 - x0 - 1, fg, bg); AT(x1, y, 3); }
    AT(x0, y1, 4); run(x0 + 1, y1, c[1], x1 - x0 - 1, fg, bg); AT(x1, y1, 5);
#undef AT
}
/* a name set into a frame, between two short posts */
static void inset(int x, int y, const char *t, int fg, int bg, int line, int back) {
    put(x, y, dbl ? "\xB5" : "\xB4", line, back, 0);
    put(x + 1, y, t, fg, bg, colour[theme][bg] != colour[theme][back]);
    put(x + 1 + (int)strlen(t), y, dbl ? "\xC6" : "\xC3", line, back, 0);
}
static int tab_gap = 3;                          /* 1 = the tabs share their posts: there are many */
static int tab_x(int n) { int x = LX + 2; for (int i = 0; i < n; i++) x += (int)strlen(tabs[i]) + tab_gap; return x; }
static void tab_fit(void) { tab_gap = 3; if (tab_x(ntab) > RX) tab_gap = 1; }
static void shade(int x0, int y0, int x1, int y1) {
    for (int y = y0; y < y1 && y < MENU_H; y++) for (int x = x0; x < x1 && x < MENU_W; x++) px[y * MENU_W + x] = 0x80000000u;
}
/* text in lines of at most w characters; returns the number of lines, draws from line y (or not: y < 0) */
static int wrap(const char *t, int w, int x, int y, int fg) {
    int lines = 0;
    while (*t) {
        int n = (int)strlen(t);
        if (n > w) { n = w; while (n && t[n] != ' ') n--; if (!n) n = w; }
        char b[81]; snprintf(b, sizeof b, "%.*s", n, t);
        if (y >= 0) put(x, y + lines, b, fg, C_PANEL, 0);
        lines++; t += n; while (*t == ' ') t++;
    }
    return lines;
}

/* a few words of the game about this value */
static void note(int i) {
    if (it[i].noted && !strcmp(it[i].note_of, it[i].val)) return;
    const char *n = GAME.menu_note ? GAME.menu_note(it[i].i.section, it[i].i.key, it[i].val) : NULL;
    snprintf(it[i].note, sizeof it[i].note, "%.22s", n ? n : "");
    strcpy(it[i].note_of, it[i].val);
    it[i].noted = 1;
}

void menu_draw(uint32_t *out) {
    px = out;
    memset(px, 0, MENU_W * MENU_H * 4);
    char t[128], name[64];
    snprintf(name, sizeof name, "%s", GAME.name);
    for (char *p = name; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
    int kf = compact ? C_TEXT : C_WINDOWLINE, kb = compact ? C_PANEL : C_WINDOW, ky = compact ? 21 : 22;
    if (compact) {
        shade((LX + 2) * 8, 3 * 16, (RX + 3) * 8, 24 * 16);
        frame(LX, TY, RX, 22, C_LINE, C_PANEL);
        put(LX, 20, dbl ? "\xC7" : "\xC3", C_LINE, C_PANEL, 0); run(LX + 1, 20, '\xC4', RX - LX - 1, C_LINE, C_PANEL); put(RX, 20, dbl ? "\xB6" : "\xB4", C_LINE, C_PANEL, 0);
        snprintf(t, sizeof t, "%.50s " APP_VERSION, name);
        inset(RX - 3 - (int)strlen(t), 22, t, C_TITLE, C_TITLEBACK, C_LINE, C_PANEL);
    } else {
        shade(4 * 8, 2 * 16, 80 * 8 - 8, 24 * 16 + 8);
        frame(2, 1, 77, 23, C_WINDOWLINE, C_WINDOW);
        if (strlen(name) < 16) { int n = 0; for (char *p = name; *p; p++) { if (n) t[n++] = ' '; t[n++] = *p; } t[n] = 0; } else strcpy(t, name);
        inset(39 - (int)strlen(t) / 2, 1, t, C_TITLE, C_TITLEBACK, C_WINDOWLINE, C_WINDOW);
        frame(LX, TY, RX, 21, C_LINE, C_PANEL);
        put(RX - (int)strlen(APP_VERSION), ky, "v" APP_VERSION, kf, kb, 0);
    }
    put(LX + 1, ky, waits ? (pad_used ? "B Cancel" : "Esc Cancel")
        : page >= 0 ? (pad_used ? "D-pad Select, choose  A Key  B Back" : "Enter Key  \x1B\x1A Choose  Bksp None  Del Default  Esc Back")
        : pad_used ? "D-pad Select, change  LB RB Tab  X Default  B Close"
                             : "\x18\x19 Select  \x1B\x1A Change  Tab Next  Del Default  Esc Close", kf, kb, 0);
    tab_fit();
    if (page >= 0) {   /* a page: where it is, and the device */
        const char *n = page == 2 ? stick_name : pad_name;
        inset(LX + 2, TY, "Input", C_TAB, C_PANEL, C_LINE, C_PANEL);
        snprintf(t, sizeof t, "%s%s%.40s", pages[page] + 6, *n ? ": " : "", n);
        inset(LX + 10, TY, t, C_TABON, C_TABBACK, C_LINE, C_PANEL);
    } else for (int i = 0; i < ntab; i++) {
        inset(tab_x(i), TY, tabs[i], i == tab ? C_TABON : C_TAB, i == tab ? C_TABBACK : C_PANEL, C_LINE, C_PANEL);
        if (tab_gap == 1 && i) put(tab_x(i), TY, "\xB3", C_LINE, C_PANEL, 0);
    }
    for (int y = LY; y < LY + ROWS; y++) put(SPLIT, y, "\xB3", C_LINE, C_PANEL, 0);

    int l[MAXI], c = list(l), first = top[place()], w = SPLIT - LX - 4;
    if (first) put(SPLIT, LY, "\x1E", C_VALUE, C_PANEL, 0);
    if (first + ROWS < c) put(SPLIT, LY + ROWS - 1, "\x1F", C_VALUE, C_PANEL, 0);
    for (int n = first; n < c && n < first + ROWS; n++) {
        int i = l[n], y = LY + n - first, on = n == sel[place()];
        char v[48], q[64];
        if (it[i].i.flags & MENU_PAGE) {   /* the device, and an arrow */
            const char *d = !strcmp(it[i].i.key, MENU_STICK) ? stick_name : pad_name;
            if (!strcmp(it[i].i.key, MENU_LAYER)) snprintf(t, sizeof t, "%s", it[i].i.label);
            else snprintf(t, sizeof t, "%s: %s", it[i].i.label, *d ? d : "not connected");
            char row[64]; snprintf(row, sizeof row, "%-*.*s \x10", w - 2, w - 2, t);
            put(LX + 2, y, on ? "\x10" : " ", C_TEXT, C_PANEL, 0);
            put(LX + 3, y, row, on ? C_SELECT : C_TEXT, on ? C_SELECTBACK : C_PANEL, on);
            continue;
        }
        text_of(&it[i].i, it[i].val, v, sizeof v);
        snprintf(q, sizeof q, "[%14.14s]", *v ? v : "-");
        snprintf(t, sizeof t, "%s%s", it[i].i.label, it[i].i.flags & MENU_RESTART ? "*" : "");
        note(i);
        if (it[i].note[0] && strlen(t) + strlen(it[i].note) + 3 <= (size_t)(w - 16)) { size_t e = strlen(t); snprintf(t + e, sizeof t - e, " (%s)", it[i].note); }
        if (on && waits) snprintf(q, sizeof q, "[%14s]", waits == MENU_KEY ? "press a key" : "move it");
        put(LX + 2, y, on ? "\x10" : changed(i) ? "\xFE" : " ", on ? C_TEXT : C_VALUE, C_PANEL, 0);
        char row[128]; snprintf(row, sizeof row, "%-*.*s", w - 16, w - 16, t);
        put(LX + 3, y, row, on ? C_SELECT : C_TEXT, on ? C_SELECTBACK : C_PANEL, on);
        put(LX + 3 + w - 16, y, q, on ? C_SELECT : C_VALUE, on ? C_SELECTBACK : C_PANEL, on);
        /* a colour of the menu shows itself */
        uint32_t col;
        if (!strncmp(it[i].i.key, "custom_", 7) && colour_read(it[i].val, &col))
            for (int yy = 3; yy < 13; yy++) for (int xx = 0; xx < 16; xx++)
                px[(y * 16 + yy) * MENU_W + (LX + w - 16) * 8 + xx - 0] = yy == 3 || yy == 12 || !xx || xx == 15 ? rgba(colour[theme][on ? C_SELECT : C_TEXT], 255) : rgba(col, 255);
    }
    if (!c) return;
    const int i = l[sel[place()]], hx = SPLIT + 2;
    put(hx, LY, it[i].i.label, C_HEAD, C_PANEL, 0);
    if (it[i].i.flags & MENU_KEY) {   /* what the choice stands for in the ini file, and how it works */
        snprintf(t, sizeof t, "Now: %.40s", it[i].val);
        int y = LY + 2 + wrap(t, 22, hx, LY + 2, C_VALUE);
        wrap(waits ? "Press the key that this button stands for, with Ctrl, Alt or Shift if you like."
                   : page == 2 ? "Press a button of the stick to go to its line." : "Press a button to go to its line (not A, B and the D-pad).", 22, hx, y + 1, C_TEXT);
    } else wrap(it[i].i.help ? it[i].i.help : "", 22, hx, LY + 2, C_TEXT);
    /* what the block means, as long as there is one; a note is in the line itself too, if there is room */
    int blocks = 0, room = strlen(it[i].i.label) + !!(it[i].i.flags & MENU_RESTART) + strlen(it[i].note) + 3 <= (size_t)(w - 16);
    for (int n = 0; n < c; n++) blocks |= changed(l[n]);
    if (blocks && (!it[i].note[0] || room)) { put(hx, LY + 12, "\xFE", C_VALUE, C_PANEL, 0); put(hx + 2, LY + 12, "= not the default", C_TEXT, C_PANEL, 0); }
    else if (it[i].note[0]) put(hx, LY + 12, it[i].note, C_VALUE, C_PANEL, 0);
    if (it[i].has_def) {
        char v[48]; text_of(&it[i].i, it[i].def, v, sizeof v);
        if (it[i].i.flags & MENU_BAR) snprintf(v, sizeof v, "%s", it[i].def);
        snprintf(t, sizeof t, "Default: %.13s", *v ? v : "-");
        put(hx, LY + 13, t, C_TEXT, C_PANEL, 0);
    }
    if (it[i].i.flags & MENU_RESTART) put(hx, LY + 14, "* after a restart", C_HEAD, C_PANEL, 0);
}

void menu_mouse(int x, int y, int click, int wheel) {
    int l[MAXI], c = list(l);
    if (waits) { if (click) waits = 0; return; }
    if (wheel) { go(sel[place()] - wheel); return; }
    if (!click) return;
    x /= 8; y /= 16;
    if (y == TY && page >= 0) { if (x < LX + 9) page = -1; return; }
    if (y == TY) {
        for (int i = 0; i < ntab; i++) if (x >= tab_x(i) && x < tab_x(i) + (int)strlen(tabs[i]) + 2) { tab = i; go(sel[i]); }
        return;
    }
    int n = top[place()] + y - LY;
    if (x <= LX || x >= SPLIT || y < LY || y >= LY + ROWS || n >= c) return;
    int again = n == sel[place()], value = x >= SPLIT - 17;
    go(n);
    /* on the value: a click takes the next one (a number: right half more, left half less), the right button the one before */
    if (it[l[n]].i.flags & MENU_PAGE) { enter(l[n]); return; }
    if (it[l[n]].i.flags & (MENU_KEY | MENU_AXIS)) {   /* on the value: wait for a key; the right button: the next choice */
        if (click == 2) change(l[n], 1); else if (value || again) enter(l[n]);
        return;
    }
    if (value || again) change(l[n], click == 2 || (value && !it[l[n]].i.choices && x < SPLIT - 9) ? -1 : 1);
}

const char *menu_check(void) {
    static char msg[160];
    char v[48], t[48];
    for (int i = 0; i < nit; i++) {
        const MenuItem *m = &it[i].i;
        const char *bad = NULL;
        if (strlen(m->label) > 22) bad = "label";
        else if (wrap(m->help ? m->help : "", 22, 0, -1, 0) > 10) bad = "help";
        else if (!m->choices && !(m->flags & MENU_PAGE) && (m->step <= 0 || m->max <= m->min)) bad = "range";
        for (int n = 0; !bad && choice(m, n, v, t, sizeof v); n++) if (strlen(t) > 14) bad = "choice";
        if (m->flags & MENU_PAGE) continue;
        if (!bad && !it[i].has_def) bad = "not in the ini file";
        if (!bad && m->choices && strncmp(m->key, "custom_", 7) && !(m->flags & MENU_KEY) && which(m, it[i].def) < 0) bad = "default is none of the choices";
        if (bad) { snprintf(msg, sizeof msg, "[%s] %s: %s", m->section, m->key, bad); return msg; }
    }
    tab_fit();
    if (tab_x(ntab) > RX) return "the tabs do not fit";
    return NULL;
}
