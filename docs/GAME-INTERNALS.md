# Jet Set Radio (PAL) -- game internals

Facts about the game, measured by this port, with how each was found.

- The boot file is a loader; the game is `JET.BIN` (60 Hz) / `JET_PAL.BIN` (50 Hz). See
  `findings/phase-00.md`.
- **Frame interpolation pairs poorly** (2026-12-21): dreamcomp's in-between frames pair only
  72-76 % of vertices between consecutive frames (owner's 629 s session: 75.9 %, 3.38 M strips
  not blended; scripted street run: 72.2 %). Soulcalibur, which the method was gated on, paired
  97.8-100 %. Mispaired strips tear moving characters at their edges in the blended frames
  (owner: "glitching around the edges" of moving objects, worst on characters; confirmed with
  `DREAM_SHOT_INTERP=1` captures: streaks and a stray sliver on the player's legs in the blended
  frame, the real frame clean). Inference, unproven: the cel-shaded characters (body + outline
  hull) submit strips with equal parameter words and vertex counts in an order that changes
  between frames. Port default `fps=60` until the matcher handles it (phase 04).
- **Characters are drawn translucent, with auto-sort** (2026-12-21, guest frame 6040 of the
  scripted street run, `--dump-ta` + `--dump-vram`): the player is in list 2 (translucent),
  textured body strips (`pcw 828c008a`, colour `ff8a8aaa`) plus a separate untextured dark mesh
  (`pcw 828c0082`, colour `ff220002`, alpha 0xFF, SRC_ALPHA/INV_SRC_ALPHA) at almost the same
  depth -- the cel-shading outline hull, meant to show only where it sticks out past the body.
  The game relies on the PowerVR's per-pixel translucent sort: ISP_FEED_CFG = 0x00800408 (bit 0
  clear = auto-sort), FPU_PARAM_CFG = 0x0027DF77 (bit 21 set). dreamcomp sorts translucent
  **strips** by their farthest vertex (engine `render/src/vk/renderer.cpp`), so wherever a long
  body strip reaches farther back than the hull strip, the hull draws over the body: the dark red
  spots on faces, hats and legs that the owner saw (2026-12-21), changing as the mesh animates.
  Translated and interpreted runs give identical geometry at that frame (only texture
  addresses differ, from load timing), so this is the renderer, not the translation.
  Fix, step 1 (2026-12-21): per-triangle translucent sort in the engine (dreamcomp
  `engine-changes.md`): the leg spot is gone in 12 consecutive frames, present again with
  `DREAM_SORT_STRIPS=1`. Owner (session 3): still some spots around Tab's face and hat,
  mostly the back of the head.
  Fix, step 2 (2026-12-21): per-pixel translucent sort in the engine (linked lists + resolve,
  dreamcomp `engine/docs/runtime-render.md`); per-triangle stays as the fallback
  (`DREAM_NO_OIT=1`). Same 12 frames at 2x (`jetgrindradio` play presses, frames 6000-6011):
  grey patches on the sleeve, the broken waist band and outline gaps gone; ~1,000 pixels a frame
  differ from per-triangle. A green speck at the cap's lower left is in every mode, also without
  mipmaps: not sorting (open; may be the model's own detail). Open: owner play check.
  Capture note: shots of gameplay need the `jetgrindradio` play presses
  (`tools/scenario.py jgr_play_press`); with only `start@600,start@900` the run stays in the
  attract loop.

## Widescreen (2026-12-21; 16:9 is the default shape, owner 2026-12-22)

| Fact | Value / how found |
|---|---|
| View width | `0x8C32F9BC`, float 640.0 (Flycast cheats.cpp MK-5105850 writes 480.0 for 16:9); `--dump` at frames 2500 and 6000. Neighbours 0x8C32F9C0..C8 = 480 / 320 / 240 |
| Horizontal scale | `0x8C32F9EC`, float 1.0 (Flycast: 0.75) |
| Derived from the width | screen centre `0x8C32F9C4` (= width / 2) and right clip edge `0x8C32F9DC` (= width - 1): with Flycast's two words alone the centre became 240 and the picture sat left of centre (owner, 2026-12-21; --dump at 16:9: 240.0 / 479.0) |
| Scale alone | zooms in (both axes): the width is what widens |
| Port hook | width and scale times (4/3)/aspect, centre and clip edge back to 320 / 639, every vblank; a word is written only while it holds the original, our last value or the game's derived value (all are in memory the game fills after boot). Exactly 1 at 4:3 |
| HUD depth | flat polygons at 1/w >= 1.0 (bars, points, timer 3.3-5.1; dialogue 3.33 / 5.08; title logo and PRESS START exactly 1.0). Rule: `polygons`, `overlay_z 1.0`, `min_shared` off |
| Title opening | logo, TM and copyright are a 3D model in front of the camera (1/w ~0.97-1.17, not flat): widened by the projection, not the HUD rule |
| Not HUD | loading screen "NOW LOADING": flat 3D polygons at one 1/w (0.0118); with the shared-depth test on, they were squeezed twice |
| Pause menu | task `0x1E`, made by `0x8C033728`: models that face the camera, so flat at 1/w 1.10-1.43 like the HUD, but the widened projection (centre 350, D 500) already narrows them. The HUD rule squeezed them a second time, each piece towards its own edge (owner, 2026-12-22). Pieces drawn by the four model functions are now labelled `projected` and are never HUD; the dimming quad behind the menu is carried to the picture's edges (it ended short at 21:9). 27 demo pictures identical before and after. The spray direction arrows had the same fault: exactly flat arrow halves squeezed again, their slightly turning tile not (owner's F11 capture: arrow 242-297 on tile 240-299 as drawn, 262-303 after the old rule, 242-297 after the new one) |
| Override | graffiti notice: one full-screen quad, texture 0x480b5c00, 1/w 0.2: `game/hud_overrides.ini`, centred 4:3 |
| Override | text band y 200-480 (mission intro lines and dialogue), any texture, HUD depth only (`hud=1`, 2026-12-22), centred: fonts load at a different address per mission (0x500dfb04 tutorial, 0x50067a10 a Love Shockers mission: owner's F11 captures). Dialogue: typed letter by letter, a short line's centre sat in the left third, so the automatic anchor moved it from the left edge to the centre mid-line (owner 2026-12-21). Checked at 21:9 every 10 frames while typing |
| Front-end screens | LOAD / VM select, stage map, garage and character select draw their art as flat polygons at small depths (1/w ~0.002-0.023) through the 3D projection: the widescreen projection already gives them their shape. Screen-wide 4:3 overrides on them (tried 2026-12-21) squashed the LOAD menu and, through a shared text texture (0x500a5c00), boxed the garage's full-width panels into 4:3: removed. Owner's VMU reaches the garage in a scripted run: `--press start@2250,start@2500,a@2700,a@3000,a@3300` (RTC seed 1000000, a copy of the VMU), garage at guest frame ~3850 |
| Card screen (load / save) | task `0x21F`, made by `0x8C029000` for both; all the `JETSET___` file code is in the same module, messages in `E_LOAD.AFS` etc. Live tasks: one pointer per id at `0x8C2E89B4`, looked up by `0x8C0B3E10` (0xA06 ids). Kept 4:3 while the task exists (`PortInfo::keep_4x3`), flat background carried to the picture's edges; hook on `0x8C029000` exit, since the first frame is built before the next vblank (2026-12-22) |
| SYSTEM menu | garage tab (Save, Stage Score, Options): task `0x21D`, made by `0x8C02836C`, alive under its pages (`0x220` scores, `0x221` options, `0x21F` save). Same art, kept 4:3 the same way. Scripted: from the garage `right@3960,right@4060,right@4160,right@4260,a@4440`, then `a@4720` opens SAVE |
| Culling at the sides | Fixed 2026-12-22 (owner check pending). The game tests visibility with the camera's horizontal angle, which stays the 4:3 one (word at camera +28, 65536 per turn, 0x3555 = 75 degrees; main camera `0x8C2EB1D0`): `0x8C0C2FC8` (camera in r4) builds the left / right edges for the scenery, three distance zones (`0x8C2E45D8`-`0x8C2E4658`); `0x8C06DB60` (position r4, distance fr4) drops an object beyond about 1.1 x half the angle. Hooks `scenery_view` / `object_in_view` give both the angle the picture covers, during the call only. Old / new build on the same frames of the attract demo at 21:9: buildings, cars and cans back at both sides; 4:3 byte-identical (61 frames) |
| Projection set-up | `0x8C27C06C` (camera r4) and `0x8C27C3CC`: D `0x8C32F9B8` = width / (2 * horizontal scale * tan(angle / 2)), so width and scale must shrink together. Horizontal focal distance = D * `0x8C32F9EC`, vertical = D * `0x8C32F9F0`. The library's sphere tests (`0x8C2354C8`, `0x8C235E44`) use scale, centre and clip edges and are right at any shape |
| Stage map | task `0x21C`, made by `0x8C022B04`, gone when a stage is picked. The map is one 640-wide textured quad; bubble (1/w 0.25), its text and the 3D icons only line up at 4:3, so the screen is kept 4:3 like the card screen, black at the sides (owner, 2026-12-22) |
| Graffiti pages | choose from the list and make new: task `0x223`, made by `0x8C04A7D0`; plain 640x480 2D, so stretched at wide shapes. Kept 4:3 (owner, 2026-12-23), no hook: opened through black. Scripted: from the garage `left@3960,a@4440`, then `a@4700`. Open: thin frames round the three previews, not in the art's own edge texels (alpha 0) |
| Music player | task `0xA04` (only maker: `0x8C0FF4xx`): picture in 3D, song title in 2D, so the title left its display. Kept 4:3 the same way. Scripted: `right@3960,right@4060,right@4160,a@4440`. `JSR_TASK_LOG=1` prints every task that comes or goes |
| Sides of the pinned screens | graffiti pages (choose, list, name, paint) and music player: background is one textured quad over the screen (1/w 0.1, 0.1, 3e-5, 3e-5, 0.022), fades an untextured one at 1/w 10. Its edge colours fill the sides (`fill_sides`, owner, 2027-01-01). The stage map stays black at the sides (owner) |
| Stage map icons | flat layers of 3D art at 1/w 0.0020, a few 1e-6 apart, opaque list, intensity colour mode with junk (up to 20.0) in the vertex intensity: relies on the hardware saturating it. Scripted: from the garage `a@3960`, map at frame ~4300 (2026-12-22) |
| Handler table | `jsr @r0` at 0x0C030814 calls through 58 words at 0x8C1769A4 (42 handlers, P1 addresses): all seeded (iteration 6) |

## The player's own graffiti

Saved to the memory card as `JETSET___SMA` / `LAR` / `XLA` (128x128, 256x128, 512x128). Large, read from a file the
game wrote: 128-byte header, one icon (data from 0x280), a text length and "YOURS", a second text, then just before the
picture a mask of one bit per pixel (width x height / 8 bytes, lowest bit = leftmost pixel, 1 = painted), a 32-bit
length, and an ordinary JPEG. The bytes after the JPEG are left over from memory. The same order holds for the other sizes.
The game draws the design into a texture (ARGB4444, `FB_W_SOF1` bit 24), reads it back from video memory and makes the
JPEG and the mask from it. Until 1.1.3 the engine did not write such pictures back: black JPEG, empty mask (GitHub issue 1).
After the header: 32-bit length and "YOURS", 32-bit length and "This is the graffiti that you created.", a 32-bit 0,
32-bit mask length and mask, 32-bit JPEG length and JPEG (baseline 4:2:0). CRC-16 (0x1021) at 0x46 over 0x280 + data length.
**Any number of others**: `0x8C0DCA10` also takes every file whose name starts `JETSET___S` / `___L` / `___X` (once: from
the Internet). They are the yellow **DL** squares after the numbered ones; the list shows 26 card graffiti per size (`0x8C09E53C`).
The launcher's import writes `JETSET___S01` and so on (`src/graffiti.cpp`), at most 25.
**The save does not remember a card graffiti**: for one of those `0x8C09E86E` stores number 0 (first of the size) at
`0x8C10FED4` + 0x3E5 + size, so after a restart it has to be chosen again. Seen by script with an import, saved, then
restarted. Removing the file is harmless. Scripts: `work/tools-graffiti/`.
**The port remembers it (2026-12-30, `CardGraffiti` in `src/graffiti.cpp`)**, the save itself is not changed. Each size has a
picture in memory (ARGB1555: small `0x8CFB0000`, large `0x8CFA0000`, extra large `0x8CF80000`), a mark "from the card"
(`0x8C2C74D6` / `D5` / `D4`) and a texture made from it by `0x8C095370` (r4: 4 / 2 / 1; bit 8 = the editor's). Choosing one
from the card reads the file to `0x8C800000` (without its 0x280 bytes of header and icon), decodes it there and calls
`0x8C095844`: the hook looks for the file with these bytes on the cards. `0x8C02CA60` scrambles the save with eight random
bytes before it goes to the card, `0x8C02CB4C` undoes that after loading (both at `0x8CFC0000`, 0x3F0 bytes), so each saved
state has a fingerprint (taken at `0x8C02BFC0`, the call after the scrambling, whose own exit hook gets lost): the setting `card_graffiti` = "SAVE=small,large,extra large;..." holds the fingerprints of the files,
for the last 16 saves. After loading, the picture goes back right before its texture is made (the old one is released with `0x8C095718` first: the game's artwork is ARGB4444), if the save's number is 0. A
file that is gone, another save or a new game: the game's own artwork, as before. `JSR_GRAFFITI_LOG=1` compares our picture with the game's.
In the list they are green squares marked E after the game's own. Test cards: `work/tools-path/card-with-custom-large.bin`.

## Idle skip

The wait for the next picture is the loop at `0x8C227A58` (inside `0x8C227900`): it calls the empty
function `0x8C225B50` (pointer at `0x8C32F364`; return address `0x0C227A60`) until the vblank interrupt
clears `0x8C32F470`, 22 cycles a pass. Hook `idle_wait` lets the clock jump over the empty passes
(dreamcomp HOOKS.md "Idle skip"); `DREAMCOMP_NO_IDLE_SKIP=1` spins as before. Checked on against off in
eight scenes (street at 16:9 with Original 30 and Smooth 60, 21:9, title, Poison Jam fight, garage radio,
pause map, save screen): sound, screenshots, camera path, rivals, blended pictures and card identical.
Game thread in 30 s of play, i7-14700F: about a fifth less in both modes, at full and at normal speed.
Not checked: spraying. In Original 30 at normal speed the slowest 1 % of vblanks took 10.5 ms instead of
9.2 (two runs each): the work is the same, so probably the processor clocks lower when it is less busy.

## Memory cards and vibration

The LOAD and SAVE screens offer both sockets of controller A. Socket 1 is `vmu_a1.bin`; socket 2 is
`vmu_a2.bin` when that file is beside it, else empty. The vibration pack is in socket 2 as well: the
vibration task (`0x9FB`, step `0x8C0B0760`) always uses unit 2 (`0x8C0B0868`), the library sends through
`0x8C28B46A` and first asks `0x8C28AF84` whether a pack is there. Its answer comes from the device's
own description, and a card that also names vibration is not opened by the backup library. Hook
`pack_there` therefore answers yes for unit 2 when a second card is in (dreamcomp `CardWithPack`).
Patterns: `0x8C1CBAB0` (24 pointers), each a list of condition word, length in vblanks; 0 ends it.

Checked by script on copies: load and save on both cards, only the chosen card changes, vibration is
sent as often as without the second card, and without that file everything is as before. The graffiti
importer works on card 1 only.

## Control delay

The library's pad records: `0x8C33A764`, 52 bytes each: +8 held, +12 not held, +16 newly pressed, +20 released, +24 R, +26 L (16 bits, 0 to 255),
+28 / +30 stick (-128 to 127), +44 held before. `0x8C28ACB6` fills them once per step, after the wait; `0x8C28AA7C` takes one controller's reply apart;
`0x8C0B2DE0` copies them for the game (which record: table `0x8C1CE128`). L / R count as pressed from the byte at `0x8C33ACA8` (192), released at or below `0x8C33ACA9` (160), both set
once at start-up; `trigger_pull = short` writes 32 and 16 there, so the travel itself stays true. The dash needs a stick length
(`0x8C2E6130`, 0 to 1) over about 0.9. `JSR_PAD_LOG=1` logs the record at each step.
In the original order four steps in five use a pad read one vblank older than need be (`docs/findings/responsive-controls-phase-0.md`). With
`fresh_pads` (default on) the hook at `0x8C0B2DE0` writes the pads as they are now into the record while the game copies it, and puts the
library's own values back afterwards; with `late_wait` (default on) the wait for the next frame's time comes just before that
(`docs/findings/responsive-controls-phase-2.md`). Scripted presses (`--press`) go the old way.

## Frame rate

The game draws 30 pictures a second on a 60 Hz signal: the owner's 80.7 s session (2026-12-22b) had
4851 vblanks, 2364 renders and 2365 frame swaps. The menu's Frame rate "60" means interpolation off,
not 60 drawn frames.

**Logic is tied to the picture** (measured 2026-12-22). The main loop `0x8C01408E` does one step
`0x8C0143C4` per picture: pads `0x8C0B2DE0`, update pass `0x8C0B3018`, draw pass `0x8C0B34D0`; then it
waits two vblanks (`njInitSystem(mode, 0, 2)` at `0x8C0141C0`; count - 1 at `0x8C32F2E0`). With the
wait forced to one vblank the demo's camera reaches the same places at the same step numbers in
half the time: double speed. The draw pass is not pure either: it writes about 1.4 MB, and running
it twice changed the demo's camera from step 1616. So 60 pictures are made by blending.

**`smooth60 = redraw`** (menu: "Redraw 60"; 2026-12-29; the default since 1.3.0): in the levels the game draws the pictures between itself; how, what
is moved and what is not: `docs/findings/redrawn-60-phase-2.md`. Code: `src/halfway.cpp`.

**Blended pictures** ("Smooth 60" up to 1.2.1; since 1.3.0 not a choice of its own, but what Redraw 60 shows in the garage, menus, loading screens and City Explore; for tests `smooth60=blend`; dreamcomp `docs/INTERPOLATION.md`). Hooks:

| Address | What |
|---|---|
| `0x8C27A558` / `0x8C27A400` | matrix push / pop around each task's draw function in the tree walk `0x8C0B3614` (task in r11; three call sites = three draw variants) |
| `0x8C2366C8`, `0x8C2372C8` | draw one model (r4: +0 vertex chunks, +4 strip chunks); transformed vertices in the buffer at `*0x8C32FA20`, 16 bytes a slot: x, y, 1/z, shade |
| `0x8C23714C`, `0x8C295AA8` | the same, 32 bytes a slot: flag, x, y, 1/z, ... |

A character's parts share slots at the joints. Measured: 99.6-100 % of vertices tracked in five
scenes; display lists byte-identical with the setting on and off (7600 frames of play, 9000 of
demos); 1.0x speed, 0 audio underruns. Slowest 1 % of vblanks: 16 ms of work instead of 9.
Not checked: a real 60 Hz display (the session was remote, 32 Hz), skating under a player's
control, graffiti, other stages.

## Outlines (2026-12-23)

A cel-shaded body part (Ninja chunk model: vertex chunk type 0x29, position + normal) carries its
outline in the same model: strips with flag bit 0 (not lit), untextured (0x40) or textured (0x41),
on vertices of their own, 0.05 to 0.105 units off the body along their normals (cosine -0.97 to
-1.0: they point inwards). That is about one console pixel for the player in play.

**Setting `outline`** (1 to 3, default 1 = nothing touched; menu: Display, Outlines; `Outlines` in
`src/jetsetradio.cpp`): hooks on the four model functions move the shell further out while the
model is drawn and put it back after. Corners at joints belong to the part drawn before; they are
found through the slot numbers. Checked at 3x against 1x: 182-185 outline strips moved a picture, no
other strip changed except one or two more or fewer drawn; blending with `smooth60` unchanged.
Not affected: lines drawn in textures (buildings, vehicles). Not looked at closely: pedestrians,
rivals, police.

## Grinding (2026-12-23)

Player state 4 (+0x80). Read from the code and a write log of a demo grind (frames 2300-2312).

| Address | What |
|---|---|
| `0x8C0209E0`, `0x8C020D40` | start of a grind; one step of it |
| `0x8C020BBC` | speed of the step: slope (+0x174) and friction, held within the top speed. Player +0xDC is the speed along the rail (negative: backwards), +0xD0 the velocity |
| stats (player +0x88) +0x70, +0x78 | top speed on a rail 3.3333 a step (the only value seen so far), friction 0.0065 a step on the flat |
| player +0x1E4, +0x78 | stance 0-5, picked at random at the start; its animation, table `0x8C10E260` (22, 26, 30, 34, 38, 42) |
| `0x8C0446B4`, `0x8C044874` | place / draw the star at one skate (task +0x18 player, +0x6C skate, +0x2C matrix, +0x70 shown); size = speed / 2.31, at most 1. Skate positions at player +0x768 |
| `0x8C027D30` | the pad in play: A, B, L and R only. X (0x400 in `0x8C2E616C`) is never read there |

**Setting `grind_boost`** (default off; menu: Mods, "Grind Boost (X)"; `GrindBoost` in
`src/jetsetradio.cpp`): X multiplies the speed by 1.2 (1.1 in the first session; owner wanted to feel it more) up to the game's top speed, picks another
stance and throws 16 sparks, drawn by the game's own star routine with a matrix and a draw tag
each. Nothing happens at the top. Off: 4,476 camera steps of demos equal the build before.
Tests: `JSR_BOOST_AT=F,F` presses at these vblanks, in demos too; `JSR_BOOST_LOG=1`.
The new stance is faded in over 8 steps (`JSR_BOOST_FADE=N`; 0 = the cut), see below.
Owner's first session (`work/play-boost1.log`): 39 grinds, 116 boosts, landing at 77 % of the top
speed (median). A boost at a crawl is tiny (0.55 -> 0.59 did not beat the slope).

## Skating backwards (2026-12-30)

Player +0x1DC is 1 while the character faces backwards. The pose (`0x8C03EFB4`) sets and clears it by the flags at
+0x1C of an animation's row (table under "How the player's animations change"; the second half is the backwards
version): 4 / 0x10 set / clear it when the animation starts, 8 / 0x20 when it ends.

| Address | What |
|---|---|
| `0x8C06BD94` | step on the ground (player +0x6C, state 0); `0x8C06BFEC` chooses the animation: 6 skating, 4 rolling, 12 braking, **15 the switch**, 16 turning round when standing |
| `0x8C01A6D8` | the stick went back and forward again in time (its last ten angles at +0x190, tilts at +0x1B4) |
| `0x8C06C1C4` | starts the switch: +0x210 (braking) and +0x218 = 0, +0x214 = 1, animation 15, +0x3D8 = 3 (the points three steps on), +0x228 = 1 (nothing else until it ends, 17 steps), +0x894 = 14 (the move, for a mission's list `0x8C0FF94C`) |
| `0x8C05B4A0` | points for a trick (r4 player, r6 kind; 5 = "Turn", by `0x8C05B2EC`): 10 to 100 by the length of the chain (+0x3D0; table `0x8C183FB8`), times 1 to 6. Clears +0x3D4, the way ridden towards the next points for grinding |
| `0x8C08E818` | a mission's list of moves to do (+0x610, inferred): the switch is done |
| `0x8C020AF4` | step on a rail (state 4). The game has no switch there; all six stances have a backwards version |

The step passes only A, B, L, R and the stick to the player (`0x8C027D30`), so Y (0x200) was free in play.

**Setting `quick_switch`** (default on; menu: Mods, "Reverse skating (Y)"; `QuickSwitch` in `src/jetsetradio.cpp`): Y
starts the switch without the stick move and the braking, with the points the game gives; it waits six steps
for its chance (before a landing). On a rail it flips +0x1DC and fades to another stance over 8 steps. It gives the
points of a turn, at most once in 34 vblanks as on the ground (owner), with +0x3D4 put back; the ride and the
grind's own points are unchanged. The game's functions are called with `QuickSwitch::call`: called plainly, the rest of
the hook was lost. Not in City Explore. Tests: `JSR_SWITCH_AT=F,F` (in demos too), `JSR_PLAYER_LOG=1`.

## Music player (2026-12-23)

The garage's music player is one VQ RGB565 picture, 1024x1024 (640x478 used), and a 128x128
ARGB4444 dial. Both are grey in the original (largest difference between a pixel's colours: 9 of
255). They are painted when they
are decoded (always since 1.3.0; before, setting `radio_colour`): `src/radio_colours.cpp`, our outlines and colours over the disc's own shading.

## How the player's animations change

`0x8C03EFB4` (r4 player) poses the player each step. When +0x78 (wanted) differs from +0x600
(posed), the pose shown last (+0x594) is copied to +0x590 and the new one (+0x58C) is mixed in:
weight +0x5B8, raised each step by the rate at +0x10 of the animation's row (`0x8C10C0C8`, 64
bytes per animation, second half when +0x1DC is set). Most moves with a fade have 1/6; **the
grind stances have 1, a cut**. +0x5AC is the frame, +0x604 the phase (0 first clip, 1 mix into the
loop, 2 loop). The boost lends the row an eased weight for the first step, puts it back, then
writes +0x5B8 itself; landing on a rail is still the game's cut.

## The follow camera (2026-12-22)

Task `0x8C01DCFC` (r4 camera task, player at +0x18). Per step: event camera (+0x10C), else by the
player's state (+0x80), then the result goes to the main camera `0x8C2EB1D0` through `0x8C02063C`.

| Address | What |
|---|---|
| camera +0x88 / +0xA0 | wanted eye / look point; +0x7C / +0x94 follow them by 0.3 a step (`0x8C020278`) |
| camera +0xC4, +0xD0 | angle the player's stick is read against (inferred: skating turns with it); extra height, 0-30 |
| `0x8C01E4E0` | main step: easing, routine for the player's state, wall rays `0x8C01E358` / `0x8C01E3DC` |
| `0x8C01F600` | state 0, normal: keeps the eye's direction from the player, distance held in 30-43, eye 18 and look point 14 above the feet. The camera only trails; it never turns behind by itself |
| `0x8C01F9A0`, `0x8C01FBF8`, `0x8C01FE28`, `0x8C020048` | states 3 (seen briefly before 6 and on its own), 4 and 6 (grinding, seen in the demos), 5 (not seen). All alike: the eye eases towards an angle fixed to the rail, around the look point |
| `0x8C01EC3C`, `0x8C01F108` | state 2 (inferred: graffiti); states 8 and 9 |
| `0x8C01F89C` | the L snap behind the player, asked for by player +0x84 |
| `0x8C0204F8` | places the camera anew |
| `0x8C027D30` | copies the pad to a player's input object; demos do not call it |

**Right stick** (`src/jetsetradio.cpp`, settings `camera_*`): hooks on `0x8C01F600` turn the eye's
direction on the way in and raise or lower the eye on the way out, before the easing and wall rays.
Held 1.5 s of skating after release, for as long as the player stands still; then the game's own
trailing takes over and the height eases back. The snap and the reset clear it. Only while the pad
feeds the player.

**On rails** (states 3-6, 2026-12-22) the turn is an offset on top: each step the routine gets its own
eye back (plus the platform's motion, player +0x820, added by `0x8C01E1FC`) and its own distance
(camera +0xBC, which the game measures from the eye shown: without that a lowered camera drifted from
30 to 96 units away). After release the offset holds 1.5 s, then eases to nothing, at most 5 degrees a
step. Off the rail the normal follow goes on from the direction shown. `JSR_CAMERA_DEMO=1` lets the
stick work in demos, for tests. Checked in four demo grinds by `JSR_CAMERA_LOG`: the game's own eye
equals the untouched run to 0.01, stick idle = 6,562 follow steps identical to the build before. The
demos show another camera, so the turned picture itself was not seen: owner check.

Checked with scripted input and `JSR_CAMERA_LOG=1`: full circle at 150 degrees a second (speed
50 %), eye 8 to 41 units above the feet, wall, L during a turn, 4:3 / 21:9 with `smooth60`; with the
stick centred the display lists equal the build before it (10 compared). Skating forward the camera
is behind again within 1.5 s; skating straight at the camera it stays in front, as in the original.
Owner played with a pad: camera, L and graffiti good (2026-12-22). Not checked: state 5, every stage.
The first street's GAME OVER on leaving the area is the game's own.

## Start-up screens

The boot task (step function at +0xA8, `0x8C0147A8` onwards) makes one task per screen and waits for
each to end; the next files load under them (task `0x7`), so it also waits for that.

| Screen | Task | Steps (state at +0x6C) |
|---|---|---|
| SEGA | `0xE`, update `0x8C01751C` | 1 fade in, 2 hold 60, 3 start fade out, 4 fading, 5 end; level +0x7C (1 = black), step +0x80, drawn while +0x88 |
| ADX, then the graffiti notice | `0xF`, update `0x8C024B6C` | ADX 0-4, notice 5-11: 1 / 6 fade in, 2 hold 60, 7 hold 150, 8 hold 300 more **or A / Start**, 3 / 9 start fade out, 4 / 10 fading, 11 end |

The ADX / notice fade is task `0x217` (pointer at `0x8C2C4530`): on +0x6C, colour +0x70, level +0x74
(1 = black), step +0x78; `0x8C020F5C` starts one and puts the level back to 0 or 1. Buttons:
`0x8C2E616C` held, +4 newly pressed (A = 4, Start = 8).

**A skips each screen** (owner, 2026-12-23; hooks `sega_screen`, `notice_screens`): a new press starts
the fade-out from the level of the moment. Start is left as it was: the scripted runs press it here.

The loader (task `0x7`, update `0x8C0167AC`) does one step (`0x8C016804`) a frame while `0x8C2EB5A4` is
set and task `0xB` is absent, else up to 20. The files of the next screens load under the SEGA screen
until about vblank 537, so skipping SEGA early leaves up to 4 s of black. Tried and removed: lowering
that word around the loader. The main loop (`0x8C014070`) neither draws nor waits for the display while
it is 0, so ADX and the notice ran past unseen, and loading only ended 1.2 s sooner.

## Title sequence

The title is played by the game itself: task `0x14` over a street with a real player (task `0x6A`)
who follows a recording. The player's character number (+0x7C) is 16, which with the flag
`0x8C2AFA00` set means "the boot task's": task `0x6`, +0x78. Numbers: Beat 0, Gum 1, Corn 2, Combo 3,
then in the program's own names CODE 4, NUTS 5, RECO 6, BIS 7, YO_YO 8, PENCH 9.

Boot step `0x8C015B68` sets it before the files load. With `0x8C2C42A8` (place in the order) at 0 it
copies the ten numbers from `0x8C105F64` to `0x8C2C42AC` and shuffles them; each title then takes the
next. The generator (`0x8C013A3C`, state `0x8C105300`) starts the same at every power-on, so the
first title was always Combo, then 7, 9, 2, 8, 6, 4, 5, 1, 0. The hook `title_character` starts the
generator from the console's clock for the shuffle only and puts it back as the shuffle would have
left it. `--rtc-seed` therefore gives the same character every time; `JSR_TITLE_CHAR=n` picks one.

**The recorded run is the best test there is of the maths** (2026-12-27): the player's place must equal
Flycast's to the last bit at every step. Until then our games started with the wrong rounding mode
(dreamcomp `engine/docs/boot-state.md`), the first step was already off in the last digits and the character ended
in a wall by the EXIT sign; rivals in races ran with the same wrong sums, and had a second fault of their own ("Rivals" below). Now 2,258 of 2,258 steps are equal,
random numbers too, with any character and with `smooth60`. Test: `JSR_PATH_LOG=1` here, `work/tools-path/flycast.lua`
beside a copy of flycast.exe, compared by `cmpath.py`.

## Rivals (2026-12-27)

In the boss tag fights the three rivals are tasks `0x6B` to `0x6D`, on the player's own step (`0x8C0199B4`). Each waits at a
spot until the player comes near, then skates the same route each time, probably recorded input (not traced). **Each has an
unseen camera and steers by it**, so the follow-camera routines run once for every skater (r4 camera, r5 skater;
`0x8C0204F8` gets only the camera). Our right-stick hooks turned all of them: a few hundredths of a unit at first, a wall or
the water some seconds later. Now they only act for task `0x6A` (`own_camera`). **Any hook on player code must ask whose
step it is.** Rivals that run together push each other a little; one alone keeps to the route as well.

Test: Poison Jam (stage 1, section 2) with `work/tools-path/save-poison-jam.bin`, `JSR_PATH_LOG=1` (lines `r`),
`JSR_PLAYER_WAY=file` moves the player along a given route; `flycast-rivals.lua` plays the same fight in Flycast, `cmpr.py`
compares. As a group all three equal Flycast's within the log's 0.02 units; with the stick held all fight long nothing changes.

## Garage tabs, stages and free camera (survey for the Explore modes, 2026-12-25)

- Garage: the screen to open is dispatched at `0x8C0218B0` (13 cases). Internet is case 7, `0x8C0219A4`, which
  calls `0x8C0E156C` (task `0x22B`; checked in play, case 5 / `0x8C04B84C` is another screen); here it only shows "You will need to use your browser
  disc". Scripted: from the garage `right@3960,a@4300`.
- Stage to load: boot task (`0x6`) +0x7C stage, +0x80 section; load lists `0x8C105708[stage]`, 16 bytes
  per section. Stages 0-2 have 12 entries, 3 has 4, 4 and 5 have 6, 6 has 1. Loading: boot steps
  `0x8C015538`, `0x8C0155C8`, `0x8C015640`.
- Starting a stage without the map and briefing: set boot +0x7C / +0x80, call `0x8C0EF47C` (task 8, the
  mission record), when task 8 is gone call `0x8C0F0108` (task 9, the stage files), then garage (`0x222`)
  +0x70 = 12. Without task 9 textures are missing; without task 8 the old record stays and other cities
  break. Stage 1 is Kogane, stage 2 is Benten (seen in their intro texts). Back to the garage: pause task
  `0x20` +0x6C = 4 with boot +0xAC = 5 (from the code). Explore uses the pause map's own "Back to the garage".
- A mission's opening scene is task `0x956` (step `0x8C04F170`): +0x6C = 17 / 18 while it plays; A in a
  scene marked skippable sets +0x6C = 19 and +0x8C = `*(*0x8C1837E8 + 8)` (`0x8C04F780`). Explore does that in
  every scene. Pause task `0x20` and clock `0x21` are made when the scene ends. Police radio text: `0x56`.
- **Stage 4 looped for ever in our build, in normal play too** (found 2026-12-26 with City Explore): `0x8C03E4B8`
  has a count table for stages 0-3 and reads the word behind it for stage 4: a saved return address. The
  console's is `0x8C......` (negative: no loop), ours `0x0C......`. Hook `nearest_spot` answers 0. The general
  cause stays: the translator emits return addresses without bit 31 (`emit.cpp`, `c.pr = pc + 4`).
- **The blue tint of Grind City belongs to the opening scene** ("two months ago"; task `0xA02`, draw
  `0x8C0FDDA4`, a sheet over the picture): made about 40 frames after the start, ended by the scene. A skipped
  scene leaves it on, in the garage and other stages too, so Explore ends it itself. It also turned plain blue:
  object `0x6BE` leaves the 3D library's control word `0x8C32FA00` at `0x4400`, and bit `0x4000` makes
  `0x8C276F54` swap the see-through and cut-out lists. Hook `city_tint` clears the bit first. Not a fault of
  normal play, as first noted here.
- The opening scene also moves the player in 0,0 1,0 2,0 4,0 5,0 (`kStarts` holds where it leaves them).
- **Zones**: a stage is cut into zones (`0x8C0C3368` registers them): now `0x8C2E4694`, count `0x8C2E468C`, lists
  of the zones seen from each at `*0x8C2E4698` (8 bytes an entry, list pointer at +4, ends at -1). Things are
  loaded and drawn by those lists. Gates (`0x8C0C347C`: callback, table) are upright rectangles; the zone tests
  are `0x8C0C2BF4`, with the player's place `0x8C2E474C`. Three rings around the camera leave things out: squared
  radius `0x8C2E45D0`, `0x8C2E45BC`, `0x8C2E45A8`. `0x8C0C32C8` = squared distance from the camera, mostly for
  choosing the near or the far model.
- **Exits**: gates and the stage's own script (commands from `0x8C059DD0`) end the stage with
  `0x8C0301E8(11)` (state of mission task `0x19`); the sign is task `0x5A`.
- Vibration starts in `0x8C0B0870`, a spoken message in `0x8C02D604`.
- **Who hunts the player**, by the step of their task (ids are handed out by the mission): made by
  `0x8C0703F8`; the list is in `end_unwanted`. Traffic is probably `0x8C089B38`, `0x8C08A13C`, `0x8C08A4AC`.
- 64 functions that only tables point to were not translated until seeds iteration 10 (mostly 3D library).
- Every camera seen reaches the picture through `0x8C02063C` (r4: position +0, direction +0Ch, view angle
  +1Ch). Writing it there (hook `camera_show`, test aid `JSR_FLY`) flies the view free of the player;
  traffic and people go on. Seen in the first Shibuya mission only.
- From 2,500 units up only the part of the city round the player is there: the rest is probably loaded
  by the player's place (not traced yet).
- Files: `STAGE1/2/3/5/6/LAST.AFS` cities, `PLAYER.AFS` 16 characters (`PLAY` + `PTEX`), `ENEMY.AFS` 27
  model + texture pairs, `MISSIONSET.AFS` 64 layouts (`JMSc`). Models look like Ninja chunk models with
  absolute addresses. No object names found on the disc.

### Drawing lists

Each picture is built in lists of fixed size in the last 2.2 MB of memory (from `0xAC5E6B40`), set once at
boot by `0x8C27DE9A`: solid 1,000,000 bytes, solid shadow 600,000, see-through shadow 400,000, cut-out
200,000 (see-through is not kept). A full solid list means an empty picture. **Directly behind the last list,
at `0x0C800000`, is the city's texture list** ("PTEX"), and the drawing library does not stop at the end: too much
in the last list writes vertices over it. That gave wrong textures, and a crash on leaving (owner, 2026-12-27).
So `draw_model` leaves a model out when a list lacks room for the largest one (`kModelRoom`; not needed since
the lists have 4 MB each). Limits `0x8C32F5C0/C4/CC/D0`, positions while drawing `0x8C32F7A4/A8/B0/B4`. One picture of a
whole city needs up to 4 MB (after a quick turn), so while exploring all four lists move to memory behind the
console's 16 MB, 4 MB each (`split_lists`, engine `DcMemory::extra_ram`, from `0xAD000000`). Before that they
shared the 2.2 MB, and what did not fit was left out: up to 140 models in a picture, seen as blinking buildings
(owner, 2026-12-27). The far ring now changes 5 % at a time; it used to fall back at once, which blinked too.

**Paused, for some pictures after, and when an opening scene is skipped, the game does not draw: it sends the
last picture's lists again**, up to the ends kept at `0x8C330758` (five words, in the order sent). A list
moved without its contents and end is rubbish, and the drawing library then waits ten vblanks for each later
picture (mask of finished lists `0x8C32F468` stays at 7, not 1Fh): the owner's freeze in Benten area 2. So
`set_split` moves contents and ends too, and never while lists are under way.

While exploring, a model's drawing counts an eighth of its processor time (`time_model`, engine `System::cheap`),
and the graphics chip is charged for 1 MB of lists at most (`Core::render_words_charged`): a whole city took three
vblanks a picture. The first way, turning the clock back after each model, was refused for 70 to 90 % of them (an
event had come in between) and stopped for good after eight models that left without the exit hook.

The PC has to keep up too: with everything drawn the owner's game ran at 0.8x speed with the sound running dry
(`work/play-explore6.log`, 2026-12-27), nearly all of it from the blended pictures of `smooth60` (dreamcomp
INTERPOLATION.md, "Very full scenes"). The disc runs eight times as fast while exploring (`Bios::disc_speed`), so
that the other districts arrive sooner.

### City Explore on Jet Tech (2026-12-27)

The owner's choice instead of the story missions: no rivals, hunters or police, and one entry for each city.

- **Section numbers** (boot +0x80): stages 0 to 2 have 0-3 story, 7 Jet Graffiti, **8 Jet Tech**, 9 Jet Crash. Jet Tech
  is **4** in stages 4 and 5 and **2** in the final stage (3).
- **Grind City's Jet Tech has no cars, people or trains** (its mission layouts hold none; owner, 2026-12-27). We use
  section **1** there, which opens the same way and has them: 10 cars, 62 other movers in Bantam Street, a train
  over the bridge about 25 s after the start.
- It opens on the map (task `0x1E`, step `0x8C035174`), and pause task and clock are made when a button closes
  it: `opening_map` presses Start for the visitor and does not draw it.
- **Episode number**: +0Ch of the mission's record (`*0x8C17F8E0`; read through `0x8C0421D4`). 1 to 20 are the
  chapters (the pause map loads their contents), 20h Jet Tech in the cities, 1Ah in Bantam Street, 0 in Grind
  Square and the final stage. **With 0 the pause map has no "Back to the garage"**: we write 20h there.
  Writing 1 gives millions of bad reads.
- **District textures**: a city's textures are in slots, loaded by `0x8C05E004` (r5 slot), dropped by
  `0x8C05E0CC`; states `0x8C2C6B40[slot]` (0 none, 1 coming, 2 there). Scenery of a district that is not loaded is not
  drawn. Gates load and drop them. Shibuya has 1, 2, 3, Kogane 1 and 2 (0 and 3 are 1 again), Benten 0 and 1; other
  numbers give bad reads. `load_districts` loads them all, `drop_district` keeps them.
- **The game stops while the district the player is in is not there** (loader step `0x8C05E1C4`: "Now Loading", player's step
  not called). A stage loads with the district of the mission's own start. Our start in Benten is in the other one (0), so
  arriving stopped for 76 vblanks with half the city missing (fixed 2026-12-31): hook `stage_loading` on the loading screen's
  step `0x8C0CA9F8` (state +6Ch; 12 = waits for the loader task `*0x8C1B4F18`) loads that district there too, about 24
  vblanks more of loading. In Shibuya and Kogane our start is in the district already loaded. `JSR_OWN_DISTRICTS=1` = without.
- **The final stage has no zones or districts**: no zone table (`0x8C2E46A8` = 0), zone -1. The game still asks for the zone's
  district at every step (`0x8C0C32F8`: table + 4 * zone) and so read `0xFFFFFFFC`, in the story missions too. Those were all
  of the "bad reads" counted there. The result is not used in that stage. Hook `zone_district` (2026-12-31) gives the same 0
  without the read, to the same cycle: story missions 0 and 1, Jet Tech and City Explore identical to before in every memory write.
- **They do not fit in the console's 8 MB of video memory**: Shibuya needs 344 textures and got 327, Benten 346 and
  342; the ones without room are drawn black. Loading only the nearest worked, but each change in Benten stopped
  the picture for 98 vblanks. So while exploring, textures go into 8 MB more behind the console's (`texture_room`,
  `texture_free`, on the library's allocator `0x8C221AE0` and release `0x8C229628`; engine `DcMemory::extra_vram`).
  The texture's address in a drawing command reaches 16 MB. The game's own heap and normal play are not touched.
- **Zone by place**: `0x8C0DD7F8` looks a place (`0x8C2E4770`, flag `0x8C2E476C`) up in the stage's volumes
  (`*0x8C2E477C`: list, count; 56 bytes each, box +0 / +0Ch, district + 1 at +28h, zone at +2Ch) and puts the answer in
  `0x8C2E4764`. The player's step hands the place over; `follow_zone` gives the camera's. Above the roofs there are
  no volumes: the nearest one counts. Without it: no ground, black sky, no traffic away from the start.
- **The player's collision is off** (`0x8C2E619C[1]`, a word per owner, cleared each step): it tests everything
  between the place of the last real step and here, so the farther the camera flew, the slower (60 to 70 % of the
  processor time, 3 to 5 vblanks a picture in Shibuya). Very probably slowed the first version as well.

### What City Explore hides

- Cars (steps `0x8C06B360`): not drawn when very near the camera (`0x8C06B950`), so that caller keeps the real
  distance; with 0 all traffic was invisible.
- Graffiti arrows, red and green: the call of `0x8C0B90D4` that returns to `0x8C03EC34`, not made. Setting
  `0x8C2AFA00` ("the game stands still", read by about 70 routines) during the draw hides them too, but a vblank
  in that moment lost a press of Start now and then.
- Floating spray cans: steps `0x8C04DEFC` (common, tasks from `0x79E`) and `0x8C0DC0F4` (special, from `0x81E`);
  the souls to collect: `0x8C0DBCC4`.
- Rival crews: tasks `0x6B` to `0x6D`, on the player's step; their arrows are part of their own drawing.

## Languages

2026-12-29. JET.BIN follows the console's language setting (flash): English, German, French, Spanish; Italian and Japanese
come up in English. Text files on the disc have a prefix per language. The save does not hold a language: one card came up in each
of the four. Setting `language`, from the next start (`PortInfo::languages`, engine `--language`). Checked by script: notice, title
menu, LOAD, loading, opening story, garage, briefing, pause map. The opening (100 s) has the same recordings in all four, shifted by one sample at most. Not
checked: later stages, tutorial, graffiti editor, system menu.

French "Chargement en cours" runs off the right edge at 4:3 too.

## The Explore sign

The garage's INTERNET sign (it opens City Explore) is painted over with EXPLORE from our own letter shapes
(`src/explore_sign.cpp`, `PortInfo::repaints`): a 256x256 picture with the white signs at the sides and a 512x512 one with the selected
sign, one pair per language. The caption below is text: `*0x8C800348` is the record of the garage's texts, loaded each time the garage opens;
its first pointer (+0x10) is this line. `explore_caption` replaces it only when it reads exactly as the original.

## Photo Mode (2026-12-30)

`src/photo.cpp`, `photo_mode()` in `src/jetsetradio.cpp`. In hook `draw_pass` (`0x8C0B34D0`) the step has been made and
is about to be drawn. Photo Mode stays there and lets the pass run again for each picture, with a camera of its own;
every run is undone (`ExtraPass`, as in Redraw 60). So the console's clock, sound, score and random numbers stand
still, and what follows is what would have followed: street and boss fight, three visits each, are the same to the
last memory write, sound sample and card byte as without. Only with a player (task) and not in scenes; in City Explore
the button takes a picture at once. The camera (task + `0x190`) goes round the player's chest (player + `0x854`),
14 to 70 units away (the game keeps 30 to 43); circles at both limits were complete in all five cities tried.

**The solid world**, as the collision pass `0x8C0B41E4` reads it. The lists are empty again when the step is drawn, so
their lengths are noted at its entry (hook `solids_pass`). Everything ends in strips of 36 bytes: box (smallest corner,
largest corner: not a sphere), +24 point numbers, +28 triangles (low half), +32 mask (1 floors, 2 walls, 4 rails; the
camera is stopped by 1 and 2), +34 kind of ground.

| Where | What | Shape |
|---|---|---|
| `*0x8C2F7B74`, task `0x8C2F7B78` | the city | 32 x 32 cells of (entries, count), 128 units wide, used again every 4,096 units. Entry of 16 bytes: points, strip, lowest and highest y, mask, z block << 8 / x block (cell number >> 5) |
| `0x8C2F7AA4`, full lists `0x8C2F7B6C`, last one's length `0x8C2F7B70` | things in parts (31 in Bantam Street) | +8 parts, +12 count, +16 box; part of 24 bytes: mask +2, mesh +4 (two sets of points, +16 says which) |
| `0x8C2F79D4`, `0x8C2F7A9C`, `0x8C2F7AA0` | other things (none seen yet) | tree: kind 1 = box with children, kind 5 = mesh |

Lists hold 50 x (root, owner, task); a task with a word at `0x8C2E619C` + 4 x id is off. Water is not solid: with
nothing below it the camera stays above the player's feet. With a wall close behind, it goes up and over the player.
Known: by the curved billboard in Grind Square the sign can fill the view (drawn where it is not solid).
Tests: `JSR_PHOTO_LOG=1`, `JSR_PHOTO_FAR=n`, `JSR_STAGE_PLAY=1` with `JSR_EXPLORE=stage,mission`; `work/tools-photo/`.
