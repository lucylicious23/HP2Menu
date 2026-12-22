#include "audio.h"
#include "game.h"
#include "util.h"
#include "replay.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace audio {

bool repeat = false;
bool mutePoliceRadio = false;
EngineCfg engine;

namespace {

// ---- addresses (audio_report.md) ----
constexpr uintptr_t kSelectTrack = 0x512FA0;  // ChooseNextTrack C0 -> index or -1
constexpr uintptr_t kSelCallAuto = 0x514C84, kSelCallFirst = 0x513545;
constexpr uintptr_t kChannelGain = 0x51CA10;  // CalculateChannelGain C3(base, class, level) = base*slider*level >> 14
constexpr uintptr_t kEngGainCall = 0x51D247;  // the engine-class call of the vehicle audio update
constexpr uintptr_t kLoadEngine  = 0x4355E0;  // EngineAudio::LoadPlayerEngine C2(type, viewport)
constexpr uintptr_t kLoadEngCall = 0x51BFE7;  // player 1 in VehicleAudio::LoadRaceCarBanks
constexpr uintptr_t kClearGroup  = 0x5EE210;  // ClearStreamGroup C1 (locks itself)
constexpr uintptr_t kStreamGain  = 0x5ED620;  // SetStreamGain C2(group, gain)
constexpr uintptr_t kStreamInfo  = 0x5EE910;  // GetStreamEntryInfo C2(ticket, info[4])
constexpr uintptr_t kLock = 0x5ECE10, kUnlock = 0x5ECE30;

constexpr uintptr_t kAudioOn = 0x7930D4, kMusicBase = 0x79371C, kEngineObj = 0x6E26E8, kEngineTypes = 0x7A0C68;
constexpr uintptr_t kMusicOn = 0x79D6F8, kTrack = 0x79D6FC, kMusicMode = 0x79D700, kMusicGroup = 0x79D704,
                    kTrackTotal = 0x79D708, kTitle = 0x79D3E8, kArtist = 0x79D4EC, kAlbum = 0x79D5F0,
                    kBackend = 0x7A0BE0, kDuck = 0x7A0C50, kPaths = 0x79D8F8, kMeta = 0x793B90;
constexpr int PATH_STRIDE = 0x104, META_STRIDE = 0x30C, kMaxTracks = 50;
constexpr int GAME_AUDIO = 0x50, A_TICKET = 0x04;
constexpr int E_BEND = 0x1C, E_BASS = 0x20;
constexpr int B_FACE = 0x214, B_ZONE = 0x248;
// speech
constexpr uintptr_t kPlayLine = 0x5239D0;     // Speech::PlayBankLine T3(bankId, relOffset, extra), ret 0x0C
constexpr uintptr_t kPlayLineCall = 0x523AA9; // in the event callback 0x523A90 (ecx = Speech)
constexpr uintptr_t kStopSpeech = 0x5241D0;   // T0: clear the speech stream group
constexpr uintptr_t kResolveLine = 0x63B330;  // C3(header, line, out): out[1] = offset in the bank's .dat
constexpr uintptr_t kBankRows = 0x82E838;     // 450 rows of 0x60: +0 id, +4 viv path, +0x54 header, +0x5C dat offset
constexpr int GAME_SPEECH = 0x54, SP_READY = 0x14, ROW_STRIDE = 0x60, kRows = 450;
// siren
constexpr uintptr_t kSirenRead = 0x51AB08;    // mov al,[ebx+62B] in the player sound update 0x51A670

const int kOptionField[CH_COUNT] = {0x918, 0x91C, 0x930, 0x934, 0x920};  // options 0x30..0x34 (GameRules ctor 0x53552A..)

typedef int(__cdecl* IntFn)();
typedef int(__cdecl* GainFn)(int base, int cls, int level);
typedef int(__cdecl* LoadFn)(int type, int vp);
typedef int(__cdecl* Int1Fn)(int);
typedef int(__cdecl* Int2Fn)(int, int);
typedef int(__cdecl* InfoFn)(int, int*);
typedef void(__cdecl* VoidFn)();
typedef int(__fastcall* PlayLineFn)(uintptr_t speech, int edx, int bank, int offset, int extra);
typedef void(__fastcall* ThisFn)(uintptr_t self, int edx);
typedef int(__cdecl* ResolveFn)(const void* header, unsigned line, void* out);

volatile LONG g_request = -1;   // track the selector returns once
int g_history[32], g_histN = 0, g_lastSeen = -1;
bool g_hookSel = false, g_hookGain = false, g_hookLoad = false, g_hookSpeech = false;
int g_siren = SIREN_GAME;
struct EngSave { uintptr_t e = 0; int bass = 0, bend = 0, wroteBass = 0, wroteBend = 0; bool wrote = false; } g_eng;

bool MusicReady() {
    return util::ReadOr<int>(kAudioOn, 0) && util::ReadOr<int>(kMusicOn, 0) && util::ReadOr<int>(kBackend, 0) == -4;
}
int Total() {
    int n = util::ReadOr<int>(kTrackTotal, 0);
    return n < 0 ? 0 : n > kMaxTracks ? kMaxTracks : n;
}
bool HasPath(int i) { return i >= 0 && i < Total() && util::ReadOr<char>(kPaths + i * PATH_STRIDE, 0) != 0; }

// Song length from the EA stream header of the track file (SCHl, "PT" patch: tag 0x85 = samples, 0x84 = rate).
// GetStreamEntryInfo's fourth value is only the 5 s stream buffer, not the length.
void CopyStr(char* dst, size_t n, uintptr_t src);
int g_lenMs[kMaxTracks];
char g_lenPath[kMaxTracks][64];

int ParseAsfLength(const char* rel) {
    char path[MAX_PATH];
    if (rel[0] && rel[1] == ':') strcpy_s(path, rel);
    else {
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char* sl = strrchr(path, '\\');
        if (sl) sl[1] = 0;
        strcat_s(path, rel);
    }
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    uint8_t d[256] = {};
    DWORD got = 0;
    ReadFile(f, d, sizeof(d), &got, nullptr);
    CloseHandle(f);
    if (got < 16 || memcmp(d, "SCHl", 4) != 0 || memcmp(d + 8, "PT", 2) != 0) return 0;
    DWORD end = *(uint32_t*)(d + 4);
    if (end > got) end = got;
    uint32_t samples = 0, rate = 22050;
    for (DWORD p = 12; p < end;) {
        uint8_t t = d[p++];
        if (t == 0xFF) break;
        if (t >= 0xFC) continue;  // sub-header markers without a value
        if (p >= end) break;
        uint8_t n = d[p++];
        if (n > 4 || p + n > end) break;
        uint32_t v = 0;
        for (uint8_t k = 0; k < n; ++k) v = (v << 8) | d[p + k];
        p += n;
        if (t == 0x85) samples = v;
        else if (t == 0x84 && v) rate = v;
    }
    return samples ? (int)((unsigned long long)samples * 1000 / rate) : 0;
}

int SongLengthMs(int i) {
    if (!HasPath(i) || i >= kMaxTracks) return 0;
    char rel[64] = {};
    CopyStr(rel, sizeof(rel), kPaths + i * PATH_STRIDE);
    if (strcmp(rel, g_lenPath[i]) != 0) {  // cached per path, read once
        strcpy_s(g_lenPath[i], rel);
        g_lenMs[i] = ParseAsfLength(rel);
    }
    return g_lenMs[i];
}

int __cdecl SelectHook() {
    LONG req = InterlockedExchange(&g_request, -1);
    if (req >= 0 && HasPath((int)req)) return (int)req;
    int cur = util::ReadOr<int>(kTrack, -1);
    if (repeat && HasPath(cur)) return cur;
    return ((IntFn)kSelectTrack)();
}

int __cdecl EngineGainHook(int base, int cls, int level) {
    int g = ((GainFn)kChannelGain)(base, cls, level);
    if (!engine.fix || cls != 1 || replay::Playing()) return g;  // replay keeps its distance fades
    uintptr_t rules = game::Sub(game::GAME_GAMERULES);
    if (!rules || util::ReadOr<int>(rules + kOptionField[CH_ENGINE], 0) <= 0 || base <= 0 || level <= 0) return 0;
    int lo = engine.fixLevel < 1 ? 1 : engine.fixLevel > 40 ? 40 : engine.fixLevel;
    return g < lo ? lo : g;
}

int __cdecl LoadEngineHook(int type, int vp) {
    int n = util::ReadOr<int>(kEngineTypes, 0);
    if (engine.donor >= 0 && engine.donor < n && engine.donor != type) {
        util::Log("Audio: Motorsound Typ %d statt %d (Spieler %d)", engine.donor, type, vp + 1);
        type = engine.donor;
    }
    return ((LoadFn)kLoadEngine)(type, vp);
}

bool RowIsFrontend(int bank) {
    for (int i = 0; i < kRows; ++i) {
        uintptr_t row = kBankRows + i * ROW_STRIDE;
        if (util::ReadOr<int>(row, -2) != bank) continue;
        char path[0x50];
        if (!util::SafeCopy(path, (const void*)(row + 4), sizeof(path))) return true;
        path[sizeof(path) - 1] = 0;
        _strlwr_s(path);
        return strstr(path, "frontend") != nullptr;  // announcer, car and track descriptions, Busted
    }
    return true;  // unknown: let it through
}

void RecordHeard(int bank, int offset);  // speech statistics, defined below
int g_lastUnit = 0;
void NoteUnit(int bank);

int __fastcall PlayLineHook(uintptr_t speech, int edx, int bank, int offset, int extra) {
    (void)edx;
    RecordHeard(bank, offset);  // what the game picked, also while the radio is muted
    NoteUnit(bank);
    if (mutePoliceRadio && !RowIsFrontend(bank)) return 0;  // police radio, dispatch and location calls
    return ((PlayLineFn)kPlayLine)(speech, 0, bank, offset, extra);
}

bool PatchCall(uintptr_t site, uintptr_t expect, void* hook, const char* what) {
    uint8_t cur[5];
    bool ok = util::Read(site, cur) && cur[0] == 0xE8 && (int32_t)(expect - (site + 5)) == *(int32_t*)(cur + 1);
    if (ok) {
        int32_t rel = (int32_t)((uintptr_t)hook - (site + 5));
        ok = game::WriteCode(site + 1, &rel, 4);
    }
    util::Log("Audio: %s bei %08X %s", what, (unsigned)site, ok ? "aktiv" : "NICHT installiert (unerwartete Bytes)");
    return ok;
}

void CopyStr(char* dst, size_t n, uintptr_t src) {
    if (!util::SafeCopy(dst, (const void*)src, n - 1)) dst[0] = 0;
    dst[n - 1] = 0;
}

void ApplyMusicGain() {
    if (!MusicReady() || util::ReadOr<int>(kDuck, 0)) return;  // a running speech duck keeps its own level
    int mode = util::ReadOr<int>(kMusicMode, 0);
    int gain = 0;
    __try {
        gain = ((GainFn)kChannelGain)(util::ReadOr<int>(kMusicBase, 0), mode == -1 ? 4 : 5, 127);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    ((VoidFn)kLock)();
    __try {
        ((Int2Fn)kStreamGain)(util::ReadOr<int>(kMusicGroup, -1), gain);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Audio: Musik-Lautstärke live - Ausnahme");
    }
    ((VoidFn)kUnlock)();  // never leave the library lock held
}

}  // namespace

bool Install() {
    if (!game::Ok()) return false;
    if (!g_hookSel) {
        g_hookSel = PatchCall(kSelCallAuto, kSelectTrack, (void*)&SelectHook, "Titelwahl (weiter)");
        if (g_hookSel) PatchCall(kSelCallFirst, kSelectTrack, (void*)&SelectHook, "Titelwahl (Start)");
    }
    if (!g_hookGain) g_hookGain = PatchCall(kEngGainCall, kChannelGain, (void*)&EngineGainHook, "Motor-Pegel");
    if (!g_hookLoad) g_hookLoad = PatchCall(kLoadEngCall, kLoadEngine, (void*)&LoadEngineHook, "Motorsound laden");
    if (!g_hookSpeech) g_hookSpeech = PatchCall(kPlayLineCall, kPlayLine, (void*)&PlayLineHook, "Sprachfilter (Polizeifunk)");
    return g_hookSel && g_hookGain && g_hookLoad && g_hookSpeech;
}

void OnFrame() {
    FlushHeard();
    // engine pitch: E+0x20 base offset in cents, E+0x1C bend range; read by the layer update at its next callback
    uintptr_t e = util::Ptr(kEngineObj);
    if (e != g_eng.e) g_eng = EngSave(), g_eng.e = e;
    if (e) {
        int bass, bend;
        if (util::Read(e + E_BASS, bass) && util::Read(e + E_BEND, bend)) {
            if (!g_eng.wrote || bass != g_eng.wroteBass || bend != g_eng.wroteBend) {
                g_eng.bass = bass, g_eng.bend = bend;  // first look, or the game loaded a new engine here
                g_eng.wrote = false;
            }
            float p = engine.pitch < 0.25f ? 0.25f : engine.pitch > 4.0f ? 4.0f : engine.pitch;
            float s = engine.sweep < 0.1f ? 0.1f : engine.sweep > 4.0f ? 4.0f : engine.sweep;
            int wantBass = g_eng.bass + (int)std::lround(1200.0 * std::log2((double)p));
            int wantBend = (int)std::lround(g_eng.bend * (double)s);
            if (wantBass != bass) util::Write<int>(e + E_BASS, wantBass);
            if (wantBend != bend) util::Write<int>(e + E_BEND, wantBend);
            g_eng.wroteBass = wantBass, g_eng.wroteBend = wantBend, g_eng.wrote = true;
        }
    }
    // music history for "previous": every track that actually came on
    if (MusicReady()) {
        int cur = util::ReadOr<int>(kTrack, -1);
        if (cur != g_lastSeen && HasPath(cur)) {
            if (g_histN == (int)(sizeof(g_history) / sizeof(g_history[0]))) {
                memmove(g_history, g_history + 1, sizeof(g_history) - sizeof(int));
                --g_histN;
            }
            g_history[g_histN++] = cur;
        }
        g_lastSeen = cur;
    }
}

bool CurrentSong(Song& s) {
    s = Song();
    if (!util::ReadOr<int>(kAudioOn, 0) || !util::ReadOr<int>(kMusicOn, 0)) return false;
    s.index = util::ReadOr<int>(kTrack, -1);
    s.total = Total();
    s.mode = util::ReadOr<int>(kMusicMode, 0);
    CopyStr(s.title, sizeof(s.title), kTitle);
    CopyStr(s.artist, sizeof(s.artist), kArtist);
    CopyStr(s.album, sizeof(s.album), kAlbum);
    uintptr_t a = game::Sub(GAME_AUDIO);
    int ticket = a ? util::ReadOr<int>(a + A_TICKET, -1) : -1;
    if (ticket >= 0 && util::ReadOr<int>(kBackend, 0) == -4) {
        int info[4] = {}, r = -1;
        ((VoidFn)kLock)();
        __try {
            r = ((InfoFn)kStreamInfo)(ticket, info);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            r = -1;
        }
        ((VoidFn)kUnlock)();
        if (r == 0) s.state = info[0], s.elapsedMs = info[1];
    }
    s.totalMs = SongLengthMs(s.index);
    s.valid = s.index >= 0 && s.index < s.total;
    return s.valid;
}

int TrackCount() { return Total(); }

bool TrackLabel(int i, char* out, size_t n) {
    if (!out || n < 4) return false;
    out[0] = 0;
    if (!HasPath(i)) return false;
    char artist[64], title[64];
    CopyStr(artist, sizeof(artist), kMeta + i * META_STRIDE);
    CopyStr(title, sizeof(title), kMeta + i * META_STRIDE + 0x104);
    if (title[0] && artist[0]) sprintf_s(out, n, "%d. %s - %s", i + 1, artist, title);
    else if (title[0]) sprintf_s(out, n, "%d. %s", i + 1, title);
    else sprintf_s(out, n, "%d. track%d.asf", i + 1, i);
    return true;
}

bool RequestTrack(int i) {
    if (!g_hookSel || !MusicReady()) return false;
    if (i >= 0 && !HasPath(i)) return false;
    InterlockedExchange(&g_request, i);
    __try {
        ((Int1Fn)kClearGroup)(util::ReadOr<int>(kMusicGroup, -1));  // the player sees an empty queue and asks the selector
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedExchange(&g_request, -1);
        util::Log("Audio: Titelwechsel - Ausnahme");
        return false;
    }
    util::Log("Audio: Titelwechsel auf %d", i);
    return true;
}

bool PreviousTrack() {
    if (g_histN < 2) return RequestTrack(util::ReadOr<int>(kTrack, -1));  // nothing before: restart this one
    int prev = g_history[g_histN - 2];
    g_histN -= 2;  // the requested track is pushed again when it comes on
    g_lastSeen = -1;
    return RequestTrack(prev);
}

int Volume(int ch) {
    uintptr_t rules = game::Sub(game::GAME_GAMERULES);
    if (ch < 0 || ch >= CH_COUNT || !rules) return -1;
    return util::ReadOr<int>(rules + kOptionField[ch], -1);
}

bool SetVolume(int ch, int value) {
    uintptr_t rules = game::Sub(game::GAME_GAMERULES);
    if (ch < 0 || ch >= CH_COUNT || !rules) return false;
    value = value < 0 ? 0 : value > 127 ? 127 : value;
    if (!util::Write<int>(rules + kOptionField[ch], value)) return false;  // CalculateChannelGain reads these live
    if (ch == CH_MENU_MUSIC || ch == CH_RACE_MUSIC) {
        int mode = util::ReadOr<int>(kMusicMode, 0);
        if ((mode == -1) == (ch == CH_MENU_MUSIC)) ApplyMusicGain();  // the running stream keeps its gain otherwise
    }
    return true;
}

int EngineTypes() {
    int n = util::ReadOr<int>(kEngineTypes, 0);
    return n < 0 ? 0 : n > 64 ? 64 : n;
}

const char* EngineName(int t) {
    // audio\sfx\car.ini types and the car folders that use them (RE-3 B1); the game reuses some sets
    static const char* const kNames[] = {"Diablo / Murciélago", "F50", "Carrera GT", "McLaren F1", "Jaguar XKR",
                                         "911 Turbo", "BMW M5", "Speedster / VX220", "HSV GTS", "Mustang Cobra R",
                                         "Vanquish", "CL55 AMG", "360 Modena", "Corvette Z06", "Elise",
                                         "Z8 / Crown Victoria", "Barchetta", "CLK-GTR", "Holden TS50", "Viper GTS"};
    static char buf[16];
    if (t >= 0 && t < (int)(sizeof(kNames) / sizeof(kNames[0]))) return kNames[t];
    sprintf_s(buf, "Typ %d", t);
    return buf;
}

bool EngineLive() { return util::Ptr(kEngineObj) != 0; }

int Zone(uintptr_t car) {
    uintptr_t b = car ? game::Body(car) : 0;
    if (!b || !util::Ptr(b + B_FACE)) return -1;
    return util::ReadOr<uint16_t>(b + B_ZONE, 0xFFFF) & 0xFF;
}

const char* ZoneName(int z, bool de) {
    switch (z) {
    case 0: return de ? "offen" : "open";
    case 1:
    case 2: return de ? "hallend" : "reflective";
    case 3: return de ? "Fels / Schlucht, Tunnel-Einfahrt" : "rock / canyon, tunnel approach";
    case 4: return de ? "Tunnel / überdacht" : "tunnel / covered";
    case 5: return de ? "Sonderfläche" : "special surface";
    case 6: return de ? "Brücke" : "bridge";
    case -1: return de ? "unbekannt" : "unknown";
    default: return "?";
    }
}

// ---------------------------------------------------------------- speech
namespace {
struct Labels {
    bool loaded = false;
    int numBanks = 0, numLoc = 0;
    char dir[MAX_PATH] = {};
    char bank[256][32];
    char loc[64][24];
} g_lbl;

void LoadLabels() {
    if (g_lbl.loaded) return;
    g_lbl.loaded = true;
    // the speech folder from the first registered row's archive path (audio\speech\<language>\radio.viv)
    char rel[0x50] = {};
    for (int i = 0; i < kRows && !rel[0]; ++i) {
        uintptr_t row = kBankRows + i * ROW_STRIDE;
        if (util::ReadOr<int>(row, -1) >= 0 && util::SafeCopy(rel, (const void*)(row + 4), sizeof(rel) - 1)) rel[sizeof(rel) - 1] = 0;
    }
    char* slash = strrchr(rel, '\\');
    if (!slash) slash = strrchr(rel, '/');
    if (!slash) return;
    slash[1] = 0;
    char dir[MAX_PATH];
    if (rel[1] == ':') strcpy_s(dir, rel);
    else {
        GetModuleFileNameA(nullptr, dir, MAX_PATH);
        char* s = strrchr(dir, '\\');
        if (s) s[1] = 0;
        strcat_s(dir, rel);
    }
    char ini[MAX_PATH], key[32];
    sprintf_s(ini, "%sspchbnks.ini", dir);
    g_lbl.numBanks = (int)GetPrivateProfileIntA("speech", "numbanks", 0, ini);
    if (g_lbl.numBanks > 256) g_lbl.numBanks = 256;
    for (int i = 0; i < g_lbl.numBanks; ++i) {
        sprintf_s(key, "bank%d", i);
        GetPrivateProfileStringA(key, "bank", "", g_lbl.bank[i], sizeof(g_lbl.bank[i]), ini);
    }
    sprintf_s(ini, "%slocation.ini", dir);
    g_lbl.numLoc = (int)GetPrivateProfileIntA("locations", "numloc", 0, ini);
    if (g_lbl.numLoc > 64) g_lbl.numLoc = 64;
    for (int i = 0; i < g_lbl.numLoc; ++i) {
        sprintf_s(key, "loc%d", i);
        GetPrivateProfileStringA("locations", key, "", g_lbl.loc[i], sizeof(g_lbl.loc[i]), ini);
    }
    strcpy_s(g_lbl.dir, dir);
    util::Log("Audio: Sprachbänke beschriftet (%d Bänke, %d Orte aus %s)", g_lbl.numBanks, g_lbl.numLoc, dir);
}

void RowLabel(int i, char* out, size_t n) {
    LoadLabels();
    if (i < g_lbl.numBanks && g_lbl.bank[i][0]) {
        sprintf_s(out, n, "%s", g_lbl.bank[i]);
        return;
    }
    // location groups after the named banks: <archive prefix> + location name (19loc.viv -> "19 Tunnel")
    char path[0x50] = {};
    util::SafeCopy(path, (const void*)(kBankRows + i * ROW_STRIDE + 4), sizeof(path) - 1);
    const char* file = strrchr(path, '\\');
    file = file ? file + 1 : path;
    char prefix[16] = {};
    for (int k = 0; k < 15 && file[k] && file[k] != '.'; ++k) prefix[k] = file[k];
    char* l = strstr(prefix, "loc");
    if (l) *l = 0;
    int idx = g_lbl.numLoc > 0 && i >= g_lbl.numBanks ? (i - g_lbl.numBanks) % g_lbl.numLoc : -1;
    if (idx >= 0 && g_lbl.loc[idx][0]) sprintf_s(out, n, "%s %s", prefix, g_lbl.loc[idx]);
    else sprintf_s(out, n, "%s #%d", prefix[0] ? prefix : "bank", i);
}

uintptr_t Speech() { return game::Sub(GAME_SPEECH); }

// ---- which recordings the game itself picks (statistics across sessions) ----
struct Heard {
    bool loaded = false, dirty = false;
    DWORD savedAt = 0;
    std::map<std::string, int> n;  // "<bank label>#<line>" -> times picked
} g_heard;

void HeardFile(char* out, size_t n) {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&HeardFile, &self);
    GetModuleFileNameA(self, out, (DWORD)n);
    char* sl = strrchr(out, '\\');
    if (sl) sl[1] = 0;
    strcat_s(out, n, "HP2Menu_speech.tsv");
}

void LoadHeard() {
    if (g_heard.loaded) return;
    g_heard.loaded = true;
    char path[MAX_PATH];
    HeardFile(path, sizeof(path));
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") || !f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char* t1 = strchr(line, '\t');
        char* t2 = t1 ? strchr(t1 + 1, '\t') : nullptr;
        if (!t1 || !t2 || line[0] == '#') continue;
        *t1 = 0, *t2 = 0;
        g_heard.n[std::string(line) + "#" + (t1 + 1)] = atoi(t2 + 1);
    }
    fclose(f);
}

void SaveHeard() {
    char path[MAX_PATH];
    HeardFile(path, sizeof(path));
    FILE* f = nullptr;
    if (fopen_s(&f, path, "w") || !f) return;
    fputs("# HP2Menu: speech recordings the game itself picked (bank, recording 1-based, count)\n", f);
    for (auto& kv : g_heard.n) {
        size_t h = kv.first.rfind('#');
        fprintf(f, "%s\t%s\t%d\n", kv.first.substr(0, h).c_str(), kv.first.substr(h + 1).c_str(), kv.second);
    }
    fclose(f);
    g_heard.dirty = false;
    g_heard.savedAt = GetTickCount();
}

int RowOfBank(int bank) {
    for (int i = 0; i < kRows; ++i)
        if (util::ReadOr<int>(kBankRows + i * ROW_STRIDE, -2) == bank) return i;
    return -1;
}

void NoteUnit(int bank) {
    int row = RowOfBank(bank);
    if (row < 0) return;
    char label[48];
    RowLabel(row, label, sizeof(label));
    int u = atoi(label);
    if (u == 19 || u == 27 || u == 31 || u == 46) g_lastUnit = u;
}

int LineOfOffset(int row, int offset) {
    uintptr_t hdr = util::Ptr(kBankRows + row * ROW_STRIDE + 0x54);
    int lines = hdr ? util::ReadOr<uint8_t>(hdr + 5, 0) : 0;
    for (int l = 0; l < lines; ++l) {
        uint32_t info[16] = {};
        __try {
            if (((ResolveFn)kResolveLine)((const void*)hdr, (unsigned)l, info) && (int)info[1] == offset) return l;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1;
        }
    }
    return -1;
}

std::string HeardKey(int row, int line) {
    char label[48];
    RowLabel(row, label, sizeof(label));
    return std::string(label) + "#" + std::to_string(line + 1);
}

void RecordHeard(int bank, int offset) {
    int row = RowOfBank(bank);
    int line = row >= 0 ? LineOfOffset(row, offset) : -1;
    if (line < 0) return;
    LoadHeard();
    ++g_heard.n[HeardKey(row, line)];
    g_heard.dirty = true;
}
}  // namespace

int HeardCount(int row, int line) {
    LoadHeard();
    auto it = g_heard.n.find(HeardKey(row, line));
    return it == g_heard.n.end() ? 0 : it->second;
}

int HeardLines(int row, int lines) {
    int k = 0;
    for (int l = 0; l < lines; ++l) k += HeardCount(row, l) > 0;
    return k;
}

int HeardTotal() {
    LoadHeard();
    return (int)g_heard.n.size();
}

void FlushHeard() {
    if (g_heard.dirty && GetTickCount() - g_heard.savedAt > 10000) SaveHeard();
}

// ---- banks the speech index lists but the PC version ships without audio (folders "unused") ----
const CutSpeech& Cut() {
    static CutSpeech c;
    if (c.loaded) return c;
    c.loaded = true;
    LoadLabels();
    char path[MAX_PATH];
    if (g_lbl.dir[0]) sprintf_s(path, "%sspeechdr.viv", g_lbl.dir);
    else {
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char* sl = strrchr(path, '\\');
        if (sl) sl[1] = 0;
        strcat_s(path, "audio\\speech\\english\\speechdr.viv");
    }
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return c;
    DWORD size = GetFileSize(f, nullptr), got = 0;
    std::vector<uint8_t> d(size < (8u << 20) ? size : 0);
    if (!d.empty()) ReadFile(f, d.data(), size, &got, nullptr);
    CloseHandle(f);
    if (got < 16 || memcmp(d.data(), "BIGF", 4) != 0) return c;
    auto be32 = [&](size_t o) { return (uint32_t)d[o] << 24 | (uint32_t)d[o + 1] << 16 | (uint32_t)d[o + 2] << 8 | d[o + 3]; };
    const double kBytesPerSec = 5171.0;  // EA ADPCM speech, measured on radio.viv
    uint32_t count = be32(8);
    size_t p = 16;
    for (uint32_t i = 0; i < count && p + 9 < got; ++i) {
        uint32_t off = be32(p), len = be32(p + 4);
        p += 8;
        const char* name = (const char*)&d[p];
        size_t nl = strnlen(name, got - p);
        p += nl + 1;
        if (nl < 5 || _stricmp(name + nl - 4, ".hdr") != 0 || off + 12 > got || len < 12) continue;
        const uint8_t* h = &d[off];
        int lines = h[5];
        double secs = (double)(*(uint32_t*)(h + 8)) * (h[7] + 1) * 256 / kBytesPerSec;
        char low[128];
        strncpy_s(low, name, _TRUNCATE);
        _strlwr_s(low);
        if (!strstr(low, "\\unused\\")) {
            ++c.shippedBanks, c.shippedLines += lines, c.shippedSecs += (int)secs;
            continue;
        }
        c.cutLines += lines, c.cutSecs += (int)secs;
        if (strstr(low, "locations")) {
            ++c.cutLocBanks;
            continue;
        }
        CutSpeech::Bank b;
        const char* base = strrchr(name, '\\');
        strncpy_s(b.name, base ? base + 1 : name, _TRUNCATE);
        char* dot = strrchr(b.name, '.');
        if (dot) *dot = 0;
        b.lines = lines, b.secs = (int)(secs + 0.5);
        c.banks.push_back(b);
    }
    std::sort(c.banks.begin(), c.banks.end(), [](const CutSpeech::Bank& a, const CutSpeech::Bank& b) { return _stricmp(a.name, b.name) < 0; });
    util::Log("Audio: Sprach-Index %s: %d Bänke im Spiel, %d gestrichen (+%d Ortsbänke), %d gestrichene Aufnahmen",
              path, c.shippedBanks, (int)c.banks.size(), c.cutLocBanks, c.cutLines);
    return c;
}

bool SpeechReady() {
    uintptr_t sp = Speech();
    return sp && util::ReadOr<int>(sp + SP_READY, 0) != 0;
}

int SpeechBanks(SpeechBank* out, int max) {
    int n = 0;
    for (int i = 0; i < kRows && n < max; ++i) {
        uintptr_t row = kBankRows + i * ROW_STRIDE;
        uintptr_t hdr = util::Ptr(row + 0x54);
        if (util::ReadOr<int>(row, -1) < 0 || !hdr) continue;
        int lines = util::ReadOr<uint8_t>(hdr + 5, 0);
        if (lines <= 0) continue;
        out[n].row = i, out[n].lines = lines;
        RowLabel(i, out[n].label, sizeof(out[n].label));
        ++n;
    }
    return n;
}

bool StopSpeech() {
    uintptr_t sp = Speech();
    if (!SpeechReady()) return false;
    __try {
        ((ThisFn)kStopSpeech)(sp, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool PlaySpeech(int row, int line, bool interrupt) {
    if (!SpeechReady() || row < 0 || row >= kRows) return false;
    uintptr_t r = kBankRows + row * ROW_STRIDE;
    int bank = util::ReadOr<int>(r, -1);
    uintptr_t hdr = util::Ptr(r + 0x54);
    if (bank < 0 || !hdr || line < 0 || line >= util::ReadOr<uint8_t>(hdr + 5, 0)) return false;
    uint32_t info[16] = {};  // byteLength, relativeOffset, attribute count, attributes
    int ticket = 0;
    __try {
        if (!((ResolveFn)kResolveLine)((const void*)hdr, (unsigned)line, info)) return false;
        if (interrupt) ((ThisFn)kStopSpeech)(Speech(), 0);
        ticket = ((PlayLineFn)kPlayLine)(Speech(), 0, bank, (int)info[1], 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Audio: Jukebox - Ausnahme");
        return false;
    }
    util::Log("Audio: Jukebox Bank-Zeile %d, Aufnahme %d (Offset %u) -> %d", row, line + 1, info[1], ticket);
    return true;
}

bool PlayNamed(const char* name, int line) {
    static struct { char name[32]; int row; } cache[32];
    static int cached = 0;
    int row = -1;
    for (int i = 0; i < cached && row < 0; ++i)
        if (_stricmp(cache[i].name, name) == 0) row = cache[i].row;
    if (row < 0) {
        char label[48];
        for (int i = 0; i < kRows && row < 0; ++i) {
            if (util::ReadOr<int>(kBankRows + i * ROW_STRIDE, -1) < 0) continue;
            RowLabel(i, label, sizeof(label));
            if (_stricmp(label, name) == 0) row = i;
        }
        if (row < 0) {
            util::Log("Audio: Bank \"%s\" nicht gefunden", name);
            return false;
        }
        if (cached < 32) strncpy_s(cache[cached].name, name, _TRUNCATE), cache[cached++].row = row;
    }
    if (line < 0) {
        uintptr_t hdr = util::Ptr(kBankRows + row * ROW_STRIDE + 0x54);
        line += (hdr ? util::ReadOr<uint8_t>(hdr + 5, 0) : 0) + 1;
    }
    return PlaySpeech(row, line - 1, false);
}

int LastUnit() { return g_lastUnit; }

// ---------------------------------------------------------------- siren
bool SetSiren(int mode) {
    static const uint8_t kOrig[6] = {0x8A, 0x83, 0x2B, 0x06, 0x00, 0x00};
    uint8_t cur[6];
    if (mode < 0 || mode >= SIREN_COUNT || !util::Read(kSirenRead, cur)) return false;
    bool known = memcmp(cur, kOrig, 6) == 0 || (cur[0] == 0xB0 && cur[1] <= 1 && cur[2] == 0x90 && cur[5] == 0x90);
    if (!known) {
        util::Log("Audio: Sirene - unerwartete Bytes bei %08X", (unsigned)kSirenRead);
        return false;
    }
    uint8_t want[6] = {0xB0, (uint8_t)(mode == SIREN_ON ? 1 : 0), 0x90, 0x90, 0x90, 0x90};
    if (!game::WriteCode(kSirenRead, mode == SIREN_GAME ? kOrig : want, 6)) return false;
    g_siren = mode;
    util::Log("Audio: Sirenen-Ton %s", mode == SIREN_GAME ? "wie im Spiel" : mode == SIREN_ON ? "immer an" : "stumm");
    return true;
}
int SirenMode() { return g_siren; }

}  // namespace audio
