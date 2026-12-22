# Installing HP2Menu

## Contents

- [1. Prepare the game](#1-prepare-the-game)
- [2. Install the ASI loader](#2-install-the-asi-loader)
- [3. Install HP2Menu](#3-install-hp2menu)
- [4. First start](#4-first-start)
- [Controls](#controls)
- [Files the menu writes](#files-the-menu-writes)
- [Troubleshooting](#troubleshooting)
- [Uninstalling](#uninstalling)

## 1. Prepare the game

HP2Menu works with one version of the game: **patch 242, version 1.32.20-R** (executable built on 21 November 2002). HP2WSFix needs the same version, so a game prepared for the widescreen fix is already ready for HP2Menu.

1. Install *Need for Speed: Hot Pursuit 2* from your own disc.
2. Apply the official patch 242. The HP2WSFix requirements list where to get it.
3. Use an executable that runs without the disc. SafeDisc, the original copy protection, does not run on current versions of Windows. This project does not provide or link such a file.

Keep a backup of the original `NFSHP2.exe`.

## 2. Install the ASI loader

The menu is an `.asi` plugin and needs the Ultimate ASI Loader. There are two ways to get it.

**Recommended: HP2WSFix.** Download the latest release of [HP2WSFix](https://github.com/xan1242/hp2wsfix/releases) and extract the archive into the game folder. Follow its README. The package contains the ASI loader as `d3d8.dll` with d3d8to9 enabled, and fixes widescreen resolutions. HP2Menu was developed and tested with this setup.

**Loader only.** Download `d3d8-Win32.zip` from the [Ultimate ASI Loader releases](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases) and put `d3d8.dll` into the game folder, next to `NFSHP2.exe`. This setup has not been tested with HP2Menu.

## 3. Install HP2Menu

1. Download `HP2Menu-<version>.zip` from the [latest release](https://github.com/lucylicious23/HP2Menu/releases/latest).
2. Copy the `scripts` folder from the ZIP into the game folder, next to `NFSHP2.exe`. If the game already has a `scripts` folder, the files go into it.

```
Need For Speed Hot Pursuit 2\
    NFSHP2.exe
    d3d8.dll            (Ultimate ASI Loader)
    scripts\
        HP2Menu.asi
        HP2Menu.ini     (settings, with the defaults as shipped)
        HP2WSFix.asi    (if you use the widescreen fix)
```

**Updating:** copy only the new `HP2Menu.asi`. Your `HP2Menu.ini` keeps your settings.

No extra runtime is needed. The plugin is built with the C runtime linked in.

## 4. First start

Start the game and press **F8**, or **RB + D-pad left** on an Xbox controller. The menu key can be changed under *Settings*.

The menu language is English. You can switch to German under *Settings*.

On an executable it does not recognize, the menu still opens, but every feature that changes the game stays off. See [Troubleshooting](#troubleshooting).

## Controls

### Menu

| Action | Keyboard | Controller |
|---|---|---|
| Open or close | F8 | RB + D-pad left |
| Up / Down | Arrow keys or Num 8/2 | D-pad or left stick |
| Change a value | Left/Right or Num 4/6 (Shift = x10) | Left/Right (trigger = x10) |
| Select | Enter or Num 5 | A |
| Back | Backspace or Num 0 | B |

### Shortcuts

| Action | Keyboard | Controller |
|---|---|---|
| Boost | Hold left Ctrl | |
| Bullet time | Hold Q | |
| Jump | X | |
| Autopilot on/off | F6 | RB + D-pad up |
| Photo mode on/off (free camera, HUD off, cinema bars, time stopped; *Camera & Photo > Photo settings* can set the key to the plain free camera) | F7 | RB + D-pad right |
| Screenshot (PNG, without the menu; *Camera & Photo* has a switch that includes it) | F12 | RB + D-pad down |
| Camera positions | 1 to 5 to jump, Ctrl + 1 to 5 to save | |

### Free camera and photo mode

| Action | Keyboard | Controller |
|---|---|---|
| Fly | W A S D, Space or R up, C or F down | Left stick, RT up, LT down |
| Look | Arrow keys, or hold the right mouse button and move the mouse | Right stick |
| Zoom | Mouse wheel or Page Up/Down | D-pad up/down |
| Speed | Shift x4, Ctrl x0.25, + / - base speed | RB x4, LB x0.25 |
| Roll | Q / E | D-pad left/right |
| Next / previous car camera | V / Shift + V | |
| Attach to the car or detach | G | |
| Camera path: add keyframe, delete the last one, play or stop | K, Delete, P | |
| HUD on/off | H | X |
| Cinema bars on/off | B | Y |
| Stop or start time | T | B |
| Take a picture | F12 | A |

### Driving with a controller

HP2Menu reads the controller through XInput and feeds it into the game. A controller plugged in after the game has started works too. The keyboard stays active.

| Action | Controller |
|---|---|
| Throttle / Brake and reverse | RT / LT |
| Steer | Left stick (dead zone and curve under Settings > Controller) |
| Handbrake, look back, change camera | A, B, Y |
| Shift down / up (manual gearbox) | LB / RB |
| Back onto the road | Hold X for 0.4 s |
| Horn (as a cop: choose a target) | L3 |
| Look left / right / back | Right stick left / right / down |
| As a cop: helicopter, roadblock, backup | D-pad up / left / right |
| Pause | Start |

In the game's own menus, the D-pad or left stick moves, **A** confirms, **B** goes back and **Start** continues.

## Files the menu writes

| File | Contents |
|---|---|
| `scripts\HP2Menu.ini` | Settings. The ZIP contains it with the defaults and a short comment for each. The menu saves every change here. A setting missing from the file uses its default, so deleting the file resets everything. |
| `scripts\HP2Menu.log` | Log of the last session. Currently written in German. |
| `scripts\HP2Menu_speech.tsv` | Which speech recordings the game has played, for the speech jukebox. |
| `scripts\HP2Menu_cinema.csv` | One line per cinema camera shot, for tuning the camera. |
| `Pictures\HP2Menu\` | Screenshots taken with F12. |

The menu does not modify game files. Profile changes, such as points or unlocked cars, are written to your savegame when the game saves or when you use *Save now*. *Profile > Back up profiles now* makes a copy first.

## Troubleshooting

**The menu does not open.**
Check that `d3d8.dll` is in the game folder and `HP2Menu.asi` is in `scripts`. If `scripts\HP2Menu.log` does not exist, the ASI loader did not load the plugin.

**The menu opens, but the features do nothing.**
Open `scripts\HP2Menu.log`. The first lines contain an `exe check` line. `UNBEKANNT` means the executable is not version 1.32.20-R, and the menu has switched all features off. Use patch 242.

**A replay stops early.**
A replay plays back the recorded inputs, and the car has to drive exactly as in the recording. Teleporting, boosting or changing the physics during the race breaks this. Some replays also stop without any menu action; the cause is being investigated. The menu shows when the replay stopped and which menu action came before it.

**The game crashes.**
Remove `HP2Menu.asi` and check whether the crash still happens. If it only happens with the menu, open an issue and attach `scripts\HP2Menu.log`.

## Uninstalling

Delete `scripts\HP2Menu.asi`. Delete `HP2Menu.ini`, `HP2Menu.log` and the other `HP2Menu_*` files in `scripts` too, if you like. Nothing else needs to be restored.
