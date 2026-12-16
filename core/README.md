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
  - `frontend.c`: SDL3 frontend: window and full screen, scaling, gamepad and flight stick, keyboard as a virtual stick, ini file, diagnostic recording. Sound: one audio device with a stream for the emulated PC and, where the game has one, a stream for the game's own sound source (`GameInfo.audio`), which SDL's audio thread fills itself, so a busy moment in the main thread cannot interrupt it. Frame pacing: with `frame_pacing=on` the frame rate is fitted to the monitor (the nearest rate that divides its refresh rate) and the emulation advances in whole monitor frames.
  - `crt_gl.c`: OpenGL presentation with the CRT shaders of DOSBox Staging 0.83, for a VGA monitor (double scan) and an EGA monitor (single scan, EGA colours).
  - `recorder.c`: diagnostic AVI recording.
  - `config.h`: the settings from the ini file.
- `pc/`: the emulated PC.
  - `cpu.h`: the processor for the rest of the core, one interface for two interpreters. A game chooses one when it is built (see "Building a game"); code outside the interpreters reads and writes registers with `CPU_W`, `CPU_BL` and `CPU_BH`, which work with both.
  - `cpu86.c`: 8086/80186/80286 real-mode interpreter. `GameInfo.cpu_model` chooses `CPU_286` (the default) or `CPU_8086`, the 8088/8086 of an XT: no 186/286 instructions (their opcodes do what they do on an 8086), 0Fh is POP CS, PUSH SP pushes the new SP, PUSHF sets flag bits 12-15, shift counts are not masked, a divide error returns after the instruction, AAA/AAS adjust AL and AH separately, and the undocumented SETMO. As a 286 it raises #UD for invalid forms.
  - `cpu386.c`: 80386 real-mode interpreter (from BloodNet and Shadow Sorcerer Enhanced): 32-bit registers and operands (66h, 67h), FS/GS, the 0Fh instructions of the 386, a small x87 subset.
  - `machine.c`: timing per instruction, PIC, PIT, keyboard with typematic repeat, CGA (mode 4/5), EGA and VGA (planar and mode 13h), OPL2 (Nuked-OPL3), joystick port, mouse. The vertical retrace can run at a game's frame rate (`GameInfo.frame_by_retrace`), with the CPU sleeping through the wait.
  - `hle.c`: BIOS and DOS services implemented on the host; all time the program sees comes from one emulated clock (its local time worked out once per emulated second). DOS 5 with drive C: (the game folder, optionally with an overlay folder on top that takes every write, as GOG's cloud saves), EXEC (programs that start other programs, nested, with their own memory, files and exit codes), resident programs, the default FCBs, extended open (6Ch) and truename (60h); the mouse driver with event handlers (INT 33h/0Ch and 14h); MSCDEX for a CD image as drive D: (DOS drives, EXEC and MSCDEX from Shadow Sorcerer and BloodNet Enhanced).
  - `ems.c`: expanded memory (LIM EMS 4.0, 8 MB, page frame at E000h), from BloodNet Enhanced.
  - `iso9660.c`: read-only CD images: `.iso`, raw images (`.bin`, GOG's `.gog`) and cue sheets (`.cue`, GOG's `.bdn`), from BloodNet Enhanced.
- `game.h`: the game profile (see below).
- `core.sh`: the core's source files and include paths, for a game's `build.sh`.
- `tools/headless.c`: test runner without a window (scripted input, screenshots, sound).
- `tools/unexepack.py`, `tools/unlzexe.py`: unpack EXEPACK and LZEXE programs for analysis.
- `tests/`: processor tests against the SingleStepTests suites (see below), regression tests per game (`tests/regress`), and a test of the DOS layer (`tests/dos`, see below).

Still to come, as the other games move to the core: sound devices as modules in `sound/` (OPL3, MT-32, SC-55, MOD, Ogg).

## The game profile

A game repository defines one `GameInfo` called `GAME` (see `game.h`): the name, the game's program, its command line, the game-specific lines of the ini file, keys typed at start-up (for example the answer to a graphics menu), whether the game looks best on an EGA or a VGA monitor, and optional hooks into the machine. A game repository also has `src/version.h` (`APP_VERSION`, `APP_VERSION_NUM`).

Besides the hooks of the 3D games (frame routine, high-resolution view, throttle) a profile can use: address hooks (`addr_hook`, called before an instruction at a given address), a sound tick per millisecond and OPL access (`audio_tick`, `machine_opl_write`), its own way of playing the PC speaker on the AdLib (`speaker_to_opl`), events after DOS/BIOS calls and file access (`int_event`, `file_event`), and a sound source in the audio thread (`audio`).

For the DOS set-up a profile has `dos_setup`, which runs before the game's program is loaded and can call `machine_mount_cd` (a CD image as a drive, with MSCDEX), `machine_set_overlay` (a folder over drive C: that takes every write) and `machine_enable_ems` (expanded memory; without it there is no EMS manager). `mcb_first` and `env_paras` set where the program lands in memory (the defaults are those of the Lucasfilm games, whose overlays depend on it), `blaster` the BLASTER variable, and `mouse_cb_regs` can change the registers the game's mouse event handler gets.

The rule: a game never changes anything in `core/`. When a game needs something the core does not offer, the core gets a new hook, for all games.

## Building a game

A game's `build.sh` sources `core.sh` and uses what it defines. A game that needs the 80386 sets `CORE_CPU=386` before that:

```
C=core
CORE_CPU=386   # only for the 386; without it the 8086/286
. $C/core.sh
$CC ... $CORE_INC -Isrc -o build/win/Game-Enhanced.exe $CORE_SRC src/game.c ...
cc ... $CORE_INC -Isrc -o build/headless $CORE_HEADLESS_SRC src/game.c -lm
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

## Working on the core

Changes to the core are made here first, or in a game's `core/` folder and pushed back. A game repository brings them in with:

```
git subtree pull --prefix=core https://github.com/Zwarteziel/ZWZ.DOS.Enhanced.Core main --squash
```

Before a change goes in, the regression tests of all games that use the core should pass (see `tests/regress/README.md`).

## Licence

GPL-3.0-or-later, (c) Zwarteziel. Third-party parts: Nuked-OPL3 (LGPL-2.1-or-later, `third_party/`), shaders from DOSBox Staging 0.83 (MIT, `third_party/dosbox-staging-shaders/`).

The games themselves are (c) their publishers and are not included.
