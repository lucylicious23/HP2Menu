// HP2Menu - lines in the 3D world (RE-4 F): drawn inside the game's own world scene, with its camera matrices and
// depth buffer, so they sit in the world and hide behind houses like real objects.
// Hook: the call at 0x4D7922 that ends the world viewport (0x550260, after world, cars, glow and particles, before
// the HUD). Matrices from the world viewport (0x722C08: +0x34 projection, +0x74 view), device 0x847068.
// Game coordinates -> renderer: z negated (0x40C750).
#pragma once
#include <cstdint>

namespace overlay3d {

struct Config {
    bool paths = false;      // the AI path ahead of every car that has one (PathCursor::SampleAhead 0x4BE990)
    bool edges = false;      // road edges of the watched car's path
    bool copRadius = false;  // bust and threat radius around every cop (AI::System, racetune.ini)
    bool boxes = false;      // car boxes from car.ini sizes + velocity arrow (distance in the next second)
    bool xray = false;       // through walls (no depth test)
    float pathLen = 150.0f;  // metres ahead
};
extern Config cfg;

bool Install();                 // from features::Install
bool Installed();
bool Any();                     // something to draw
void SetWatched(uintptr_t car); // the car whose road edges are shown (player or spectated car)
void OnLostDevice();            // before IDirect3DDevice8::Reset
int LastPrims();                // primitives drawn in the last world frame
int LastPaths();                // cars with a path in the last world frame

}  // namespace overlay3d
