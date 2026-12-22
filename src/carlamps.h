#pragma once
#include <cstdint>

// Headlights, tail lights and brake lights for every car (v0.38). The PC game has a drawing function for lamps on cars
// (Glow::DrawVehicle 0x540AC0), but uses it for the brake, reversing and police lights of the drivable cars only: no car
// shows headlights, and the traffic has no light data at all. This module calls the same function for all of them, with
// the game's own picture of a lamp, at places from a table (carlamps_table.h).
namespace carlamps {

struct Want {
    bool head = false, tail = false, brake = false;
    float headSize = 0.5f;  // metres
    int headAlpha = 255;
};
typedef bool (*Ask)(uintptr_t car, bool ownBrakes, Want& w);  // ownBrakes: the game draws its brake lights; false = nothing to draw

bool Install(Ask ask);
void Source(uintptr_t player);  // render thread, every frame: the car whose lamp pictures are borrowed; 0 = no race
float Nose(uintptr_t car);  // metres from the middle of the car to its headlights, 0 = not a car from the table
struct State { bool installed, failed; int cars; };
State Info();

}  // namespace carlamps
