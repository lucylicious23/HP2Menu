#include "copwreck.h"
#include "audio.h"
#include "game.h"
#include "replay.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace copwreck {

bool on = false;
int tough = 1;
bool radio = true;

namespace {
// AICop's function table 0x6625B0: slot 37 = OnCollision, slot 44 = what a stopped car does each step
constexpr uintptr_t kSlotCollision = 0x662644, kOnCollision = 0x4A9FB0;
constexpr uintptr_t kSlotWaiting = 0x662660, kWaiting = 0x4A9680;
constexpr uintptr_t kStopControls = 0x4CD060;    // AICar::ApplyStopControls: brakes to a stop, handbrake
constexpr uintptr_t kUpdateChase = 0x4AC0D0;     // ChaseManager::UpdateActiveChase(chase)
constexpr uintptr_t kEscapeRadioCall = 0x4A8A60, kQueueEvent = 0x524C40;  // OnSpeederEscaped: events 8 / 9
constexpr uintptr_t kCopsWin = 0x70305C;         // byte g_chase_forceCopsWin: an escape counts as an arrest

constexpr int ENT_WAIT_FROM = 0x174, ENT_WAIT_TICKS = 0x178, ENT_MODE = 0x194;
constexpr int MODE_STOPPED = 4;
constexpr int BODY_MASS = 0x20, BODY_HIT = 0x25C;
constexpr int ON_DUTY = 5;   // COP_DUTY: in a pursuit
constexpr int WRECK = 8;     // the game uses 0..7 and does nothing for anything else
constexpr int kWreckTicks = 600;  // 10 s before the game may use the car again (and only out of your sight, 350 m)

typedef void(__fastcall* HitFn)(uintptr_t cop, int, const int* hit);
typedef void(__fastcall* CtlFn)(uintptr_t cop, int, void* cmd);
typedef void(__fastcall* ChaseFn)(uintptr_t self, int, uintptr_t chase);
typedef unsigned(__fastcall* QueueFn)(uintptr_t self, int, int, int, int, int, int, int, int, int, int, int, int);

bool g_installed = false, g_tried = false;
bool g_noEscapeRadio = false;
int g_news = -1, g_count = 0;
int g_hitLog = 0;

struct Slot {
    uintptr_t cop = 0;
    float meter = 0.0f;     // 1 = out of action
    bool byCar = false;     // the last hard hit came from another car
    bool forced = false;    // from the menu
    bool wreck = false;
    int touched = -100000;  // when you last hit it
    int placed = -100000;   // when the game last put the car somewhere else
    int hitTick = -100000;  // a crash lasts several steps: its hardest moment counts, once
    float peak = 0.0f;
    float at[3] = {};
    bool seen = false;
};
constexpr int kSlots = 16;
Slot g_slot[kSlots];

// the switch as it was while the race was recorded: a replay computes the cops again and must decide the same way
bool g_useOn = false;
int g_useTough = 1;

uintptr_t CopAt(int i) {
    int n = util::ReadOr<uint16_t>(game::kChaseMgr + (i < 8 ? game::CM_COPCOUNT : game::CM_RBCOPCOUNT), 0);
    int k = i & 7;
    return k < n ? util::Ptr(game::kChaseMgr + (i < 8 ? game::CM_COPS : game::CM_RBCOPS) + k * 4) : 0;
}

int State(uintptr_t cop) { return util::ReadOr<int>(cop + game::COP_DUTY, 0); }

// the pursuit part of a cop or racer sits behind a virtual base: entity + 4 + table[0x10]
uintptr_t Participant(uintptr_t e) {
    uintptr_t vb = util::Ptr(e + 4);
    return vb ? e + 4 + util::ReadOr<int>(vb + 0x10, 0) : 0;
}
uintptr_t ChaseOf(uintptr_t cop) {
    uintptr_t p = Participant(cop);
    uintptr_t c = p ? util::Ptr(p + 8) : 0;
    return c == game::kChase0 || c == game::kChase0 + game::kChaseStride ? c : 0;
}

Slot* Find(uintptr_t cop) {
    for (Slot& s : g_slot)
        if (s.cop == cop && cop) return &s;
    return nullptr;
}

uintptr_t CopOf(uintptr_t car) {
    if (!car) return 0;
    for (int i = 0; i < kSlots; ++i) {
        uintptr_t c = CopAt(i);
        if (c && util::Ptr(c + game::ENT_CAR) == car) return c;
    }
    return 0;
}

bool BeTheCop() {  // the player's own career modes: the suspects are the ones with the meter there
    int mode = util::ReadOr<int>(game::Sub(game::GAME_GAMERULES) + 0x98, 0);
    return mode == 10 || mode == 4;
}

uintptr_t CarOfBody(uintptr_t body) {
    for (int i = 0, n = body ? game::CarCount() : 0; i < n; ++i) {
        uintptr_t car = game::CarAt(i);
        if (car && util::Ptr(car + game::CAR_BODY) == body) return car;
    }
    return 0;
}

// The record of a hit is part of the body (+0x25C). Its mass (+0x38) belongs to the pair: m1 m2 / (m1 + m2), so impulse / mass is
// the speed at which the two met. Against a road sign that is the full speed of the car, although the car hardly feels it -
// that is why the cops of v0.37 fell apart at every sign. What counts is how much speed the cop itself loses.
// The damage grows with the square of it, like the energy of a crash: scratches add up to next to nothing, a crash at full speed
// decides. In v0.38 it grew evenly, so two nudges and a wall were enough, while 90 km/h into a roadblock was not.
void AddHit(Slot& s, const int* hit) {
    static const float kMin[3] = {2.0f, 3.0f, 5.0f}, kFull[3] = {14.0f, 22.0f, 32.0f};  // m/s
    constexpr int kPushed = 4 * 60;     // so long after your hit a crash is your work
    constexpr int kSettle = 90;         // after the game has put the car somewhere else
    constexpr float kOther = 0.8f;      // crashes with other cars, their own roadblocks included
    constexpr float kAlone = 0.35f;     // walls and signs without you: they hurt, but a cop never finishes itself off
    constexpr float kAloneMost = 0.75f;
    float impulse = 0.0f, up = 0.0f, mass = util::ReadOr<float>((uintptr_t)hit - BODY_HIT + BODY_MASS, 0.0f);
    memcpy(&impulse, hit + 1, 4);
    memcpy(&up, hit + 0x10, 4);
    if (!(mass > 100.0f) || !std::isfinite(impulse)) return;
    uintptr_t other = (uintptr_t)hit[0], car = CarOfBody(other);
    if (!other && fabsf(up) > 0.5f) return;  // the ground: landing after a jump, a steep ramp
    int now = util::ReadOr<int>(game::kSimTick, 0), t = g_useTough < 0 ? 0 : g_useTough > 2 ? 2 : g_useTough;
    float dv = fabsf(impulse / mass);
    bool you = car && car == game::PlayerCar();
    if (you && dv > 0.7f) s.touched = now;
    bool pushed = now - s.touched < kPushed, duty = State(s.cop) == ON_DUTY;
    if (now - s.placed < kSettle && !you) return;  // put onto the road by the game, sometimes into something
    if (!duty && !pushed) return;                  // what happens on patrol does not count: a cop joins the pursuit unharmed
    if (!(dv > kMin[t])) return;
    float add = (dv * dv - kMin[t] * kMin[t]) / (kFull[t] * kFull[t] - kMin[t] * kMin[t]) * (pushed ? 1.0f : car ? kOther : kAlone);
    if (now - s.hitTick > 30) s.peak = 0.0f;
    s.hitTick = now;
    if (add <= s.peak) return;
    float most = pushed || car ? 1.0f : kAloneMost;
    if (s.meter < most) s.meter = (std::min)(most, s.meter + add - s.peak);
    s.peak = add;
    s.byCar = car != 0;
    if (g_hitLog < 150) {
        ++g_hitLog;
        uintptr_t chase = ChaseOf(s.cop);
        util::Log("Cop-Schrott: %08X verliert %.1f m/s (%s%s, Normale %.2f), Schaden %.0f %%, Dienst %d, Phase %d", (unsigned)s.cop, dv, you ? "du" : car ? "Auto" : other ? "Gegenstand" : "Wand",
                  !you && pushed ? ", von dir gestoßen" : "", up, s.meter * 100.0f, State(s.cop), chase ? util::ReadOr<int>(chase + game::CH_PHASE, 0) : -1);
    }
}

void __fastcall CollisionHook(uintptr_t cop, int, const int* hit) {
    if (State(cop) == WRECK) return;  // bumping a wreck must not start a pursuit
    if (g_useOn && hit && !BeTheCop())
        if (Slot* s = Find(cop)) AddHit(*s, hit);
    ((HitFn)kOnCollision)(cop, 0, hit);
}

void __fastcall WaitingHook(uintptr_t cop, int, void* cmd) {
    if (State(cop) == WRECK) ((CtlFn)kStopControls)(cop, 0, cmd);
    ((CtlFn)kWaiting)(cop, 0, cmd);  // for a wreck: only the clean-up once you are far away
}

unsigned __fastcall EscapeRadioHook(uintptr_t self, int, int ev, int unit, int c, int d, int e, int f, int g, int h, int i, int j, int k) {
    if (g_noEscapeRadio) return 0;  // "I've lost sight of the suspect" does not fit
    return ((QueueFn)kQueueEvent)(self, 0, ev, unit, c, d, e, f, g, h, i, j, k);
}

// ---- radio: recordings of the game, checked by listening (_RE/voice_lines.md)
int Rnd(int n) {
    static uint32_t x = GetTickCount() | 1;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return (int)(x % (uint32_t)n);
}

void Say(int unit, const char* bank, int line) {
    char name[32];
    if (unit) sprintf_s(name, "%d%s", unit, bank);
    else strcpy_s(name, bank);
    audio::PlayNamed(name, line);
}

void Radio(bool last, bool byCar) {
    static DWORD lastAt = 0;
    static const int kUnits[4] = {27, 31, 19, 46};  // order of the dispatcher's recordings
    DWORD now = GetTickCount();
    if (!radio || audio::mutePoliceRadio || !audio::SpeechReady() || (!last && now - lastAt < 4000)) return;
    lastAt = now;
    int u = -1;
    for (int i = 0; i < 4; ++i)
        if (kUnits[i] == audio::LastUnit()) u = i;
    if (u < 0) u = Rnd(4);
    int unit = kUnits[u];
    if (last) {
        if (byCar) Say(unit, "BPbCopHR", 1 + Rnd(2));  // "I've just been hit by another vehicle."
        Say(unit, "BackupReq", -1 - Rnd(2));           // the last two: "gonna need more units" / "some help with this guy"
    } else if (byCar && Rnd(2)) {
        Say(kUnits[(u + 1 + Rnd(3)) & 3], "BPbCopHR", 1 + Rnd(2));  // the one that was hit
        Say(0, "DispCopHitRunB", 1 + u);  // "<unit> in pursuit of a hit-and-run vehicle involving a patrol car."
    } else {
        static const int kSeen[5] = {1, 2, 4, 6, 7};  // "He ate it" / "bit the dust" / "lost it" / "He's wrecked!"
        Say(unit, "SusCrash", kSeen[unit == 46 ? (Rnd(4) + 2) % 5 : Rnd(5)]);  // 46 says "You bit the dust"
    }
    Say(0, "RadioBlips", 7 + Rnd(3));
}

// ---- taking a cop out
bool LeaveChase(uintptr_t cop, uintptr_t chase, bool& last) {
    int n = util::ReadOr<int>(chase + game::CH_COPCOUNT, 0), at = -1;
    for (int i = 0; i < n && i < 3; ++i)
        if (util::Ptr(chase + game::CH_COPS + i * 4) == cop) at = i;
    if (at < 0) return false;
    last = n == 1;
    __try {
        if (last) {
            // The game ends the pursuit itself, exactly like an escape: result, score, helicopter, roadblock.
            // "Cops always win" would turn that into an arrest, so it is off for this one call.
            uint8_t win = util::ReadOr<uint8_t>(kCopsWin, 0);
            util::Write<uint8_t>(kCopsWin, 0);
            util::Write<uint8_t>(chase + game::CH_SUPPORTED, 1);  // no reinforcement in the same moment
            util::Write<int>(chase + game::CH_RESULTREQ, 2);
            g_noEscapeRadio = true;
            __try {
                ((ChaseFn)kUpdateChase)(game::kChaseMgr, 0, chase);
            } __finally {
                g_noEscapeRadio = false;
                util::Write<uint8_t>(kCopsWin, win);
            }
            return util::ReadOr<int>(chase + game::CH_PHASE, 1) == 0;  // otherwise you were arrested in this very step
        }
        // One of several: what AIChase::Finish 0x4A8780 does for each of them, then close the gap in the list.
        uintptr_t p = Participant(cop);
        uintptr_t fn = util::Ptr(util::Ptr(p) + 0x0C);
        if (!p || !fn) return false;
        ((ChaseFn)fn)(p, 0, chase);
        for (int i = at; i + 1 < n && i < 2; ++i)
            util::Write<uintptr_t>(chase + game::CH_COPS + i * 4, util::Ptr(chase + game::CH_COPS + (i + 1) * 4));
        util::Write<uintptr_t>(chase + game::CH_COPS + (n - 1) * 4, 0);
        util::Write<int>(chase + game::CH_COPCOUNT, n - 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Cop-Schrott: Ausnahme beim Austragen");
        return false;
    }
}

void MakeWreck(Slot& s) {
    util::Write<int>(s.cop + game::COP_DUTY, WRECK);
    util::Write<int>(s.cop + ENT_MODE, MODE_STOPPED);
    util::Write<int>(s.cop + ENT_WAIT_FROM, util::ReadOr<int>(game::kSimTick, 0));
    util::Write<int>(s.cop + ENT_WAIT_TICKS, kWreckTicks);
    game::SetWreckLook(util::Ptr(s.cop + game::ENT_CAR), true);
    s.wreck = true, s.meter = 1.0f;
}

void TakeOut(Slot& s, uintptr_t chase) {
    uintptr_t target = util::Ptr(chase + game::CH_TARGET);
    bool mine = target && util::Ptr(target + game::ENT_CAR) == game::PlayerCar();
    int left = util::ReadOr<int>(chase + game::CH_COPCOUNT, 0) - 1;
    bool last = false;
    if (!LeaveChase(s.cop, chase, last)) {
        s.meter = 0.0f, s.forced = false;
        return;
    }
    MakeWreck(s);
    ++g_count;
    util::Log("Cop-Schrott: Cop %08X raus (%s), noch %d in der Verfolgung", (unsigned)s.cop, s.forced ? "Menü" : s.byCar ? "Auto" : "Wand", left);
    if (mine) {
        g_news = left;
        Radio(last, s.byCar || s.forced);
    }
}

// The game only ever repairs the tyres of racers. In the original no strip bursts the tyres of a cop, so there was no need; with
// free strips (spikes.cpp) it is needed: the few cop cars are used again and again and came back with flat tyres.
void FreshTyres(Slot& s) {
    uintptr_t car = util::Ptr(s.cop + game::ENT_CAR);
    float p[3];
    if (!car || !game::CarPos(car, p)) return;
    float x = p[0] - s.at[0], y = p[1] - s.at[1], z = p[2] - s.at[2];
    bool moved = s.seen && x * x + y * y + z * z > 25.0f * 25.0f;  // no car drives 25 m in a sixtieth of a second: it was put elsewhere
    if (moved || !game::CarActive(car)) {
        s.placed = util::ReadOr<int>(game::kSimTick, 0);
        if (game::FlatTyres(car)) game::RepairTyres(car, false);
    }
    memcpy(s.at, p, sizeof(p));
    s.seen = true;
}

bool PatchSlot(uintptr_t slot, uintptr_t expect, void* hook) {
    if (util::ReadOr<uintptr_t>(slot, 0) != expect) return false;
    uintptr_t h = (uintptr_t)hook;
    return game::WriteCode(slot, &h, 4);
}
}  // namespace

bool Install() {
    if (g_tried || !game::Ok()) return g_installed;
    g_tried = true;
    uint8_t cur[5] = {};
    bool radioOk = util::Read(kEscapeRadioCall, cur) && cur[0] == 0xE8 && *(int32_t*)(cur + 1) == (int32_t)(kQueueEvent - (kEscapeRadioCall + 5));
    if (radioOk) {
        int32_t rel = (int32_t)((uintptr_t)&EscapeRadioHook - (kEscapeRadioCall + 5));
        radioOk = game::WriteCode(kEscapeRadioCall + 1, &rel, 4);
    }
    g_installed = PatchSlot(kSlotWaiting, kWaiting, (void*)&WaitingHook) && PatchSlot(kSlotCollision, kOnCollision, (void*)&CollisionHook);
    util::Log("Cop-Schrott: %s, Funk beim Ende %s", g_installed ? "aktiv" : "NICHT installiert (unerwartete Bytes)", radioOk ? "aktiv" : "NICHT umgeleitet");
    return g_installed;
}

void OnPostTick() {
    if (!g_installed) return;
    if (!game::PlayerCar()) {
        for (Slot& s : g_slot) s = Slot();
        g_count = 0, g_news = -1, g_hitLog = 0;
        return;
    }
    if (!replay::Playing()) g_useOn = on, g_useTough = tough;
    static int lastTick = 0;
    int tick = util::ReadOr<int>(game::kSimTick, 0);
    if (tick < lastTick) {  // a new race on the same track
        g_count = 0, g_hitLog = 0;
        for (Slot& s : g_slot) s.touched = s.hitTick = s.placed = -100000;
    }
    lastTick = tick;
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = g_slot[i];
        uintptr_t cop = CopAt(i);
        if (cop != s.cop) s = Slot(), s.cop = cop;
        if (!cop) continue;
        FreshTyres(s);
        int st = State(cop);
        if (s.wreck) {
            if (st != WRECK) {  // the game has put the car back to work (or the race was restarted)
                game::SetWreckLook(util::Ptr(cop + game::ENT_CAR), false);
                s = Slot(), s.cop = cop;
            } else if (util::ReadOr<int>(cop + ENT_MODE, 0) != MODE_STOPPED) {
                util::Write<int>(cop + ENT_MODE, MODE_STOPPED);
            }
            continue;
        }
        if (st == 0) {
            s.meter = 0.0f, s.forced = false;
            continue;
        }
        if (s.meter < 1.0f || (!g_useOn && !s.forced)) continue;
        // A cop breaks down at the crash, or not at all. The pursuit it belongs to may still have to begin (you rammed a cop on
        // patrol), so there is a short wait. In v0.38 there was no end to it: cops fell apart half a minute later, out of nowhere.
        if (!s.forced && tick - s.hitTick > (tick - s.touched < 300 ? 240 : 30)) {
            s.meter = 0.9f;
            continue;
        }
        uintptr_t chase = st == ON_DUTY ? ChaseOf(cop) : 0;
        if (chase && util::ReadOr<int>(chase + game::CH_PHASE, 0) == 2) TakeOut(s, chase);
    }
}

bool Wreck(uintptr_t car) {
    uintptr_t cop = CopOf(car);
    Slot* s = Find(cop);
    if (!g_installed || !s || s->wreck || State(cop) != ON_DUTY || !ChaseOf(cop) || BeTheCop()) return false;
    s->meter = 1.0f, s->forced = true;
    replay::Note(replay::CH_STOP);
    return true;
}

bool IsWreck(uintptr_t car) {
    Slot* s = Find(CopOf(car));
    return s && s->wreck;
}

int Damage(uintptr_t car) {
    Slot* s = Find(CopOf(car));
    return s ? (int)(s->meter * 100.0f + 0.5f) : -1;
}

int Wrecked() { return g_count; }

bool TakeNews(int& left) {
    if (g_news < 0) return false;
    left = g_news, g_news = -1;
    return true;
}

}  // namespace copwreck
