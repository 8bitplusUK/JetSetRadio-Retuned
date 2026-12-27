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
| Stage map icons | flat layers of 3D art at 1/w 0.0020, a few 1e-6 apart, opaque list, intensity colour mode with junk (up to 20.0) in the vertex intensity: relies on the hardware saturating it. Scripted: from the garage `a@3960`, map at frame ~4300 (2026-12-22) |
| Handler table | `jsr @r0` at 0x0C030814 calls through 58 words at 0x8C1769A4 (42 handlers, P1 addresses): all seeded (iteration 6) |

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

**Setting `smooth60`** (default off; menu: Display, Frame rate, "Smooth 60"; dreamcomp `docs/INTERPOLATION.md`). Hooks:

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

## Music player (2026-12-23)

The garage's music player is one VQ RGB565 picture, 1024x1024 (640x478 used), and a 128x128
ARGB4444 dial. Both are grey in the original (largest difference between a pixel's colours: 9 of
255). **Setting `radio_colour`** (default on; menu: Mods, "Colourful radio") paints them when they
are decoded: `src/radio_colours.cpp`, our outlines and colours over the disc's own shading.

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
in a wall by the EXIT sign; rivals in races ran with the same wrong sums (another cause as well: "Rivals"). Now 2,258 of 2,258 steps are equal,
random numbers too, with any character and with `smooth60`. Test: the player's place logged at each vblank here and in
Flycast (by its `flycast.lua`), compared step by step.

## The player's own graffiti

Saved to the memory card as `JETSET___SMA` / `LAR` / `XLA` (128x128, 256x128, 512x128). Large, read from a file the
game wrote: 128-byte header, one icon (data from 0x280), a text length and "YOURS", a second text, then just before the
picture a mask of one bit per pixel (width x height / 8 bytes, lowest bit = leftmost pixel, 1 = painted), a 32-bit
length, and an ordinary JPEG. The bytes after the JPEG are left over from memory. The same order holds for the other sizes.
The game draws the design into a texture (ARGB4444, `FB_W_SOF1` bit 24), reads it back from video memory and makes the
JPEG and the mask from it. Until 1.1.3 the engine did not write such pictures back: black JPEG, empty mask (GitHub issue 1).
In the list they are green squares marked E after the game's own.

## Grind City (2026-12-26)

- **Stage 4 (Bantam Street) looped while loading**: `0x8C03E4B8` has a count table for stages 0 to 3 and reads
  the word behind it for stage 4, a saved return address. The console's is `0x8C......` (negative: no loop), ours
  `0x0C......`. Hook `nearest_spot` answers 0. The general cause stays: the translator emits return addresses
  without bit 31 (`emit.cpp`, `c.pr = pc + 4`).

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
