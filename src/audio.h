#pragma once
#include <vector>
#include <cstdint>
#include <cstddef>

// Audio & music (RE-3, _RE\codex\audio_report.md). Everything goes through the game's own audio code: its five volume
// options (GameRules+0x918..0x934, the same values as the options screen), its music stream player (track selector
// 0x512FA0, stream group 0x5EE210), the player engine object (0x6E26E8) and its engine loader (0x4355E0).
namespace audio {

bool Install();   // call wrappers: track selector 0x514C84/0x513545, engine gain 0x51D247, engine loader 0x51BFE7
void OnFrame();   // game thread, every frame (front end too): engine pitch, music history

// ---- music ----
struct Song {
    bool valid = false;
    int index = -1, total = 0, mode = 0;  // mode -1 menu music, -2 race music
    char title[96] = {}, artist[96] = {}, album[96] = {};
    int state = 0, elapsedMs = 0, totalMs = 0;  // state 2 = playing
};
bool CurrentSong(Song& s);
int TrackCount();
bool TrackLabel(int i, char* out, size_t n);  // "artist - title" from the playlist
bool RequestTrack(int i);                     // -1 = the game's own random pick; returns false when music is not playing
bool PreviousTrack();
extern bool repeat;                           // the selector returns the current track again

// ---- volume: the game's own five options (0..127), saved with the profile like the options screen ----
enum Channel { CH_MENU_MUSIC, CH_RACE_MUSIC, CH_ENGINE, CH_VOICE, CH_EFFECTS, CH_COUNT };
int Volume(int ch);              // -1 = not available
bool SetVolume(int ch, int value);

// ---- engine ----
struct EngineCfg {
    float pitch = 1.0f;  // base pitch E+0x20 (cents), x0.5..2
    float sweep = 1.0f;  // pitch bend range with rpm E+0x1C
    int donor = -1;      // engine sound type for player 1, next race load (-1 = the car's own)
    bool fix = false;    // low-volume fix: the engine gain never falls between 1 and the level below
    int fixLevel = 11;   // RE-3 B3: 11 is the lowest input gain that is never silent in all 20 engines
};
extern EngineCfg engine;
int EngineTypes();               // audio\sfx\car.ini maxcars (0x7A0C68)
const char* EngineName(int t);   // the cars that use this sound
bool EngineLive();               // player 1 has an engine object

// ---- speech (RE-3 D) ----
extern bool mutePoliceRadio;     // filter at the line submission 0x523AA9: everything but frontend.viv is dropped
struct SpeechBank { int row = -1, lines = 0; char label[48] = {}; };
int SpeechBanks(SpeechBank* out, int max);  // registered banks of the runtime table 0x82E838 (450 rows)
bool SpeechReady();
bool PlaySpeech(int row, int line, bool interrupt);  // Speech::PlayBankLine 0x5239D0, bypasses the radio filter
bool PlayNamed(const char* bank, int line);          // by name, line 1-based (negative: from the end); queued behind what is playing
int LastUnit();                                      // 19 / 27 / 31 / 46: the police unit the game last let speak, 0 = none yet
bool StopSpeech();                                   // 0x5241D0: clears the speech stream (announcer too)
// statistics of what the game itself picks (scripts\HP2Menu_speech.tsv, kept across sessions)
int HeardCount(int row, int line);
int HeardLines(int row, int lines);
int HeardTotal();
void FlushHeard();  // writes the statistics at most every 10 s (called from OnFrame)
// the speech index speechdr.viv lists far more banks than the PC version ships: the rest sits in "unused"
// folders without audio (only line counts and sizes are left)
struct CutSpeech {
    struct Bank { char name[40] = {}; int lines = 0, secs = 0; };
    bool loaded = false;
    std::vector<Bank> banks;  // radio, dispatch, helicopter, supervisor, announcer, menu
    int cutLocBanks = 0, cutLines = 0, cutSecs = 0;
    int shippedBanks = 0, shippedLines = 0, shippedSecs = 0;
};
const CutSpeech& Cut();

// ---- siren sound of your own car (RE-3 F2): the light bar stays as it is ----
enum Siren { SIREN_GAME, SIREN_OFF, SIREN_ON, SIREN_COUNT };
bool SetSiren(int mode);
int SirenMode();

// ---- environment ----
int Zone(uintptr_t car);         // acoustic zone of the ground face under the car (Body+0x248), -1 unknown
const char* ZoneName(int z, bool de);

}  // namespace audio
