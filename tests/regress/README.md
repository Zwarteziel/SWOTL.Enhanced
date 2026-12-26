# Regression tests

Each game has a script (`script.txt`) for its headless test runner and the
expected result (`expected.txt`): an MD5 of every screenshot and of the
sound. The emulated clock starts at a fixed time, so two runs give exactly
the same result. A change to the core that changes what a game shows or
plays shows up here.

| Test | Game | What it goes through |
|---|---|---|
| `bh1942` | Battlehawks 1942 | start-up, main menu, training mission, 15 s of flight with stick input |
| `tfh-bob` | Their Finest Hour | mouse instead of joystick, credits, main menu, training flight, the cockpit |
| `swotl` | Secret Weapons of the Luftwaffe | logo, title and credits over the 3D attract mode |
| `bladewarrior` | Blade Warrior | logo, main menu, new game, walking, sword, map |
| `shadowsorcerer` | Shadow Sorcerer | logo, title, opening text, journal, the map |
| `bloodnet-disk` | BloodNet (disk) | logo, title, opening text, the bar, a conversation |
| `bloodnet-cd` | BloodNet (CD-ROM) | the same, read from the ISO image |

## Running

The game files are not in this repository. Put each game in a folder under
one folder (`GAMES`), named as in `tests.txt`, and build each game's
headless runner into `bin/` under the name `tests.txt` gives it. Then:

```
GAMES=/path/to/games BINDIR=/path/to/bin tests/regress/check.sh
GAMES=/path/to/games BINDIR=/path/to/bin tests/regress/check.sh bladewarrior swotl
```

`OK` means the game still shows and plays exactly the same; `FAIL` lists the
screenshots that changed. A change that is meant (a fix, a new feature) is
then recorded with `run.sh` into that game's `expected.txt`.

The expected results were recorded on 13 December 2026 from BH1942 0.1.19,
TFH-BOB 0.1.22, SWOTL 0.1.39 and Blade Warrior 1.2.3 (both re-recorded when
they moved to the core: SWOTL 0.2.0, Blade Warrior 1.3.0, which starts the
BIOS clock at the time of day and has the Amiga colours on, as the game's
defaults), Shadow Sorcerer 1.1.0 and BloodNet 0.5.0 (`bloodnet-disk` and `bloodnet-cd` run BloodNet 0.6.0 on
the core since 17 and 18 December 2026, with the same screens and the same sound (on the CD the
speech starts one sample earlier at places); their `env.txt`
plays the music card in BLOODNET.CFG with the MIDI going nowhere, so the test
needs no ROM files). A test folder can hold
`env.txt` with extra environment, e.g. `LWAC_SET=intro_cycles=4770` (game
settings for the test runner).

The `swotl` test runs with `ems=0` (its `env.txt`): the results were recorded
before SWOTL Enhanced 0.2.26 gave the game expanded memory.
