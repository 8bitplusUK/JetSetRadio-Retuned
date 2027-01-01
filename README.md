# Jet Set Radio Retuned: native recompilation for Windows and Linux

Brought to you by **8bitplus** ([www.8bitplus.co.uk](https://www.8bitplus.co.uk)).

**Version 1.3.1**: a steady 60 on the stage map, and no more black sides on the graffiti and music screens. For Windows and
[Linux](#linux). See [CHANGELOG.md](CHANGELOG.md) and [the release notes](docs/releases/1.3.1.md).

A static recompilation of the Sega Dreamcast game *Jet Set Radio* (Europe, MK-5105850) to a native
Windows or Linux program, built with [dreamcomp](dreamcomp/README.md) on
[dream-recomp](https://github.com/phobos665/dream-recomp). The game's SH-4 machine code is
translated into C++. The console's hardware is emulated: the PowerVR2 graphics run on Vulkan, and
the AICA sound chip is emulated too.

**This repository contains no game data.** You need your own copy of the disc, dumped to a
`.gdi` image. The installer reads the game's program from that image and compiles it on your
machine. Nothing from the disc leaves your computer or goes into this repository.

## Features

- Plays at the original speed, with music and sound effects.
- **City Explore** (the garage's EXPLORE sign): fly a free camera round every part of the city, with its traffic and people.
- **Photo Mode**: **LB** (P on the keyboard) while skating stops the game and lets you move the camera round your character
  for a photo.
- **Your own pictures as graffiti** (start menu > Graffiti), in all three sizes.
- **Redraw 60** (on by default): the game draws 30 pictures a second, as on the Dreamcast; this adds one
  between every two, for smoother movement at the same game speed. Asks more of the processor; on a
  Core i7-7700 with a GeForce GTX 1050 Ti it ran at full speed in the levels under Linux, but not under Windows with
  version 1.2.1. If the game feels slow, choose **Original 30** (Display > Frame rate).
- **Camera on the right stick**, with speed and invert settings. **L** still snaps the camera behind you.
- **Reverse skating on Y** (Mods page, on by default): turn round to skate or grind backwards with one press.
- **Grind Boost** (Mods page, off by default): press **X** on a rail for more speed, sparks and a new stance.
- The garage's music player in colour.
- **Stats** (Display page, or **F10**): frame rate, response time, load and settings at the top of the screen.
- **A** skips each start-up screen.
- Anti-aliasing, and character outlines up to 3 times as thick for high resolutions.
- Widescreen at 4:3, 16:10, 16:9 or 21:9 (16:9 by default), with the HUD kept in proportion and
  scenery drawn out to the edges of the picture.
- Resolution up to 8x the console's.
- Choice of the graphics card that draws the game, on PCs with more than one.
- The European disc's four languages: English, German, French and Spanish.
- Characters and effects drawn with per-pixel transparency sorting.
- Game controllers, or the keyboard.
- **Escape** opens the menu and pauses the game: display, audio, controls, restart and quit.

## Requirements

- Windows 10 or 11, 64-bit, or a 64-bit desktop Linux (see [Linux](#linux)).
- A GPU with a Vulkan driver (any recent NVIDIA, AMD or Intel GPU).
- Your *Jet Set Radio* disc image: **European release, MK-5105850 (V1.002), `.gdi` format**. The
  installer checks the game program on the disc and refuses other versions (including the American
  *Jet Grind Radio* and the Japanese releases), because the recompilation settings are specific to
  this exact program.
- On Windows, the build tools below. The installer offers to install any that are missing, with `winget`.
  They are needed only to build the game, not to play it.
  - **Visual Studio Build Tools** with "Desktop development with C++": a one-time download of
    several GB from Microsoft.
  - **LLVM** (the clang compiler).
  - **CMake** and **Ninja**. These normally come with the Build Tools.
- About 3 GB of free disk space for the build, and about 2 to 15 minutes of compiling.

## Install

1. Download this repository (**Code → Download ZIP**, or the release's source zip) and extract it
   to a folder of your choice, for example `C:\Games\Jet Set Radio Retuned`.
2. **Copy your disc image into that same folder**, next to `install.cmd`: the `.gdi` file
   *and all the track files it lists* (`.bin` and `.raw`). A `.gdi` is only a small index; the
   game is in the track files, and they must stay together.

   ```
   Jet Set Radio Retuned\
     install.cmd
     install.ps1
     README.md
     dreamcomp\
     ...
     Jet Set Radio.gdi     <- your disc image
     track01.bin           <- ...and its track files
     track02.raw
     track03.bin
   ```
3. Double-click **`install.cmd`**. It finds the `.gdi` in the folder by itself. If there is
   none, or more than one, it asks you to choose.
4. Wait for it to finish. It shows a progress bar and the elapsed time.

The installer:

1. checks the build tools and offers to install any that are missing;
2. downloads the helper libraries it compiles with: Python (to read the disc), SDL3, the Vulkan
   headers, FreeType, RmlUi and asio. Each one is checked against a fixed SHA-256;
3. checks that the disc is the European release, and verifies the game program's SHA-1;
4. recompiles the game;
5. puts the finished game in the **`JetSetRadio-Retuned`** folder, as `JetSetRadio-Retuned.exe`.
   Then it offers to put a shortcut on the desktop.

Logs of each step are kept in `install-logs\`. Include them if you report a problem.

Option: `install.cmd -Gdi "D:\path\game.gdi"` uses a disc image somewhere else.

Keep the disc image where it is after installing, because the game reads stage data and music
from it while it runs. If you move it, run `install.cmd` again (or choose it in the menu).

## Play

Double-click **`JetSetRadio-Retuned\JetSetRadio-Retuned.exe`**, or the desktop shortcut.

- **Escape**: menu (the game pauses). Controls can be changed there, under **Controls**.
- Settings, the memory card and a log of the last session (`last-session.log`) are in
  `%APPDATA%\dreamcomp\jetsetradio\`.

## Linux

The same game, built on your own PC by `install.sh`. Linux versions are published as releases of their own, with
`-linux` at the end of the name: take that one's source zip.

1. Extract the zip and copy your disc image (the `.gdi` **and** its track files) next to `install.sh`.
2. Open a terminal in that folder and run:

   ```
   bash install.sh
   ```
3. It lists the packages it needs (compiler, CMake, Ninja, development files) and installs them with apt, dnf or pacman
   after asking. That step needs your password. Then it builds the game, which takes longer the first time because SDL3
   is built too.
4. Start **Jet Set Radio Retuned** from your applications menu, or `JetSetRadio-Retuned/JetSetRadio-Retuned`.

- Settings, the memory card and `last-session.log` are in `~/.config/dreamcomp/jetsetradio/`.
- **Update now** in the menu, or `bash update.sh`, installs a newer Linux release. Windows releases are not offered.
- The graffiti import reads PNG, JPEG, BMP and GIF on Linux.
- The Latency setting is for Windows only.
- Options: `bash install.sh --help`.

## Updates

When the game starts it asks GitHub once whether a newer release exists. That is the only time it
goes online. If there is one, the start-up message says so, and the menu (**Escape**) shows it on
the Updates card.

- **Update now** (on the card) closes the game and opens the updater window. The updater
  downloads the new release's source, compiles it from your disc the same way as the first
  install, and starts the game again. Only what changed is recompiled.
- Or close the game and double-click **`update.cmd`** in this folder.
- Your disc image, memory card and settings are kept. If the new version does not build, the
  game you had stays in `JetSetRadio-Retuned\` and still works.
- **Check at start: Off** on the Updates card stops the automatic check. **Check for updates**
  still checks when you press it.

## Known issues

- The load and save screens, the garage's SYSTEM menu, music player and graffiti screens, and the stage
  map stay 4:3 in the middle of a wide picture. Their background colours fill the sides; the stage map's sides are black.
- In widescreen, the last letters of "NOW LOADING" can appear late while it slides in.
- With **Redraw 60**, a small flaw may flash up now and then in the garage, menus and City Explore.
  **Original 30** shows only the game's own pictures.
- With **Redraw 60**, the timer, HUD and some small effects still move at 30 pictures a second in the levels.
- See the release notes for what has and has not been tested: [1.3.1](docs/releases/1.3.1.md),
  [1.3.1 Linux](docs/releases/1.3.1-linux.md), [1.3.0](docs/releases/1.3.0.md),
  [1.3.0 Linux](docs/releases/1.3.0-linux.md), [1.2.1](docs/releases/1.2.1.md),
  [1.2.0](docs/releases/1.2.0.md),
  [1.1.3](docs/releases/1.1.3.md), [1.1.2](docs/releases/1.1.2.md),
  [1.1.1](docs/releases/1.1.1.md),
  [1.1.0](docs/releases/1.1.0.md).

## Credits

- [dreamcomp](dreamcomp/README.md) by Daniel Gomes Vieira: the port framework, launcher and menu.
- [dream-recomp](https://github.com/phobos665/dream-recomp) by phobos665: the SH-4 to C++
  translator and emulated Dreamcast hardware, with portions of Flycast (flyinghead and
  contributors). The two widescreen values the port starts from are Flycast's.
- Menu design ("Action HUD") and 8BITPLUS logo: 8BITPLUS.
- Fonts: Archivo Black, Rajdhani, Inter and PromptFont (SIL Open Font License 1.1). Interface:
  RmlUi (MIT), FreeType, SDL3 (zlib). Full list: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Licence

GPL-2.0 (`LICENSE`), like dream-recomp.

*Jet Set Radio* is © SEGA. This project is not affiliated with or endorsed by SEGA, and it does
not distribute any part of the game.
