# Roadmap

What HP2Menu can do today, what is being worked on, and what is planned. The complete list of current features, with the test status of each, is in [docs/FEATURES.md](docs/FEATURES.md).

## Contents

- [Goals](#goals)
- [Available](#available)
- [In progress](#in-progress)
- [Planned](#planned)
- [Game modes](#game-modes)
- [Under investigation](#under-investigation)
- [Ruled out](#ruled-out)
- [Research](#research)

## Goals

- **Use the game's own systems.** Every feature uses code, data or effects that are already in the game, active or dormant, or combines them. Night is fog, light and headlights together; rain is the particle engine plus the wet asphalt surface; snow recolours the track's own textures. Features that would need new graphics, particles or shaders are out of scope.
- **Change things live.** As much as possible should work during a race, without a restart.
- **Bring the PC version closer to the PlayStation 2 version.** EA Seattle made the PC version and EA Black Box made the PS2 version. The engine can do things that the PC version never used or showed: headlight glows, cut vehicles, a replay button in the pause menu. Its replays also lack the camera work of the PS2 version.
- **Fix real bugs of the original**, such as the car loader writing the anti-roll bar values over anti-dive and anti-squat.

## Available

A summary by area. Details and test status are in [docs/FEATURES.md](docs/FEATURES.md).

- **Vehicle:** boost, jump, repair, stunts, tyres, hood and trunk, autopilot.
- **Physics and tuning:** engine, gearbox, drive layout, tyres, steering, suspension, brakes, presets, ghost mode.
- **Garage:** any car and paint job for you, the police and opponents; cut emergency vehicles.
- **Profile:** points, unlocks, backups, all career events playable.
- **Teleport:** waypoints, checkpoint, coordinates, race leader, nearest cop, long-distance track loading.
- **Camera:** photo mode, free camera, cinema camera, car cameras, camera paths, screenshots, spectating any car.
- **Replay:** cinema and free camera in replays, start a replay during a race, automatic replay after a race, hidden pause menu button, recordings up to 60 minutes.
- **Other cars, police and race:** group and per-car control, formations, pursuit control, police and helicopter in modes without police, arrest options, instant win, chaos mode.
- **World and time:** moods, fog, light and sun, visibility, gravity, time scale, 3D debug overlays.
- **Weather:** time of day, thunderstorm, lightning, rain, wet roads, snow.
- **Audio:** music player, volume, engine sounds, police radio, speech jukebox, cut speech.
- **Controller:** full XInput support for driving, for the game's menus and for the mod menu.
- **Developer:** the game's developer switches, live diagnostics, telemetry panel.

## In progress

| Item | State |
|---|---|
| Cinema camera | Works, but can clip into rock and tunnel ceilings, which have no collision in the game data. |
| Replays recorded with a controller | Can stop near the start because the playback no longer matches the recording. |
| Wet and snowy roads | Spray works, but the lower grip is hardly noticeable. The cause is found: at speed the tyres never reach the lowered limit. Rain noise still needs testing. Replays with rain can stop early; the cause is open. |
| Snow | Falls and settles, but the light baked into the tracks tints it. Some trees stay colourful or turn pink. |
| Drive on two wheels | The car tips, but cannot really be driven. |
| Free roam on sprint tracks | Opponents keep driving against you after the finish line. |
| Traffic density | Has little visible effect, because the game only uses a small traffic pool. |
| Draw distance | No visible effect yet. The loaded track sections are probably the limit, not the camera. |
| Skip the intro at the main menu | The movie is skipped, but the front end still restarts briefly. |
| Engine smoke | Forcing it works. Switching a car's own smoke off is still open. |
| Own race position, live lap count | Lap count works; position is open. |
| Status of AI and cars | Shown in the live diagnostics; a cleaner display is planned. |

## Planned

**Cars**

- Change the paint job live, without a restart.
- Change your car live.
- Free RGB paint through a tinted copy of the paint shader.
- Duplicate loaded cars, then spawn any model live.
- Switch into another car and drive it, including taking over an AI car.
- Save and load groups of cars.

**Police and AI**

- Place spike strips freely.
- Police pursuits against any opponent.
- Give a single cop another target, or make cops allies.
- An alternative heat system with dynamic escalation.
- Opponents that drive the wrong way, to a position, after you, or in a convoy.

**Race and track**

- Number of opponents and starting position.
- Next and previous track section, and a track browser.
- Trigger the Busted and Escaped screens.
- Career progress and leaderboard editing.

**Developer tools**

- Camera, fog and render statistics, a texture inspector and a benchmark.
- A status list: physics mode, AI controller, loaded track sections, simulation tick, police state.

## Game modes

Modes built from the features above, once their parts are ready:

| Mode | Idea |
|---|---|
| Survival | Survive an endless pursuit. |
| Last Car Standing | Wrecked cars drop out. |
| Bus Racing | Buses only. |
| One vs All | Every cop goes after you. |
| Randomizer Race | Random cars, physics and events. |
| Traffic Cruise | Drive without race rules. Free roam and police in Free Run are the first parts of it. |
| Cinematic Sandbox | Control cars and cameras freely. |
| Time Attack | Own timing and records. |
| Chaos Race | Chaos mode as a race. |
| Classic Pursuit | Races with the alternative heat system. |

## Under investigation

Possible or partly possible, but not yet clear enough to plan:

- The game's own debug overlays, such as the camera position display.
- Changing the game mode in the middle of a race.
- Drawing more track sections at once. Geometry that is already loaded can be drawn; streaming more than three sections is much harder.
- The "Time of day" and "Weather" options left over in the multiplayer lobby menu.
- More dramatic volcano effects (lava, geysers) through the world particle settings.
- A separate time scale for the AI only.
- Rewinding through the replay buffer. The game keeps no snapshots, so this would mean re-simulating from the start.
- Playing your own music file through the game's music player.
- The replay theatre: its interface exists, but only with three fixed test entries.
- The GameCube fog values that every track section still carries.

## Ruled out

Checked and not realistic within a plugin:

- **Crown Victoria without police paint.** Tested: the car keeps the police livery even with its normal paint file.
- **More than 24 cars.** Fixed pools for car models, AI distances, traffic and sound limit the count.
- **Full physics for distant AI cars.** AI far from the camera drives without physics, because no collision geometry is loaded there.
- **Headlight beams on the road.** The PC code has headlight glows, but no light cones or lit road surface.

## Research

Research happens in [hp2-research](https://github.com/lucylicious23/hp2-research).

- Translating the research handbook into English and publishing it there.
- Naming more functions. Thousands of functions still have only automatic names.
