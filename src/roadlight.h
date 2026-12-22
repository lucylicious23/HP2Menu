#pragma once
#include <cstdint>

struct IDirect3DDevice8;

// Light on the road (v0.37). The PC game draws headlights as glowing spots only: nothing in front of the car gets
// brighter, because the light of a track is baked into its vertex colours. This module lets the parts of the track that
// stand in a beam be drawn a second time at the end of the world scene: the game's own texture of the part x the picture
// of the lamp projected onto it, added to what is there. So it follows every bump, wall and tree. No shadows: a beam
// goes through a wall that stands closer than its reach.
namespace roadlight {

enum Kind { BEAM = 0, BEACON = 1 };
struct Light {
    int kind;
    float pos[3], right[3], up[3], fwd[3];  // game coordinates
    float colour[3];  // light in the middle, 1 = the texture as it is
    float range;      // metres
};

struct Part {                // a piece of track as the game has just drawn it (renderer coordinates: z negated)
    void *vb, *ib, *tex[3];  // Direct3D objects; the pictures in the order of the game's stages
    unsigned fvf, stride, prim, verts, prims;
    float lo[3], hi[3];
    float model[16];
    bool moved;              // model is not the identity
};

void Collect(uintptr_t rm, uintptr_t block);        // right after the game's executor has drawn a part
typedef int (*Source)(Light* out, int max);         // the lights of this very moment, asked right before drawing
void Use(Source s);                                 // render thread, once per frame; null = off
bool Wanted();
void Fail();                                        // something was not as expected: off until the next start
void Draw(uintptr_t vp);                            // end of the world scene
void DrawParts(IDirect3DDevice8* d, const float view[16], const float proj[16], const Part* p, int n, const Light* l, int lights, float fog);
void OnLostDevice();
struct State { bool failed; int lights, parts, drawn; };
State Info();

}  // namespace roadlight
