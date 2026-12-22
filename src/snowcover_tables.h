// Which texture of a track's track.fsh is what, for the snow cover (snowcover.cpp): measured from the track geometry
// (share of flat and steep area per texture) and checked by eye. Numbers = texture names "0000"...
#pragma once
#include <cstdint>
namespace snowtab {
enum Class : uint8_t { NONE, GROUND, ROAD, ROCK, TREE };
constexpr uint16_t kAlpineGround[] = {
    0, 1, 3, 15, 48, 52, 69, 70, 82, 93, 103, 108, 109, 117, 122, 139, 159, 225};
constexpr uint16_t kAlpineRoad[] = {
    10, 11, 12, 14, 62, 230};
constexpr uint16_t kAlpineRock[] = {
    7, 44, 45, 58, 60, 73, 102, 104, 114, 130, 144, 219, 237};
constexpr uint16_t kAlpineTree[] = {
    22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 53, 54, 55, 56, 57, 238, 239};
constexpr uint16_t kMeditGround[] = {
    0, 9, 14, 18, 53, 69, 72, 87, 91, 92, 117, 140, 164};
constexpr uint16_t kMeditRoad[] = {
    19, 21, 22, 33, 34, 60, 61, 80, 88, 128, 129};
constexpr uint16_t kMeditRock[] = {
    7, 12, 58, 62, 101, 118, 120, 122, 141, 144};
constexpr uint16_t kMeditTree[] = {
    2, 3, 4, 11, 30, 83, 84, 85, 93, 94, 95, 114, 123, 124, 125, 126, 133, 134, 135, 136, 137, 149, 165, 166};
constexpr uint16_t kParklandGround[] = {
    12, 14, 31, 57, 64, 97, 121, 139, 165, 172, 181, 202};
constexpr uint16_t kParklandRoad[] = {
    17, 18, 19, 25, 62, 71, 73, 80, 83, 112, 116, 120, 125, 130, 132, 167, 194, 198, 201, 204};
constexpr uint16_t kParklandRock[] = {
    5, 21, 22, 26, 41, 49, 58, 87, 101, 105, 137, 143, 148, 164, 166, 187, 188};
constexpr uint16_t kParklandTree[] = {
    6, 7, 8, 9, 10, 11, 20, 27, 28, 35, 36, 37, 38, 39, 40, 47, 74, 82, 96};
constexpr uint16_t kTropicsGround[] = {
    9, 30, 61, 116, 118, 123, 141, 206, 224, 229, 236, 253, 267, 309, 310, 311, 339, 376, 448, 451, 466, 478, 501,
    509, 510, 511, 512};
constexpr uint16_t kTropicsRoad[] = {
    7, 12, 13, 14, 20, 34, 46, 60, 63, 82, 92, 109, 122, 125, 134, 152, 156, 167, 175, 176, 177, 179, 180, 183, 193,
    194, 196, 200, 209, 210, 226, 228, 232, 297, 298, 314, 316, 317, 325, 328, 341, 342, 347, 349, 350, 352, 379, 380,
    398, 439, 444, 450, 453, 454, 455, 456, 457, 469, 470, 482, 483, 500, 513};
constexpr uint16_t kTropicsRock[] = {
    10, 77, 78, 81, 113, 178, 222, 240, 247, 251, 258, 259, 260, 261, 262, 312, 333, 346, 360, 431};
constexpr uint16_t kTropicsTree[] = {
    0, 1, 3, 4, 5, 6, 18, 27, 62, 66, 67, 68, 79, 114, 126, 182, 191, 233, 234, 248, 249, 264, 268, 269, 271, 272,
    280, 281, 306, 318, 319, 320, 321, 322, 323, 324, 329, 330, 331, 338, 344, 345, 368, 369, 399, 400, 458, 460, 468,
    491, 531};
struct List { const uint16_t* v; int n; };
struct Env { const char* name; int textures; List list[5]; };  // told apart by the number of textures in track.fsh
#define SNOW_L(a) {a, (int)(sizeof(a) / sizeof(a[0]))}
constexpr Env kEnvs[] = {
    {"Alpine", 240, {{nullptr, 0}, SNOW_L(kAlpineGround), SNOW_L(kAlpineRoad), SNOW_L(kAlpineRock), SNOW_L(kAlpineTree)}},
    {"Medit", 179, {{nullptr, 0}, SNOW_L(kMeditGround), SNOW_L(kMeditRoad), SNOW_L(kMeditRock), SNOW_L(kMeditTree)}},
    {"Parkland", 205, {{nullptr, 0}, SNOW_L(kParklandGround), SNOW_L(kParklandRoad), SNOW_L(kParklandRock), SNOW_L(kParklandTree)}},
    {"Tropics", 542, {{nullptr, 0}, SNOW_L(kTropicsGround), SNOW_L(kTropicsRoad), SNOW_L(kTropicsRock), SNOW_L(kTropicsTree)}},
};
#undef SNOW_L
}  // namespace snowtab
