# HP2Menu

An in-game mod menu for *Need for Speed: Hot Pursuit 2* on PC.

<!-- ![HP2Menu](docs/images/hero.jpg) -->

Drop one file into the game folder, press **F8** in the game, and a menu opens with more than a hundred features. They include a free camera, a TV-style cinema camera, replays like on the PlayStation 2, a full physics editor, night, thunderstorms and rain, police and AI control, cut vehicles and full Xbox controller support. Everything is built from the game's own systems, and no game file is changed.

**[Download](https://github.com/lucylicious23/HP2Menu/releases/latest)** · [Installation](docs/INSTALL.md) · [All features](docs/FEATURES.md) · [Roadmap](ROADMAP.md) · [Changelog](CHANGELOG.md)

> Unofficial fan project. Not affiliated with or endorsed by Electronic Arts. *Need for Speed* and *Hot Pursuit 2* are trademarks of Electronic Arts Inc. This repository contains no game files. You need your own copy of the game.

## Contents

- [Highlights](#highlights)
- [Requirements](#requirements)
- [Installation](#installation)
- [Controls](#controls)
- [Project status](#project-status)
- [The research behind it](#the-research-behind-it)
- [Building from source](#building-from-source)
- [How this was made](#how-this-was-made)
- [Credits](#credits)
- [License](#license)

## Highlights

### Cameras and replays

<!-- ![Cinema camera](docs/images/cinema.jpg) -->

- Free camera with zoom, roll and photo mode. Screenshots on F12 are saved without the menu.
- A cinema camera that films the race like a TV broadcast: roadside cameras, crane shots, tracking shots and helicopter views, with cuts between them.
- Watch a replay of the current race in the game's own replay player. The pause menu gets back its hidden "Quit To Replay" button, and replays can run automatically after each race, as on the PlayStation 2.
- Car cameras, camera paths from keyframes, and spectating any car on the track.

### Weather and time of day

<!-- ![Thunderstorm](docs/images/storm.jpg) -->

- A day that passes in game time, from night through sunrise and noon to sunset. The sun and moon move, and car shadows turn with them.
- Thunderstorms with lightning, and rain with streaks and drops on the lens.
- Wet roads with tyre spray and slightly less grip.
- Moods such as haze, sunset, thick fog and night. The headlight glows, which the PC version switched off, work again.

### Physics and tuning

<!-- ![Physics and tuning](docs/images/tuning.jpg) -->

- Engine, gearbox, drive layout, tyres, steering, suspension and brakes, with presets from Balanced to Drift.
- The game's own functions recalculate every value, and one button restores the original car.
- A fix for a bug in the PC version that leaves the anti-roll bars at zero.

### Police, AI and chaos

<!-- ![3D overlays](docs/images/overlays.jpg) -->

- Start pursuits, call backup, roadblocks and the helicopter. Choose how arrests work.
- Control opponents, police and traffic as groups or car by car, and line them up in formations.
- Chaos mode, gravity in any direction, slow motion and bullet time.
- 3D overlays show the AI's driving paths and the police arrest and threat radii.

### Hidden and cut content

<!-- ![Ambulance in traffic](docs/images/ambulance.jpg) -->

- An ambulance, a fire truck and a school bus. Their finished data ships with the game, but the game never uses it. HP2Menu puts them into traffic.
- A browser for about 6,200 speech recordings that the game's speech index still lists, but whose audio the PC release does not contain.
- The game's developer switches, sorted by what still works.

### Controller

- Full Xbox controller support through XInput for driving, for the game's own menus and for the mod menu. Out of the box, the PC version hardly works with modern controllers.

## Requirements

| What | Notes |
|---|---|
| *Need for Speed: Hot Pursuit 2* for PC | Your own installed copy. |
| Official patch 242 | Game version **1.32.20-R**. The widescreen fix needs the same version. |
| An executable that runs without the disc | SafeDisc, the original copy protection, does not run on current Windows. This project does not provide or link one. |
| [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG | Loads `.asi` plugins. Installed as `d3d8.dll`. |
| [HP2WSFix](https://github.com/xan1242/hp2wsfix) by xan1242 (recommended) | Widescreen and resolution fix. Its release package already contains the ASI loader as `d3d8.dll`. HP2Menu was developed and tested with this setup. |

When the game starts, HP2Menu checks the executable. If it does not recognize the build, every feature that changes the game stays off.

## Installation

1. Install the game, patch 242 and an executable that runs without the disc.
2. Install HP2WSFix, or only the Ultimate ASI Loader as `d3d8.dll` in the game folder.
3. Copy `HP2Menu.asi` from the [latest release](https://github.com/lucylicious23/HP2Menu/releases/latest) into the game's `scripts` folder.
4. Start the game and press **F8**, or **RB + D-pad left** on a controller.

Step-by-step instructions and troubleshooting are in [docs/INSTALL.md](docs/INSTALL.md).

## Controls

| Action | Keyboard | Controller |
|---|---|---|
| Open or close the menu | F8 | RB + D-pad left |
| Navigate | Arrow keys or Num 8/2 | D-pad or left stick |
| Change a value | Left/Right or Num 4/6, Shift for x10 | Left/Right, trigger for x10 |
| Select | Enter or Num 5 | A |
| Back | Backspace or Num 0 | B |
| Free camera on/off | F7 | RB + D-pad right |
| Autopilot on/off | F6 | RB + D-pad up |
| Screenshot (PNG, without the menu) | F12 | RB + D-pad down |

All controls, including the free camera and driving, are listed in [docs/INSTALL.md](docs/INSTALL.md#controls).

## Project status

HP2Menu is at version 0.34 and has not been released yet. Most features have been tested in the game. The rest are marked *Untested* in the [feature list](docs/FEATURES.md). Known problems:

- A replay ends early if the car no longer matches the recording, for example after teleporting or boosting during the race. The menu shows when and why the replay stopped. Replays recorded while driving with a controller can end near the start.
- The cinema camera can still clip into rock and tunnel ceilings.
- The log file `scripts\HP2Menu.log` is written in German.

What comes next is in the [roadmap](ROADMAP.md).

## The research behind it

HP2Menu is built on a reverse engineering of the game's executable. The research is in its own repository, [hp2-research](https://github.com/lucylicious23/hp2-research). It covers how the game works, symbol tables for Ghidra and analysis tools.

## Building from source

You need Visual Studio 2022 with *Desktop development with C++*. Visual Studio 2026 also compiles the menu. No DirectX SDK is needed.

```
build.bat
```

The plugin is written to `build\HP2Menu.asi`. How the menu hooks into the game, and the source layout, are described in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## How this was made

One person made this project with heavy use of AI assistants: Anthropic's Claude for analysis, code and writing, and OpenAI Codex for large static analysis passes. Every feature marked *Tested* was tried in the running game. Bug reports and contributions are welcome.

## Credits

- [ThirteenAG](https://github.com/ThirteenAG) for the Ultimate ASI Loader.
- [xan1242](https://github.com/xan1242) for HP2WSFix.
- EA Black Box and EA Seattle for the game.

## License

The source code and documentation are released under the [MIT License](LICENSE). The game, its executable and its data remain the property of Electronic Arts.
