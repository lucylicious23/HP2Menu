// HP2Menu - the PC replay (RE-12 B/C): watch the current race, native replay controls, recording status.
// The game records every driving command of the local player (16-byte records, at most 21,599, ~30 per second)
// and plays them back by resetting the level and re-simulating (result 0x12 -> 0x45D670, interface
// HP2ReplayControls vtable 0x6609D8). Playback stops when the car's x position differs from the recording
// (Replay::ReadDrivingCommand 0x5330C0), so changes that are not driving input break a replay.
#pragma once
#include <cstdint>

namespace replay {

enum Stop { STOP_NONE, STOP_END, STOP_DESYNC, STOP_NOBUFFER, STOP_FULL, STOP_OTHER };
enum Why { OK, NO_RACE, ALREADY, PLAYERS, NETWORK, EMPTY, FINISHED, BUSY };

struct Info {
    bool race = false;       // live race interface (vtable 0x660F48)
    bool controls = false;   // replay controls interface (vtable 0x6609D8)
    bool playing = false;    // GameRules+0x8C
    bool paused = false;     // simulation paused (0x7221EC)
    int count = 0;           // recording: commands so far; playback: commands consumed
    int limit = 0;           // playback: commands in the recording
    int speedIdx = 3;        // 0..5 = 0.125x .. 4x
    float speed = 1.0f;
};

bool Install();           // read wrapper at 0x4A7707 (only observes)
Info Get();
Why CanWatch();
const char* WhyText(Why w, bool german);
bool RequestWatch();      // queued; runs when the menu is closed (Present, outside the simulation)
bool Pending();
void OnFrame(bool menuOpen);
bool ControlsActive();    // the replay owns the time scale then (it rewrites 0x7221F4 every frame)
bool Playing();           // GameRules+0x8C: the simulation re-plays the recording (also before the controls appear)
void TogglePause();       // native keyboard handler 0x48A950, code 0x39 (space)
void SetSpeed(int idx);   // native 0x48A820 (delta), keeps the label and clock in step
void Eject();             // code 0x01 (escape)
// last playback end seen by the wrapper
Stop LastStop();
const char* StopText(bool german);
int Records();            // capacity: 21,599
int RateHz();             // ~30 commands per second

// Menu changes that the recording cannot contain (it only holds steering, pedals and buttons). They are noted
// with the recording position; when a playback stops early, the last one before that point is named as the cause.
enum Change { CH_TELEPORT, CH_RESET, CH_STOP, CH_DAMAGE, CH_TYRES, CH_TUNING, CH_BOOST, CH_CRUISE, CH_STUNT, CH_JUMP,
              CH_GRAVITY, CH_COUNT };
void Note(int change);    // any thread of the game; ignored while a replay plays or outside a race
const char* ChangeName(int change, bool german);
// the autopilot switches the player's gearbox (car+0x308): noted with the recording position and switched the same
// way during playback, right before that command is read (otherwise a manual-gearbox player's replay drifts)
void NoteGearbox(uint8_t automatic);
// the rain's wet grip (a physics value): world.cpp writes it on the simulation thread right before a command is
// recorded and notes it here with that command; a playback writes the noted value through the sink at the same point
// (right before the command is read), so a replay drives on the grip of its recording whatever the rain does then
typedef void(__cdecl* GripSink)(float v);
void SetGripSink(GripSink fn);
void NoteGrip(float v);   // simulation thread, every recorded command; ignored while a replay plays
bool GripReplayed();      // a playback has set the grip of its recording (world.cpp then leaves it alone)
// diagnosis: logs the first commands of a recording (call right before the game records them)
void DiagLive(int device, const void* cmd);
// a playback stopped early: one message for the screen (true once per stop)
bool TakeStopNotice(char* buf, int size, bool german);

// RE-12 B.3: the pause menu has a finished but hidden button "Quit To Replay" (pc\pc.view.pause: Q2Replay with
// GS_DISABLE|GS_HIDE, lying on top of "Quit Race"). When on, the pause initialisation (HP2Pause vtable 0x6605F8
// slot 21 = 0x486D00) is wrapped: the buttons move closer together, Q2Replay gets its own row above "Quit to Windows",
// becomes visible and the game's own gate 0x4864E0 enables it after 30 s of race time. Pressing it runs the game's
// own Pause_QuitToReplay 0x486390 (confirmation, then result 0x12 = replay of the race so far).
extern bool pauseReplayButton;

// PS2-like: after the results (and their autosave) the race plays once with the game's replay player, then the
// end-game menu comes as usual (hook on the end-game call 0x45ACFB). Offline, one player.
extern bool afterRace;
bool InstallAfterRace();
bool AutoPlaying();       // the running playback was started by afterRace
bool InstallPauseButton();
bool PauseButtonActive();

}  // namespace replay
