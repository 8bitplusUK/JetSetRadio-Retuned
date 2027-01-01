# Ports registry

One section per port: paths, commands, keys, status. Skills read this instead of guessing.

## Soulcalibur (USA) — `soulcalibur-recomp`

| | |
|---|---|
| Local repo | `ports/soulcalibur-recomp` (branch `main`), public at https://github.com/danielgomesvieira2000/soulcalibur-recomp (2026-10-08) |
| Disc | T1401N V1.000 (1999-07-30); boot `1ST_READ.BIN` 3,679,460 bytes, SHA-1 `967ca1fe2e8c7df57a5de1e83d939bed483cc6c9` |
| SDK | Shinobi 1.43, Ninja (Apr 1999), Kamui 1.06, sd 1.00.18 (strings in the boot file) |
| Build | `python tools/dc.py build ports/soulcalibur-recomp` → `build/game/soulcalibur-recomp.exe` |
| Run | `python tools/dc.py run ports/soulcalibur-recomp --window`, or double-click the exe |
| Settings | `%APPDATA%\dreamcomp\soulcalibur\settings.ini`, VMU `vmu_a1.bin` beside it |
| Standard script | `--press start@600,start@900,a@1200,a@1260` → title, Arcade, Kilik, first fight (~frame 1700+) |
| Port flags | `--widescreen` (anamorphic, Flycast value 0.75 at `0x8C266C28`) |
| Status | boots, intro, menus, arcade fights across stages, saves; 2026-10-06 accuracy pass (HUD, shadows, fog, texture invalidation, tile clip, mipmaps) and performance pass; scenarios: `python tools/scenario.py boot|menus|fight|fight-long|attract` |

## Jet Grind Radio (USA) — `jet-grind-radio-recomp`

| | |
|---|---|
| Local repo | `ports/jet-grind-radio-recomp` (branch `main`; no GitHub remote yet) |
| Disc | MK-51058 V1.005 (2000-10-02); boot `1ST_READ.BIN` 3,075,648 bytes, SHA-1 `dc0bda1431d97223885a22c68f7ddb3524757895` |
| SDK | Shinobi 1.68, Ninja (Feb 2000), Kamui 1.11; CRI ADX/SJ middleware (streamed music) |
| Build | `python tools/dc.py build ports/jet-grind-radio-recomp` → `build/game/jet-grind-radio-recomp.exe` |
| Settings | `%APPDATA%\dreamcomp\jetgrindradio\settings.ini` |
| Standard script | `--press start@600,start@900` → title flyby (~frame 2100), "PRESS START BUTTON" |
| Not translated | `2_DP.BIN` (Dream Passport 2 browser for the online features) |
| Status | 2026-10-06: boots, `scenario.py play --port jetgrindradio` reaches Gum's tutorial and skates the first street (0 untranslated / 0 unmapped); widescreen to 21:9 with the HUD corrected (polygon rule + one override); idle skip; translated = interpreted at attract frame 10040. Not yet: compared with Flycast, listened to by Daniel, played past the tutorial. Plan: the port's docs/PLAN.md |

## Outtrigger (USA) — `outtrigger-recomp`

| | |
|---|---|
| Local repo | `C:\Outtrigger-Project\outtrigger-recomp` (dreamcomp beside it at `tools\dreamcomp`, branch `outtrigger-1.0`) |
| Public | https://github.com/8bitplusUK/outtrigger-recomp: first-run recompile kit (port + vendored dreamcomp + installer), assembled by `make-release.ps1` into `ReleaseBuild\V1.0`; releases v1.0.0 (2026-12-13), v1.0.1 (2026-12-14: menu logo fix, first update delivered through the in-game check), v1.1.0 (2026-12-14: online play through the emulated Broadband Adapter; kit in `ReleaseBuild\V1.1.0`), v1.1.1 (2026-12-14: updates rebuild every changed source file; 1.1.0 updates had kept the old menu), v1.1.2 (2026-12-15, Latest: widescreen Network Battle screens, attract movie fix, title logo, logon help; kit in `ReleaseBuild\v1.1.2`) |
| Disc | MK-51102 V1.003; boot SHA-1 `6971dca7017bb35427f92bb937cd2d00f224f87a` |
| Build / run | `.\dc.ps1 build`, `.\dc.ps1 play` (window + Dreamcast mouse B / keyboard C); players: `install.cmd`, `update.cmd` |
| Settings | `%APPDATA%\dreamcomp\outtrigger\settings.ini` (Linux: `~/.config/dreamcomp/outtrigger/`), VMU `vmu_a1.bin`, `last-session.log` |
| Status | 2026-12-13: 1.0.0 released. Boot to Arcade / Mission gameplay at 60 Hz with sound; widescreen 4:3-21:9; F1 menu with pause; update check + updater. Not tested: VS split screen, Character Edit, later Mission courses, loading a save, Network (modem unemulated) |
