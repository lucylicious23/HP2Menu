#pragma once
#include <cstdint>
#include <string>

struct IDirect3DDevice8;

// Light on the road (v0.37, drawn part by part since v0.38). The PC game draws headlights as glowing spots only: nothing
// in front of the car gets brighter, because the light of a track is baked into its vertex colours. This module draws the
// parts of the track that stand in a beam a second time, each one right after the game has drawn it: the game's own
// picture of the part x the picture of the lamp projected onto it, added to what is there. So it follows every bump, wall
// and tree, and vertices, indices, pictures and camera are the very ones the game has just used. No shadows: a beam goes
// through a wall that stands closer than its reach.
namespace roadlight {

enum Kind { BEAM = 0, BEACON = 1 };
struct Light {
    int kind;
    float pos[3], right[3], up[3], fwd[3];  // game coordinates
    float colour[3];  // light in the middle, 1 = the texture as it is, at most 2
    float range;      // metres
};

struct Part {                // a piece of track that was drawn last; its buffers, pictures and camera are still set on the device
    unsigned fvf, prim, verts, prims;
    float lo[3], hi[3];      // renderer coordinates: z negated
    float model[16];
    bool moved;              // model is not the identity
};

void Collect(uintptr_t rm, uintptr_t block);        // right after the game's executor has drawn a part
typedef int (*Source)(Light* out, int max);         // the lights of this very moment, asked before the first part of a picture
void Use(Source s);                                 // render thread, once per frame; null = off
bool Wanted();
void Fail();                                        // something was not as expected: off until the next start
void EndWorld();                                    // end of the world scene
bool SetLights(const Light* l, int n);              // for the parts that follow; false = none of them is bright enough
int LightPart(IDirect3DDevice8* d, const Part& p);  // how many of them reached the part
void OnLostDevice();
struct State { bool failed; int lights, parts, drawn, away, kind, sky; };
State Info();

// The light check (v0.39): shows for every part of the track why it is lit or not (lightcheck.cpp takes the pictures).
//   PARTS  green lit, blue no lamp reaches it, red no known material, yellow another camera, magenta taken for the sky,
//          cyan size not readable, grey the draw call failed
//   DEPTH  red the part as the game drew it + green where the light may go: yellow = right, red = the light is refused there
//   ALL    every part gets light, no matter where it is        FLAT  beam without its shape: only its reach is left
//   NONE   no light at all                                     IDS   every part in a colour of its own (number in Records)
enum Check { CHECK_OFF, CHECK_PARTS, CHECK_DEPTH, CHECK_ALL, CHECK_FLAT, CHECK_NONE, CHECK_IDS, CHECKS };
void SetCheck(int mode);
void Record(bool on);   // note every part of the pictures that follow
std::string Records();  // the last picture noted, one line per part

}  // namespace roadlight
