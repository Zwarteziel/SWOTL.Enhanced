/* SWOTL Enhanced - its own settings in the settings menu (Ctrl+M;
 * core/host/menu.h). The settings of the core are in the core; the values and
 * their defaults come from ini_read and ini_write in game.c. To add a
 * setting: a line in ini_write and ini_read, and one here. GPL-3.0-or-later. */
#include "swotl_menu.h"

const MenuItem swotl_menu[] = {
    /* ---- Graphics */
    {"Graphics", "game", "hires_aircraft", "Aircraft and smoke", "0=original|1=sharp|2=smooth edges", .after = "hires", .help =
        "How the high-resolution 3D view draws aircraft, smoke and explosions. original = as the game draws them."},
    {"Graphics", "game", "time_of_day", "Time of day", "0=original|1=mission clock", .after = "hires_aircraft", .help =
        "The light follows the clock of the mission, with dawn, dusk, night and haze. Only in the high-resolution 3D view. Ctrl+T switches it."},
    {"Graphics", "game", "detail", "Ground detail", "1=1 (least)|2=2|3=3|4=4|5=5 (most)", .flags = MENU_RESTART, .after = "time_of_day", .help =
        "How much there is to see on the ground. In flight Alt+G switches the ground off and on."},
    {"Graphics", "game", "frame_rate", "Frame rate", NULL, 0, 200, 1, " fps", .help =
        "Frames per second in flight. The speed of the game stays the same. 0 = as many as the CPU speed allows."},
    {"Graphics", "game", "frame_pacing", "Fit to the monitor", "off=off|on=on", .help =
        "Every frame stays on the screen equally long: 60 a second, or 48 on a 144 Hz monitor. Ctrl+R switches it."},

    /* ---- Gameplay */
    {"Gameplay", "game", "advanced", "Flight controls", "0=standard|1=advanced", .flags = MENU_RESTART, .help =
        "advanced = with a rudder, and with damage when you fly too fast. Alt+X switches it during a flight."},

    /* ---- System */
    {"System", "game", "mips", "CPU speed", NULL, 5, 200, 5, " MIPS", .help =
        "60 is enough for 60 frames per second. Higher gives a smoother 3D view, not a faster game. Ctrl+F11 and Ctrl+F12 change it."},
    {"System", "game", "ems", "Expanded memory", MENU_ONOFF, .flags = MENU_RESTART, .help =
        "Room for the large pictures of the aircraft, with twice the detail close by. off = as on a PC with 640 KB."},
    {0}
};

/* the colours of "custom" in this game: the grey of a German cockpit, with the
 * yellow and the red of its markings; the player can change them in the menu */
const char swotl_menu_custom[] =
    "window=#15191b window_line=#8d9a8c title=#ffd84a title_back=#15191b panel=#15191b line=#8d9a8c tab=#a9b5a6 "
    "tab_on=#ffffff tab_back=#a3211c text=#c3cdbf value=#ffffff select=#15191b select_back=#e6b422 head=#ffd84a";

/* what a button can do: the keys of the game */
const char swotl_menu_actions[] =
    "joy1=Fire|joy2=Second guns|ENTER=Drop bombs|W=Arm bombs|R=Arm rockets|PLUS=Throttle up|MINUS=Throttle down|"
    "F5/F9=Rudder left|F8/F9=Rudder right|F=Flaps|L=Landing gear|A=Autopilot|T=Fuel tank|D=Drop tanks|"
    "KP2/KP8=Back, held|KP4/KP8=Left, held|KP6/KP8=Right, held|KP5/KP8=Up, held|S=Scan view|"
    "G=To a gunner|B=To bombardier|P=To the pilot|"
    "M=Map|C=Gun camera|V=Film room|ALT+T=Faster time|ALT+W=Where am I|ALT+P=Pause|J=Bail out|Q=End mission|ESC=Esc|none=nothing";
