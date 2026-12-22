<p align="center">
  <img src="docs/images/logo.png" alt="HP2Menu, the Hot Pursuit 2 mod menu" width="760">
</p>

<h3 align="center"><i>Need for Speed: Hot Pursuit 2</i> on PC, expanded and enhanced</h3>

<p align="center">Dynamic lighting, day and night, storms and snow, police you can wreck, a cinema camera and a physics editor.<br>All of it live in the game, from one menu.</p>

<p align="center">
  <a href="https://github.com/lucylicious23/HP2Menu/releases/latest"><img src="https://img.shields.io/badge/download-latest%20release-2f81f7?style=for-the-badge" alt="Download the latest release"></a>
  <img src="https://img.shields.io/badge/version-0.39-30363d?style=for-the-badge" alt="Version 0.39">
  <img src="https://img.shields.io/badge/game-1.32.20--R-30363d?style=for-the-badge" alt="Game version 1.32.20-R">
  <img src="https://img.shields.io/badge/license-MIT-30363d?style=for-the-badge" alt="MIT License">
</p>

<p align="center">
  <a href="docs/INSTALL.md"><b>Installation</b></a> &nbsp;&middot;&nbsp;
  <a href="docs/FEATURES.md"><b>All features</b></a> &nbsp;&middot;&nbsp;
  <a href="ROADMAP.md"><b>Roadmap</b></a> &nbsp;&middot;&nbsp;
  <a href="CHANGELOG.md"><b>Changelog</b></a> &nbsp;&middot;&nbsp;
  <a href="https://github.com/lucylicious23/hp2-research"><b>Research</b></a>
</p>

![A police light bar colours the bridge red and blue at night, with a roadblock and a spike strip ahead](docs/images/hero.jpg)

HP2Menu started as a mod menu and has grown well beyond one. It still opens with **F8** in the middle of a race and offers more than a hundred features. By now it also gives the game things it never had: headlights that light up the road, a sun that rises and sets, thunderstorms, snow that settles, and police cars that can be wrecked.

HP2Menu makes extensive use of the game's original engine and assets without modifying the existing game files on disk. With an ASI loader installed, you only drop `HP2Menu.asi` into the `scripts` folder.

> [!NOTE]
> Unofficial fan project. Not affiliated with or endorsed by Electronic Arts. *Need for Speed* and *Hot Pursuit 2* are trademarks of Electronic Arts Inc. This repository contains no game files. You need your own copy of the game.

## Contents

- [What's new in 0.39](#-whats-new-in-039)
- [Dynamic lighting](#-dynamic-lighting)
- [Day, night and weather](#-day-night-and-weather)
- [More highlights](#-more-highlights)
- [Gallery](#-gallery)
- [Requirements](#requirements)
- [Installation](#installation)
- [Controls](#controls)
- [Project status](#project-status)
- [The research behind it](#the-research-behind-it)
- [Building from source](#building-from-source)
- [How this was made](#how-this-was-made)
- [Credits](#credits)
- [License](#license)

## <img src="docs/icons/new.svg" width="26" height="26" alt=""> What's new in 0.39

- **Dynamic lighting.** Headlights and police light bars light up the track at night. [See below](#-dynamic-lighting).
- **Working lamps on every car.** All 41 models have headlights and tail lights, traffic and police included. Traffic also brakes with brake lights.
- **Police cars can be wrecked**, as in the PlayStation 2 version. When the last one is out, the pursuit is over. Off by default.
- **Spike strips** wherever you want them, for you and for the police. The helicopter can drop them too.
- **Fixes** for arrests in Free Run, for engine smoke after a repair, and for braking on snow and wet roads.

The full list is in the [changelog](CHANGELOG.md).

## <img src="docs/icons/light.svg" width="26" height="26" alt=""> Dynamic lighting

![A police car and a BMW side by side on a snowy bridge, the light bar turns the snow blue](docs/images/light-bridge.jpg)

In the original game no car ever lights up the road. The PC version even keeps the headlights switched off. HP2Menu adds the missing light:

- **Headlights** light up the road, walls, trees and the ground beside the track, for your car, opponents, police and traffic.
- **Police light bars** throw red and blue on everything around them.
- **The horn** flashes the high beam, which reaches further.
- The darker the scene, the stronger the light. Brightness and range are adjustable.

<p>
  <img src="docs/images/light-valley.jpg" width="49%" alt="Headlights cut a bright cone into a dark valley road between autumn trees">
  <img src="docs/images/light-rain.jpg" width="49%" alt="A police car turns the wet road red while it chases a car in the rain">
</p>

<p>
  <img src="docs/images/light-curve.jpg" width="49%" alt="A pursuit in a dark curve, the headlights show the way">
  <img src="docs/images/light-leaves.jpg" width="49%" alt="Off the road, headlights sweep over fallen leaves">
</p>

**How it works.** The light in the tracks is baked in: sun and shade are painted into the colours of the road and the scenery. The engine has no lights that could shine on them. HP2Menu waits until the game has drawn a part of the track, then draws the same part again with its own textures, only where a lamp reaches it. There are no new textures and no replaced files.

**Limits.** The light casts no shadows, and it does not shine on other cars. It comes from the seven nearest cars with headlights and the six nearest light bars.

**Try it.** Press F8 and pick *Weather & Time of Day > Mood > Night*. The headlights come on by themselves. The settings are under *Vehicle*, in the section *Lights*.

## <img src="docs/icons/weather.svg" width="26" height="26" alt=""> Day, night and weather

In the original every track always looks the way it was painted. HP2Menu recolours that painted light in memory, so the whole track follows the time of day and the weather, not only the sky and the cars. Each row below shows the same moment twice.

<table>
  <tr>
    <td width="50%" align="center"><img src="docs/images/roadblock-sunset.jpg" alt="A roadblock on the bridge at sunset"><br><b>Sunset</b></td>
    <td width="50%" align="center"><img src="docs/images/roadblock-night.jpg" alt="The same roadblock at night, lit by headlights"><br><b>Night</b></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/snow-day.jpg" alt="A car on a snowed-in road between palm trees"><br><b>Snow by day</b></td>
    <td width="50%" align="center"><img src="docs/images/snow-night.jpg" alt="The same road at night, the headlights shine on the snow"><br><b>Snow at night</b></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/storm-dark.jpg" alt="A McLaren F1 flees from the police in a dark storm"><br><b>Thunderstorm</b></td>
    <td width="50%" align="center"><img src="docs/images/g-palms.jpg" alt="The same moment lit up by lightning"><br><b>During a flash of lightning</b></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/mood-sunset.jpg" alt="A Ferrari and a police Porsche at sunset"><br><b>Sunset mood</b></td>
    <td width="50%" align="center"><img src="docs/images/mood-haze.jpg" alt="The same scene in haze"><br><b>Haze mood</b></td>
  </tr>
</table>

- **Day and night cycle.** One day lasts from 1 to 120 minutes. The sun and moon move, car shadows turn with them, and the track turns warm in the evening and dark blue at night.
- **Thunderstorms and rain.** Lightning, streaks that follow the camera, drops on the lens, and spray behind the wheels. Tunnels stay dry.
- **Snow** that falls, settles on roads, roofs and trees, and thaws again. The wheels use a snow effect that the developers finished but never switched on.
- **Grip.** Wet and snowy roads are slippery for you and, less so, for the AI. You choose how much.
- **Moods** such as haze, sunset, overcast, thick fog and night with one click.

More pictures of every kind of weather are in the [gallery](docs/GALLERY.md).

## <img src="docs/icons/star.svg" width="26" height="26" alt=""> More highlights

![The HP2Menu main menu over a race at sunset](docs/images/menu.jpg)

### <img src="docs/icons/camera.svg" width="24" height="24" alt=""> Cameras and replays

![The cinema camera page and a roadside shot of the race](docs/images/cinema.jpg)

- Photo mode on F7: free camera, no HUD, cinema bars and stopped time with one key. The free camera also works alone, with zoom and roll. Screenshots on F12, with or without the menu.
- A cinema camera that films the race like a TV broadcast: roadside cameras, crane shots, tracking shots and helicopter views, with cuts between them.
- Better replays. The PC version offers a replay only in the end-of-race menu, and shows it with its ordinary cameras. HP2Menu adds the cinema camera and the free camera, starts a replay in the middle of a race, brings back the hidden "Quit To Replay" button in the pause menu, and can run a replay automatically after each race, as on the PlayStation 2.
- Car cameras, camera paths from keyframes, and spectating any car on the track.

### <img src="docs/icons/tuning.svg" width="24" height="24" alt=""> Physics and tuning

![The physics and tuning page with the telemetry panel](docs/images/tuning.jpg)

- Engine, gearbox, drive layout, tyres, steering, suspension and brakes, with presets from Balanced to Drift.
- The game's own functions recalculate every value, and one button restores the original car.
- A fix for a bug in the PC car loader that writes the anti-roll bar values into the anti-dive and anti-squat fields, so the anti-roll bars stay at zero.

### <img src="docs/icons/police.svg" width="24" height="24" alt=""> Police, AI and chaos

![A police Lamborghini drifts past a rolled-over patrol car during a pursuit in a thunderstorm](docs/images/storm-pursuit.jpg)

- Start pursuits, call backup, roadblocks and the helicopter. Choose how arrests work. Bring the police into Free Run, where the game has none, with up to 12 cars.
- Wreck police cars until the pursuit is over, as in the PlayStation 2 version. The harder the crash, the bigger the damage, and roadblocks are no exception.
- Drop spike strips on the road, behind you or ahead of you. The helicopter can drop them too.
- Control opponents, police and traffic as groups or car by car, and line them up in formations.
- Chaos mode, gravity in any direction, slow motion and bullet time.
- 3D overlays show the AI's driving paths and the police arrest and threat radii.

<p>
  <img src="docs/images/night-spikes.jpg" width="49%" alt="A pursuit at night heads for a spike strip beside a police car">
  <img src="docs/images/overlays.jpg" width="49%" alt="3D overlays: the AI driving paths, road edges and boxes around the cars">
</p>

### <img src="docs/icons/cut.svg" width="24" height="24" alt=""> Hidden and cut content

![The unused ambulance driving in traffic](docs/images/ambulance.jpg)

- An ambulance, a fire truck and a school bus. Their models and data ship with the game, but the game never uses them. HP2Menu puts them into traffic.
- A browser for about 6,200 speech recordings that the game's speech index still lists, but whose audio the PC release does not contain.
- The game's developer switches, sorted by what still works.

### <img src="docs/icons/controller.svg" width="24" height="24" alt=""> Controller

- Full Xbox controller support through XInput for driving, for the game's own menus and for the mod menu. Out of the box, the PC version hardly works with modern controllers.

## <img src="docs/icons/gallery.svg" width="26" height="26" alt=""> Gallery

All pictures were taken in the game with HP2Menu (F12). The game itself runs in German here, so a few labels of the original HUD are German.

<p>
  <img src="docs/images/snow-cop.jpg" width="49%" alt="A police car leans into a curve in the snow at night">
  <img src="docs/images/storm-spray.jpg" width="49%" alt="Spray and drops on the lens, a police car behind a BMW in the rain">
</p>

<p>
  <img src="docs/images/snow-cables.jpg" width="49%" alt="A pursuit on the bridge in the snow, seen between the cables">
  <img src="docs/images/sunset-patrol.jpg" width="49%" alt="Three police cars on the overpass at sunset">
</p>

<p>
  <img src="docs/images/g-rollover.jpg" width="49%" alt="A patrol car rolls over a McLaren during a pursuit">
  <img src="docs/images/g-helicopter.jpg" width="49%" alt="The police helicopter over a crash on a mountain road">
</p>

<p>
  <img src="docs/images/g-falls-chase.jpg" width="49%" alt="Police cars chase a McLaren past two waterfalls">
  <img src="docs/images/day-corvette.jpg" width="49%" alt="A yellow Corvette on a clear day">
</p>

**[See the full gallery](docs/GALLERY.md)**, sorted by night, snow, rain, sunset and daylight.

## Requirements

| What | Notes |
|---|---|
| *Need for Speed: Hot Pursuit 2* for PC | Your own installed copy. |
| Official patch 242 | Game version **1.32.20-R**. The widescreen fix needs the same version. |
| An executable that runs without the disc | SafeDisc, the original copy protection, does not run on current Windows. This project does not provide or link one. |
| [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG | Loads `.asi` plugins. Installed as `d3d8.dll`. |
| [HP2WSFix](https://github.com/xan1242/hp2wsfix) by xan1242 (recommended) | Widescreen and resolution fix. Its release package already contains the ASI loader as `d3d8.dll`. HP2Menu was developed and tested with this setup. |

> [!IMPORTANT]
> HP2Menu works with one game version only: **1.32.20-R** (patch 242). When the game starts, HP2Menu checks the executable. If it does not recognize the build, every feature that changes the game stays off.

## Installation

1. Install the game, patch 242 and an executable that runs without the disc.
2. Install HP2WSFix, or only the Ultimate ASI Loader as `d3d8.dll` in the game folder.
3. Download the ZIP from the [latest release](https://github.com/lucylicious23/HP2Menu/releases/latest) and copy its `scripts` folder into the game folder. It holds `HP2Menu.asi` and `HP2Menu.ini` with the default settings.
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
| Photo mode on/off | F7 | RB + D-pad right |
| Autopilot on/off | F6 | RB + D-pad up |
| Screenshot (PNG, with or without the menu) | F12 | RB + D-pad down |

All controls, including the free camera and driving, are listed in [docs/INSTALL.md](docs/INSTALL.md#controls).

## Project status

Version 0.34.1 was the first public release, 0.39 is the current version. Most features have been tested in the game. The rest are marked *Untested* in the [feature list](docs/FEATURES.md).

> [!WARNING]
> Known problems:
>
> - A replay ends early if the car no longer matches the recording, for example after teleporting or boosting during the race. Some replays also stop without any menu action; the cause is being investigated. The menu shows when and why a replay stopped.
> - Replays recorded while driving with a controller can end near the start.
> - The cinema camera can still clip into rock and tunnel ceilings.
> - The log file `scripts\HP2Menu.log` is written in German.

What comes next is in the [roadmap](ROADMAP.md).

## The research behind it

HP2Menu is built on a reverse engineering of the game's executable. The research is in its own repository, [hp2-research](https://github.com/lucylicious23/hp2-research). It covers how the game works, symbol tables for Ghidra and analysis tools.

## Building from source

You need Visual Studio 2022 with *Desktop development with C++*. Visual Studio 2026 also compiles the menu. No DirectX SDK is needed.

```
build.bat
```

The plugin is written to `build\HP2Menu.asi`. `release.bat 0.39` also packs the release ZIP into `release\`, with the default settings from `dist\HP2Menu.ini`. How the menu hooks into the game, and the source layout, are described in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## How this was made

I developed this project with extensive help from AI assistants. Claude was used for reverse engineering, implementation and documentation, while OpenAI Codex handled large-scale static analysis. I directed the research, designed the features and tested them in-game. Every feature marked as *Tested* has been verified in the running game. Bug reports, corrections and contributions are welcome.

## Credits

- [ThirteenAG](https://github.com/ThirteenAG) for the Ultimate ASI Loader.
- [xan1242](https://github.com/xan1242) for HP2WSFix.
- EA Black Box and EA Seattle for the game.

## License

The source code and documentation are released under the [MIT License](LICENSE). The game, its executable and its data remain the property of Electronic Arts.
