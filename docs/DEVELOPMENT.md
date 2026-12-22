# Developing HP2Menu

HP2Menu is a 32-bit DLL with the `.asi` extension, loaded by the Ultimate ASI Loader. It is written in C++17 and has no dependencies beyond the Windows SDK.

## Building

Run `build.bat` in the repository root. It finds Visual Studio through `vswhere`, preferring Visual Studio 2022, which the releases are built with; Visual Studio 2026 also works. The result is `build\HP2Menu.asi`.

Set `HP2_GAME_DIR` to the game folder to have the script copy the plugin into `scripts`. It refuses while `NFSHP2.exe` is running, because Windows locks a loaded plugin.

`release.bat 0.39` builds the plugin and packs `release\HP2Menu-0.39.zip` with `scripts\HP2Menu.asi`, `scripts\HP2Menu.ini`, a read-me and the license. It checks first that `src\version.h` holds the same version; the menu footer and the log take it from there. `dist\HP2Menu.ini` holds the shipped defaults; keep its values in step with the defaults in the code.

### Publishing a release

Pushing a tag such as `v0.39` publishes the release. GitHub builds the plugin from that commit (`.github/workflows/release.yml`), checks the package and uploads the ZIP. The text comes from the version's section in `CHANGELOG.md` and from `.github/release-notes.md`. The run stops if the changelog has no section for the version or if `src\version.h` holds another one.

```
git tag v0.39
git push origin v0.39
```

### Checking the menu pages without the game

`tools\menu_preview\build.bat` builds `build\menu_preview.exe`. It loads the game's executable as data only, walks through all menu pages, switches everything on, tries the values of every list and saves each page as a picture. It also lists every text that does not fit its row.

```
build\menu_preview.exe "C:\Games\Need For Speed Hot Pursuit 2\NFSHP2.exe" out en
```

The pages show no race data, and the panels drawn at the edge of the screen are not covered.

## How it hooks into the game

| Part | How |
|---|---|
| Loading | The ASI loader loads `scripts\HP2Menu.asi`. On start the menu checks the PE timestamp (`0x3DDD5A2C`) and image size of the executable and switches all game features off on an unknown build. |
| Drawing | Hook on `IDirect3DDevice8::Present`. Own renderer with a GDI font atlas, one draw call. |
| Menu input | Keyboard through `GetAsyncKeyState` (the game uses DirectInput 7 non-exclusively), controller through XInput. |
| Blocking game input | Hooks on `GetDeviceState`/`GetDeviceData` of the game's input devices and on the window procedure. |
| Simulation tick | The call to `Sim::Step` at `0x4D0370` is redirected. Cheats run there, at 60 Hz. |
| Safety | Every memory access is guarded by structured exception handling. Cars are recognized by their vtable. Code patches check the original bytes first and stay off if they differ. |

The game simulates in fixed steps of 1/60 second. Every frame, it runs the steps that are due (at most 15), then draws the frame, all in the same thread. The menu draws in `Present`, once per frame. Because the number of steps per frame varies, a value written per frame lands at a different step each time. Cheats that act every tick, and values that replays depend on, such as wet grip, are therefore written in the simulation step, right before a driving command is recorded, so a replay sees them at the same step. In the source comments, "render thread" means the per-frame path and "simulation thread" the per-step path.

## Source files

All in `src`.

| File | Contents |
|---|---|
| `dllmain.cpp` | Entry point, paths, log, installing the hooks |
| `hooks.cpp` | Direct3D 8, DirectInput, window procedure and `Sim::Step` hooks; controller buttons into the game's keyboard state |
| `game.cpp`, `game.h` | Game addresses and structures from the research |
| `menu.cpp` | Menu framework: pages as functions, animation, notifications |
| `renderer.cpp` | 2D renderer on the game's device |
| `input.cpp` | Keyboard and XInput with key repeat |
| `features.cpp` | Menu pages, per-tick cheats, overlay, settings, free camera, car cameras, camera paths |
| `pad.cpp` | Controller support: XInput into the game's driving command, the game's menus with the controller |
| `autopilot.cpp` | Autopilot: input hook, speed planner, calls into the game's AI helpers |
| `cinema.cpp` | Cinema camera: shot placement from the jump-camera logic, road corridor, line-of-sight checks with the game's collision, shot direction |
| `replay.cpp` | Replay: start, control, status, reason for early stops, log of menu actions, wet grip journal |
| `physics.cpp` | Physics editor: per-car snapshot, factors, recalculation through the game's functions, loader bug fix |
| `world.cpp` | World look: fog, light, sun, visibility, particles, time of day, storm, rain, wet road, snow |
| `snowcover.cpp`, `snowcover_tables.h` | Snow cover: turns the track's own textures white in memory and restores them; the tables list which textures are ground, road, rock, trees and painted shadows |
| `bakedlight.cpp` | Track light: rewrites the vertex colours of the track right before a part is drawn, for night, weather and snow |
| `roadlight.cpp` | Light of headlights and light bars on the track: draws a lit part of the track again right after the game has drawn it, added on top, with the same buffers and textures and projected lamp pictures |
| `lightcheck.cpp` | Test pictures for the light on the track: seven views of the same moment and a list of all drawn parts with their size, state and reason, saved to `scripts\HP2Menu_Light` |
| `carlamps.cpp`, `carlamps_table.h` | Headlights, tail lights and brake lights for every car, drawn with the game's own lamp function; the table holds the place of the lamps on all 41 models |
| `copwreck.cpp` | Wreckable cops: damage per police car, leaving the pursuit, radio lines |
| `spikes.cpp` | Free spike strips and the helicopter that drops them |
| `audio.cpp` | Music player, volume, engine sound, police radio, speech jukebox |
| `overlay3d.cpp` | 3D overlays drawn inside the game's world pass |
| `screenshot.cpp` | Screenshots: back buffer in the `Present` hook, PNG through WIC in a worker thread |
| `util.cpp` | Logging, exception-safe memory access, import table and vtable hooks, timing |
| `d3d8min.h` | The Direct3D 8 declarations the menu needs, so no DirectX SDK is required |

Comments in the code give the game addresses each feature relies on. Addresses are for version 1.32.20-R. Some comments name internal analysis reports (RE-1 to RE-12); their findings are being published in [hp2-research](https://github.com/lucylicious23/hp2-research).

## Conventions

- Game methods use `thiscall`. They are called through `__fastcall(self, edx, ...)` function pointers.
- A patch checks the expected bytes at its address before it writes code, and logs the site as not installed otherwise.
- Settings are read from and written to `scripts\HP2Menu.ini` in `features.cpp`.
- Menu texts exist in German and English. `L("German", "English")` picks the language.
