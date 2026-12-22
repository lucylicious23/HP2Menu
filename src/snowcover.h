#pragma once
#include <cstdint>

// Snow on the ground (v0.35). The game has no snow textures, so the track's own ones (track.fsh, all DXT) turn white in
// memory: only the two colours of each 4x4 block move towards white, the pattern stays. The files are never touched, and
// the game keeps the original pixels in memory, so the snow melts by writing those back.
namespace snowcover {

struct Look {
    float ground = 0.0f;  // 0..1 how much snow lies on grass, earth and roofs; 0 everywhere = the original textures
    float road = 0.0f;    // on roads and paving
    float rock = 0.0f;    // on cliffs and walls of rock
    float tree = 0.0f;    // on trees, bushes and the painted mountains
};
struct State {
    int textures, listed, white, pending;  // in track.fsh / on our list / changed now / still waiting for their turn
    const char* area;                      // "Alpine" ..., nullptr = track not recognised
    bool failed;
};

void Frame(uintptr_t track, const Look& want, bool fast);  // render thread, once per frame in a race; a part of the textures each time
void Forget();                                             // the race is over: the textures may be gone
State Info();

// one run of DXT blocks (8 bytes each, DXT3 16); cls = snowtab::Class
void Recolour(const uint8_t* src, uint8_t* dst, int blocks, bool dxt3, int cls, float amount);

}  // namespace snowcover
