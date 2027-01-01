# Changelog

## 1.3.1 (2027-01-01)

Notes: [docs/releases/1.3.1.md](docs/releases/1.3.1.md), [Linux](docs/releases/1.3.1-linux.md).

- Stage map: the frame rate no longer drops to about 42 while the Shibuya GG icon is highlighted.
- Widescreen: the graffiti pages and the music player fill the sides of the screen with their background colours instead of black.

## 1.3.0 (2027-01-01)

Notes: [docs/releases/1.3.0.md](docs/releases/1.3.0.md), [Linux](docs/releases/1.3.0-linux.md).

- Photo Mode: press LB (P on the keyboard) while skating. The game stands still and the camera goes round your character: either stick moves it, R and L go closer and farther, A takes the photo, Y hides the guides, LB or B goes back. The score, time and health are not in the picture.
- Photos and screenshots (F12) are now PNG files in Pictures\Jet Set Radio Retuned. Mods > Screenshot folder chooses another place.
- City Explore: LB takes a photo.
- City Explore: Benten no longer stands still for a second, half empty, when you arrive.
- Reverse skating (Y): press Y to turn round and skate backwards, and again to face forwards, while skating or grinding. A turn gives points, on rails too. The stick back and forward still does it too. Mods page, on by default.
- A graffiti chosen from the memory card (your own or an imported picture) is still there after a restart, if you saved the game. Before, it had to be chosen again each time.
- Redraw 60 is now the default frame rate, and Smooth 60 is no longer a choice of its own: Redraw 60 already uses it for the garage, menus, loading screens and City Explore. If you had chosen Smooth 60, you now get Redraw 60; a saved choice of Original 30 stays.
- Stats (Display page, or F10 while playing): the frame rate, or also the game speed, slowest frame, response time, processor and graphics card load and your settings, in a line at the top. Off by default, and never in photos.
- Redraw 60: arrows, spray cans, sparks, shots, police and the trails behind skaters now move at 60 too.
- If the game runs too slowly for a while with Redraw 60, a message suggests Original 30.
- The same pictures for less graphics card work.
- Fixed with Latency set to Low: the picture froze when a program such as Lossless Scaling covered the game with its own.
- Linux: `install.sh` builds the game on a Linux PC, `update.sh` updates it. Linux versions are releases of their own, named `...-linux`.
- Installing and updating: the game's translated code is compiled in many small parts side by side, which takes far less time.
- Graffiti import: photos marked as mirrored and turned at once came in the wrong way round.
- Display > Window mode: "Fullscreen" is now called "Windowed Fullscreen", which is what it always was.
- The garage's music player is always in colour; the "Colourful radio" option is gone.

## 1.2.1 (2026-12-30)

Notes: [docs/releases/1.2.1.md](docs/releases/1.2.1.md).

- Quicker controls in all three frame rate modes: about 25 to 40 ms less from reading the pad to the picture. The game still runs at 30 steps a second.
- Very short presses on a controller are no longer lost.
- L and R on keys act at once; Controls > Gradual L / R keys brings the old way back.
- Stick dead zone (Controls): round and 10 % by default, so full diagonals reach full speed. Original and other sizes can be chosen.
- Trigger pull (Controls): Original, or Short for quick pulls.
- Fixed with Redraw 60: the lift in Grind Square moved unevenly.

## 1.2.0 (2026-12-29)

Notes: [docs/releases/1.2.0.md](docs/releases/1.2.0.md).

- City Explore (the garage's Internet spot): fly a free camera round Shibuya, Benten, Kogane, both parts of Grind City and the final zone. All are open from the start, each city in one piece, with its traffic and people.
- Graffiti import (start menu > Graffiti): use your own pictures as graffiti in all three sizes. Crop, zoom, move, remove a plain background, then save to the memory card. In the garage they are the yellow DL squares.
- Redraw 60 (Display > Frame rate, experimental): like Smooth 60, but in the levels the game draws the added pictures itself, with fewer flaws. Asks more of the processor. City Explore, menus and loading screens work as in Smooth 60.
- Render GPU (Display, on PCs with more than one graphics card): choose the card that draws the game, also when the screen is connected to another one. Takes effect after a restart.
- Language (Mods page): English, German, French or Spanish texts and subtitles, as on a European Dreamcast. Takes effect after a restart.
- The garage's INTERNET sign is now EXPLORE, with "Explore Tokyo-to" below it in the chosen language.
- Graffiti page: a button opens the folder with the memory card file.
- A second memory card: a card file named `vmu_a2.bin` beside `vmu_a1.bin` is plugged into the second socket.
- The same pictures and sound for less processor work.
- Fixed: with the expanded HUD layout in widescreen, the number of spots left on the pause map stood too far left.
- Fixed with Smooth 60: ground and railings juddered when the camera turned near moving trains or traffic, worst on the railway in Bantam Street.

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
