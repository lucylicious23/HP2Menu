#pragma once
// Player autopilot (RE-7, _RE\codex\ai_control_report.md section A).
//
// The game builds the player's 8-byte driving command in AIPlayer::vf40 (0x4C14C0) by reading the input
// devices (0x4A76D0 -> InputMgr 0x52E800). We replace that one read: the rest of vf40 (tyre effects, finish
// brake), race progress, police, HUD, camera and replay recording all keep working with the original player.
// Steering, road preview and obstacle avoidance come from the game's own AI helpers; speed planning and
// pedals are ours, so the set speed is held exactly and corners are braked for in advance.
#include <cstdint>

namespace ap {

enum Style { STYLE_CALM, STYLE_CINEMA, STYLE_SPORT, STYLE_COUNT };
enum AtEnd { END_STOP, END_RETURN };  // point-to-point road in Free Roam

struct Config {
    bool on = false;
    float kmh = 120.0f;
    int style = STYLE_CINEMA;
    bool avoid = true;
    int atEnd = END_RETURN;
    bool freeRoam = false;  // the menu's Free Roam patch is on (set every tick by the menu)
};
extern Config cfg;

enum State { ST_OFF, ST_WAIT, ST_DRIVE, ST_REORIENT, ST_HOLD, ST_ENDSTOP, ST_NOROAD };

struct Status {
    State state = ST_OFF;
    float planned = 0, forward = 0, advised = 0, preview = 0, remaining = -1;
    float align = 1;
    int steer = 0, throttle = 0, brake = 0;
    bool avoiding = false;
    int resets = 0;
};
Status GetStatus();

bool Install();         // input hook 0x4A7731 + AIPlayer vf40 scope (vtable 0x6637D0); verified bytes only
bool Installed();
void PreTick();         // between sim ticks: restore the gearbox, return to the start, race changes
const char* StateName(State s, bool german);
// set by the controller when it gives up (three resets in a row); the menu shows a toast and clears it
extern volatile bool g_gaveUp;
bool HornHeld();         // the player's drive command has the horn bit (0x200) right now

}  // namespace ap
