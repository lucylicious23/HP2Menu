// HP2Menu - full XInput pad support for the game: driving (fed into the game's own driving command, so replays,
// cop tactics and gear logic all see it) and the game's own menus (keys plus clicks on their Back/Next buttons).
#pragma once
#include "util.h"

namespace pad {

struct Config {
    bool drive = true;        // XInput driving with the modern layout
    bool menus = true;        // pad in the game's own menus
    bool muteGamePad = true;  // release the game's own DirectInput pad buttons while we drive (no double mapping)
    float deadzone = 0.10f;   // steering dead zone, share of the stick travel
    float curve = 1.35f;      // steering response exponent (1 = linear, higher = finer around the centre)
    float triggerDz = 0.06f;  // trigger dead zone
};
extern Config cfg;

// sim thread: right after InputManager::ReadDrivingInput (0x52E800) built the command for player `device` (0/1).
// cmd is the game's 8-byte driving command {buttons, steer, throttle, brake, 0}.
void ApplyDriving(int device, void* cmd);

// render thread, once per frame after input::Poll.
//   overlayOpen: HP2Menu is open (it owns the pad) · freecam: the freecam owns the pad · autopilot: drives itself
//   inRace: race interface loaded · driving: race running and not paused
void Frame(bool overlayOpen, bool freecam, bool autopilot, bool inRace, bool driving, double now);

const char* MenuContext();     // "", "race", "pause", "menu" (for the log / settings page)
bool DrivingActive();          // the pad drives right now
int LastDriveTick();           // sim tick of the last command the pad changed (-1 = never)

}  // namespace pad
