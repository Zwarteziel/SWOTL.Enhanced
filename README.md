<p align="center">
<img width=80% height=80% alt="swotl-p51d-komets" src="https://github.com/user-attachments/assets/1a297e1d-246c-48fd-a9ba-8b5aa44c0a98" />
</p>

# SWOTL Enhanced

Version 0.2.37

In 1991, Lucasfilm Games released their third WW2 air-combat game, called
**Secret Weapons of the Luftwaffe**. This enhanced version lets you play the
game on a modern Windows machine, with several (optional) QoL fixes and without the need to install DOSBox. 

You will need your own copy of the original files: The original `SWOTL.EXE` and its overlay files run inside a small PC emulation layer that covers the x86 CPU, DOS, BIOS, VGA, AdLib, joystick and mouse. SDL3 handles the window, scaling, sound and gamepads.

The enhanced version was tested with the original 1991 release and with the
later 1994 release included in Lucasarts Air Combat Classics, that included the P-38, P-80, He 162 and Do 335.

## Highlights 

_Graphics_
- **Display** Window or full screen, with the original 4:3 aspect ratio. Three scaling styles: *sharp*, *nearest* and *linear*.

- **High res mode** An experimental high-res mode renders the ground, roads, buildings and aircraft at up to 1280x800 instead of 320x200. Off by default (Ctrl+F4 or `hires=4`).

- **Detailed aircraft** In high res mode the aircraft, smoke and explosions are also drawn at the high resolution, with smooth edges and smooth movement. 

- **Time of day** Light follows the clock of the mission, with dawn, day, dusk and night. There's also a glow around sun and a haze towards the horizon. Only in the high-resolution view. Off by default (Ctrl+T or `time_of_day=1`).

- **Ground dots** Small dark dots on the ground grow and rush past as you get lower, to help judge your height when flying low. Only in the high-resolution view Off by default (Ctrl+D or `ground_dots=1`)

- **CRT shader** By default the picture looks like a 1990s VGA monitor, with the CRT shaders and colour emulation of DOSBox Staging 0.83

_Sound_
- **AdLib music and sound effects.** The game's original AdLib sounds are emulated with Nuked-OPL3.

_Controls_
- **Gamepad and flight sticks** Use modern controllers and more traditional joysticks, also through a USB gameport adapter.

- **Keyboard flying** By default the arrow keys drive a smooth virtual joystick while you fly. Reset with `keyboard_flight=classic`

_Settings menu_
- **Settings while you play** Ctrl+M opens a menu in the style of a DOS text screen with nearly all settings, each with a short explanation. The game waits while it is open. The tab Input has a page for the gamepad and one for a flight stick, with up to 32 buttons. Its colours are ice blue; amber, green, white or your own colours are there too.

_Gameplay_
- **Speed** The title bar shows the game's speed (`speed`): emulated time against real time. At 100% the game runs as fast as on a real PC.

- **Frame rate** The emulated CPU adapts to your PC. The flight model runs on the game's 237 Hz timer, so fps do not change how planes handle. The flight view is held at 60 frames per second (48 on a 144 Hz monitor), each exactly as long as the next on the game's timer, so that the picture moves evenly (`frame_rate`, `frame_pacing`; Ctrl+R). In a busy sky the emulated CPU runs up to one and a half times as fast as set, if your PC can manage it.

- **Smooth rudder** The original moves the rudder, and the nose with it, in ten steps per second. At a modern frame rate that shows as jerks, so the view now glides from one step to the next. The flight itself is the same.

- **Mouse** The mouse is captured when you click in the window.

- **Modified game copies** Some copies of SWOTL have a modified `NOTCAMP.OVL` that only works when the program is loaded at certain memory addresses. SWOTL Enhanced loads the game at an address where it works, so you get the *Choose a side* screen and clean menu text, just as in DOSBox. Unmodified copies are not affected.

## Installation

1. Copy `SWOTL-Enhanced.exe` into the folder that holds `SWOTL.EXE` and the
   `AC`, `CP`, `FE`, `FX` and `MIS` folders.
2. Start `SWOTL-Enhanced.exe`.

On first start the program writes `swotl-enhanced.ini` next to the exe. All
settings are in that file, each with a short explanation; most of them are also
in the settings menu (Ctrl+M). When you start a new
version for the first time, it rewrites the file in its own layout: your values
stay as they are, new settings are added, and every setting gets its current
explanation. The old file is kept as `swotl-enhanced.ini.bak`. Your own
comments in the file are not carried over.

## Keys added by SWOTL Enhanced

| Key | Action |
|---|---|
| Alt+Enter or F11 | Full screen on/off |
| Ctrl+M | Settings menu; the game waits (gamepad: press both sticks in) |
| Ctrl+F10 | Release or capture the mouse |
| F12 | Screenshot (`swotlNNNN.bmp`) |
| Ctrl+F11 / Ctrl+F12 | Lower / raise the CPU speed limit |
| Ctrl+F9 | Show speed, frame rate and CPU speed in the picture (they are always in the title bar) |
| Ctrl+R | Frame pacing on/off: evenly shown (48 on 144 Hz) or always 60 frames per second (saved in the ini file) |
| Ctrl+F6 | CRT shader on/off (saved in the ini file) |
| Ctrl+D | Ground dots on/off (saved; they show in the high-resolution 3D view) |
| Ctrl+T | Time of day on/off: the light follows the mission clock (saved; it shows in the high-resolution 3D view) |
| Ctrl+F4 | High-resolution 3D view on/off (experimental, saved in the ini file) |
| Diagnostic keys |
| Ctrl+F3 | Source view of the high-resolution 3D view on/off (diagnostic; see below) |
| Ctrl+F2 | Steady strip below the horizon on/off (diagnostic; the strip is always on otherwise; see below) |
| Ctrl+F7 / Ctrl+F8 | Make the gamepad stick less / more curved (saved in the ini file) |
| Ctrl+F5 | Start / stop a diagnostic recording (`swotl-rec-NNNN.avi` + `.log`, max 60 s; diagnostic) |

The diagnostic keys (Ctrl+F2, Ctrl+F3 and Ctrl+F5) are for testing and are off
by default: then these keys go to the game. Set `diagnostic_keys=1` in the
`[game]` section of the ini file to use them.

All other keys go to the game. See `SWOTL.DOC` for the game's own keys.

## Default gamepad layout

| Gamepad | Game |
|---|---|
| Left stick | Joystick (in menus: mouse pointer) |
| A | Fire button 1 (in menus: click) |
| B | Fire button 2 |
| X | Enter (drop bombs / rockets) |
| Y (hold) | Look back |
| Right stick | Look around (keypad views) |
| RT / LT | Throttle up / down |
| RB / LB | Rudder right / left (needs `advanced=1`) |
| D-pad | Flaps (up), gear (down), map (left), gun camera (right) |
| Start | Pause (Alt+P) |
| Back | Esc |

You can change every button in the settings menu (Ctrl+M, tab Input, Controller)
or in the `[gamepad]` section of the ini file.

**Rudder.** SWOTL has a rudder only with advanced flight controls: set
`advanced=1` in `[game]`. Without it the rudder keys (F5-F9) do nothing, and a
message in the window says so. LB and RB give full rudder while held and centre
it when released. For an **analog rudder on the triggers**, set `lt=RUDDER` and
`rt=RUDDER`, and move the throttle to the bumpers with `lb=MINUS` and `rb=PLUS`.
The game itself only knows partial and full rudder, so SWOTL Enhanced turns the
trigger into rudder key presses: a slight pull gives partial rudder, a further
pull switches between centre and full rudder ten times a second in the ratio of
the pull, and a full pull gives full rudder. In a P-51B over 6 seconds, a 15%
pull turns about 4 degrees, 50% about 35 and a full pull about 76.
Triggers can also take `KEY1/KEY2` (held like a button, e.g. `lt=F5/F9`).

**Stick response.** By default the left stick is linear, just like a joystick
from 1991. `stick_curve` (1.0 to 3.0) bends the response: small movements
around the centre give finer control, and full stick still gives full
deflection. Try 1.5 to 2.0. `stick_range` (0.3 to 1.0) limits the maximum
deflection. Ctrl+F7 / Ctrl+F8 change the curve in steps of 0.25 while you fly.

**Diagnostic recording.** With `diagnostic_keys=1`, Ctrl+F5 records the game picture (320x200, 30 fps,
uncompressed AVI) to `swotl-rec-NNNN.avi` in the game folder. The top-left
corner of the picture shows the input state. A `.log` file next to it lists, for
each frame, the timing (speed, fps, CPU speed), the keys and the stick values
sent to the game. A recording of 20 seconds is about 115 MB.

## Flight sticks

A joystick that is not a gamepad, such as a CH Flightstick Pro or a Thrustmaster
stick (USB, or an old gameport stick through a USB gameport adapter), works as
the game's joystick, next to a gamepad if you have one. Connect it before you
start SWOTL Enhanced, so that the game is started with its joystick on.

| Flight stick | Game |
|---|---|
| Stick | Joystick (in menus: mouse pointer) |
| Button 1 (trigger) | Fire button 1 (in menus: click) |
| Button 2 | Fire button 2 |
| Button 3 | Enter (drop bombs / rockets) |
| Button 4 (hold) | Look back |
| Hat switch | Look around (keypad views) |
| Throttle lever or wheel | Throttle |

**Calibration.** The joystick is calibrated automatically; you do not need
Alt+C. The game's own calibration (Alt+C) still works.

**Which stick.** Some devices that are no flight stick at all (RGB lighting
controllers, virtual devices) also present themselves as a joystick. The stick
you move first, or whose button you press first, is the one that is used. The
window then shows its name and how many axes, buttons and hats it has.
`device=` in `[joystick]` picks a stick by part of its name, and `device=none`
turns this off.

**Throttle.** The game only has throttle keys (+ and -, 32 steps from idle to
full). SWOTL Enhanced reads the game's throttle and presses + or - until it
matches the lever, so lever and game never run apart. At the start of a flight
the game's own throttle stays as it is until you move the lever, and the
throttle keys keep working. If the throttle works the wrong way round, set
`throttle_invert=1`; if your stick has no throttle, or it is on another axis,
change `axis_throttle`.

The `[joystick]` section of the ini file sets the axes (`axis_x`, `axis_y`,
`axis_throttle`, `axis_rudder` for pedals or a twist grip), the dead zone, the
hat (`hat_views`) and the buttons (`button1` to `button32`, the same values as
the gamepad buttons). They are also in the settings menu (tab Input, Joystick). `stick_curve` and `stick_range` apply to the flight stick
too.

## CRT shader

SWOTL Enhanced uses the CRT shaders of DOSBox Staging 0.83.0 and chooses
between them in the same way as its `shader = crt-auto` setting does for VGA
games. A real VGA monitor drew every line of the 320x200 picture twice
(double scanning), so a convincing scanline effect needs at least two to three
screen pixels per line. The variant therefore depends on the height of the
picture:

| Height available for the picture | Variant |
|---|---|
| 1600 pixels and more (4K screens) | `crt-hyllian`, VGA 4K preset |
| 1200 to 1599 pixels (1440p screens) | `crt-hyllian`, VGA 1440p preset |
| 800 to 1199 pixels (1080p screens) | `vga-1080p-fake-double-scan` |
| less than 800 pixels | no CRT effect, plain `scale` |

As in DOSBox Staging, the picture is scaled in whole or half steps where that
gives cleaner scanlines, and the colours are adjusted to those of a VGA
monitor (P22 phosphors, 7800 K white point). When the window changes size, the
variant can change; a short message shows the new one. `shader=crt-1080p`,
`crt-1440p` or `crt-4k` forces one variant. `shader=none` switches the effect
off. Ctrl+F6 switches between `crt-auto` and `none`.

**With the high-resolution 3D view.** The CRT shader also works with the
high-resolution view (Ctrl+F4); `shader` and Ctrl+F6 decide, as always. A VGA
monitor shows the game's 320x200 mode as 400 lines, so the high-resolution
picture goes through the shader as 400 lines as well, with the full
horizontal detail: two lines of the 1280x800 picture become one line on the
simulated monitor. That is still twice the vertical detail of the game, and it
keeps room for the scanlines. The 1080p variant then draws the 400 lines
directly instead of faking the double scan, so on a 1080p screen the
scanlines look a little different in flight than in the menus. Without the
shader you see all 800 lines.

The shaders need OpenGL 3.3, which every PC graphics card from the last 15
years supports. If OpenGL does not work, the program falls back to its normal
renderer without the effect, and writes the reason to
`swotl-enhanced-gl.log`. `renderer=sdl` always uses the normal renderer.

## High-resolution 3D view (experimental)

With `hires=4` (or Ctrl+F4) the 3D view from the cockpit is drawn at 1280x800
instead of 320x200. The ground, rivers, villages, roads, buildings, aircraft, smoke and
explosions are drawn at that resolution; the cockpit stays as the game draws
it, scaled up. `hires=2` and `hires=3` give 640x400 and 960x600.

How it works: the game still draws its own picture at 320x200. SWOTL Enhanced
watches the routines that draw the ground polygons, roads and buildings, and
draws the same shapes again at the higher resolution. Each corner point is
computed a second time, with more precision, by running the game's own
projection routine again on the side with a 64 times larger focal length.
Anything it does not recognise is taken from the game's own picture.

In a bank the game draws the ground on rows that it shifts to follow the
horizon, with slopes in steps of 0.35 degrees and from a horizon rounded to
whole pixels. The horizon and all of the ground jumped up and down by a pixel
or two from frame to frame. In the high-resolution view the horizon is worked
out from the game's camera (including that it sinks a little with the height),
and the ground is laid along that line, so both turn smoothly.

The aircraft are not shapes but pictures: 51 views of each, which the game
picks by angle and scales by distance. SWOTL Enhanced draws the same view
again from the large set of pictures, also far away, where the game uses its
small set. The place and the size are worked out precisely, so that an
aircraft no longer moves and grows in steps of whole pixels, and the edges are
smoothed by enlarging the picture four times with the EPX method, which keeps
the colours of the camouflage.

**Source view (Ctrl+F3, needs `diagnostic_keys=1`).** For finding the cause of flicker. Every pixel of the
high-resolution view gets half the colour of where it comes from:

| Colour | Source |
|---|---|
| none | the game's own pixel, scaled up |
| magenta | background under a redrawn shape, filled from a neighbouring game pixel |
| cyan | bare ground, computed at the high resolution |
| yellow | sky along the horizon |
| blue | redrawn ground shape (field, river, village area) |
| red | redrawn object (house, building, small far shape) |
| orange | redrawn line (road) |
| green | redrawn picture (aircraft, smoke, explosion, parachute) |
| white | kept from the game's picture (tracers, anything not recognised) |

**Steady strip below the horizon (Ctrl+F2, needs `diagnostic_keys=1`).** Just below its horizon the game
itself changes its mind from frame to frame: a far field has a thin point one
frame and not the next, a short road is drawn in one frame and not in the next.
In a strip of 8 game pixels below the horizon, a pixel of the high-resolution
view only changes when the change is still there in the next frame. Aircraft,
explosions, smoke and pixels taken from the game's own picture are not held
back. That takes away most of this flicker; the price is that the strip runs
one frame behind when something new appears in it. On by default, not saved.

Limits of this first version:
- For the release of August 1991 and the later one in LucasArts Air Combat
  Classics. With any other release the setting has no effect and a message says
  so.
- All views from the cockpit (forward, side, shoulder, rear and up), and in
  the B-17 also the gunner and bombardier positions. The aircraft's own wing
  in the side views and the frames of the turrets are pixel art and stay as
  they are. A view with only sky in it stays in high resolution too, so the
  picture does not switch back and forth when a view or turret turns away
  from the ground. The map and the menus are shown as before.
- With ground detail off (Alt+G in the game) the plain ground and the horizon
  stay at the original resolution.
- The redrawn view shows a game frame once the game has copied it to the
  screen completely, so that it never mixes old and new pixels.
- It costs about 10% more CPU time for the emulation.

## Settings (`swotl-enhanced.ini`)

- `mips`: the emulated CPU speed (in a busy sky up to 1.5 times as much, to
  hold the frame rate). The default is 60 (40 up to v0.2.25; an
  ini file with 40 is updated once, any other value is kept), enough for 60 frames per second at
  `detail=5`. About 20 is a fast 486. More speed gives a smoother 3D view.
- `frame_rate`: frames per second in the flight view, 60 by default. It does not
  change the speed of the game, only how evenly the picture moves. The game
  counts time in ticks of its own 237 Hz timer; with `frame_pacing=on`
  (default) the rate is fitted to the monitor and to that timer, which then
  runs about 1% faster, so that every frame lasts exactly the same number of
  ticks: 60 on a 60 or 120 Hz monitor (4 ticks), 48 on 144 Hz (5 ticks; 72
  would be 3, 3 and 4 ticks by turns, and the fields would tremble). When the
  game cannot draw that many (a busy sky at the CPU speed set), it gets a lower
  rate until it can again; a higher `mips` helps. `frame_rate=0`: as many as the CPU allows.
- `frame_pacing`: `on` (default) as above. `off` keeps 60 where it does not fit
  the monitor, such as 144 Hz: more frames, each still exactly 4 ticks of the
  game's timer, but on the screen for 2 and 3 refreshes by turns. No difference
  on 60 and 120 Hz. Ctrl+R switches it.
- `detail`: ground detail, 1 to 5.
- `advanced`: advanced flight controls (rudder).
- `ems`: `1` (default) or `0`. Expanded memory for the game. Without it the
  game only has room for its small pictures of the aircraft and enlarges them
  up to twice, and reads the cockpit views from disk.
- `hires_aircraft`: aircraft, smoke, explosions and parachutes in the
  high-resolution view. `2` (default): drawn at the high resolution, with
  smooth edges. `1`: the same with the original square pixels. `0`: as the
  game draws them.
- `time_of_day`: `0` (default) or `1`. With `1` the light in the high-resolution
  view follows the clock of the mission. The game's sun rises at 6:00 and sets
  at 21:00; from 10:00 to 17:00 it is plain day. The missions that come with
  the game start between 8:00 and 17:00; for dawn and dusk set the time in the
  Mission Builder. Ctrl+T switches it. The ground dots are then softer and fade
  into the haze.
- `joystick`: `auto`, `on` or `off`. With `auto`, the game's joystick is on
  when a gamepad or joystick is connected or `keyboard_flight=stick`. With `off`, the arrow
  keys always work as classic keys.
- `sound`: `1`/`adlib`, `sb`, `speaker` or `0` (off). SWOTL only uses the FM
  (AdLib) part of a Sound Blaster: with the SB setting it writes to the same
  OPL2 ports and uses no digital sound, so both sound exactly the same. With
  `speaker` the game uses the PC speaker: sound effects, no music. The
  `speaker` setting then chooses how they sound: `pc` (the PC speaker), `adlib`
  (a softer FM tone) or `tandy` (the Tandy 1000 sound chip).
- `volume`
- `shader`: `crt-auto` (default), `crt-1080p`, `crt-1440p`, `crt-4k` or `none`.
- `renderer`: `opengl` (default, needed for the shader) or `sdl`.
- `hires`: experimental high-resolution 3D view: `0` (off, default), `2`, `3`
  or `4`. See above.
- `scale`, `aspect`, `integer`, `fullscreen`, `width`, `height`. `scale` and
  `integer` apply when no CRT shader is active.
- `mouse_speed`
- `keyboard_flight`: `stick` (default) or `classic`. See *Keyboard flying* above.
  `keyboard_stick_ramp` and `keyboard_stick_return` set the seconds to full
  deflection and back to the centre.
- `key_repeat_rate`, `key_repeat_delay`: the key repeat while a key is held.
  The defaults are 30 per second and 250 ms.
- `show_fps`
- `diagnostic_keys`: `0` (default) or `1`. Turns on the diagnostic keys
  Ctrl+F2, Ctrl+F3 and Ctrl+F5.

## Building from source

The Windows build is cross-compiled on Linux with mingw-w64 and a static SDL3
3.4 (see `build.sh`). The emulation layer is in `core/` (a git subtree of
[ZWZ.DOS.Enhanced.Core](https://github.com/Zwarteziel/ZWZ.DOS.Enhanced.Core), the core shared by the Enhanced projects).
SWOTL's own parts are `src/game.c` (the game profile: command line, settings,
the game's frame routine and throttle), `src/hires.c` (the high-resolution
3D view), `src/hires_sse41.c` (the same for processors with SSE4.1), `src/light.c` (the time of day)
and `src/menu.c` (its settings in the settings menu). `core/tools/headless.c` runs the game without a window from a script
with key presses, mouse clicks and screenshots, for tests; the environment
variable `LWAC_CLOCK` (seconds since 1970) starts the game's clock at a fixed
time, so that test runs repeat exactly.

## Licences

- SWOTL Enhanced source code: GPL-3.0-or-later, (c) 2026 Zwarteziel. See
  `LICENSE`.
- Nuked-OPL3 (`core/third_party/opl3.c`, `opl3.h`): LGPL-2.1-or-later, (c) Nuke.YKT.
  See `core/third_party/LICENSE.Nuked-OPL3`.
- CRT shaders and image adjustments (`core/third_party/dosbox-staging-shaders`): MIT,
  (c) The DOSBox Staging Team, Hyllian, Tyrells and others. See the README in
  that folder.
- SDL3 (linked statically in the Windows build): zlib licence.
- Characters of the settings menu and the DOS text screen (`core/pc/text_fonts.inc`): from the Ultimate Oldschool PC Font Pack
  by VileR (https://int10h.org/oldschool-pc-fonts/), CC BY-SA 4.0, changed from outlines to bits.
  See `core/third_party/LICENSE.oldschool-pc-fonts`.
- 8x8 BIOS font (`core/pc/font8x8.inc`): derived from font8x8 by Daniel Hepper
  (public domain).
- Secret Weapons of the Luftwaffe is (c) Lucasfilm Games / LucasArts. No game
  files are included.
