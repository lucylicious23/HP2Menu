#include "replay.h"
#include "game.h"
#include "util.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace replay {

namespace {

// ---- addresses (RE-12 report, _RE/codex/replay_report.md) ----
constexpr uintptr_t kGame = 0x83C024;
constexpr uintptr_t kVtLiveSim = 0x660F48, kVtReplayCtl = 0x6609D8;
constexpr uintptr_t kReadCall = 0x4A7707, kRead = 0x5330C0;  // bool __thiscall Replay::ReadDrivingCommand(player, cmd*) ret 8
constexpr uintptr_t kSpeedDelta = 0x48A820;                  // void __thiscall HP2ReplayControls::ChangeSpeed(delta) ret 4
constexpr uintptr_t kReplayKey = 0x48A950;                   // __thiscall HP2ReplayControls::OnKey(code, 0) ret 8
constexpr uintptr_t kSpeedTable = 0x6605C8;                  // {const char* label; float speed}[6]
constexpr uintptr_t kIsNetworkGame = 0x4E49A0;               // int __cdecl()
constexpr int G_RULES = 0x48, G_RACEMGR = 0x5C, G_FRONTEND = 0x60, G_REPLAY = 0x84;
constexpr int F_PENDING = 0x24, F_IFACE = 0x28, F_GATE = 0x68;
constexpr int W_RESULT = 0xDC, W_SPEED = 0x134;
constexpr int H_REPLAY = 0x8C, H_LOCALS = 0xB0;
constexpr int P_RECORDS = 0x04, P_CURSOR = 0x28, P_COUNT = 0x2C, P_LIMIT = 0x30;
constexpr int RM_RACE = 0x04, R_FINISHTICK = 0x8724;
constexpr int REC_SIZE = 0x10, REC_X = 0x0C;
int REC_SLOTS = 0x5460;  // the game's 21,600 slots; LongBuffer() raises it
constexpr int RESULT_REPLAY = 0x12;

typedef bool(__fastcall* ReadFn)(uintptr_t p, int edx, int player, void* cmd);
typedef void(__fastcall* SpeedFn)(uintptr_t w, int edx, int delta);
typedef int(__fastcall* KeyFn)(uintptr_t w, int edx, int code, int zero);
typedef int(__cdecl* IntFn)();

bool g_installed = false;
volatile bool g_pending = false;
double g_pendingT = 0;
Stop g_stop = STOP_NONE;
float g_stopRec = 0, g_stopAct = 0;
int g_stopAt = 0, g_stopOf = 0;
bool g_wasControls = false;
volatile bool g_notice = false;  // a playback stopped early, the menu shows why

// journal of menu changes during the recording (position = recorded commands at that moment)
struct Entry { int at; int change; };
constexpr int kJournal = 48;
Entry g_journal[kJournal];
int g_jn = 0;
int g_cause = -1, g_causeAt = 0;  // the change named for the last early stop
CRITICAL_SECTION g_jcs;
bool g_jcsInit = false;
struct GearEv { int at; uint8_t v; };
constexpr int kGear = 32;
GearEv g_gear[kGear];
int g_gn = 0;
// the rain's wet grip (world.cpp), a physics value the recording does not hold: value from command `at` on
struct GripEv { int at; float v; };
std::vector<GripEv> g_grip;
uintptr_t g_gripRec = 0;
int g_gripSeen = -1;
volatile bool g_gripPlayed = false;
GripSink g_gripSink = nullptr;
float g_gripSet = 0.0f;
constexpr int CAR_AUTOMATIC = 0x308;

uintptr_t G() { return util::Ptr(kGame); }
uintptr_t Iface() {
    uintptr_t f = G() ? util::Ptr(G() + G_FRONTEND) : 0;
    return f ? util::Ptr(f + F_IFACE) : 0;
}

// Diagnosis for replays that stop at once: the first commands of a recording and of a playback, with the state the
// car's input filter keeps (Car::ProcessDrivingInputs 0x4286F0), so one test shows what differs between the two.
void DiagLine(const char* what, int at, const void* cmd) {
    uintptr_t car = game::PlayerCar(), body = car ? game::Body(car) : 0;
    uint32_t c0 = 0, c1 = 0;
    if (cmd) c0 = util::ReadOr<uint32_t>((uintptr_t)cmd, 0), c1 = util::ReadOr<uint32_t>((uintptr_t)cmd + 4, 0);
    float x = body ? util::ReadOr<float>(body + game::BODY_POS, 0.0f) : 0.0f;
    float y = body ? util::ReadOr<float>(body + game::BODY_POS + 4, 0.0f) : 0.0f;
    float z = body ? util::ReadOr<float>(body + game::BODY_POS + 8, 0.0f) : 0.0f;
    auto B = [&](int o) { return car ? (unsigned)util::ReadOr<uint8_t>(car + o, 0) : 0u; };
    auto F = [&](int o) { return car ? util::ReadOr<float>(car + o, 0.0f) : 0.0f; };
    uint32_t xb;
    memcpy(&xb, &x, 4);
    util::Log("Replay-Diag %s #%d: Tick %d Uhr %d Start %d | Befehl %08X %08X | x %.6f (%08X) y %.6f z %.6f | "
              "Gas %u/%u Bremse %u/%u digital %u/%u/%u Hand %u Gang %u Auto %u | Lenk %.5f/%.5f | Motor %.3f",
              what, at, util::ReadOr<int>(game::kSimTick, 0), util::ReadOr<int>(game::kRaceClockTicks, 0),
              (unsigned)util::ReadOr<uint8_t>(game::kRaceStarted, 0), (unsigned)c0, (unsigned)c1, x, (unsigned)xb, y, z,
              B(0x628), B(0x62F), B(0x62D), B(0x62C), B(0x638), B(0x639), B(0x63A), B(0x631), B(game::CAR_GEAR),
              B(CAR_AUTOMATIC), F(0x640), F(0x644), F(game::CAR_ENGINE_W));
}

bool __fastcall ReadHook(uintptr_t p, int, int player, void* cmd) {
    int cursor = util::ReadOr<int>(p + P_CURSOR, 0), count = util::ReadOr<int>(p + P_COUNT, 0), limit = util::ReadOr<int>(p + P_LIMIT, 0);
    uintptr_t recs = util::ReadOr<uintptr_t>(p + P_RECORDS, 0);
    if (count == 0) g_stop = STOP_NONE;  // the first command of a new playback
    for (int i = 0; i < g_gn; ++i)  // the autopilot's gearbox switches, at the command where they were recorded
        if (g_gear[i].at == count) {
            uintptr_t pc = game::PlayerCar();
            if (pc) util::Write<uint8_t>(pc + CAR_AUTOMATIC, g_gear[i].v);
        }
    if (count == 0 && recs) {  // what the recording holds for the first commands
        for (int i = 0; i < 4 && i < limit; ++i) {
            uintptr_t r = recs + i * REC_SIZE;
            util::Log("Replay-Diag Puffer #%d: Befehl %08X %08X | x %.6f (%08X)", i, (unsigned)util::ReadOr<uint32_t>(r, 0),
                      (unsigned)util::ReadOr<uint32_t>(r + 4, 0), util::ReadOr<float>(r + REC_X, 0.0f),
                      (unsigned)util::ReadOr<uint32_t>(r + REC_X, 0));
        }
    }
    if (g_gripSink && !g_grip.empty()) {  // the grip of the recording at this command (simulation thread)
        size_t lo = 0, hi = g_grip.size();
        while (hi - lo > 1) {
            size_t mid = (lo + hi) / 2;
            if (g_grip[mid].at <= count) lo = mid; else hi = mid;
        }
        float v = g_grip[lo].v;
        if (!g_gripPlayed || v != g_gripSet) {
            g_gripSink(v);
            g_gripSet = v;
            if (!g_gripPlayed && count == 0) util::Log("Replay: Nässe-Haftung aus der Aufnahme (%d Wechsel, Start %.3f)", (int)g_grip.size(), v);
        }
        g_gripPlayed = true;
    }
    bool ok = ((ReadFn)kRead)(p, 0, player, cmd);
    if (count < 3 && player == 0) DiagLine(ok ? "Wiedergabe" : "Wiedergabe FEHLT", count, ok ? cmd : nullptr);
    if (!ok && g_stop == STOP_NONE) {
        float rec = 0, act = 0;
        int v = game::ViewCar();  // the reader compares against the viewport-0 car (0x41C510(0))
        uintptr_t car = v >= 0 ? game::CarAt(v) : game::PlayerCar(), body = car ? game::Body(car) : 0;
        if (recs && cursor >= 0 && cursor < REC_SLOTS) rec = util::ReadOr<float>(recs + cursor * REC_SIZE + REC_X, 0.0f);
        if (body) act = util::ReadOr<float>(body + game::BODY_POS, 0.0f);
        if (count >= limit) g_stop = STOP_END;
        else if (!recs) g_stop = STOP_NOBUFFER;
        else if (cursor >= REC_SLOTS) g_stop = STOP_FULL;
        else if (body && rec != act) g_stop = STOP_DESYNC;
        else g_stop = STOP_OTHER;
        g_stopRec = rec, g_stopAct = act, g_stopAt = count, g_stopOf = limit;
        g_cause = -1, g_causeAt = 0;
        if (g_stop != STOP_END && g_jcsInit) {  // the last menu change at or before this point
            EnterCriticalSection(&g_jcs);
            for (int i = g_jn - 1; i >= 0; --i)
                if (g_journal[i].at <= count + 1) {
                    g_cause = g_journal[i].change, g_causeAt = g_journal[i].at;
                    break;
                }
            LeaveCriticalSection(&g_jcs);
        }
        if (g_stop != STOP_END) g_notice = true;
        util::Log("Replay: Wiedergabe endet bei %d/%d (Grund %d, x Aufnahme %.4f, x jetzt %.4f, Eingriff %d bei %d)", count, limit,
                  (int)g_stop, rec, act, g_cause, g_causeAt);
    }
    return ok;
}

}  // namespace

// ---------------------------------------------------------------- longer replays
// The game records only the human players' commands (16 bytes each, ~30/s) and re-simulates everything else, so the
// length does not depend on opponents, cops or traffic. Its buffer holds 0x5460 slots (12 minutes). The capacity is
// an immediate in Record 0x532F30, GetPreviousCommand 0x533080 and Read 0x5330C0. We keep the game's own allocation
// (vtable 0x665208 slot 1 AllocateBuffer 0x532DD0, slot 2 FreeBuffer 0x532E70, memory class REPLAY) and only point
// Replay+4 at a bigger buffer of ours while the level runs; the game's pointer goes back before it is freed.
namespace {
constexpr uintptr_t kVtReplay = 0x665208, kAllocBuffer = 0x532DD0, kFreeBuffer = 0x532E70;
constexpr int kBigSlots = 108000;  // 60 minutes at 30 commands per second = 1.7 MB
struct Imm { uintptr_t at; uint32_t was, now; };
const Imm kImms[] = {
    {0x532F4A, 0x5460, kBigSlots},     {0x532FD3, 0x5460, kBigSlots}, {0x532FFA, 0x545F, kBigSlots - 1},
    {0x53308E, 0x545F, kBigSlots - 1}, {0x533095, 0x545F, kBigSlots - 1}, {0x5330EE, 0x5460, kBigSlots},
    {0x533154, 0x5460, kBigSlots},
};
typedef void(__fastcall* SelfFn)(uintptr_t self);
SelfFn g_origAlloc = nullptr, g_origFree = nullptr;
uint8_t* g_big = nullptr;
uintptr_t g_gameBuf = 0;

void __fastcall AllocHook(uintptr_t self) {
    g_origAlloc(self);
    g_gameBuf = util::ReadOr<uintptr_t>(self + P_RECORDS, 0);
    memset(g_big, 0, (size_t)kBigSlots * REC_SIZE);  // the game's DriveCommand::Initialize zeroes its entries too
    util::Write<uintptr_t>(self + P_RECORDS, (uintptr_t)g_big);
}

void __fastcall FreeHook(uintptr_t self) {
    if (util::ReadOr<uintptr_t>(self + P_RECORDS, 0) == (uintptr_t)g_big) {
        util::Write<uintptr_t>(self + P_RECORDS, g_gameBuf);
        g_gameBuf = 0;
        if (!util::ReadOr<uintptr_t>(self + P_RECORDS, 0)) return;  // the game had none (its pool was full)
    }
    g_origFree(self);
}

void LongBuffer() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    void** vt = (void**)kVtReplay;
    if (util::ReadOr<uintptr_t>(kVtReplay + 4, 0) != kAllocBuffer || util::ReadOr<uintptr_t>(kVtReplay + 8, 0) != kFreeBuffer) {
        util::Log("Replay: vtable 0x665208 unbekannt - bleibt bei 12 Minuten");
        return;
    }
    for (const Imm& m : kImms)
        if (util::ReadOr<uint32_t>(m.at, 0) != m.was) {
            util::Log("Replay: Puffergrenze an %08X unbekannt - bleibt bei 12 Minuten", (unsigned)m.at);
            return;
        }
    g_big = (uint8_t*)VirtualAlloc(nullptr, (size_t)kBigSlots * REC_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_big) {
        util::Log("Replay: kein Speicher für den langen Puffer - bleibt bei 12 Minuten");
        return;
    }
    // a buffer that already exists (level running): copy what it holds and switch before the limits grow
    uintptr_t g = G(), p = g ? util::Ptr(g + G_REPLAY) : 0, cur = p ? util::ReadOr<uintptr_t>(p + P_RECORDS, 0) : 0;
    if (cur) {
        memcpy(g_big, (void*)cur, (size_t)0x5460 * REC_SIZE);
        g_gameBuf = cur;
        util::Write<uintptr_t>(p + P_RECORDS, (uintptr_t)g_big);
    }
    g_origAlloc = (SelfFn)util::PatchVTable(vt, 1, (void*)&AllocHook);
    g_origFree = (SelfFn)util::PatchVTable(vt, 2, (void*)&FreeHook);
    for (const Imm& m : kImms) game::WriteCode(m.at, &m.now, 4);
    REC_SLOTS = kBigSlots;
    util::Log("Replay: Puffer auf %d Befehle vergrößert (ca. %d Minuten, %.1f MB)", kBigSlots, kBigSlots / 30 / 60,
              kBigSlots * REC_SIZE / 1048576.0);
}
}  // namespace

bool Install() {
    if (!g_jcsInit) {
        InitializeCriticalSection(&g_jcs);
        g_jcsInit = true;
    }
    LongBuffer();
    if (g_installed) return true;
    uint8_t want[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(want + 1) = (int32_t)(kRead - (kReadCall + 5));
    if (memcmp((void*)kReadCall, want, 5) != 0) {
        util::Log("Replay: Aufruf bei %08X unbekannt - Status ohne Abbruchgrund", (unsigned)kReadCall);
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)&ReadHook - (kReadCall + 5));
    if (!game::WriteCode(kReadCall + 1, &rel, 4)) return false;
    g_installed = true;
    util::Log("Replay: Lese-Hook bei %08X aktiv", (unsigned)kReadCall);
    return true;
}

// ---------------------------------------------------------------- hidden pause button (RE-12 B.3)
bool pauseReplayButton = true;

namespace {
constexpr uintptr_t kVtPause = 0x6605F8, kPauseInit = 0x486D00, kFindChild = 0x58F4E0, kSetVisible = 0x592FE0,
                    kEnableReplay = 0x4864E0;
// GWidget fields (GWidget::LoadProperties 0x593F80): +0x3C style, +0x44 tab order, +0x5C CHILDREN view,
// +0x60 bounds x, y, w, h, +0x80 layout
constexpr int kPauseSlot = 21, W_STYLE = 0x3C, W_CHILDREN = 0x5C, W_Y = 0x64;
typedef void(__fastcall* PauseInitFn)(uintptr_t self, int edx);
typedef uintptr_t(__fastcall* FindFn)(uintptr_t self, int edx, const char* name);
typedef void(__fastcall* VisFn)(uintptr_t self, int edx, int on);
typedef int(__cdecl* EnableFn)(uintptr_t widget, int event, int a, int b);
PauseInitFn g_pauseOrig = nullptr;
bool g_pauseHooked = false, g_guiHooked = false;
int g_viewPatched = 0;  // 0 not seen, 1 patched, -1 failed

int Rd(uintptr_t w, int off) { return util::ReadOr<int>(w + off, 0); }

// ---- the layout text --------------------------------------------------------------------------------------
// Q2Replay has no CHILDREN (the other buttons get text, focus glow and click sound from pc\pc.bt3.pass1), so a
// visible Q2Replay draws nothing and shrinks to nothing (LAYOUT_SHRINKTOFIT). The race loads FrontEnd\gui\GUI.viv
// whole into memory (FILE_load, call 0x45AACE in 0x45AA90) and the GUI parses its views from that buffer. Right
// after the load the view text is corrected in place, same length (blank lines between sections make room), so the
// game's own loader builds the button like every other one: children, layout, and the sorted tab list
// (Quit Race 5, Quit To Replay 6, Quit to Windows 7).
constexpr uintptr_t kGuiLoadCall = 0x45AACE, kFileLoad = 0x526D90;
typedef uintptr_t(__cdecl* FileLoadFn)(const char* path, int memclass);

uint32_t Be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

bool ReplaceIn(std::string& t, size_t from, size_t to, const char* a, const char* b) {
    size_t i = t.find(a, from);
    if (i == std::string::npos || i >= to) return false;
    t.replace(i, strlen(a), b);
    return true;
}

size_t SectionEnd(const std::string& t, size_t from) {
    size_t e = t.find("\n[", from);
    return e == std::string::npos ? t.size() : e;
}

// 1 patched, 0 already patched / nothing to do, -1 failed
int PatchPauseText(char* data, uint32_t size) {
    std::string t(data, size);
    size_t q = t.find("[Q2Replay.GButton]");
    if (q == std::string::npos) return -1;
    size_t qe = SectionEnd(t, q);
    if (t.find("CHILDREN=", q) < qe) return 0;
    const char* eol = t.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    // Q2Replay: like "Quit Race" (children, centred, same size), tab 6
    size_t hdrEnd = t.find('\n', q);
    if (hdrEnd == std::string::npos) return -1;
    t.insert(hdrEnd + 1, std::string("CHILDREN=pc\\pc.bt3.pass1") + eol);
    qe = SectionEnd(t, q);
    ReplaceIn(t, q, qe, "GUI.mLayout=LAYOUT_SHRINKTOFIT", "GUI.mLayout=LAYOUT_HCENTER");
    qe = SectionEnd(t, q);
    ReplaceIn(t, q, qe, "GUI.mBounds=[35, 240] 222, 16", "GUI.mBounds=[37, 240] 222, 18");
    if (!ReplaceIn(t, q, SectionEnd(t, q), "GUI.mTabOrder=7", "GUI.mTabOrder=6")) return -1;
    size_t x = t.find("[<EXITSYSTEM>.GButton]");
    if (x == std::string::npos || !ReplaceIn(t, x, SectionEnd(t, x), "GUI.mTabOrder=6", "GUI.mTabOrder=7")) return -1;
    // make room: two blank lines between sections become one
    std::string three = std::string(eol) + eol + eol + "[", two = std::string(eol) + eol + "[";
    while (t.size() > size) {
        size_t i = t.find(three);
        if (i == std::string::npos) return -1;
        t.replace(i, three.size(), two);
    }
    while (t.size() + strlen(eol) <= size) t += eol;  // only if a replacement above did not apply
    while (t.size() < size) t += ' ';
    memcpy(data, t.data(), size);
    return 1;
}

// BIGF: "BIGF", size, count (BE), header size (BE), then {offset BE, size BE, name\0}
int PatchGuiArchive(uintptr_t viv) {
    const uint8_t* b = (const uint8_t*)viv;
    if (!viv || memcmp(b, "BIGF", 4) != 0) return -1;
    uint32_t total = Be32(b + 4), count = Be32(b + 8);
    if (total < 16 || total > (64u << 20) || count > 100000) return -1;
    const uint8_t* p = b + 16;
    for (uint32_t i = 0; i < count; ++i) {
        if (p + 9 > b + total) return -1;
        uint32_t off = Be32(p), sz = Be32(p + 4);
        const char* name = (const char*)(p + 8);
        size_t n = strnlen(name, 256);
        if (n >= 256) return -1;
        if (_stricmp(name, "pc\\pc.view.pause") == 0) {
            if (off + sz > total || sz < 64 || sz > 65536) return -1;
            return PatchPauseText((char*)(viv + off), sz);
        }
        p += 8 + n + 1;
    }
    return -1;
}

int PatchGuiArchiveSafe(uintptr_t viv) {
    __try {
        return PatchGuiArchive(viv);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

uintptr_t __cdecl GuiLoadHook(const char* path, int memclass) {
    uintptr_t viv = ((FileLoadFn)kFileLoad)(path, memclass);
    if (viv && pauseReplayButton) {
        int r = PatchGuiArchiveSafe(viv);
        if (r != 0) g_viewPatched = r;
        util::Log("Pausemenü: Layout „Quit To Replay“ %s", r > 0 ? "ergänzt (Kinder, Layout, Tab-Reihenfolge)" : r == 0 ? "schon ergänzt" : "nicht gefunden - Knopf bleibt versteckt");
    }
    return viv;
}

void RestoreReplayButton(uintptr_t pause) {
    // order on screen; "Q2Replay" goes between "Quit Race" and "Quit to Windows"
    static const char* const kNames[] = {"<ResumeRace>", "<RESTART>", "<Options3>", "<Options>", "<Options2>",
                                         "<QuitRace>", "Q2Replay", "<EXITSYSTEM>"};
    uintptr_t w[8];
    for (int i = 0; i < 8; ++i) {
        w[i] = ((FindFn)kFindChild)(pause, 0, kNames[i]);
        if (!w[i]) {
            util::Log("Pausemenü: %s nicht gefunden - Replay-Knopf bleibt versteckt", kNames[i]);
            return;
        }
    }
    uintptr_t first = w[0], quit = w[5], q = w[6], exitw = w[7];
    if (!(Rd(q, W_STYLE) & 0x2)) return;  // already shown
    if (!Rd(q, W_CHILDREN)) {
        // without its children it would be an empty, unreachable row (v0.27): leave it hidden
        util::Log("Pausemenü: Replay-Knopf ohne Layout-Ergänzung (erst ab dem nächsten Rennstart) - bleibt versteckt");
        return;
    }
    int y0 = Rd(first, W_Y), y1 = Rd(exitw, W_Y), step = (y1 - y0) / 7;
    if (!(y0 < Rd(quit, W_Y) && Rd(quit, W_Y) < y1) || step < 12) {
        util::Log("Pausemenü: Knopf-Positionen unerwartet (%d, %d, %d) - Replay-Knopf bleibt versteckt", y0, Rd(quit, W_Y), y1);
        return;
    }
    for (int i = 1; i < 7; ++i) util::Write<int>(w[i] + W_Y, y0 + i * step);  // first and last stay where they are
    util::Write<int>(q + W_STYLE, Rd(q, W_STYLE) | 0x100);  // GS_MOUSEFOCUS like the other buttons
    ((VisFn)kSetVisible)(q, 0, 1);
    ((EnableFn)kEnableReplay)(q, 0x12, 0, 0);  // the game's own gate: enabled after 30 s of race time
    util::Log("Pausemenü: Replay-Knopf sichtbar (Zeile %d, %s)", y0 + 6 * step, (Rd(q, W_STYLE) & 1) ? "noch gesperrt, < 30 s Rennzeit" : "frei");
}

void __fastcall PauseInitHook(uintptr_t self, int edx) {
    g_pauseOrig(self, edx);
    if (!pauseReplayButton) return;
    __try {
        RestoreReplayButton(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Pausemenü: Ausnahme beim Replay-Knopf");
    }
}
}  // namespace

// ---- replay after the race (RE-12 B.4, "cheaper intermediate feature"): the race flow calls the end-game menu
// 0x45D350 at 0x45ACFB for result 0x16. After a genuine results screen (race 0x660848 / cop 0x660B60) has closed - its
// close handler already autosaved - the first such call returns 0x12 instead: the game plays the race with its own
// replay player (0x45D670) and that returns 0x16, so the end-game menu follows afterwards as usual.
bool afterRace = false;
namespace {
constexpr uintptr_t kEndGameCall = 0x45ACFB, kEndGame = 0x45D350;
constexpr uintptr_t kVtResults = 0x660848, kVtCopResults = 0x660B60;
bool g_afterArmed = false, g_afterHooked = false, g_autoPlay = false;

bool ReplayUsable() {
    uintptr_t g = G(), h = g ? util::Ptr(g + G_RULES) : 0, p = g ? util::Ptr(g + G_REPLAY) : 0;
    if (!h || !p || util::ReadOr<int>(h + H_LOCALS, 0) != 1 || !util::Ptr(p + P_RECORDS) || util::ReadOr<int>(p + P_LIMIT, 0) < 60) return false;
    int net = 1;
    __try { net = ((IntFn)kIsNetworkGame)(); } __except (EXCEPTION_EXECUTE_HANDLER) { net = 1; }
    return net == 0;
}

int __fastcall EndGameHook(uintptr_t f, int) {
    if (afterRace && g_afterArmed) {
        g_afterArmed = false;
        if (ReplayUsable()) {
            g_autoPlay = true;
            util::Log("Replay nach dem Rennen: Ergebnis 0x12 statt Rennende-Dialog");
            return RESULT_REPLAY;
        }
        util::Log("Replay nach dem Rennen: keine brauchbare Aufnahme (Splitscreen, Netzwerk oder leer)");
    }
    g_afterArmed = false;
    typedef int(__fastcall * EndFn)(uintptr_t, int);
    return ((EndFn)kEndGame)(f, 0);
}
}  // namespace

bool InstallAfterRace() {
    if (g_afterHooked) return true;
    uint8_t cur[5];
    bool ok = util::Read(kEndGameCall, cur) && cur[0] == 0xE8 && *(int32_t*)(cur + 1) == (int32_t)(kEndGame - (kEndGameCall + 5));
    if (ok) {
        int32_t rel = (int32_t)((uintptr_t)&EndGameHook - (kEndGameCall + 5));
        ok = game::WriteCode(kEndGameCall + 1, &rel, 4);
    }
    g_afterHooked = ok;
    util::Log("Replay nach dem Rennen: Hook bei %08X %s", (unsigned)kEndGameCall, ok ? "aktiv" : "NICHT installiert (unerwartete Bytes)");
    return ok;
}

bool AutoPlaying() { return g_autoPlay && ControlsActive(); }

bool InstallPauseButton() {
    if (g_pauseHooked) return true;
    void** vt = (void**)kVtPause;
    if ((uintptr_t)vt[kPauseSlot] != kPauseInit) {
        util::Log("Pausemenü: vtable-Eintrag unerwartet (%08X) - Replay-Knopf aus", (unsigned)(uintptr_t)vt[kPauseSlot]);
        return false;
    }
    void* prev = util::PatchVTable(vt, kPauseSlot, (void*)&PauseInitHook);
    if (!prev) return false;
    g_pauseOrig = (PauseInitFn)prev;
    g_pauseHooked = true;
    util::Log("Pausemenü: Hook auf HP2Pause::Initialize aktiv");
    uint8_t want[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(want + 1) = (int32_t)(kFileLoad - (kGuiLoadCall + 5));
    if (memcmp((void*)kGuiLoadCall, want, 5) != 0) {
        util::Log("Pausemenü: GUI-Ladeaufruf bei %08X unbekannt - Replay-Knopf bleibt versteckt", (unsigned)kGuiLoadCall);
        return true;
    }
    int32_t rel = (int32_t)((uintptr_t)&GuiLoadHook - (kGuiLoadCall + 5));
    if (game::WriteCode(kGuiLoadCall + 1, &rel, 4)) {
        g_guiHooked = true;
        util::Log("Pausemenü: GUI-Ladeaufruf bei %08X umgehängt", (unsigned)kGuiLoadCall);
    }
    return true;
}

bool PauseButtonActive() { return g_pauseHooked && g_guiHooked && pauseReplayButton; }

Info Get() {
    Info i;
    uintptr_t g = G();
    if (!g) return i;
    uintptr_t w = Iface(), vt = w ? util::Ptr(w) : 0;
    i.race = vt == kVtLiveSim;
    i.controls = vt == kVtReplayCtl;
    uintptr_t h = util::Ptr(g + G_RULES), p = util::Ptr(g + G_REPLAY);
    i.playing = h && util::ReadOr<int>(h + H_REPLAY, 0) != 0;
    i.paused = util::ReadOr<uint8_t>(game::kSimPaused, 0) != 0;
    if (p) {
        i.count = util::ReadOr<int>(p + P_COUNT, 0);
        i.limit = util::ReadOr<int>(p + P_LIMIT, 0);
    }
    if (i.controls) {
        int idx = util::ReadOr<int>(w + W_SPEED, 3);
        i.speedIdx = idx < 0 || idx > 5 ? 3 : idx;
        i.speed = util::ReadOr<float>(kSpeedTable + i.speedIdx * 8 + 4, 1.0f);
    }
    return i;
}

Why CanWatch() {
    uintptr_t g = G();
    if (!g) return NO_RACE;
    uintptr_t f = util::Ptr(g + G_FRONTEND), w = Iface(), h = util::Ptr(g + G_RULES), p = util::Ptr(g + G_REPLAY);
    if (!f || !w || !h || !p || util::Ptr(w) != kVtLiveSim) return util::Ptr(w) == kVtReplayCtl ? ALREADY : NO_RACE;
    if (util::ReadOr<int>(h + H_REPLAY, 0) != 0) return ALREADY;
    if (util::ReadOr<int>(h + H_LOCALS, 0) != 1) return PLAYERS;
    int net = 1;
    __try { net = ((IntFn)kIsNetworkGame)(); } __except (EXCEPTION_EXECUTE_HANDLER) { net = 1; }
    if (net) return NETWORK;
    if (!util::Ptr(p + P_RECORDS) || util::ReadOr<int>(p + P_COUNT, 0) <= 0) return EMPTY;
    uintptr_t rm = util::Ptr(g + G_RACEMGR), r = rm ? util::Ptr(rm + RM_RACE) : 0;
    if (!r || util::ReadOr<int>(r + R_FINISHTICK, -1) >= 0) return FINISHED;
    if (util::ReadOr<int>(f + F_PENDING, 0) != 0 || util::ReadOr<int>(w + W_RESULT, 0) != 0 || util::ReadOr<uint8_t>(f + F_GATE, 0) != 0)
        return BUSY;
    return OK;
}

const char* WhyText(Why w, bool de) {
    switch (w) {
        case OK: return de ? "bereit" : "ready";
        case NO_RACE: return de ? "kein laufendes Rennen" : "no race running";
        case ALREADY: return de ? "Replay läuft schon" : "replay already running";
        case PLAYERS: return de ? "nur mit einem Spieler" : "single player only";
        case NETWORK: return de ? "nicht im Netzwerkspiel" : "not in network games";
        case EMPTY: return de ? "noch nichts aufgenommen" : "nothing recorded yet";
        case FINISHED: return de ? "Rennen ist vorbei - Replay im Rennende-Dialog" : "race is over - replay is in the end-of-race dialog";
        default: return de ? "Spiel ist gerade beschäftigt" : "the game is busy";
    }
}

bool RequestWatch() {
    if (CanWatch() != OK) return false;
    g_pending = true;
    g_pendingT = util::Seconds();
    return true;
}

bool Pending() { return g_pending; }

void OnFrame(bool menuOpen) {
    Info i = Get();
    static int lastRec = 0;
    if (i.race && !i.playing) {  // a live race records: a smaller count means a new recording
        if (i.count < lastRec && g_jcsInit) {
            EnterCriticalSection(&g_jcs);
            g_jn = 0;
            LeaveCriticalSection(&g_jcs);
            g_gn = 0;
        }
        lastRec = i.count;
    }
    {
        uintptr_t w = Iface(), vt = w ? util::Ptr(w) : 0;
        if (vt == kVtResults || vt == kVtCopResults) g_afterArmed = true;  // a genuine results screen is up
        else if (i.race) g_afterArmed = false;                              // a new race: nothing to replay yet
        if (!i.controls && g_wasControls) g_autoPlay = false;
    }
    if (i.controls && !g_wasControls) util::Log("Replay: Wiedergabe gestartet (%d Befehle)", i.limit);
    if (!i.controls && g_wasControls) util::Log("Replay: Wiedergabe beendet (Grund %d)", (int)g_stop);
    g_wasControls = i.controls;
    if (!g_pending) return;
    if (util::Seconds() - g_pendingT > 10.0) {  // the menu stayed open or the race changed
        g_pending = false;
        return;
    }
    if (menuOpen || i.paused) return;
    g_pending = false;
    if (CanWatch() != OK) return;
    uintptr_t f = util::Ptr(G() + G_FRONTEND);
    if (f && util::Write<int>(f + F_PENDING, RESULT_REPLAY))  // the race flow (0x48ED10) takes it from here: 0x45C4C0 seals, 0x45D670 plays
        util::Log("Replay: Ergebnis 0x12 angefordert (%d Befehle aufgenommen)", i.count);
}

bool Playing() {
    uintptr_t g = G(), h = g ? util::Ptr(g + G_RULES) : 0;
    return h && util::ReadOr<int>(h + H_REPLAY, 0) != 0;
}

bool ControlsActive() {
    uintptr_t w = Iface();
    return w && util::Ptr(w) == kVtReplayCtl;
}

void TogglePause() {
    uintptr_t w = Iface();
    if (!w || util::Ptr(w) != kVtReplayCtl) return;
    __try { ((KeyFn)kReplayKey)(w, 0, 0x39, 0); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SetSpeed(int idx) {
    uintptr_t w = Iface();
    if (!w || util::Ptr(w) != kVtReplayCtl) return;
    idx = idx < 0 ? 0 : idx > 5 ? 5 : idx;
    int cur = util::ReadOr<int>(w + W_SPEED, 3);
    if (cur == idx) return;
    __try { ((SpeedFn)kSpeedDelta)(w, 0, idx - cur); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void Eject() {
    uintptr_t w = Iface();
    if (!w || util::Ptr(w) != kVtReplayCtl) return;
    __try { ((KeyFn)kReplayKey)(w, 0, 0x01, 0); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

Stop LastStop() { return g_stop; }

const char* StopText(bool de) {
    static char buf[240];
    switch (g_stop) {
        case STOP_NONE: return de ? "-" : "-";
        case STOP_END: return de ? "bis zum Ende abgespielt" : "played to the end";
        case STOP_DESYNC: {
            int at = g_stopAt / 30;
            int n = sprintf_s(buf, de ? "abgebrochen bei %d:%02d: Auto weicht ab (x %.2f statt %.2f)" : "stopped at %d:%02d: car deviates (x %.2f, recorded %.2f)",
                              at / 60, at % 60, g_stopAct, g_stopRec);
            if (g_cause >= 0 && n > 0) {
                int ct = g_causeAt / 30;
                sprintf_s(buf + n, sizeof(buf) - n, de ? " - Ursache: %s bei %d:%02d" : " - cause: %s at %d:%02d", ChangeName(g_cause, de), ct / 60, ct % 60);
            }
            return buf;
        }
        case STOP_NOBUFFER: return de ? "kein Aufnahmepuffer" : "no recording buffer";
        case STOP_FULL: return de ? "Puffer voll" : "buffer full";
        default: return de ? "abgebrochen" : "stopped";
    }
}

int Records() { return REC_SLOTS - 1; }
int RateHz() { return 30; }

void Note(int change) {
    if (!g_jcsInit || change < 0 || change >= CH_COUNT) return;
    uintptr_t g = G();
    if (!g || Playing()) return;
    uintptr_t w = Iface(), p = util::Ptr(g + G_REPLAY);
    if (!w || util::Ptr(w) != kVtLiveSim || !p) return;
    int at = util::ReadOr<int>(p + P_COUNT, -1);
    if (at < 0) return;
    EnterCriticalSection(&g_jcs);
    while (g_jn > 0 && g_journal[g_jn - 1].at > at) --g_jn;  // a new recording started (restart, new race)
    Entry* last = g_jn > 0 ? &g_journal[g_jn - 1] : nullptr;
    if (last && last->change == change && at - last->at < 60) {
        last->at = at;  // a lasting change (boost held, tuning, stunt): keep its latest moment
    } else {
        if (g_jn == kJournal) {
            memmove(g_journal, g_journal + 1, sizeof(Entry) * (kJournal - 1));
            --g_jn;
        }
        g_journal[g_jn++] = {at, change};
    }
    LeaveCriticalSection(&g_jcs);
}

void DiagLive(int device, const void* cmd) {
    uintptr_t g = G();
    if (!g || device != 0 || Playing()) return;
    uintptr_t p = util::Ptr(g + G_REPLAY);
    if (!p) return;
    int at = util::ReadOr<int>(p + P_COUNT, -1);  // the command that is about to be recorded
    if (at >= 0 && at < 3) DiagLine("Aufnahme", at, cmd);
}

void NoteGearbox(uint8_t v) {
    uintptr_t g = G();
    if (!g || Playing()) return;
    uintptr_t w = Iface(), p = util::Ptr(g + G_REPLAY);
    if (!w || util::Ptr(w) != kVtLiveSim || !p) return;
    int at = util::ReadOr<int>(p + P_COUNT, -1);
    if (at < 0) return;
    while (g_gn > 0 && g_gear[g_gn - 1].at > at) --g_gn;  // a new recording
    if (g_gn == kGear) {
        memmove(g_gear, g_gear + 1, sizeof(GearEv) * (kGear - 1));
        --g_gn;
    }
    g_gear[g_gn++] = {at, v};
    util::Log("Replay: Getriebe %s bei Befehl %d notiert", v ? "Automatik" : "manuell", at);
}

void SetGripSink(GripSink fn) { g_gripSink = fn; }

void NoteGrip(float v) {
    uintptr_t g = G();
    if (!g || Playing()) return;
    g_gripPlayed = false;
    uintptr_t w = Iface(), p = util::Ptr(g + G_REPLAY);
    if (!w || util::Ptr(w) != kVtLiveSim || !p) return;
    int at = util::ReadOr<int>(p + P_COUNT, -1);
    if (at < 0) return;
    if (p != g_gripRec || at < g_gripSeen || g_grip.empty()) {  // a new recording: the value it starts with
        g_grip.clear();
        g_grip.push_back({0, v});
        g_gripRec = p;
    }
    g_gripSeen = at;
    GripEv& last = g_grip.back();
    if (v == last.v) return;
    if (last.at == at) last.v = v;
    else if (g_grip.size() < 200000) g_grip.push_back({at, v});
}

bool GripReplayed() {
    if (!g_gripPlayed) return false;
    if (Playing()) return true;
    g_gripPlayed = false;
    return false;
}

const char* ChangeName(int c, bool de) {
    static const char* const kDe[CH_COUNT] = {"Teleport/Platzierung", "Reset", "Auto angehalten", "Schaden/Reparatur", "Reifen", "Live-Tuning",
                                              "Boost", "Tempomat", "Stunt", "Sprung", "Schwerkraft"};
    static const char* const kEn[CH_COUNT] = {"teleport/placement", "reset", "car stopped", "damage/repair", "tyres", "live tuning",
                                              "boost", "cruise control", "stunt", "jump", "gravity"};
    if (c < 0 || c >= CH_COUNT) return "";
    return de ? kDe[c] : kEn[c];
}

bool TakeStopNotice(char* buf, int size, bool de) {
    if (!g_notice || !buf || size < 2) return false;
    g_notice = false;
    int at = g_stopAt / 30, of = g_stopOf / 30;
    if (g_stop == STOP_DESYNC && g_cause >= 0) {
        int ct = g_causeAt / 30;
        snprintf(buf, size,
                 de ? "Replay abgebrochen bei %d:%02d von %d:%02d - dein Auto weicht von der Aufnahme ab. Ursache: %s bei %d:%02d (Menü-Eingriffe sind nicht in der Aufnahme)."
                    : "Replay stopped at %d:%02d of %d:%02d - your car deviates from the recording. Cause: %s at %d:%02d (menu changes are not in the recording).",
                 at / 60, at % 60, of / 60, of % 60, ChangeName(g_cause, de), ct / 60, ct % 60);
    } else if (g_stop == STOP_DESYNC) {
        snprintf(buf, size,
                 de ? "Replay abgebrochen bei %d:%02d von %d:%02d - dein Auto weicht von der Aufnahme ab (kein Menü-Eingriff notiert)."
                    : "Replay stopped at %d:%02d of %d:%02d - your car deviates from the recording (no menu change noted).",
                 at / 60, at % 60, of / 60, of % 60);
    } else {
        snprintf(buf, size, de ? "Replay abgebrochen bei %d:%02d von %d:%02d: %s" : "Replay stopped at %d:%02d of %d:%02d: %s", at / 60, at % 60,
                 of / 60, of % 60, StopText(de));
    }
    return true;
}

}  // namespace replay
