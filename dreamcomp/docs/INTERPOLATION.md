# High frame rate: geometry interpolation

## Why not "matrix interpolation"

N64 ports interpolate matrices because the N64's RSP receives matrices and transforms vertices on
the GPU side, where RT64 can blend them. A Dreamcast game transforms every vertex on the SH-4 and
hands the PowerVR2 finished screen-space vertices: the display list holds no matrices. The
equivalent here is to blend the **geometry** of two consecutive game frames. The game's logic
keeps running at its own 60 Hz (series rule: never change the logic rate).

## Method

1. Each game render produces a decoded `Frame` (strips with screen-space vertices).
2. Strips of frame N+1 are paired with strips of frame N (`dream::render::match_frames`,
   `engine/render/include/dream/render/interpolate.h`): same parameter words and vertex count, in submission
   order, with a small lookahead for strips that appear or disappear.
3. An in-between frame is drawn with every paired strip's vertices blended at t = 0.5 (position
   and 1/w; texture coordinates and colours from the newer frame), unpaired strips as in the newer
   frame. HUD primitives do not move, so they blend to themselves.
4. Presentation: in-between frame, then the real frame half a game-frame later. One game frame of
   added latency (~16.7 ms). Only useful on displays above 60 Hz; off otherwise.
5. Camera cuts (median displacement far above normal) skip the in-between frame.

## Gates

| Gate | Measurement | Status |
|---|---|---|
| G1 Correspondence | `dreamcomp_ta_match` on consecutive fight frames: ≥ 95 % of vertices paired, displacement distribution plausible | **passed** 2026-10-05: 7 consecutive Soulcalibur fight pairs, 97.8-100 % of vertices paired, median 2-3 px / p90 5-13 px per frame; outliers are off-screen or behind-camera vertices (clipped by the game) and a few mispairs, so strips moving implausibly far are not blended |
| G2 Visual | in-between frames look like a frame of the game (no torn strips) on contact sheets of fights, menus, cuts | **passed for fights** 2026-10-05 (`DREAM_SHOT_INTERP=1` sequences: real, blended, real); menus/cuts not inspected frame by frame (23 cuts detected and skipped in 2700 frames). 2026-10-06: Daniel watched the `tools/slowmo.py` clips (pre-round camera sweep, fight action): the 120 fps side "much smoother", no glitches noticed |
| G3 Cost | per-frame matching + second render within budget on Iris Xe (`DREAM_PROFILE=1`) | **passed**: 0.03-0.10 ms per blend; unthrottled 3.9x real time with interpolation vs 4.1x without (scale 1) |
| G4 Pacing | 120 Hz output smooth (frame times even), audio unaffected | **partly measured** 2026-10-06: with `--present-mode immediate` the 60 Hz laptop panel no longer blocks the second present, and a fight runs at 1.0x real time with 1186 blended + 1192 real presents (~120/s), 0 audio underruns. Seeing the smoothness still needs a >60 Hz display. With vsync on a 60 Hz panel the second present blocks and the game runs at 0.5x, hence `fps = auto` (on only above 60 Hz). Before the pacing fix in `engine-changes.md` (2026-10-06) runs without vsync were not throttled at all |

## Tools

- `dreamcomp_ta_match A.ta B.ta [--window N]` — pairing coverage and displacement.
- `--dump-ta FILE --dump-ta-at-frame N --dump-ta-count K` — K consecutive display lists.
- `tools/slowmo.py` — half-speed side-by-side clip, 60 fps vs 120 fps with blended frames, for
  judging the motion on a 60 Hz screen (2026-10-06: pre-round camera sweep and fight action,
  180 frames each, every frame blended, no torn strips seen).

## Using it

Setting `fps`: `auto` (default: blend only when the window's display refreshes above 60 Hz),
`120` (always; on a 60 Hz panel this halves the game's speed), `60` (off). Engine flags:
`--interpolate`, `--interpolate-auto`. The end-of-run report prints an `interpolation:` line
(blended frames, cuts, paired vertices, strips not blended, cost). `DREAM_SHOT_INTERP=1` makes
every screenshot also write the blended frame before it (`screenshot-NNN-interp.ppm`).

## Implementation

- `engine/render/src/interpolate.cpp`: `match_frames`, `blend_frames` (cut detection on the
  median motion of paired on-screen strips, per-strip jump limit, depth range covering both
  frames).
- `engine/runtime/boot/boot_main.cpp` (`Live`): keeps the previous decoded frame (after the HUD
  correction, so the HUD blends to itself), renders the blended frame into a second offscreen
  target before the real one, presents it ahead of the real frame, which follows half a guest
  frame later. The renderer rotates four vertex buffers so two targets in flight never share one.

## 60 pictures from a 30 fps game (`--inbetween`, 2026-12-22)

For a game that draws every second vblank (Jet Set Radio). The first vblank of a new picture shows
the blend of it and the one before, the second the picture itself: one present per vblank as
before, so it works on a 60 Hz display and nothing sleeps or waits. It adds one vblank of delay
(16.7 ms). The game's logic is untouched. Port: `PortInfo::draw_tags = true` and hooks; setting
`smooth60` (default off; with `PortInfo::redraw60` it is on as `redraw`, `true` means the same there, and
`blend` gives blended pictures only, for tests).

**Pacing (2026-12-23).** A vblank with a new picture did all the work (tracking, blending, two
draws), the next none. Now the blend runs on its own thread from the end of `Live::render()`, and
the game's thread takes and draws it at the vblank (`finish_blend()`, under `fenv::HostScope`: the
guest's rounding mode there changes the picture). Textures are safe to draw later: the cache only
drops what the guest overwrote when the next render starts. Then each picture is held until the same
moment after its frame began (`EvenPresent`: about the slowest 3 % of the last 128 frames plus
0.5 ms), so all are one vblank apart instead of long, short, long. `DREAM_EVEN_PRESENT=0` turns the
hold off. Measured on Jet Set Radio at 1707x960, present mode immediate:

| | before | now |
|---|---|---|
| frames over 20 ms (demo, 4,599) | 34 | 4 |
| host time per guest frame p99 | 18.9 ms | 14.4 ms |
| pictures within 2 ms of 1/60 s after the last (stage; "before" = hold off) | 42.5 % | 98.7 % |
| pads read to picture shown, mean (same runs) | 5.2 ms | 10.4 ms |

All 2,512 blended and 2,586 real pictures of a scripted stage are the same as before
(`DREAM_PICTURE_LOG` thumbnails). `pacing: between pictures shown` in the run report is the measure.
A remote desktop session offers a slow display (32 Hz here): with vsync the game then runs at about
half speed; measure with `--present-mode immediate`.

**Very full scenes (2026-12-27).** A whole city in Jet Set Radio's City Explore has up to 75,000
vertices in a picture. One blend took 30 to 55 ms there, the game waited for it, ran at 0.8x speed and
the sound ran dry. Now: tracking, moving and the flash check are cut into pieces for several cores
(`render/parallel.h`; no piece touches another's results, so the picture is the same to the last bit:
the checksums in `DREAM_INTERP_LOG` are the test), and a blend that is not ready half a frame after it
is due is left out (`left out as late` in the report) so that the game keeps its speed. Heaviest
second of a Shibuya tour: 22.3 -> 7.7 ms a blend; worst picture 56 -> 14 ms. Real-time tests:
`--fast-until FRAME` races to the scene first.

**Switching in play:** host control `set_inbetween`, from the menu's Frame rate row (Original 30 /
Smooth 60), which replaces the usual one for ports with `draw_tags`.

Matching strips by their contents was not good enough there (21-91 % of vertices paired), so the
port says what it draws (`runtime/pvr/draw_tags.h`). `render/track.h` then finds where each vertex
was, best source first:

| Source | Used for |
|---|---|
| vertex number in the model's transformed vertices, handed over by the port | every model, also strips that were hidden before |
| strips of the same object aligned by material, texture coordinates and edge lengths | what is not drawn as a model |
| the model's rigid motion, fitted | corners made by cutting at the near plane |
| the camera's motion, fitted to the scenery | things not in the older frame; choosing between copies of a model |

Traps met, each seen in a picture before it was understood:

- Numbers alone hide faults: 94-99.9 % tracked still tore a character and covered the background.
  Sweep pictures and measure what is in the blended one but in neither neighbour.
- Exact tracking follows models across a camera cut: cuts are found from the camera's turn / travel.
- Fades and letterbox bars are nearer than the near plane: only what got nearer on the way is cut.
- `--screenshot-at` counts presented frames, about 40 behind guest frames.
- Flicker (owner, 2026-12-22: new areas, loading, fades) had five causes, found by comparing every
  picture shown with the two around it: things spinning 160 degrees per picture shrink to a dot half
  way (`keep_shapes`); corners the game cut at its near plane are not points of the model and must not
  be paired; shadow volumes have to move with the scenery (`blend_modifiers`); layers on one surface
  need the *same* motion, the camera's, when they stand still, also when two objects swap places;
  and the presenter rewrote its one descriptor set while the GPU could still be using it.
- Lines and pieces flashing (owner, 2026-12-22, after the fixes above): a pole beside the camera, beyond
  the right edge in one picture and the left edge in the next, stood in mid-screen between them
  (`drop_passed_by`; it must run before `blend_tracked`, which renumbers corners); and models the game
  stopped drawing left holes (`add_left_behind` keeps them for the blended picture, from a second
  tracking pass, newer to older, run on another core).
- Lines of light and shadow across the screen (owner's captures, the concrete channel): shadow volumes
  must stay closed. A game does not cut a volume at the camera but pins corners behind it to a distance
  of next to nothing; where a corner goes may depend on nothing but the corner (`blend_modifiers`).
- Gauges in several layers whose drawing mode changes all at once pair with nothing: they stay put, they
  are not scenery (`with_camera` in `track_vertices`).
- What the game cut away in the newer picture is missing half way (camera touching a wall or a car).
  Drawing the edge on past the cut covered the screen with a car door, so it is not guessed: a blended
  picture that shows surfaces or shadow neither neighbour has (`cover` / `compare`, a 40 x 30 grid,
  transparent surfaces counted too; limit 1.8 %, shadow 0.6 %, more when the view moves fast) is not used, and the real one stays for both vblanks.
- Rare texture flickers (2026-12-23): two objects that change places were missed when their point
  buffers still held points of another model: only the points the strip uses are compared now, and two
  are enough when the near plane cut the rest off. An object that has faded in moves from the
  translucent list to the opaque one: it is looked for in the list it left (`other_mode`).
- Rare judder (2026-12-23): in play, most refused pictures were refused for one shadow volume right at the
  camera. The older frame's volumes, moved forward, are then tried before the picture is given up
  (`BlendStats::other_shadows`).
- False camera cuts (2026-12-23): with only far, flat scenery in view the fitted camera motion can put the
  camera anywhere (29 units, with 0.3 pixels of motion on screen). A jump while most points are within a
  pixel of where they were is read as standing still (`common_motion`).
- Juddering shadows (owner, 2026-12-23): volumes followed the camera only, so the shadow of anything that
  moves stepped at 30 while its caster moved at 60 (typically 1 pixel off at 480 lines, 3 to 27 in the worst
  tenth of pictures). `ModifierTriangle` now carries `tag` / `draw`; when every corner of a draw's
  volumes is one of its points, each corner goes half way to where that point was (`shadow_partners`,
  `blend_modifiers`). Equal corners get equal places, so volumes stay closed.
- Cost (2026-12-23): most of a blend was one hash map per draw over 40,000 points; `PointTable` (flat, same
  results to the bit) takes about 40 % off the tracking. Tried without gain on a hybrid processor
  (i7-14700F): keeping the process on the fast cores and out of power throttling.
- A floor drawn over what is painted on it (owner, 2026-12-27): layers 0.3 % apart in depth, followed in two
  ways that disagreed a little. (1) A model whose function was interrupted by a thread switch never reached
  its exit hook, so its points were missing and it followed the camera only: a port must close it at the
  next model (Jet Set Radio: one in 1,500). (2) The fitted camera motion was off by 0.1 to 1 unit: it is now
  refitted to the half of the points that agrees best (574 instead of 57 of 1,460 within 0.02 pixels).
- Choppy ground on the railway (owner, 2026-12-28), two causes. (1) The fitted camera motion was off, by 0.7 units
  in a typical picture: a point counted as standing still when it was within a pixel of its place, and a distant
  train that comes nearer is, while being 4 units off in depth and far enough away to pull hardest. Things not
  followed by number (the deck) then landed 40 pixels off. Closeness counts now, in depth as well (`stray`): of 709
  pictures with a turning camera that stands still, the fit moved it by more than 0.1 units in 587 before, 18 now.
  (2) The flash check looks at 40 x 30 points; over slats and gaps it met surfaces its neighbours show, but not at
  their points. It now looks closer before refusing (`closer` in the log). Refused there: 104 -> 8 of 709. Area of the
  blended pictures unlike both neighbours: 0.70 % -> 0.007 %. Check: `JSR_CAMERA_LOG` against `travel` in the log.
- Frame rate drop on the stage map (owner, 2027-01-01): 41 to 44 pictures a second while the GG sign was highlighted.
  The camera's motion comes from models that exist once; there that is mostly the turning sign, as the other icons are
  copies. Its turn passed for the camera's (35 to 80 degrees), so a third or more of the blends were refused as cuts.
  After a jump all models are now asked: more than half of the points exactly where they were means a camera that
  stands still. On the map 78 % and more, in eight other scenes at most 19 % (17.5 % at a real cut).
- Known and left alone: something that turns about half round between two pictures gets thin half way
  (a person turning on the spot). Drawing it unblended instead was tried and made other pictures worse.

`DREAM_PICTURE_KEEP=FROM:COUNT:PREFIX` keeps the pictures of those vblanks whole (`B` between, `R` real).

To look for flicker: `DREAM_PICTURE_LOG=file` in a windowed run, then `tools/flicker.py file`. It lists
the shown pictures least like both neighbours. Fast turns and things passing close by score too: look
at the pictures before believing a number. `DREAM_INTERP_LOG=1` prints one line per picture, `flash` where
the check turned one down. The log sees what is drawn, not what the display does with it.

## Drawing a scene again (`ExtraPass`, 2026-12-29, experimental)

Instead of blending two finished pictures, a port can have the game draw a scene a second time. From an entry
hook on the game's draw function it calls `ExtraPass::get().run(c, fn, prepare, collect)` (`runtime/extra_pass.h`):

- The clock and interrupts are held; a function that waits for either, or makes a system call, is stopped.
- What goes to the TA lands in `list`, with its labels in `tags`. Lists the game builds in RAM are copied in
  `collect`, before memory is put back. Other device writes and stores to video or sound memory are dropped
  and counted.
- RAM is put back by copying all of it (about 0.8 ms each way), as are on-chip memory, the store queues and the CPU.
- State that a port's own hooks keep in C++ is the port's to put back.
- `prepare` runs before the draw and may write to the guest's RAM too (move everything half a step back): it is undone.

To show the result, the port sets `wanted`, passes each list to `add_list` in `collect`, and sets `ready`. With
`--inbetween` that picture then takes the place of the blended one. When the port sets no `ready`, the two real pictures are
blended as usual; for that it must set `draw_tags().keep_points` before the real draw. The first picture after a redrawn one
has nothing to blend with and is shown twice. `DREAM_INTERP_LOG=1` says for each whether it equals the real one, which it must
when nothing was moved. Jet Set Radio's use of it: the phase 2 findings in that port's repository.

`expect` and `picture()` compare the caught list with the game's next picture. To prove a port's pass harmless,
compare `--write-hash` files with and without it: the hash of every store must agree at every vblank. In Jet Set
Radio the player's path did not show a pass that was left undone; the hash, the sound and the pictures did.
