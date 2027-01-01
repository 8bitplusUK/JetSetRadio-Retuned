# Frontend

What a player sees around the game, laid out like Daniel's N64 recomp ports (RecompFrontend
style, reproduced in dreamcomp's own RML/RCSS; none of RecompFrontend's files are used). Built with
[RmlUi](https://github.com/mikke89/RmlUi) (Daniel's choice).

| Part | Where | What |
|---|---|---|
| Launcher | its own window before the game (SDL_Renderer) | banded backdrop (or the port's art), title, centred list: **Load Game** (→ **Start Game** once a verified disc is loaded), **Controls**, **Settings**, **Mods**, **Quit**; disc status in one line under the list; version bottom-left |
| Settings panel | over the launcher, and **in game over the running game** (rendered at window size, blended on the GPU) | large translucent modal: tabs **General / Controls / Graphics / Sound / Mods**, **Quit Game** (asks "Quit Soulcalibur?", Cancel focused) and **×** top right; option rows left, the focused/hovered option's description right; prompts and **Apply** at the bottom |

## Using it

| Start | What happens |
|---|---|
| no arguments (double-click) | launcher, then the game with the saved settings |
| `--launcher [flags]` | the same, keeping the other flags (e.g. `--settings`, `--vmu`) |
| `--no-launcher` or `DREAMCOMP_NO_LAUNCHER=1` | straight into the game |
| other flags | no launcher (test runs, `dc.py run/report/shots`); the in-game panel still works |
| `--launcher-screenshot F.png [--launcher-screen NAME] [--launcher-size WxH]` | renders `launcher` and `settings/<tab>` to `F-<screen>.png` (or `F.png` for one) and exits; nothing is saved |

In game: **Escape** or a pad's **Select/Back** opens and closes the panel (on the tab used last,
General at first). **The game keeps running**; while the panel is open the keyboard and pads drive
the panel and the game sees its buttons released. Start stays the game's. **F1** opens the HUD
editor (docs/HUD.md: per-element anchors over the running game) in the same overlay, **F2** the
same editor as a list with an anchor dropdown per element; it no longer
opens the engine's binding screen. Escape no longer quits; Quit Game (confirmed) or closing the window does,
through the normal stop path (report, settings, memory card). `DREAMCOMP_NO_OVERLAY=1` turns the
in-game panel off.

Quit Game is scriptable for regression runs: `scenario.py fight --speed real --env
"DREAMCOMP_OVERLAY_KEYS=@3700,esc,wait,wait,click:p-quit,wait,wait,click:modal-quit"` must end
with `stop: the window was closed` and no `crash:` line. 2026-10-06: a crash in RmlUi on exit (the
HUD editor outlived `Rml::Shutdown`) reproduced this way with `--set latency=low` and fixed; the
hang Daniel saw once (game thread still spinning in the frame wait after Quit Game) did not
reproduce with the default, `latency=low`, `fps=120` or `frame_timing=exact`.

### Tabs

| Tab | Rows | Applies in game |
|---|---|---|
| General | Rumble strength (slider, 0 = off), Frame rate (Auto/120/60), Frame timing (Match display / Exact 59.94 Hz; docs/PACING.md), About (credits; opens the read-me) | rumble live; frame rate next start |
| Controls | RecompFrontend's layout, below | bindings: at once |
| Graphics | Resolution 1–8×, Anti-aliasing (Off / Smooth edges, setting `aa`), Outlines (`PortInfo::outline`: Original to 3x, setting `outline`), Frame rate (ports with `draw_tags`: Original 30 / Smooth 60, or with `PortInfo::redraw60` Original 30 / Redraw 60, the default there; setting `smooth60`, read by `frame_rate()` in settings.h, live; a game that stays below 93 % of full speed for 15 s with added pictures shows one message that points here, `slow_watch.h`, test `DREAMCOMP_TEST_SLOW=ms`; other ports: `fps`), Aspect ratio (Original / Expanded, as in the N64 recomps; Expanded only with `PortInfo::widescreen`), Window mode, Render GPU (Automatic, then each graphics card; only with more than one; setting `gpu` = `auto` or the name), Stats (Off / FPS / Full, setting `stats`, live; "Stats" below), Latency (Standard / Low; Windows only; docs/PACING.md), HUD layout (Original = 4:3 centred / Expanded = anchored to the edges; never stretched; with `PortInfo::hud`) | aspect, window mode, HUD live; resolution next start |

**Aspect ratio.** `aspect = original`: the console's 4:3 picture, black bars when the window is
wider or taller, never stretched. `aspect = expanded`: the game's view is widened to the window's
own shape (between 4:3 and `PortInfo::max_aspect`; bars only outside that range); resizing or going
fullscreen rebuilds the render target at the new shape once the window has held it for 15 frames
(`Core::follow_window`, `HostControls::set_render_aspect`). There is no stretch or crop mode any
more. Older settings values read as: `4:3` -> original, any other ratio -> expanded.
| Sound | Master volume, Loud sounds (Original = the console's hard clipping / Softened = `--soft-clip`) | live |
| Mods | `PortInfo::extras` (gameplay options the port offers, on / off, default off); Texture pack, Open texture folder, Dump textures, mods list (on/off, ▲▼ order, first wins), Open mods folder | next start |

Option rows copy RecompFrontend's radio rows: the name, then every choice in a row; the selected
one white and underlined, the others dim, unavailable ones greyed out (aspect ratios beyond
`PortInfo::max_aspect`; HUD layout while the HUD fix is off or the picture is 4:3). Up/down moves to
the nearest row, onto its selected choice.

**Values take effect on Apply.** There is no discard: closing the panel keeps unapplied edits,
marked with a dot and "Not applied yet", for next time. In game, rows that only take effect at the
next start carry a *Next start* badge and say so in the description. Loading a disc is an action,
not a setting: a verified disc is remembered at once; a wrong release or unreadable image is
explained in a message and not kept.

### Controls tab

Copied from the N64 ports' RecompFrontend Controls tab (Wave Race 64 configuration):

| View | Contents |
|---|---|
| Player cards | one box per player (`PortInfo::players`, Soulcalibur 2): "Player N", a large PromptFont device glyph (gamepad U+243C / keyboard U+243D), the device name; **Edit Profile** (disabled with no controller). Player 1 = keyboard + controller 1; player N = controller N, in connection order |
| Mappings | "Editing: Keyboard/Controller profile" + **Go back**; one row per Dreamcast input (Analog Up/Down/Left/Right, A, B, X, Y, L/R Trigger, Start, D-Pad ×4) with **two binding boxes** (either one drives the input) and a round ✗ that clears both; footer: controller/keyboard switch and **Reset to defaults** |

Bindings show as PromptFont glyphs with RecompFrontend's code-point table
(`recompinput/src/input_types.cpp`: Xbox-style face buttons, A = U+21A7, sticks, triggers, keyboard
letters as U+FF21…, F1–F12 as U+2460…, PromptFont's swapped up/right arrows); a key PromptFont has
no glyph for shows its name. Click a box (or Enter / A on it): it turns red and the next key
(keyboard profile) or button / stick direction past half travel (controller profile) is bound;
Escape, a pad's Select, or a click elsewhere cancels. Changes are written to the bindings file at
once (the engine's per-user `bindings.txt`, or `--bindings`) and the running game reloads it
(`HostControls::reload_bindings`). No Apply, as in RecompFrontend. Bindings are per device type, not
per player: every controller uses the controller profile. The menu keys (Escape / Select) are fixed.
The engine's own binding screen is no longer reachable from F1 (the HUD editor took the key);
the Controls tab covers everything it did.

### Input

| Action | Keyboard | Gamepad | Mouse |
|---|---|---|---|
| Move | arrows | d-pad / left stick (repeats) | hover (moves the description) |
| Choose an option | ← → between the choices, Enter selects | d-pad ← →, A selects | click the choice (greyed ones are unavailable) |
| Slider | ← → on the row | d-pad ← → | click on the bar |
| Activate | Enter / Space | A | click |
| Close / back / cancel | Esc / Backspace | B (in game also Select) | × |
| Tabs | Q / E | LB / RB | click |
| Start Game (launcher) | — | Start | — |

Focus moves by the frontend's own spatial search (RmlUi's `nav: auto` does not cross scroll
containers) in regions: launcher list; panel tab bar, rows, footer; dialog buttons.

## Settings keys

`disc`, `scale`, `aspect` (`original`/`expanded`), `fullscreen`, `fps`, `frame_timing` (`display`/`exact`), `latency` (`standard`/`low`), `rumble`, `camera_stick`, `camera_speed` (percent), `camera_invert_x`, `camera_invert_y` (Controls page, only with `PortInfo::camera_stick`; live), `trigger_ramp`, `stick_deadzone` (`original` / percent of a round one; Controls page, only with `PortInfo::pad_feel`; live), `trigger_pull` (`original` / `short`; only with `PortInfo::trigger_pull`; live), `volume`, `clip`, `hud_fix`,
`hud_layout`, `picture_folder` (last folder a picture was chosen from), `texture_pack`, `dump_textures`, `mods` (ARCHITECTURE.md § Settings).

## How it is built

| Piece | Where | Notes |
|---|---|---|
| CMake | `cmake/DreamcompFrontend.cmake`, from the root `CMakeLists.txt` when `DREAMCOMP_FRONTEND` (ON), SDL3 is found and the Vulkan renderer is built | otherwise the game starts directly; `DREAMCOMP_WITH_FRONTEND` is defined for `dreamcomp_core` |
| FreeType `VER-2-14-3`, RmlUi `6.3` | `FetchContent` at configure time (shallow, pinned) | static; `Freetype::Freetype` aliases the fetched target |
| Fonts | Inter 4.1, PromptFont 1.10, downloaded with SHA-256 checks | OFL-1.1, licences shipped beside them |
| Page | `frontend/launcher.rml` (skeleton), `frontend/dreamcomp.rcss` (theme) | screens generated in `src/frontend/menu_ui.cpp` (`MenuUi`, one class for both hosts) |
| Pre-game host | `src/frontend/launcher.cpp` | SDL window + RmlUi's SDL_Renderer backend; file dialog; screenshots |
| In-game host | `src/frontend/overlay.cpp`, `soft_render.cpp` | RmlUi re-initialised with a CPU RenderInterface; laid out in the part of the frame the window shows (fit mode), 1 dp = 1/720 of it |
| Logic | `src/frontend/launcher_model.{h,cpp}` | `dreamcomp_launcher_tests` |
| Engine hooks | `host_ext.h` overlay methods + `HostControls`; `Window::event_filter`, `set_pad_menu_button`, `set_game_input_blocked`, `request_close`; `--volume` | generic; ledger rows in engine-changes.md |
| Version | `dreamcomp_add_port` generates `<id>_port_version.cpp` from the port project's VERSION | shown bottom-left |

**Threads.** With a window, the main thread only pumps SDL events (`Window::pump_events`) and
the title runs on its own thread, so moving or resizing the window (a modal loop on Windows) does
not stop the game; `DREAM_SINGLE_THREAD=1` puts everything back on one thread. The in-game menu has
a third thread of its own: RmlUi input, layout and rasterising (10-15 ms per redraw at window size)
run there, so navigating the menu never costs the game a frame. The game thread only queues events
(`Overlay::on_event`, deciding by event type whether the menu takes them), picks up the newest
finished image (`render_window`, `draw` for test screenshots) and runs what the menu asks of the
game -- Apply (`OverlayContext::applied`), Quit, the binding screen, reloading bindings -- at its
next vblank or present. `Settings` has a lock for the two threads.

**Cost while open** (Iris Xe): the panel is blended over the game on the GPU and redrawn on the
overlay thread only when it changes. Fight scenario with 40 key presses in the open panel: frames
over 20 ms 48 -> 4 after moving RmlUi off the game thread (the rest: first open, stage load).

## Automated checks

`--launcher-screenshot` as above, plus environment test aids:

| Variable | Where | Effect |
|---|---|---|
| `DREAMCOMP_LAUNCHER_KEYS="down,enter,pad:a,click:<id>,shot:<png>,drop:<file>,drag:<id>:<dx>:<dy>,..."` | launcher window | scripted input through the real handlers, 150 ms apart; quits 1.5 s after the last |
| `DREAMCOMP_OVERLAY_KEYS="@FRAME,esc,wait,shot:<png>,pad:rb,click:<id>,drag:<id>:<dx>:<dy>,space,..."` | in game | from guest frame FRAME, pushes SDL events into the window's queue (same path as real input); `shot:` writes the composited frame; `select:<id>:<value>` sets a dropdown as if chosen (HUD list `sel-N`); keys include `f1`, `f2`; `drag:` presses 20 px inside the element's top-left corner and releases dx, dy context pixels away (the HUD editor's panel: `drag:panel:600:-250`). Note: a `shot:` right after a click once showed a different 3D frame than later shots of the same pause (test path only; unexplained) |
| `DREAMCOMP_LAUNCHER_DRAFT="scale=4;mods=a,b"`, `DREAMCOMP_LAUNCHER_PADS="Name;Name"`, `DREAMCOMP_LAUNCHER_FOCUS=<id>` | screenshots | unapplied values, stand-in pads, focus |
| `DREAMCOMP_OVERLAY_PROFILE=1` | in game | composite / render times every 2 s |

## Customising it in a port

| What | How |
|---|---|
| Title, subtitle | `PortInfo::title` (else `[game] title`); `[game] product` / `region` |
| Version | the port project's `VERSION` |
| Art, colours | `dreamcomp_add_port(... LAUNCHER_DIR <dir>)`: `art.png` is drawn over the backdrop; `port.rcss` is linked after `dreamcomp.rcss` |
| Title logo, short launcher (2026-12-15) | `title-logo.png` in the port's frontend folder, when it ships one, replaces the title text on the launcher (`#l-title.logo` > `#l-logo`) and in the console header (`#ctitle.logo` > `#ctitle-logo`); the section column's foot logo (`game-logo.png` / red wordmark) is then left out. Size both in `port.rcss` (an `<img>` needs an explicit width and height, and so does its flex box). `PortInfo::launcher_minimal`: the launcher lists Start Game, Settings, Quit (Controls and Mods stay Settings tabs; no hidden items in pad navigation). Outtrigger uses both. |
| Icon | `dreamcomp_add_port(... ICON <png> ICON_ICO <ico>)`, see below |
| Panel layout | `PortInfo::menu_layout = "console"`: the settings panel becomes a full page (`#panel.console`): header (`#chead`: title and subtitle), section pills down the left (`#ptabs`, `.tdot`; order Display, Audio, Controls, Mods, About; General's rows move: rumble to Controls, frame rate and timing to Display, the credits to About; `#cleft` holds the pills and, at its foot, the port's the port's optional game-logo.png (in its frontend folder) or the title as text), a main card (`#pmain`) whose option rows render as `< value >` rows (`#prows.tiles .prow.tile`, act `rcycle:`/`rprev:`/`rnext:` stepping the enabled choices) with the focused option's help under them (`#pdesc`), a side column (`#paside`: `.acard.dark` updates placeholder, not focusable, no update service exists; `.acard` build facts; `art.png` as `#clogo`) and the footer (hints, Quit Game, Back, Apply). Same regions (`#ptabs`, `#prows`, `#pfoot`), so focus and descriptions work as before; up/down step through tiles in reading order, left/right on a tile changes it, left from a tile goes to the section list. Ships with no styling of its own: the port's `port.rcss` provides it (Outtrigger's is the reference, with a `@media (max-aspect-ratio: 3/2)` block for the in-game panel, which is laid out in the game's 4:3 picture) |
| Action layout (2026-12-21) | `PortInfo::menu_layout = "action"`: the console layout (same rows, tiles, help, Updates card, behaviour) in the "Action HUD" frame: one header row `#chead` = `#ctitle` (title, or title-logo.png as `#ctitle-logo`), `#cheading` ("SETTINGS"), `#ptabs` (the sections as a tab bar, no dots); `#cbody` = `#pmain` + `#paside` (no `#cleft`); side column: `#cbuild.acard.build` first ("GAME BUILD", the port's version as `.cver`, framework and build date), then the Updates card, then `art.png`; footer buttons Apply, Restart (`.button.prestart`), Back, Quit (`.button.pquit`). Navigation: left/right along the tab bar, down from it into the options, up from the first option back to it. Jet Set Radio's `port.rcss` is the reference (shapes as tinted image decorators: `image-color` over white sprites, since neither menu renderer has clip paths or gradients) |
| Menu key | `PortInfo::menu_key = "F1"` (SDL key name; default Escape): that key opens and closes the in-game menu, and Escape goes to the game (ports whose game reads the keyboard). With F1 as the menu key the HUD editor moves to F2 (outlines) / Shift+F2 (list) |
| Pause in menu | `PortInfo::pause_in_menu`: the game holds (clock, sound, logic; `Extension::guest_paused`, the HUD editor's pause) while the in-game menu is open; the HUD editor keeps it running. Verified on Outtrigger: 1200 real-time frames took 4.0 s longer with the menu held open for 27 script steps (27 x 150 ms) |
| Smaller menu in fullscreen | `PortInfo::menu_fullscreen_scale = 0.7`: while the game is fullscreen the in-game menu is laid out at that size (never under 640 px tall) and `body.compact` lets port.rcss place the panel, so the paused game shows around it. In a window the menu fills the picture as before. `DREAMCOMP_MENU_SMALL=1`: in a window too, for tests (2026-12-23) |
| Mouse and keyboard by default | `PortInfo::kbm`: the play path (double-click, `--launcher`, `--window`) adds the engine's `--kbm` (Dreamcast mouse on B, keyboard on C) unless `--kbm` / `--mouse-port` / `--keyboard-port` is given. For games that support both natively (Outtrigger) |
| Session log, no console | Windows, a bare launch whose console belongs to it alone (double-clicked), or with no console window (restarted from the menu): output goes to `last-session.log` in the settings folder, unbuffered, and the console window closes. Started from a terminal: unchanged. Method: `CreateFileW`, `FreeConsole`, then `_dup2` onto descriptors 1 and 2 plus `SetStdHandle`. A first try with `freopen` before `FreeConsole` lost every line written after it (2026-12-13; cause not isolated) Linux (2026-12-23): a bare launch with neither stdout nor stderr a terminal and stdout not a regular file (menu entry, file manager, Restart) writes the same `last-session.log` under `$XDG_CONFIG_HOME` (default `~/.config/dreamcomp/<id>/`); from a terminal or with output redirected to a file, unchanged. Verified on Outtrigger (Ubuntu 24.04): `setsid exe < /dev/null > /dev/null` wrote the log with the update check's line |
| Updates | `PortInfo::update_repo = "owner/name"` (`include/dreamcomp/update.h`, `src/frontend/update_check.cpp`): when someone plays (not in reports or menu screenshots) one background WinHTTP GET to `api.github.com/repos/<repo>/releases/latest` (5 s timeouts; dreamcomp's only network access apart from online play below; setting `check_updates = false` stops it, the card's "Check at start" button toggles it). The console layout's Updates card shows the state (checking, latest tag, up to date, none yet, not reached) and the start-up hint adds "Update available: vX". "Update now" (`#u-update`, act `ask-update`, then `update`) starts `<exe dir>/../update.ps1 -WaitPid <pid> -Tag <tag>` in a new console and quits; without that script (a developer build) the button is disabled. Card buttons are reached from the footer's last button with Right. Tests: `DREAMCOMP_UPDATE_URL` = an http(s) URL or a JSON file replaces the request Linux (2026-12-23): the GET runs the `curl` program (posix_spawnp, `-w` appends the HTTP status; exit 127 = "curl is not installed"); Update now looks for `update.sh` + `install.sh` instead of the .ps1 pair and starts `bash update.sh --wait-pid <pid> [--tag T]` in the first terminal found (`$TERMINAL`, gnome-terminal, kgx, ptyxis, konsole, xfce4-terminal, mate-terminal, tilix, alacritty, kitty, foot, xterm, x-terminal-emulator; none: adds `--yes` and runs without a window), in a new session so it outlives the game. The card's hint names `update.sh`. 2027-01-01: on Linux the request is the list of releases (`/releases?per_page=30`) and only tags ending in `-linux` count, the newest of them: a port publishes its Linux versions as separate releases, never as GitHub's "latest" |
| Online play | `PortInfo::online`: an **Online** tab (console layout: "Online play", before About; hidden for other ports, `tab_shown`) with `online` (Off/On, default off) and `online_dns` (default `dns.flyca.st` = Dreamcast Live; another value from settings.ini is offered as a second choice). Both take effect at the next start: the play path adds the engine's `--bba --bba-dns <online_dns>` unless `--bba` / `--bba-offline` is given. A session started with `--bba` (`Core::online_`, `OverlayContext::online`) never opens the in-game menu or the HUD editor -- menu key, pad Select/Back and F1/F2 are ignored, because pausing would stall the match for the other players -- and the start-up hint says "Online play: the menu is off until you quit". Verified on Outtrigger 2026-12-14: test settings file with `online = true` -> `--bba`, DNS dns.flyca.st, "online play: the in-game menu is off"; a scripted F1 (`DREAMCOMP_OVERLAY_KEYS=@150,f1`, delivered through SDL's queue like a key) did not open the menu. The hint's wording was not seen in a screenshot (engine screenshots exclude the overlay) |
| Start-up hint | `PortInfo::menu_hint_seconds = 5`: "Press <key> to open the menu" in a translucent strip along the bottom (`#mhint`, `.mkey`; port.rcss styles it) from the first frame, fading over the last 0.6 s. Drawn while the overlay is *visible* but not open (engine `Extension::overlay_visible`, ledger 2026-12-13), so the game keeps its input. Left out of scripted runs unless `DREAMCOMP_OVERLAY_HINT=1` |
| Restart | In-game footer button `#p-restart` (`.pquit.prestart`, act `ask-restart`): a Restart / Cancel question, applies pending changes, then the program starts again with the same command line once this process has exited (`src/frontend/relaunch.cpp`, `atexit`; Windows, and Linux since 2026-12-23: `/proc/self/exe`, `/proc/self/cmdline` and the working folder, started with posix_spawn in a new session; the button is hidden elsewhere). The new process does not inherit `DREAMCOMP_OVERLAY_KEYS` |
| Default settings | `PortInfo::default_settings = "fullscreen=true;aspect=16:9"`: values for keys the player's settings file does not have yet (applied in memory at start; a saved choice always wins) |
| 4:3 art bars | `PortInfo::pillarbox_decor`: while a `full=1` HUD override keeps a full-screen piece at 4:3 on a wider picture (`hud::Stats::full_pieces`), the overlay draws `#pbox-l` / `#pbox-r` over the bars, styled by port.rcss (Outtrigger: `pbox-left.png` / `pbox-right.png`, soft blue with scanlines). Not in `--screenshot-at` images (overlay), use a `shot:` script |
| Aspect choices | `PortInfo::fixed_aspects = true`: the Aspect ratio row offers 4:3, 16:10, 16:9, 21:9 (up to `max_aspect`) instead of Original / Expanded; the saved `aspect = W:H` is that exact shape whatever the window (`saved_fixed_aspect` in src/core.cpp), default 16:9. Off: a saved "16:9" keeps meaning Expanded, so other ports' settings files are unaffected |
| Fonts | any extra `.ttf`/`.otf` in `LAUNCHER_DIR/fonts` is loaded under the family and weight the file names (licence file beside it) |

Port art must be the port author's own work, never extracted from the disc (LEGAL.md).

### Icon

| Piece | Where it shows | Mechanism |
|---|---|---|
| `ICON_ICO` (Windows only) | Explorer, taskbar, Alt-Tab; SDL3's default class icon for every window | `<id>_icon.rc` (`1 ICON "<ico>"`) generated into the build and compiled into the exe |
| `ICON` (PNG, 256 px is plenty) | Title bar of the launcher and the game window, every platform | embedded as bytes by `<id>_port_icon.cpp` (configure time, re-run when the PNG changes); `dreamcomp::set_port_icon()` at static init; `frontend::apply_port_icon()` = `SDL_LoadPNG_IO` + `SDL_SetWindowIcon` |

The launcher sets it right after `SDL_CreateWindow`. The game window belongs to the engine, so the
overlay sets it on the first SDL event that names a window (`SDL_GetWindowFromEvent`), on the
polling thread: no engine change. Builds without the frontend keep the platform default window
icon (Windows still gets `ICON_ICO`).

Check (Windows): `[System.Drawing.Icon]::ExtractAssociatedIcon(<exe>)` shows the exe icon;
`WM_GETICON` on the game window returns non-zero only when `SDL_SetWindowIcon` ran (the class icon
is not reported there). A failed PNG decode logs `dreamcomp: window icon: <SDL error>`.

Elsewhere (any CMake + SDL3 project): embed the PNG with `file(READ ... HEX)` plus a regex into a
generated `.cpp`, decode it with `SDL_IOFromConstMem` + `SDL_LoadPNG_IO` (SDL 3.4+, no SDL_image),
call `SDL_SetWindowIcon` after creating the window; on Windows add an `.rc` with icon id 1 to the
executable's sources (CMake compiles `.rc` with the MSVC/clang-cl toolchains).

**In-game renderer and repeating images (2026-12-21).** The CPU renderer (`soft_render.cpp`) samples nearest-texel; texture coordinates outside [0, 1] now wrap, as RmlUi's own backends do with GL_REPEAT, so decorators with fit `repeat` / `repeat-x` / `repeat-y` tile in game as they do in the launcher (they were clamped: one stretched texel). RmlUi refuses repeat fits on sprites: a repeating image is its own file.

## Not done

- RecompFrontend's focus pulse, recording-dot pulse and icon SVGs are not reproduced (static
  colours; PromptFont glyphs stand in for the unlicensed SVGs). No "Assign players" dialog: players
  follow connection order. No per-player profiles.
- Gamepad navigation verified with synthetic SDL events only, not a physical pad; input blocking
  while the panel is open is verified by code path, not with a held physical key.

## A port's own list (`dreamcomp/list_page.h`)

A port can show a list in the menu's style, for a choice the game itself has no screen for.

* `frontend::show_list(ListPage)`, on the guest thread: heading and rows (`id`, title, button text, help, on).
  The game is paused while it is up. A row with `on = false` is shown but cannot be chosen.
* `frontend::list_answer(id)`, once per vblank: true once when the player has answered. An empty `id` means
  the list was closed. Without a window (headless) or without the frontend it is answered as closed at once.
* Row elements are `k-<id>`, the panel has the class `list`: style it in the port's `port.rcss`.
* First user: Jet Set Radio's Explore Modes (hook `explore_slot`).

## Picture import (`dreamcomp/picture_import.h`)

A port that sets `PortInfo::pictures` gets an entry in the launcher (not in the in-game menu) that turns the player's
picture files into files on the memory card.

* The port gives the sizes and three functions: `list` (what is on the card), `make` (picture to card file) and `add`.
* While the game runs, `card_files()` (`port.h`) names the card images in use, socket 1 first.
* `src/picture.cpp`: loading (Windows' own decoders, camera rotation applied, large pictures scaled down), cutting a plain
  background from the edges inwards, placing (fill / whole / stretch, zoom, shift), a baseline JPEG writer.
* `src/card.cpp`: `CardImage`, the 128 KB card file. Written to a temporary file, then renamed. The card as it was goes to
  `card-backups` beside it first (newest ten; within one second only the first).
* Page: `src/frontend/menu_pictures.cpp`; preview and thumbnails are files in memory (`mem-...`). RmlUi caches a texture
  under its full path, so `forget()` looks the path up before releasing it.
* Tests: `dreamcomp_picture_tests <scratch folder>`. First user: Jet Set Radio (`src/graffiti.cpp`).

## Photo Mode (`PortInfo::photo_mode`)

A port that sets it gets, on the Mods page, "Photo Mode button" (`photo_button`: `leftshoulder` (default),
`rightshoulder`, `leftstick`, `rightstick`, `off`; on the keyboard always P) and the screenshot folder. A button or key
that is bound to a game control does nothing. The port itself holds the game still and moves the camera
(`dream::host::still()`); the front end draws the guides while `still().active` (`photo_guides.cpp`: tag, viewfinder,
controls as bound by the player) and the HUD rule's pieces are taken out of the picture (`hud::remove`). The guides
are a document over the picture and never in a saved one. Ids for a port's style sheet: `ph-tag`, `ph-keys`, `ph-text`.
Opening the menu leaves Photo Mode.

## Stats (setting `stats`)

`off` (default), `fps` or `full`; the Graphics page, or F10 in play (off, FPS, Full; kept only when the menu's settings are
applied later). A line at the top left of the window, above where most games put their HUD, new once a second:

* **FPS**: new pictures a second. One shown on two vblanks counts once, so a 30 fps game shows 30, or 60 with added pictures.
* **Speed**: console time per real time. **Slowest frame**: the longest time between two new pictures in that second.
* **Response**: from reading the pads to handing the game's own picture made with them to the screen; the screen's own delay comes
  on top. Needs a port that calls `InputTrace` `step()` / `drawn()` and reads its pads through `step_pads()`; others get
  the pads' age at the last present. Scripted `--press` input is not timed rightly.
* **CPU**: this program's share of all processor threads, as in the Task Manager. **Game thread**: how busy the one
  thread is that the game runs on; near 100 % the PC cannot keep up, however low CPU is.
* **GPU**: time the card spends on this program's pictures (timestamps), at its present clock. Left out if the card has none.

The engine measures (`dream::host::stats()`, `note_stats()` in boot_main) only while it is on. The overlay thread draws the
text into a small image that `Extension::corner_image` hands to a presenter of its own: the game's picture is never read
back, and only that image is uploaded. Hidden under the menu and in Photo Mode, never in saved pictures. Ids for a style
sheet: `st-box`, `st-f`, `st-s`. Tests: `DREAM_STATS_LOG=1` prints every set; `--screenshot-presented` shows it.

## Screenshots (`dreamcomp/screenshots.h`)

F12 and photos are PNG files named by date and time ("(2)" for a second one in the same second), at the Resolution
setting, in `screenshot_folder` (Mods page: choose, open, default). Empty = `Pictures/<title of the port>`. When the
folder cannot be written to, the default one is used and a red message says so.
