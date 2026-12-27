# Changelog

## 1.1.3 (2026-12-27)

Notes: [docs/releases/1.1.3.md](docs/releases/1.1.3.md).

- Fixed: rivals left their routes and ran into walls and water when the camera was turned with the right stick. Since 1.1.0 it also turned the unseen cameras that rivals steer by.
- Fixed with Smooth 60: the artwork on the garage floor flickered during the dance after choosing a character.
- Fixed: the installer stopped with "fatal error RC1107" on PCs with an incomplete CMake first on the PATH (issues 2 and 3). It now looks for a complete one.
- Fixed: graffiti you made yourself was saved as a black picture and showed as nothing (issue 1). Graffiti saved by an older version has to be made again.
- Fixed at 21:9: a stray key beside the graffiti name page; all graffiti pages stay 4:3.
- In fullscreen the mouse pointer is hidden while you play; it comes back with the menu.

## 1.1.2 (2026-12-27)

Notes: [docs/releases/1.1.2.md](docs/releases/1.1.2.md).

- Fixed: the game's calculations are rounded as on the console. The character in the title sequence no longer leaves the route, runs into walls and gets stuck. Rivals use the same calculations, but one was still seen leaving his route.
- The title sequence shows a different character at each start, one of ten; it was always Combo.
- Fixed: Bantam Street (Grind City) never finished loading.
- Fixed: a crash when a screenshot (F12) could not be read back.
- 65 more of the game's functions are translated; one of them is used in Bantam Street.

## 1.1.1 (2026-12-25)

Notes: [docs/releases/1.1.1.md](docs/releases/1.1.1.md).

- Grind Boost (Settings > Mods, off by default): while grinding, X adds 20 % speed up to the game's top speed, with sparks and a new stance.
- Colourful radio (Settings > Mods, on by default): the garage's grey music player in colour.
- Press A to skip each start-up screen: SEGA, ADX and the graffiti notice.
- In fullscreen the menu is a smaller panel in the middle, with the paused game around it.
- Fixed in wide pictures: graffiti screens stretched, song title outside the music player's display; both now stay 4:3.

## 1.1.0 (2026-12-23)

Notes: [docs/releases/1.1.0.md](docs/releases/1.1.0.md).

- Smooth 60 (Display > Frame rate): a picture added between every two of the game's 30, at the original game speed.
- Camera on the right stick, with speed and invert settings; L still snaps and sprays.
- Anti-aliasing (Smooth edges) and adjustable character outlines, 1x to 3x.
- Fixed in wide pictures: torn pause menu, spray direction arrows off their tiles.
- Removed the Frame rate choices Auto and 120.

## 1.0.0 (2026-12-22)

First release. Notes: [docs/releases/1.0.0.md](docs/releases/1.0.0.md).

- Native Windows port of Jet Set Radio (Dreamcast, Europe MK-5105850 V1.002) on dreamcomp; your own disc required.
- Original speed (30 frames a second, as on the Dreamcast) with music and effects; controllers and keyboard.
- Widescreen 4:3 / 16:10 / 16:9 / 21:9 with HUD correction and scenery drawn to the edges; resolution up to 8x.
- Per-pixel transparency sorting.
- "Action HUD" menu on Escape (pauses the game), start-up hint, Restart.
- First-run install from your own disc (install.cmd); update check at start, Update now / update.cmd rebuild the latest release.
