# HP2Menu features

Status of each area as of version 0.39:

- **Tested**: tried in the running game and works.
- **Partly tested**: works in testing, with the open points listed.
- **Untested**: built and analysed, but not tried in the game yet.

HP2Menu builds on the game's own systems. Effects, sounds, cars and camera placements come from the game's code and data. The menu does not add new graphics or sounds. Snow and the time of day are the cases where it recolours textures and the painted light of the game's tracks, in memory only.

## Contents

- [Vehicle](#vehicle)
- [Physics and tuning](#physics-and-tuning)
- [Garage and cut content](#garage-and-cut-content)
- [Profile](#profile)
- [Teleport](#teleport)
- [Camera](#camera)
- [Replay](#replay)
- [Other cars](#other-cars)
- [Police](#police)
- [Race](#race)
- [World and time](#world-and-time)
- [Weather](#weather)
- [Audio and music](#audio-and-music)
- [Controller support](#controller-support)
- [Settings and overlays](#settings-and-overlays)
- [Developer switches](#developer-switches)

## Vehicle

| Feature | Status |
|---|---|
| Boost in the driving direction, jump | Tested |
| Repair, indestructible, wreck, through the game's damage function. The first two also stop the engine smoke, and indestructible protects the tyres from spike strips. | Tested. |
| Back onto the road, instant stop, launch | Tested |
| Stunts: flip upright, turn around, pirouette | Tested |
| Stunts: drive on two wheels | Partly tested. The car tips onto two wheels but is hard to drive. |
| Tyres: burst one, an axle, all or a random tyre, with the spike strip function and its sound; repair | Tested |
| Open the hood and trunk (cars that have them) | Tested |
| Autopilot: the car drives the track by itself, also while you film with the free camera. Speed, driving style, evasion and what happens at the end of a sprint can be set. | Tested |

## Physics and tuning

Each car's full physics specification is snapshotted. Every slider is a factor on the original value. After each change, the game's own functions recalculate the derived values (shift points, drive constants), and *Reset* restores the car exactly.

| Feature | Status |
|---|---|
| Presets: Default, Balanced, Extreme, Chaos, Drift, Tight | Tested |
| Engine: torque curve, drive force, inertia, rev limit up to 11,500 | Tested |
| Gearbox and drive: instant shifting, rear/front/all-wheel drive with front share, final drive | Tested |
| Tyres per axle: tyre type from the game's 13 presets (including rain tyres), grip, lateral force, slip angle, traction | Tested |
| Steering and suspension: steering speed, speed-sensitive steering, yaw inertia, anti-roll bars, roll stiffness, dampers, centre of gravity | Tested |
| Brakes: brake force, ABS, handbrake | Tested |
| Body: weight, downforce, no drag, no speed limit, ghost mode (no collisions with other cars) | Tested |
| Fix for a bug in the PC car loader that writes the anti-roll bar values over the anti-dive and anti-squat fields | Tested |

## Garage and cut content

Applies from the next race started from the main menu.

| Feature | Status |
|---|---|
| Your car: any model from `cars.ini`, or random. Traffic cars are experimental. | Tested |
| Paint jobs, including the police (`skincop`) and Hot Pursuit (`skinhp`) liveries | Tested |
| Models for all cops and all opponents | Tested |
| Cut content: ambulance, fire truck and school bus, whose models and data ship unused in the `Cars` folder. They drive in traffic and can be chosen as your car. Needs a game restart. | Tested. The cut cars float a bit above the road (unfinished model data). |

## Profile

| Feature | Status |
|---|---|
| NFS points, unlock all cars (including NFS editions and police cars) and tracks | Tested |
| All police cars in every event | Tested |
| All career events playable without changing the profile (sets the game's `-opentree` switch) | Untested |
| Save now, back up profiles | Tested |
| Restore a profile backup (in the main menu) | Untested |

## Teleport

| Feature | Status |
|---|---|
| Five waypoints, start line, race leader, nearest cop, X/Z coordinates | Tested |
| Checkpoint that restores position, heading and speed; a heading for coordinates | Untested |
| Long-distance teleport. The game only keeps three track sections around the camera loaded, so the menu loads the target section first and places the car with the police AI's own warp function. | Tested. On tracks that cross themselves, the wrong section can be chosen. |
| Reload the track here (emergency button if the road under you is missing) | Tested |

## Camera

| Feature | Status |
|---|---|
| Photo mode on F7: free camera, HUD off, cinema bars on and time stopped with one key. Leaving it restores what was set before. H, B and T switch the HUD, the bars and the time while you fly. What it switches on can be set, and F7 can be set to start only the free camera. | Tested |
| Free camera alone, from the menu: speed, field of view, roll, near clip, place your car at the camera | Tested |
| Camera view from the police helicopter | Untested |
| Five saved camera positions | Tested |
| Screenshot to PNG without the menu (Pictures\HP2Menu) | Tested |
| Screenshot with the menu, for pictures of the menu itself | Tested |
| Car cameras: preset shots attached to the car | Tested |
| Camera paths from keyframes | Tested |
| Cinema camera: TV-style roadside cameras that follow the car and cut to the next shot. Placement uses the game's jump-camera logic, a road corridor from the AI path and the game's collision queries. Seven shot types (the scenery cutaway is off by default), handheld shake, zoom gestures, focus on nearby police or opponents. | Partly tested. It can still clip into rock and tunnel ceilings, which have no collision. |
| Own camera spots per track for the cinema camera | Untested |
| Hide the HUD, letterbox bars | Tested |
| Spectate any active car | Tested |

## Replay

The PC version has a replay of its own: *View Replay* in the end-of-race menu, with pause and six speeds, shown with the game's ordinary cameras. HP2Menu builds on it.

| Feature | Status |
|---|---|
| Start a replay in the middle of a race, without finishing it | Tested |
| Cinema camera and free camera in replays | Tested |
| Hidden "Quit To Replay" button in the pause menu. The game has the button, its text in every language and its function, but the developers hid and disabled it. | Tested |
| Pause, speed (the game's steps from 0.125x to 4x) and stop from the menu | Tested |
| Automatic replay after the race, as on the PlayStation 2, optionally with the cinema camera | Tested |
| Recording length up to 60 minutes instead of about 12 | Untested |
| Reason and time shown when a replay stops early, with the menu action that came before | Tested |

A replay plays back the recorded inputs, so the car has to drive exactly as in the recording. Menu actions that move the car or change its physics break this. A replay recorded while driving with a controller can stop near the start; this is not fixed yet.

## Other cars

| Feature | Status |
|---|---|
| Cops, opponents and traffic as groups: launch, stop, hold in place, wreck, put behind you | Tested |
| Force field around you (negative = magnet) | Tested |
| Remove all traffic | Tested |
| Formations: column, starting grid, row, arrow, circle | Partly tested |
| List of all cars with a page per car: spectate, teleport, repair, wreck, remove from the track | Tested |
| AI per car: park, speed factor, skill, attitude | Untested |
| Chaos: orbit | Tested |
| Chaos: bouncing cars, random tyre bursts | Tested |

## Police

| Feature | Status |
|---|---|
| Arrests: normal, bar fills without an arrest, or impossible | Tested |
| Spike strips off, helicopter drops nothing | Partly tested |
| Helicopter drops spike strips in front of your car, with its barrels or instead of them, as in the PlayStation 2 version. It falls out of the helicopter and lands about six seconds ahead of you, one at a time. | Tested. |
| Spike strips without a roadblock, behind you or ahead of you. Opponents, cops and you get flat tyres from them. The game has two strips per race and shares them with the roadblocks. | Tested. Cops get flat tyres from them. Police cars that the game uses again come back with fresh tyres. |
| Cops can be wrecked, as in the PlayStation 2 version: hard hits against cars and walls add up until a police car stops with a smoking engine. Nudges hardly count, crashes into other cars and roadblocks almost in full. Without your doing no wall finishes a police car off. The pursuit ends when the last one is out. Three levels of toughness, with fitting lines from the game's radio recordings. Off by default. | Partly tested. Wrecking works. The damage in 0.38 was uneven, and some cops broke down long after the crash; the new rule in 0.39 is untested. |
| Start a pursuit, call backup, roadblock or helicopter | Tested |
| Helicopter without a pursuit and without police in the race, for example in Free Run. It stays until you send it away. Only on tracks that have one. | Tested. It follows you in reverse too. While your car stands still it can drop its barrels on the same spot again and again. |
| Police in Free Run and in single races without police: from the next race start, the game prepares its normal police of six patrol cars and two roadblock cars. At most five opponents then take part, as in every race with police. | Tested, including an arrest in Free Run. |
| Large police force: 12 police cars instead of 8 at most, 8 on patrol and 4 for roadblocks, in Free Run and single races. The menu enlarges the game's pool of car models from 16 to 24 for this. Off by default. | Tested |
| Everything at maximum: all cops, roadblocks and the helicopter at once | Tested |
| Freeze cops, endless pursuit, fixed pursuit level, cops always win, escape or get arrested instantly | Tested |
| Police parameters from `racetune` live | Tested |
| Pursuit values that stay set: waiting radar cops, backup, helicopter, escape times, grace period, radar range | Untested |

## Race

| Feature | Status |
|---|---|
| Instant win (normal races): all missing laps are reported to the game with projected times | Tested |
| Stop the race clock, skip the countdown, restart, quit | Tested |
| Laps, difficulty live, instant loss, free roam | Tested |
| Opponent AI: stop, rubber banding off, speed | Tested |
| Track info: laps, track type, current section | Tested |
| Victory fireworks from the game's particle effects | Partly tested. Triggers correctly; the look is not fully there yet. |
| Chaos mode: a random effect every N seconds, effects selectable one by one | Tested |
| Time stop: everything freezes except your car | Untested |
| Automatic slow motion on crashes and jumps | Untested |

## World and time

| Feature | Status |
|---|---|
| Moods: haze, sunset, overcast, thick fog, night | Tested |
| Fog: on/off (also at low graphics quality), density, sky fog, colour | Tested |
| Light and sun: ambient and sun light, sun direction and height. Car lighting and shadows follow. | Tested |
| Brightness and colour of the track itself (its baked light) | Untested |
| Visibility: invisible cars, particles, skid marks (show, clear), shadows, sky off with background colour | Tested |
| Track lights on/off and their size | Untested |
| Draw distance | Partly tested. No visible effect so far. |
| World particle density, size, lifetime and range | Tested |
| Traffic density and direction, redistribute traffic | Tested. Density has little visible effect because the traffic pool is small. |
| Car detail level at distance (2x, 4x or always full) | Tested |
| The game's 19 particle effects (sparks, fire, explosion, smoke bomb, glass) on any car, once or continuous | Tested |
| Headlights (switched off in the PC version) for your car or all cars, and red tail lights with them. They work on all 41 models, traffic and police cars included; flash on horn. Traffic also gets brake lights, which it lacks in the PC version. | Tested. |
| Headlights light up the track in the dark, with an adjustable range and brightness. Light bars of police cars colour their surroundings. The menu draws the lit parts of the track a second time with their own textures. No shadows, and cars are not lit. | Partly tested. In the tests of 0.37 and 0.38 the light was missing on parts of the tracks. The cause is found and fixed in 0.39, which has not been tried in the game yet. |
| Test view and test pictures for that light: colours every part of the track by what became of it, and saves seven small pictures and a list with every screenshot. Off by default. | Untested. |
| Police lights without siren | Tested |
| Gravity 0.1x to 3x | Tested |
| Gravity direction: sideways, forward, backward, up, weightless or tilted | Tested |
| Bullet time and time scale 0.1x to 2x (the real simulation rate) | Tested |
| 3D overlays drawn in the game's world: AI paths, road edges, police radii, car boxes with speed arrows | Tested |
| Freeze environment reflections | Untested |
| Sun glow: calls the game's unused sun glow drawing function (experimental, off by default) | Untested |

## Weather

| Feature | Status |
|---|---|
| Time of day: a clock in game time (one day = 1 to 120 minutes) drives fog and light from night through sunrise, noon and sunset. The sun moves from east to west, the moon at night, and car shadows turn with them. Headlights switch on automatically if you want. | Tested |
| Track light: the sun and shade painted into the tracks follow the time of day and the weather. Dark and bluish at night, warm at sunrise and sunset, no sunny patches in rain, storm and snow. Strength adjustable. | Tested |
| Car shadows at a low sun, which the original game draws across the map | Tested |
| Thunderstorm: grey sky, darkness, dense fog | Tested |
| Lightning: a flash of light on the cars and bright fog, often with a second flash | Tested |
| Rain from the game's own particle engine: drops in a box around the active camera, streaks that follow the camera motion, no rain in tunnels | Tested |
| Drops on the lens, using the game's own screen-splatter effect, which no effect in the shipped data uses | Tested |
| Wet road: tyre spray borrowed from the game's own unused "wet asphalt" surface, for all cars | Tested |
| Wet road: less grip. The setting is the real loss of tyre force at every speed, 15 % by default and 1.4 times as much in a storm. Half of it for AI cars and off the road. | Tested, braking too |
| Rain noise from the track's own water sounds (dam, waterfall, river, waves) | Untested |
| Snowfall from the game's particle engine around the active camera, with wind; together with the thunderstorm it becomes a blizzard | Tested |
| Snow that settles: the track's own ground, road, rock and tree textures turn white step by step, and thaw again. The game has no snow textures, so the menu recolours the loaded ones in memory. | Tested |
| Slippery snow: less grip at every speed, 20 % by default, half of it for AI cars; adjustable | Tested. 30 % was too much in the test, so the default is 20 %. |
| Snow spray behind the wheels with `emitter_snow`, a finished particle effect in the game's files that the game never loads | Tested |
| Particle pool raised from 450 to 4,096 entries, so rain, smoke and sparks do not run out in busy races (up to 1,500 drops) | Tested |
| Wet grip stays the same in replays | Partly tested. The replay applies the grip of the recording, but a replay with rain still stopped early; the cause is open. |

## Audio and music

| Feature | Status |
|---|---|
| Current song with title, artist, album and time; next, previous, restart, choose, repeat | Tested |
| Volume per channel live | Tested |
| Engine sound of another car, pitch, pitch with revs | Tested |
| Fix for engine layers that cut out at low volume | Tested |
| Police radio mute, siren off or always on | Tested |
| Speech jukebox: play any loaded speech recording | Tested |
| Speech jukebox: count which recordings the game itself picks, play only the ones never heard | Tested |
| Cut speech: browse about 1,400 speech banks (about 6,200 recordings) whose audio is missing from the PC release (counts and estimated length) | Untested |
| Acoustic zone under the car (tunnel detection) | Tested |

## Controller support

| Feature | Status |
|---|---|
| Driving with an Xbox controller through XInput, also when plugged in later | Tested |
| The game's own menus with the controller, including Back and Continue buttons | Tested |
| Steering dead zone, curve and trigger dead zone | Tested |
| The menu itself with the controller | Tested |

## Settings and overlays

| Feature | Status |
|---|---|
| Language (English, German), colours, size, sections as submenus | Tested |
| Long texts shrink, wrap or scroll instead of running out of the menu or into each other | Tested |
| Skip the intro movie at the main menu | Partly tested. The movie is skipped, but the front end still restarts briefly. |
| Info overlay: pursuit countdown, active cheats | Tested |
| Telemetry panel: car from above with damage per zone and flat tyres, speed, gear, revs, slip angle, g-g diagram | Tested |
| Live diagnostics and a diagnostics dump to the log | Tested |

## Developer switches

The game reads 77 command-line switches. The menu sets the 36 that still have code behind them, sorted into "works immediately", "from the next race or car" and "only at game start" (display only). A second page lists the 41 switches that the game parses but never checks.

Status: untested. The sorting comes from static analysis and has not been checked switch by switch in the game.
