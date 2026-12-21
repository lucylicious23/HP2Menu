// HP2Menu - cinema camera (RE-12 A): automatic shots like a TV broadcast, cut by the menu.
// Roadside eyes are placed the way the game's own jump camera does it (CameraDirector::UpdateJumpCamera 0x40DEB0):
// sample the AI driving path ahead of the car (PathCursor::SampleAhead 0x4BE990 on the car's AI entity),
// take the road edge, put it on the ground and lift it. The menu's free-camera hook shows it.
// Director style: every frame of a shot is computed inside the camera hook right before BuildView, from the car's
// body as it is in that very frame - an operator who pans after the car, a handheld camera (slow sway, the
// strength changes per shot and within a shot), zoom gestures (creep in, a hand on the zoom ring, pull out, widen
// when the car runs out of the picture), crane/dolly moves, a tracking car, chase cams, low car-mounted inserts and
// a helicopter orbit, cut with varying lengths, wide -> medium -> close and one side of the road per sequence.
// v0.21: a road corridor (the same path samples, kept behind the car as it drives on) keeps the cameras on the
// road and scores the line of sight - over the road it is clear, beside it low lines run into barriers, trees and
// rocks; the ground mesh catches hills. Shots that would look at the back of a barrier are not taken, cameras that
// lose the car cut early. One line per shot goes to HP2Menu_cinema.csv for tuning.
// v0.22: the line of sight also asks the game's own collision (CollisionWorld::TraceSegment 0x43F000, what the
// game's camera collision 0x40B410 uses): walls, bridges and terrain block it; camera cars pull in front of walls
// and never get closer than an ellipse around the car. Wider pictures, longer roadside approaches, firmer zooms,
// shots that pan to or frame a nearby cop or opponent (the helicopter swings over and punches in like TV), and
// scenery cutaways: a drone flight or pan over the landscape ahead, then a hard cut back to the car.
// Animation runs on the game clock (0x7221F0): slow motion slows it, pause freezes it. Camera only: replays stay intact.
#pragma once
#include <cstdint>

namespace cinema {

enum Style { STYLE_CLASSIC, STYLE_DIRECTOR };
enum Side { SIDE_GAME, SIDE_ALTERNATE, SIDE_RANDOM };
enum Zoom { ZOOM_FIXED, ZOOM_GAME, ZOOM_TV };
enum ShotType { SHOT_ROADSIDE, SHOT_CRANE, SHOT_TRACK, SHOT_CHASE, SHOT_LOW, SHOT_HELI, SHOT_SCENERY, SHOT_COUNT };

struct Config {
    int style = STYLE_DIRECTOR;  // classic = the v0.19 camera (roadside only, rigid, no gestures)
    // roadside placement (both styles)
    float height = 2.0f;    // eye above the road edge, metres (the jump camera: edge + 2 m)
    float outward = 0.0f;   // extra distance beyond the road edge, metres
    int side = SIDE_GAME;   // classic: the game uses the side the car is driving on
    bool varied = true;     // some shots low, some high
    int zoom = ZOOM_TV;
    float fov = 35.0f;      // the jump camera's first shot: 35 degrees; with TV zoom the widest angle
    float frame = 9.0f;     // TV zoom: width of the picture at the car, metres
    float hold = 20.0f;     // cut when the car is this far past the camera, metres
    // director style
    float shake = 1.0f;        // handheld camera: 0 off, 1 normal, 2 strong
    float operatorLag = 1.0f;  // 0 = aim glued to the car, 1 = an operator pans after it, 2 = loose
    float gestures = 1.0f;     // zoom gestures: 0 none, 1 normal, 2 often
    float pace = 1.0f;         // cutting pace: 0.5 long shots, 2 quick cuts
    float blend = 0.0f;        // share of soft camera moves instead of hard cuts (0..1); off since v0.23 (hard cuts look better)
    bool types[SHOT_COUNT] = {true, true, true, true, true, true, false};  // scenery off by default since v0.23
    bool focusOthers = true;   // director: some shots pan to or frame a nearby cop or opponent
    bool keepOnRoad = true;    // director: cameras stay on the road and need a free line of sight to the car
    bool log = true;           // one line per shot in HP2Menu_cinema.csv (placement, framing, sight, car detail)
};
extern Config cfg;

// hand-picked camera spots of the current track (world positions, set with the freecam): a roadside shot of the
// director uses one when it lies ahead of the car, like the fixed trackside cameras of the PS2 replay
constexpr int kMaxSpots = 64;
void SetSpots(const float (*pts)[3], int n);
int SpotsUsed();               // roadside shots from a picked spot so far
bool Start(uintptr_t car);  // false: no race / no camera hook
void Stop();
bool Active();
// every frame (Present): car = the car to film (player or spectated car); 0 stops
void Update(uintptr_t car);
int ShotCount();
bool RoadPlaced();             // the current roadside/crane shot came from the road path
int CurrentType();             // ShotType, -1 if off
const char* TypeName(int type, bool de);
const char* ShotDetail(bool de);  // type, variant, zoom gesture and focus of the current shot, e.g. "Kran (hoch) · Kriech-Zoom"
const char* LiveInfo(bool de);    // live checks of the current shot, e.g. "Sicht 92% · LOD 87 · 34 m"
const char* LogPath();            // the shot log file

}  // namespace cinema
