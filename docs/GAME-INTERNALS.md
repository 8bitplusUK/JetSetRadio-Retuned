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
not 60 drawn frames. Whether game logic also steps at 30 Hz, and how it is timed, is not known yet;
a real 60 fps mode needs that first.
