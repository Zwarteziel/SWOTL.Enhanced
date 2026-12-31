# ZWZ.DOS.Enhanced.Core

The shared core of my *Enhanced* projects, which run MS-DOS games on modern Windows from the original game files, with an SDL3 frontend, CRT shaders and modern controllers.

This repository is not a program by itself. Each game repository contains a copy of it in its `core/` folder (as a git subtree), plus its own game profile and game code.

| Game | Project | Status |
|---|---|---|
| Battlehawks 1942 (1988) | [BH1942.Enhanced](https://github.com/Zwarteziel/BH1942.Enhanced) | uses the core |
| Their Finest Hour: The Battle of Britain (1989) | [TFH-BOB.Enhanced](https://github.com/Zwarteziel/TFH-BOB.Enhanced) | uses the core |
| Secret Weapons of the Luftwaffe (1991) | [SWOTL.Enhanced](https://github.com/Zwarteziel/SWOTL.Enhanced) | uses the core |
| Blade Warrior (1991) | [BladeWarrior.Enhanced](https://github.com/Zwarteziel/BladeWarrior.Enhanced) | uses the core |
| Shadow Sorcerer (1991) | [ShadowSorcerer.Enhanced](https://github.com/Zwarteziel/ShadowSorcerer.Enhanced) | planned |
| BloodNet (1993) | BloodNet.Enhanced | planned |

The core grew out of the [Lucasfilm WW2 Air Combat core](https://github.com/Zwarteziel/Lucasfilm-WW2AirCombat.Core), whose history it keeps.

## What is in the core

- `host/`: everything on the side of the modern PC.
  - `frontend.c`: SDL3 frontend: window and full screen, scaling, gamepad and flight stick, keyboard as a virtual stick, ini file, diagnostic recording. Sound: one audio device with a stream for the emulated PC and, where the game has one, a stream for the game's own sound source (`GameInfo.audio`), which SDL's audio thread fills itself, so a busy moment in the main thread cannot interrupt it. Frame pacing: with `frame_pacing=on` the frame rate is fitted to the monitor (the nearest rate that divides its refresh rate) and the emulation advances in whole monitor frames. `frame_pacing=off` in games with `fps_by_clock` (Ctrl+R switches it) keeps `frame_rate` where it does not fit the monitor, with every frame the same number of timer ticks.
  - `crt_gl.c`: OpenGL presentation with the CRT shaders of DOSBox Staging 0.83, for a VGA monitor (double scan) and an EGA monitor (single scan, EGA colours).
  - `recorder.c`: diagnostic AVI recording.
  - `config.h`: the settings from the ini file.
  - `menu.c`: the settings menu (Ctrl+M, or both sticks of a gamepad pressed in): a DOS text screen over the held game, with the settings of the ini file on tabs. See "The settings menu".
- `pc/`: the emulated PC.
  - `cpu.h`: the processor for the rest of the core, one interface for two interpreters. A game chooses one when it is built (see "Building a game"); code outside the interpreters reads and writes registers with `CPU_W`, `CPU_BL` and `CPU_BH`, which work with both.
  - `cpu86.c`: 8086/80186/80286 real-mode interpreter. `GameInfo.cpu_model` chooses `CPU_286` (the default) or `CPU_8086`, the 8088/8086 of an XT: no 186/286 instructions (their opcodes do what they do on an 8086), 0Fh is POP CS, PUSH SP pushes the new SP, PUSHF sets flag bits 12-15, shift counts are not masked, a divide error returns after the instruction, AAA/AAS adjust AL and AH separately, and the undocumented SETMO. As a 286 it raises #UD for invalid forms.
  - `cpu386.c`: 80386 real-mode interpreter (from BloodNet and Shadow Sorcerer Enhanced): 32-bit registers and operands (66h, 67h), FS/GS, the 0Fh instructions of the 386, a small x87 subset.
  - `machine.c`: timing per instruction, PIC, PIT, keyboard with typematic repeat, CGA (mode 4/5), EGA and VGA (planar and mode 13h), OPL2 (Nuked-OPL3), joystick port, mouse. When a game switches them on: the OPL3's second bank, an MPU-401 (UART mode and the "want to send data" of intelligent mode; commands keep being acknowledged in UART mode, as BloodNet's drivers wait for that), the DMA controller and a Sound Blaster Pro (DSP 3.02, 8-bit DMA), from BloodNet and Shadow Sorcerer Enhanced. All sound is made in step with the emulation: the MIDI synthesizer, the Sound Blaster and the game's own sound a block at a time, the OPL and the speaker a frame at a time. The vertical retrace can run at a game's frame rate (`GameInfo.frame_by_retrace`), with the CPU sleeping through the wait.
  - `hle.c`: BIOS and DOS services implemented on the host; all time the program sees comes from one emulated clock (its local time worked out once per emulated second). DOS 5 with drive C: (the game folder, optionally with an overlay folder on top that takes every write, as GOG's cloud saves), EXEC (programs that start other programs, nested, with their own memory, files and exit codes), resident programs, the default FCBs, extended open (6Ch) and truename (60h); the mouse driver with event handlers (INT 33h/0Ch and 14h); MSCDEX for a CD image as drive D: (DOS drives, EXEC and MSCDEX from Shadow Sorcerer and BloodNet Enhanced).
  - `text_fonts.inc`: the characters of the DOS text screens (code page 437) of a VGA (9 x 16, a picture of 720 x 400), EGA (8 x 14, 640 x 350) and CGA card (8 x 8, 640 x 200), made by `tools/make_text_fonts.py`. Which one follows from the monitor of the game; `GameInfo.text_lines` (16, 14 or 8) chooses another.
  - `ems.c`: expanded memory (LIM EMS 4.0, 8 MB, page frame at E000h), from BloodNet Enhanced.
  - `sprites.c`: the scaled and turned pictures (aircraft, smoke, explosions) of the Lucasfilm flight simulators at a higher resolution: reads the PAC picture format, enlarges four times with EPX/Scale2x and draws at any size, angle and place (`sprites_get`, `sprites_draw`, `sprites_draw_map`; global `hires_aircraft`, the games' ini setting: 0 = off, 1 = without the smoothing, 2 = with). The game's profile says which picture goes where. `sprites_draw_rows` draws a band of the rows, so that several threads can share a large picture. From SWOTL Enhanced.
  - `worker.c`: a thread beside that of the emulation, for work a profile can do ahead, such as the next high-resolution view (`worker_start`, `worker_done`, `worker_wait`). From SWOTL Enhanced.
  - `dots.c`: ground dots, an addition to the 3D games (off unless the ini says `ground_dots=1`): points fixed on the ground on a grid, smaller and thinned out with the distance, fading out towards their range and with the height (ini `ground_dots_randomize=1` scatters them around the grid, `ground_dots_sea=0` keeps them off water), drawn darker over the pixels a mask allows. The game's profile says where the camera is and projects the points; this file chooses and draws them (`dots_ground`, `dots_disc`). From BOB Enhanced.
  - `iso9660.c`: read-only CD images: `.iso`, raw images (`.bin`, GOG's `.gog`) and cue sheets (`.cue`, GOG's `.bdn`), from BloodNet Enhanced.
- `sound/`: the sound engines.
  - `midi.c`: where the MIDI of the MPU-401 goes: Munt (MT-32 / CM-32L), Nuked-SC55 (Sound Canvas, SC-55 and SC-55mk2 firmware; band-limited to the real unit's 16 kHz with a windowed-sinc resampler, then its analog output filter, a first-order low-pass at 11 kHz as in DOSBox Staging, `synth_set_sc55_filter`, and without the emulation's DC offset; the firmware's two-second boot runs at `synth_open`, so the first notes are on time), a real MIDI port (Windows), or a synthesizer of the game's own. From BloodNet Enhanced.
  - `oplmus.c`: an OPL3 music player for MIDI files or live MIDI, with an instrument set of its own after the MT-32's program numbers (from Shadow Sorcerer Enhanced); a game can replace instruments, and it can stand in for an MT-32 as a synthesizer.
  - `roms.c`: finds the synths' ROM files by their content, whatever the files and folders are called: the MT-32 / CM-32L ROMs as Munt identifies them (SHA-1), the Sound Canvas ROMs (SC-55 v1.00-v2.00, SC-55mk2 v1.01) by SHA-256 (the hashes of jcmoyer's Nuked-SC55). `roms_find` searches a game's folders (the usual folder names first, then two levels deep; only files of the ROMs' sizes are read, and on Windows no online-only OneDrive files); `synth_open` takes any folder with a set in it.
  - `mod.c`: tracker modules with libxmp (MOD, OctaMED ...), for music of a game's other versions.
  - `pcm.c`: recorded sound, Ogg Vorbis files decoded with stb_vorbis.
  - `stream.c`: recorded music streamed from MP3 files (dr_mp3) while it plays, repeated at a song's length (refined to where the recording matches its start), for recordings of a game's other versions.
- `game.h`: the game profile (see below).
- `core.sh`: the core's source files and include paths, for a game's `build.sh`.
- `tools/headless.c`: test runner without a window (scripted input, screenshots, sound).
- `tools/unexepack.py`, `tools/unlzexe.py`: unpack EXEPACK and LZEXE programs for analysis.
- `tests/`: processor tests against the SingleStepTests suites (see below), regression tests per game (`tests/regress`), and a test of the DOS layer (`tests/dos`, see below).

Munt, Nuked-SC55, libxmp, Ogg and MP3 are built in only for the games that ask for them (see "Building a game"); the others get none of it.

## The game profile

A game repository defines one `GameInfo` called `GAME` (see `game.h`): the name, the game's program, its command line, the game-specific lines of the ini file, keys typed at start-up (for example the answer to a graphics menu), whether the game looks best on an EGA or a VGA monitor, and optional hooks into the machine. A game repository also has `src/version.h` (`APP_VERSION`, `APP_VERSION_NUM`).

Besides the hooks of the 3D games (frame routine, high-resolution view, throttle, ground dots: `dots_help`, `Machine.ground_dots`, `dots_random` and `dots_no_sea`, headless script commands `dots 1`, `dotsrandom 1`, `dotsnosea 1`; with `dots_spacing` set to the usual distance in feet, the ini file gets a line `ground_dots_spacing`, 80 to 2000, the profile finds the player's choice in `Machine.dots_spacing`, script command `dotsspacing 200`) a profile can use: address hooks (`addr_hook`, called before an instruction at a given address), a sound tick per millisecond and OPL access (`audio_tick`, `machine_opl_write`), traps (`trap`: the profile writes `F1 E0` to `F1 EF` over an instruction of the game and does its work itself, which costs nothing elsewhere), its own way of playing the PC speaker on the AdLib (`speaker_to_opl`), events after DOS/BIOS calls and file access (`int_event`, `file_event`), and a sound source in the audio thread (`audio`).

For the DOS set-up a profile has `dos_setup`, which runs before the game's program is loaded and can call `machine_mount_cd` (a CD image as a drive, with MSCDEX), `machine_set_overlay` (a folder over drive C: that takes every write) and `machine_enable_ems` (expanded memory; without it there is no EMS manager). `mcb_first` and `env_paras` set where the program lands in memory (the defaults are those of the Lucasfilm games, whose overlays depend on it), `blaster` the BLASTER variable, and `mouse_cb_regs` can change the registers the game's mouse event handler gets.

Sound hardware is switched on in `dos_setup` too: `machine_enable_opl3`, `machine_enable_mpu`, `machine_enable_sb` (port, IRQ, DMA), and `machine_set_synth` says where the MIDI goes (a synthesizer from `sound/midi.h`, or `oplmus_open_synth`). A game's own sound is mixed in with `audio_mix` (a block of frames, e.g. music of another version) and `audio_frame` (each frame, e.g. samples).

For a game whose menus have no pointer of their own, `mouse_menu` and `mouse_at` let the system's pointer point at them: while `mouse_menu` returns 1 the pointer is free and visible, and its place in the picture and its buttons go to `mouse_at` instead of to the game.

The profile also sees what the game does: `program_loaded` (each program as it is loaded, with its load segment, to put address hooks into it), `file_event` (files opened, read, written and closed: `FILE_CLOSED` gives the bytes read and written in all, e.g. to keep a file beside a savegame), `midi_filter` (each MIDI message, which it may change or leave out) and `tick` (in the run loop, before each slice). `key_filter` and `buttons_filter` see the keys and mouse buttons before the game does (for screens of the profile's own, such as a journal). `mouse_screen` makes the mouse's motion counters follow the 320x200 screen (BloodNet's and Shadow Sorcerer's mouse code), `io_read_us` / `io_write_us` give I/O the time it takes on the ISA bus (sound drivers that wait for the AdLib by reading its status port need it), and `scan_display` shows the picture as a monitor does: the page shown is taken at the vertical retrace and the lines are read as the beam passes them (`display_band` after each band, `render_over` to draw panels over the finished picture).

Games that move by the clock (`fps_by_clock`) show their frames at even refreshes of the monitor, whatever the work each took (`machine_set_show_lock`), and get up to 1.5 times the CPU speed of the ini file in busy scenes when the PC can manage it (`machine_set_speed`). `Machine.hires_keep` tells the high-resolution view that its picture is kept between two calls, so that only what changed needs to be drawn. A build with `-DCORE_DIAG_TIMING` writes `timing-summary.log`: where the time of each refresh goes, every ten seconds of flight.

The rule: a game never changes anything in `core/`. When a game needs something the core does not offer, the core gets a new hook, for all games.

## The settings menu

The menu (`host/menu.c`, `host/menu.h`) is there for every game that uses the core. The settings that the core carries out itself, such as the shader, the volume and the dead zone, are listed in `host/menu.c`. A game lists its own in its own repository, in a table named in `GameInfo.menu`, one `MenuItem` per setting: tab, section and key of the ini file, name, choices or range, and a short explanation.

```
const MenuItem kots_menu[] = {
    {"Gameplay", "game", "engine_damage", "Engine damage", MENU_ONOFF, .help = "A hit can damage an engine."},
    {"Gameplay", "game", "gyro_strength", "Gyroscope strength", NULL, 0, 300, 10, "%", .help = "100 is normal."},
    {0}
};
```

- The values and defaults are not in the table. They come from what `ini_write` writes, and a new value goes to `ini_read`, as from the ini file. It is carried out at once and saved when the menu closes. Settings that only work after a restart have `MENU_RESTART`.
- `GameInfo.menu_changed` is called after a change, for a game that has more to do than read the value.
- The page Controller and the page Joystick, behind the tab Input, set the buttons and axes. `GameInfo.menu_actions` names what a button can do in the game (`"O=Engine on/off|joy1=Fire"`), so that the player sees that and not the key.
- `GameInfo.menu_note` can add a few words to a setting, such as `ROM: found`.
- A tab with a new name becomes a tab of the game's own, between Gameplay and System.
- The items of a game come after those of the core on the same tab; `.after = "hires"` puts one directly under the line with that key.
- A small block before a line means that its value is not the default, `*` after it that a change works after a restart; the panel on the right says so.
- An item with the section and key of one of the core's takes its place; with `MENU_HIDE` it only leaves that one out.
- Colours: amber (the default), green, white, ice and custom. `GameInfo.menu_theme` chooses another default, `GameInfo.menu_custom` sets the game's own custom colours. The player changes them in the menu or in `[menu]` of the ini file.
- With the environment variable `LWAC_MENU_CHECK` set, the program says at the start which text does not fit or which key is not in the ini file. `tests/menu.c` tries the menu with random keys and clicks.

## Building a game

A game's `build.sh` sources `core.sh` and uses what it defines. A game that needs the 80386 sets `CORE_CPU=386` before that:

```
C=core
CORE_CPU=386   # only for the 386; without it the 8086/286
. $C/core.sh
$CC ... $CORE_INC -Isrc -o build/win/Game-Enhanced.exe $CORE_SRC src/game.c ...
cc ... $CORE_INC -Isrc -o build/headless $CORE_HEADLESS_SRC src/game.c -lm
```

Sound engines are chosen the same way, with `CORE_SOUND` (any of `mt32 sc55 mod ogg mp3`). Munt and libxmp are static libraries (`MT32=`, `XMP=`: their install folders, built with CMake as static libraries); Nuked-SC55 is C++ in `third_party/`, so the game builds those files first and links with the C++ compiler:

```
CORE_SOUND="mt32 sc55 mod ogg"; MT32=/opt/mt32emu-win; XMP=/opt/xmp-win
. $C/core.sh
core_cxx_objs x86_64-w64-mingw32-g++ build/win/cxx    # sets CORE_CXX_OBJ
for f in $CORE_SRC src/game.c; do $CC ... $CORE_INC -Isrc -c $f ...; done
x86_64-w64-mingw32-g++ -o build/win/Game-Enhanced.exe *.o $CORE_CXX_OBJ $CORE_LIBS ... -static
```

## Processor tests

`tests/sst_convert.py` turns the [SingleStepTests](https://github.com/SingleStepTests) suites into plain text and `tests/sst_run.c` runs them (see the comments at the top of both; the 286 and 386 suites are read with `moo2json.py` of [dbalsom/moo](https://github.com/dbalsom/moo)). Results with 300 tests per opcode (200 for the 386), 13 December 2026:

| Suite | Interpreter | Passed |
|---|---|---|
| 8088 v2, with the 186/286 aliases | `cpu86.c`, model 8086 | 93,288 of 93,300 |
| 80286 v1, real mode | `cpu86.c`, model 286 | 95,296 of 95,308 |
| 80386 v1, real mode (386EX) | `cpu386.c` | 168,683 of 170,283 |

Left out: the coprocessor, HLT, interrupts, faults on words over the end of a segment (the core wraps there, like an 8086), and for the 386 the invalid forms and LOCK where it is not allowed (#UD). The flags Intel documents as undefined are not compared. What remains: on the 8088, IDIV with a REP prefix and the flags of AAM 0; on the 286, DAA/DAS in a few cases; on the 386, cases that are undefined or that real-mode programs do not use (shift counts beyond the operand, SHLD/SHRD counts beyond 16, the upper half of ESP after POPAD and of EBP after a 32-bit ENTER with levels, 32-bit offsets beyond 64 KB).

## DOS test

`tests/dos/run.sh` builds a small DOS program (`dostest.asm`, with `child.asm`; needs nasm and xorriso) and runs it on the 8086, 286 and 386 models with EMS, a CD image and an overlay folder switched on, and on the 286 with none of them. It checks the current drive, EXEC with a command tail and an exit code, EMS allocation and mapping, MSCDEX, reading and finding files on the CD, the mouse event handler (moves and a click), creating a file (in the overlay when there is one), extended open and truename.

## Sound tests

`tests/sound/run.sh` (needs nasm, python3, and oggenc for the Ogg part) runs `sndtest.asm` on the core with a Sound Blaster, an MPU-401 and the OPL3's second bank: MPU-401 reset and UART mode, MIDI notes after three seconds, the Sound Blaster's reset, DSP version and an 8-bit DMA block ending in its interrupt, a note on the OPL3's second bank; the MIDI goes to the OPL3 player and the sound is compared by checksum. With `MT32_ROMS=` and `SC55_ROMS=` (ROM folders) it also plays the MIDI on Munt and Nuked-SC55 and checks that they are heard (the SC-55 firmware's start, about two seconds, runs when the synth is opened). `players.c` checks the OPL3 player with a MIDI file, a small module made by the test (libxmp) and an Ogg file.

## Working on the core

Changes to the core are made here first, or in a game's `core/` folder and pushed back. A game repository brings them in with:

```
git subtree pull --prefix=core https://github.com/Zwarteziel/ZWZ.DOS.Enhanced.Core main --squash
```

Before a change goes in, the regression tests of all games that use the core should pass (see `tests/regress/README.md`).

## Licence

GPL-3.0-or-later, (c) Zwarteziel. Third-party parts: Nuked-OPL3 (LGPL-2.1-or-later, `third_party/`), Nuked-SC55 (GPL-2.0-or-later, `third_party/nuked-sc55/`), stb_vorbis (public domain, `third_party/stb_vorbis.c`), dr_mp3 0.7.4 (public domain or MIT-0, `third_party/dr_mp3.h`), shaders from DOSBox Staging 0.83 (MIT, `third_party/dosbox-staging-shaders/`), the characters of the text screens from the Ultimate Oldschool PC Font Pack by VileR (https://int10h.org/oldschool-pc-fonts/, CC BY-SA 4.0, `pc/text_fonts.inc`, `third_party/LICENSE.oldschool-pc-fonts`). Linked in when a game asks for them: Munt's libmt32emu (LGPL-2.1-or-later) and libxmp (MIT).

The games themselves are (c) their publishers and are not included.
