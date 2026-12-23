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
