# Changelog

Version 0.34.1 is the first public release. The versions before it were development builds.

## 0.39

This version also holds everything from 0.37 and 0.38, two test builds that were not released.

New:

- **Lamps on every car.** Every car has working headlights and tail lights: the 24 drivable cars, their police versions and all traffic. The PC version keeps the headlights off, and most models have no data for them. The menu draws them with the game's own lamp function at the lamps of each model. Traffic also gets brake lights, which it lacks in the PC version.
- **Dynamic lighting.** Headlights light up the track in the dark. The game has no such light, so the menu draws the lit part of the road, trees and walls a second time with the track's own textures. The light bars of police cars colour their surroundings red and blue, and the horn switches to high beam for a moment. There are no shadows from this light, and cars are not lit by it. A test view and test pictures help to find places where the light is missing.
- **Wreckable police cars.** Cops can be wrecked (off by default), as in the PlayStation 2 version. Hard hits wear a police car down until it stops with a smoking engine. The damage grows with the square of the speed lost, so nudges hardly matter and a crash at full speed decides, also into its own roadblock. Without your doing no wall finishes a police car off. When the last one is out, the pursuit ends at once. Fitting lines from the game's own radio recordings play with it.
- **Spike strips** without a roadblock: drop one behind you or put one ahead of you. Cops get flat tyres from them too.
- **Helicopter.** It can throw spike strips in front of you, with its barrels or instead of them. A strip falls out of the helicopter about six seconds ahead of you, one at a time.

Fixed:

- After an arrest in Free Run the car no longer stays stuck behind the cinema bars.
- *Repair* and *Indestructible* also stop the smoke from the engine. *Indestructible* now protects the tyres from spike strips as well.
- Braking on snow and wet roads loses only as much grip as the setting says. Until now a braking car lost a good deal more.

## 0.36

New:

- The light of the tracks follows the time of day and the weather. Sun and shade are painted into the tracks, so they stayed sunny at night until now. The menu recolours that light in memory: dark at night, warm in the evening, without sunny patches in rain and snow. Strength and colour are adjustable.
- Large police force (off by default): 12 police cars instead of 8 at most, 4 of them for roadblocks, in Free Run and in single races.

Changed:

- Rain and snow now take a real share of the tyres' grip at every speed: 15 % in rain and 20 % in snow by default. In 0.35 it was only 1 to 5 % in corners.
- Snow: the painted light and the trees lose their colour as well, so the snow no longer looks bleached and no tree stays yellow or turns pink.
- The snow spray behind the wheels is made of thrown grains and a low cloud instead of steam-like puffs.

Known issues:

- An arrest in Free Run with the police switched on leaves the car stuck behind the cinema bars. Restart the race from the pause menu.
- On snow and wet roads braking loses more grip than the setting says.
- The large police force has not been tried in the game yet.

## 0.35

New:

- Photo mode on F7: free camera, HUD off, cinema bars and stopped time with one key; leaving it restores everything. The free camera from the menu is now only the camera.
- Snow: falling flakes, a snow cover on the track's own textures, slippery roads from the game's snow surface, snow spray behind the wheels and a blizzard together with the thunderstorm. Also a new chaos effect.
- Police in Free Run and in single races without police, from the next race start.
- The helicopter can be called without a pursuit and without police in the race, and sent away again.

Changed:

- The menu is sorted anew. Features sit where you would look for them: *Camera & Photo*, *Weather & Time of Day*, *Time & Gravity* and *Graphics & Effects* are pages of their own, and tuning is under *Vehicle*.
- Long texts no longer run out of the menu or into each other.
- The menu writes only changed settings to `HP2Menu.ini` instead of the whole file with every step of a slider.
- Corrected the description of the replay page and the docs: the PC version does have replays, in the end-of-race menu. Only the pause menu button was hidden.

## 0.34.1 (first public release)

- Screenshots can include the menu (Camera > Screenshot > Include the menu). Windows snips do not work while the game runs in full screen.
- The menu footer shows the right version again (it still said 0.33).
- The default rain is the look tuned in testing: a wider area around the camera, finer and lighter drops, larger drops on the lens and quieter rain noise.
- Release package with a commented default `HP2Menu.ini` (`release.bat`).

## 0.34

- Particle pool raised from 450 to 4,096 entries, so rain, smoke and sparks no longer run out in races with traffic and police. Up to 1,500 rain drops.
- Wet grip is written in the simulation step, right before a driving command is recorded, and stored with the replay, so replays play back with the grip of the recording.

## 0.33

- Time of day: a clock in game time drives fog, light, sun and moon, with automatic headlights.
- Thunderstorm with lightning; rain from the game's particle engine with streaks and drops on the lens; wet road with tyre spray, slightly lower grip and rain noise.
- Gravity direction.
- Freeze environment reflections; experimental sun glow.
- Developer switches sorted by effect; all career events playable.
- Chaos effects: storm, tilting gravity, cloudburst.
- Fix: car shadows stretched across the map at a low sun.
- Fix: "everything at maximum" did not bring backup and roadblocks.

## 0.32

- Automatic replay after the race, as on the PlayStation 2, optionally with the cinema camera.
- Own cinema camera spots per track; parallel tracking shots keep their distance.
- Camera view from the police helicopter.
- Checkpoint teleport, formations, time stop, everything at maximum, remove cars from the track.

## 0.31

- Teleport with heading, restore profile backups.
- Chaos: orbit, bounce, tyre bursts; chaos mode; victory fireworks.
- Option to hide the controller notice at start; the cinema camera recognizes tunnels and rock.

## 0.30

- Replays up to 60 minutes instead of about 12.
- Pursuit values that stay set; AI per car (park, speed, skill, attitude); automatic slow motion.

## 0.29

- Full controller support: driving through XInput, also when plugged in later.
- Controller in the game's menus with Back and Continue.

## 0.28

- First controller support in the game's menus.

## 0.27

- Hidden "Quit To Replay" button in the pause menu.
- 3D overlays: AI paths, road edges, police radii, car boxes.
- Cut speech browser; the jukebox counts which lines the game picks.
- Special characters shown correctly everywhere.

## 0.26

- Song length from the audio file; skip the intro at the main menu; menu reorganised.

## 0.25

- Audio and music: song display, track control, volume per channel, engine sound of another car, pitch, fix for engine layers cutting out, police radio mute, siren, acoustic zone.
- Suspension: anti-roll bars, roll stiffness, dampers, centre of gravity; "Tight" preset; final drive.

## 0.24

- Physics and tuning editor: presets, engine, drive layout, instant shifting, tyres, steering, brakes, ghost mode, fix for the car loader bug.

## 0.23

- Draw distance, track light size, world particles, clear skid marks, traffic density and direction.

## 0.22

- Cinema camera with collision checks, focus on police and opponents, TV helicopter shots, scenery cuts.

## 0.21

- Cinema camera stays on the road; shot log; car detail level fix; message when a replay stops early; the autopilot uses the game's reset key.

## 0.20

- Cinema camera in a TV director style.

## 0.19

- Cinema camera and replays in the game's replay player.

## 0.18

- World and time: moods, fog, light and sun, visibility, particle effects, headlights, sky.

## 0.1 to 0.17

- In-game menu, overlay and settings.
- Vehicle: boost, jump, repair, reset, stunts, tyres, teleport.
- Garage with any car and paint job; cut emergency vehicles.
- Profile: points, unlocks, saving.
- Spectating other cars; police, AI and race controls.
- Free camera, photo mode, screenshots, hidden HUD, letterbox, car cameras and camera paths.
- Telemetry panel; autopilot.
