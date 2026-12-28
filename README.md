# PoP RE

**PoP RE** is a native, 64-bit port of **Prince of Persia** (Jordan Mechner / Broderbund) for DOS,
made by **statically recompiling** the original `PRINCE.EXE` into C and running it on a small emulated PC on top of SDL3.
The game itself plays exactly as it did in 1990. All four DOS releases work: **1.0, 1.1, 1.3 and 1.4**.

**No game data is included.** You need your own copy of the DOS version, whichever release it is. See [Your copy of the game](#your-copy-of-the-game).

https://github.com/user-attachments/assets/f4eea71a-41f0-459c-bf2b-6abe408d5b80

## What it adds

* **Native 64-bit program for Windows, Linux and macOS**: no DOSBox, no settings to look up.
* **Full screen** with the right 4:3 shape, or a window (Alt+Enter), and three pictures: Sharp, Smooth and CRT.
* **Torchlight** (on at first; turn it off under Options for the original picture): torches and potions light the rooms, and walls and people cast shadows. The dungeon has
  old, worn stone walls with a little water here and there; in the palace the moon shines through the windows onto a polished floor.
  Only the picture changes, not the game.

  <img width="640" alt="The dungeon, the palace and the princess's room with the original picture, then with Torchlight" src="https://github.com/user-attachments/assets/84f90fb5-6caa-41ca-8c9e-71b41fc666a2" />

* **A title menu and a pause menu** in the game's own font and style, for keyboard and gamepad.
* **Four ways to play**, each one a step harder than the one before:

  | Mode | Saving | Breaks |
  |---|---|---|
  | Modern | yes, by the game's own rules (from level 3, one save) | yes |
  | Classic | no | yes |
  | Hourglass | no | no: time runs even in the menu |
  | One Life | no | no, and the first death ends the run |

* **An hourglass** beside the picture, made from the game's own drawing, shows how much of your hour is left.
* **A report** at the end of a run, high scores, and the best time for each mode.
* **Gamepads** (Xbox, PlayStation, Nintendo and others through SDL3) with rumble. The menus show the buttons of yours.
* **Seven languages, in the game itself**: English, Turkish, Spanish, French, Italian, German and Brazilian Portuguese.
  The translations were made with AI help and checked by AI; except for the Turkish, no native speaker has read them yet.
  Corrections are welcome in the issues.
* **No SETUP**: releases 1.3 and 1.4 normally stop until their `SETUP.EXE` has been run. Here they start at once, with VGA and Sound Blaster.
* **Later corrections for earlier releases**: see [Differences between the releases](#differences-between-the-releases).
* **RecompLauncher Easy Setup**: choose your copy once and press Play (`package/recomplauncher.json`).

What it does not add, on purpose: checkpoints, rewinding, extra time. Sixty minutes are sixty minutes.

## Your copy of the game

Start `pop-re.exe` (Linux: `./pop-re`, macOS: `PoP RE.app`). The first time it asks for your copy: its **zip file**, its **`PRINCE.EXE`** or its **folder**. The files are
copied once to `recompdata/game` next to the program (or to `RECOMPLAUNCHER_DATA`); your copy stays as it is. On macOS, `PoP RE.app` keeps them
and everything else in `~/Library/Application Support/PoP RE` instead of `recompdata`. On a Linux system without
a window for choosing files, start it once with `./pop-re --prepare --game=<zip file or folder>`. To change to another
release later, delete `recompdata/game` and start again: settings, saves and scores stay and work with every release.

If macOS does not let the app start the first time, go to **System Settings, Privacy & Security, Open Anyway**; the app is not notarized.

The translated code belongs to exact files, so these four `PRINCE.EXE` are accepted:

| Release | Bytes | SHA-256 |
|---|---|---|
| 1.0 | 129 504 | `09451d0b19755dd03c4f7b3e58d3da63b7ee3bab6ad403732ee19b6c4caf3111` |
| 1.1 | 126 304 | `39cab67459cdc82b076eb82877737de74487ad787a5cfb81a2f5328440ee4e5d` |
| 1.3 | 129 472 | `1315bbf282c85a5d014ff4ef24b3a015f639a503044b43abe17fe0a33e55341d` |
| 1.4 | 115 008 | `30f96da959e8a56739467fe6be4f57b0d0b9f219e08be2a9be2adc2160f38dbe` |

Changed programs are refused by this question. `pop-re --game=<folder>` tries to run them on the interpreter. If you own an original DOS copy
that is refused, please open an issue with the SHA-256 of its `PRINCE.EXE` (never the file itself).

## Differences between the releases

The levels are the same in all four, and so are the menus, modes and languages of PoP RE. What Broderbund changed on the way:

* **1.1**: guards strike about a quarter more often, but need a quarter longer to recover from a hit.
* **1.3**: some levels have their own wall colours; retouched pictures, credits and music.
* **1.4**: VGA only, new sound drivers.

PoP RE leaves these as they are in your copy. Four faults that a later release no longer has are corrected in the earlier ones too
(`src/hooks/fixes.c`): a high score of "-1:59" for a player who wins after the hour, a floor falling at the edge of a room that
could set the checkpoint of level 3, colour tables of the title released too early, and the playing of sounds that are not there.

## Controls

| | Keyboard | Gamepad (Xbox names) |
|---|---|---|
| Run, turn around | Left / Right | D-pad or left stick |
| Jump, climb up | Up | A or up |
| Crouch, climb down | Down | B or down |
| Careful step, hold on, drink, take the sword, strike | Shift | X, shoulder buttons or triggers |
| Parry | Up | A or up |
| Put the sword away | Down | B or down |
| Time left | Space | Y |
| Menu | Esc | Menu / Start |
| Restart level | Ctrl+A | in the menu |
| Save game (Modern, from level 3) | Ctrl+G | in the menu |
| Full screen / window | Alt+Enter | in the options |

Settings, saves and scores are in `recompdata/saves`. The settings can also be changed in RecompLauncher.
`pad_<button>=<key>` lines in `settings.ini` remap the gamepad.

## How it works

* `tools/recompile.py` unpacks your `PRINCE.EXE` in memory, finds its code and translates **every** instruction (38 000 to 46 000 of
  them, depending on the release) from 16-bit real mode x86 to C (`gen/`).
* `src/runtime/` is the CPU: registers, flags, memory. It also holds an independent interpreter. Both engines run the same input,
  and `tests/compare_engines.py` compares the complete state of the machine every 50 ms of game time: that is how the
  translation was proved over all 14 levels.
* `src/machine/` is the small PC around it, written for this project: DOS and BIOS calls, timer, interrupts, keyboard, VGA,
  AdLib (OPL2), Sound Blaster and PC speaker. Time is counted in executed instructions, so every run can be repeated exactly.
* `src/hooks/` attaches to chosen addresses of the game (menus, modes, statistics, translated texts, corrections) without changing its
  rules. `src/ui/addresses.h` says where things are in each release. With `ui=0` in the settings and in English the program is bit
  for bit the original game.
* `src/ui/` draws the menus, using the font and pictures of the player's own copy.
* `src/host/` is the window, sound output, gamepads, settings and first-start setup on SDL3.

The project was developed with AI (Claude) writing most of the code.

## Building (Windows)

Requirements: Visual Studio 2022 Build Tools (C, x64), CMake (the one that comes with VS is fine), Python 3 with `capstone`
and `Pillow`, Git Bash, SDL3 in `third_party/sdl3`.

```sh
py -3 tools/recompile.py <path to your PRINCE.EXE>          # translate your own copy -> gen/; repeat for other releases
                                                            # (without it a release runs on the interpreter, without menus)
py -3 tools/make_icon.py <path to your TITLE.DAT> gen       # program icon from the game's own lettering
sh tools/build.sh                                           # -> build/Release/pop-re.exe
sh tests/run.sh quick                                       # optional; needs the game in original/, see tools/versions.py
```

## Building (Linux)

Requirements: a C compiler, CMake, SDL3 3.4 or later (another place than the system: `CMAKE_PREFIX_PATH`), Python 3 with `capstone`.

```sh
python3 tools/recompile.py <path to your PRINCE.EXE>        # as above
sh tools/build-linux.sh                                     # -> build-linux/pop-re

# the release zip, for a package with its own SDL3
cmake --install build-linux --prefix stage && cp -L <SDL3 folder>/lib/libSDL3.so.0 stage/
python3 tools/package.py linux stage                        # -> package/output
```

The release is built on Ubuntu 22.04, needs glibc 2.34 or later and carries its own `libSDL3.so.0`. It has not been tried on a
Steam Deck yet. With the same input the Windows and the Linux program go through exactly the same states, pictures and sound.

## Building (macOS)

Requirements: Xcode command line tools, CMake, the SDL3 source code (3.4 or later), Python 3 with `capstone` and `Pillow`.

```sh
python3 tools/recompile.py <path to your PRINCE.EXE>        # as above
python3 tools/make_icon.py <path to your TITLE.DAT> gen
SDL3_SRC=<SDL3 source folder> ARCHS="arm64;x86_64" sh tools/build-macos.sh     # -> build-macos/pop-re, for macOS 11 and later
bash tools/package_macos.sh                                 # -> PoP RE.app in package/output/PoP-RE-<version>-macos-universal.zip
```

The app carries its own SDL3 and is signed ad hoc, not notarized. If something is wrong on your Mac, please open an issue. Its data folder is `~/Library/Application Support/PoP RE`.

RecompLauncher uses `pop-re --prepare --game=<copy>` and `pop-re --identify --game=<copy>`.

## Licenses

* Code in this repository: MIT (see `LICENSE`). SDL3: zlib license.
* Prince of Persia © 1989, 1990 Jordan Mechner / Broderbund Software. This repository contains no game data and no game code:
  `gen/` is generated on your computer from your own `PRINCE.EXE`.

## Credits

Recomp, menus, modes and Turkish translation: **MiAsimBilir** ([x.com/miasimbilir](https://x.com/miasimbilir)).
Prince of Persia by **Jordan Mechner** (1989). This is a fan project. It is not affiliated with or endorsed by Jordan Mechner or Ubisoft.
