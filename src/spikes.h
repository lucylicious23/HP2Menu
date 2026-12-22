#pragma once
// Free spike strips: the game's two strips (models and tyre test are its own) without a roadblock around them, laid by
// you or dropped by the helicopter as in the PlayStation 2 version. Notes: ROADMAP 3.3 / 3.4.
#include <cstdint>

namespace spikes {

enum Drops { HELI_BARRELS, HELI_BOTH, HELI_STRIPS, HELI_NOTHING };
extern int heliDrops;  // [Police] HeliDrops
extern bool noHarm;    // "spike strips harmless" is on for the player

enum Result { OK, NORACE, NOFREE, NOROAD, FAILED };
Result Ahead(uintptr_t car);   // on the road in front of the car, further away the faster it drives
Result Behind(uintptr_t car);  // right behind it
int Laid();                    // strips of ours on the road
int Free();                    // strips the game still has, -1 = no race
void Clear();
bool TakeNews();               // one message for the screen: the helicopter has just thrown one in front of you

bool Install();     // the call that lets the helicopter drop something
void OnPostTick();  // simulation thread, after each step

}  // namespace spikes
