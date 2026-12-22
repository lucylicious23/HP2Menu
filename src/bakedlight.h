#pragma once
#include <cstdint>

// The light of the tracks (v0.36). The game has no lights for the world: the makers baked sun, shade and colour into the
// vertex colours of the track, and the pictures are multiplied by them. That is why a track stays sunny at night and why
// snow looked like bleached sand. The game keeps every vertex buffer's source in memory, so this module writes a changed
// copy into the buffer right before it is drawn and leaves the source alone: undo = write the source again.
namespace bakedlight {

struct Look {
    float tone[5] = {};             // per snowtab::Class: how far the light loses its colour (0..1)
    float lift[5] = {};             // how much snow lies there: it throws the light back, so the shade gets brighter
    float tint[3] = {1, 1, 1};      // light of the day on the track, 1 = as it was made
    float flat = 0.0f;              // 0..1: sunny patches and shade come closer together (no sun, no hard shade)
    float sky[3] = {1, 1, 1};       // the same for the sky mesh
};
struct State { bool hooked, failed, active; int changed, waiting; };  // buffers written / still waiting in the last frame

bool Install();                                // the three calls of the draw executor
void Frame(const Look& want, bool fast);       // render thread, once per frame; fast: no budget (the race is just starting)
void Renew();                                  // the device was reset: the game has filled the buffers from the sources again
State Info();

struct Share { float tone, lift; };
uint32_t Shade(uint32_t bgra, const Look& l, Share s);  // one vertex colour
Share ShareOf(const Look& l, const int* cls, int n);    // for a material with these pictures

}  // namespace bakedlight
