#include "autopilot.h"
#include "game.h"
#include "pad.h"
#include "replay.h"
#include "world.h"
#include <cmath>
#include <cstring>

namespace ap {

Config cfg;
volatile bool g_gaveUp = false;

namespace {

// ---- game addresses (RE-7 report, verified there unless noted) ----
constexpr uintptr_t kInputCallSite = 0x4A7731;  // E8 -> 0x52E800 inside 0x4A76D0 (read the device command)
constexpr uintptr_t kReadInput     = 0x52E800;  // void __thiscall InputMgr::Read(int device, DriveCommand*) ret 8
constexpr uintptr_t kVf40Slot      = 0x6637D0;  // AIPlayer vtable 0x663730 + 0xA0
constexpr uintptr_t kPlayerVf40    = 0x4C14C0;  // AIPlayer::vf40(DriveCommand*) ret 4
constexpr uintptr_t kAIPlayerVtbl  = 0x663730;
constexpr uintptr_t kSampleAhead   = 0x4BE990;  // bool T1C (cursor: target*, speed*, sample**, frame*, dist, posAI*, 0)
constexpr uintptr_t kAvoid         = 0x4A67C0;  // bool T14 (entity: in*, out*, speed, outSpeed*, 5.0f)
constexpr uintptr_t kSteer         = 0x4A54D0;  // float T8 (entity: targetAI*, cmd*) -> writes cmd+4
constexpr uintptr_t kRecover       = 0x4A5790;  // bool T8 (entity: cmd*, speed) orientation recovery

constexpr int E_ACTIVE = 0xD4, E_CURSOR = 0xDC, E_EDGE = 0xF4, E_CAR = 0x170, E_MODE = 0x194;
constexpr int E_FINBRAKE = 0x199, E_REMAIN = 0x234, E_FINISHED = 0x254;
constexpr int C_GOVERNOR = 0x23C, C_AUTOMATIC = 0x308, C_FWD = 0xC60;
constexpr uint32_t kResetButton = 0x20;  // command bit 5 = input event 5 (DecodeDrivingCommand 0x52EB20): reset onto the road

#pragma pack(push, 1)
struct DriveCommand {
    uint32_t buttons;
    int8_t steer;      // -127..127
    uint8_t throttle;  // 0..255
    uint8_t brake;     // 0..255
    uint8_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(DriveCommand) == 8, "command layout");

struct RoadFrame {
    float center[3], tangent[3], flat[3], lateral[3], posEdge[3], negEdge[3], racing[3];
};
static_assert(sizeof(RoadFrame) == 0x54, "road frame layout");

typedef void(__fastcall* ReadInputFn)(uintptr_t mgr, int edx, int device, DriveCommand* out);
typedef void(__fastcall* Vf40Fn)(uintptr_t e, int edx, DriveCommand* cmd);
typedef bool(__fastcall* SampleFn)(uintptr_t cursor, int edx, float* target, float* speed, void** sample, RoadFrame* frame,
                                   float dist, const float* posAI, int rev);
typedef bool(__fastcall* AvoidFn)(uintptr_t e, int edx, const float* in, float* out, float speed, float* outSpeed, float plan);
typedef float(__fastcall* SteerFn)(uintptr_t e, int edx, const float* target, DriveCommand* cmd);
typedef bool(__fastcall* RecoverFn)(uintptr_t e, int edx, DriveCommand* cmd, float speed);

struct StyleParams { float latAcc, decel, advice, line, steerRate; };
// latAcc: corner limit in m/s^2 from the road curvature. The road's advised speed (aipaths.dat, median 62.6 m/s)
// is what the race AI drives (0x4C4BB0 caps its factor at 1.0), so "sport" uses it unscaled.
const StyleParams kStyle[STYLE_COUNT] = {
    {4.0f, 3.5f, 0.65f, 0.0f, 12.0f},   // calm: road centre, early and gentle braking
    {6.5f, 5.0f, 0.80f, 0.35f, 16.0f},  // cinema
    {10.0f, 9.0f, 1.00f, 0.9f, 0.0f},   // sport: like the race AI, racing line, late braking, no steering filter
};

bool g_installed = false;
uintptr_t g_scopeEntity = 0;
DriveCommand* g_scopeCmd = nullptr;

// controller state (sim thread)
Status g_st;
uintptr_t g_car = 0;
int g_lastTick = -1;
float g_integral = 0, g_lastThr = 0;
int g_lastSteer = 0;
int g_stuckTicks = 0, g_misTicks = 0, g_noRoadTicks = 0, g_goodTicks = 0;
int g_recoverStart = 0, g_lastReset = -100000, g_resets = 0;
bool g_autoSaved = false;
uintptr_t g_autoCar = 0;
uint8_t g_autoOrig = 0;
volatile bool g_returnReq = false;

float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
bool Finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
float DistXZ(const float a[3], const float b[3]) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2])); }

void ResetController() {
    g_lastTick = -1;
    g_integral = g_lastThr = 0;
    g_lastSteer = 0;
    g_stuckTicks = g_misTicks = g_noRoadTicks = g_goodTicks = 0;
    g_st.state = ST_DRIVE;
}

bool Sample(uintptr_t e, float dist, const float posAI[3], float target[3], float& speed, RoadFrame& fr) {
    void* smp = nullptr;
    memset(&fr, 0, sizeof(fr));
    speed = 0;
    bool ok = ((SampleFn)kSampleAhead)(e + E_CURSOR, 0, target, &speed, &smp, &fr, dist, posAI, 0);
    return ok && Finite3(fr.center) && std::isfinite(speed);
}

float WrapPi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

// returns true if it wrote *out
bool Drive(uintptr_t e, DriveCommand* out) {
    if (!cfg.on) {
        g_st.state = ST_OFF;
        return false;
    }
    uintptr_t car = util::Ptr(e + E_CAR), body = car ? game::Body(car) : 0;
    if (!car || !body || util::ReadOr<uintptr_t>(e, 0) != kAIPlayerVtbl || car != game::PlayerCar() ||
        !util::ReadOr<uint8_t>(e + E_ACTIVE, 0) || !util::ReadOr<uint8_t>(body + game::BODY_ACTIVE, 0) ||
        util::ReadOr<int>(e + E_MODE, 0) != 0 || util::ReadOr<uint8_t>(e + E_FINBRAKE, 0) ||
        util::ReadOr<uint8_t>(e + E_FINISHED, 0) || !util::ReadOr<uint8_t>(game::kRaceStarted, 0) || replay::Playing()) {
        g_st.state = ST_WAIT;
        return false;
    }
    if (car != g_car) {
        g_car = car;
        g_resets = 0;
        ResetController();
    }
    int tick = util::ReadOr<int>(game::kSimTick, 0);
    int dt = g_lastTick >= 0 ? tick - g_lastTick : 2;
    if (dt <= 0 || dt > 30) dt = 2;
    g_lastTick = tick;

    // automatic gearbox while we drive (0x429DD0 also selects reverse when braking at a standstill)
    if (!g_autoSaved || g_autoCar != car) {
        g_autoOrig = util::ReadOr<uint8_t>(car + C_AUTOMATIC, 1);
        g_autoCar = car;
        g_autoSaved = true;
    }
    if (util::ReadOr<uint8_t>(car + C_AUTOMATIC, 1) != 1) {
        util::Write<uint8_t>(car + C_AUTOMATIC, 1);
        replay::NoteGearbox(1);  // the playback switches at the same command
    }

    const StyleParams& sp = kStyle[cfg.style >= 0 && cfg.style < STYLE_COUNT ? cfg.style : STYLE_CINEMA];
    float fwd = util::ReadOr<float>(car + C_FWD, 0.0f);
    if (!std::isfinite(fwd)) fwd = 0;
    float pos[3], R[3], U[3], F[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) return false;
    const float posAI[3] = {pos[0], pos[1], -pos[2]};
    const float fAI[3] = {F[0], F[1], -F[2]};

    DriveCommand cmd = {};
    cmd.buttons = 0xE000 | (out->buttons & 0x64);  // analog flags; keep camera, reset and rear view from the pad
    g_st.forward = fwd;
    g_st.avoiding = false;

    // ---- steering target ----
    float steerDist = Clamp(7.0f + 0.65f * (fwd > 0 ? fwd : 0), 9.0f, 50.0f);
    float tgt[3], adv;
    RoadFrame fr;
    if (!Sample(e, steerDist, posAI, tgt, adv, fr)) {
        g_st.state = ST_NOROAD;
        if (++g_noRoadTicks > 30) {  // no road under us: brake to a stop
            cmd.brake = std::fabs(fwd) > 1.0f ? 200 : 0;
            if (std::fabs(fwd) <= 1.0f) cmd.buttons |= 2;
            *out = cmd;
            return true;
        }
        return false;
    }
    g_noRoadTicks = 0;
    float target[3];
    for (int i = 0; i < 3; ++i) target[i] = fr.center[i] + fr.racing[i] * sp.line;
    float flatLen = std::sqrt(fr.flat[0] * fr.flat[0] + fr.flat[2] * fr.flat[2]);
    float fLen = std::sqrt(fAI[0] * fAI[0] + fAI[2] * fAI[2]);
    float align = flatLen > 1e-3f && fLen > 1e-3f ? (fr.flat[0] * fAI[0] + fr.flat[2] * fAI[2]) / (flatLen * fLen) : 1.0f;
    g_st.align = align;
    g_st.advised = adv;

    // ---- speed plan: set speed, governor, preview corners and braking distance ----
    float plan = cfg.kmh / 3.6f;
    float gov = util::ReadOr<float>(car + C_GOVERNOR, 0.0f);
    if (gov > 1.0f && gov < plan) plan = gov;
    float v = fwd > 0 ? fwd : 0;
    // The road path is a polyline with a vertex about every 17 m, so the curvature is the heading change between
    // chords two steps apart (25 m baseline) - three points 10 m apart saw every vertex as a corner.
    const float kStep = 12.5f;
    float horizon = std::fmin(v * v / (2.0f * sp.decel) + 60.0f, 330.0f);
    float pts[28][3], advs[28], hd[28] = {};
    int n = 0;
    for (float d = kStep; d <= horizon + 0.1f && n < 28; d += kStep) {
        float t2[3], a2;
        RoadFrame f2;
        if (!Sample(e, d, posAI, t2, a2, f2)) break;
        if (n > 0 && DistXZ(f2.center, pts[n - 1]) < 1.5f) break;  // no more road in the preview
        memcpy(pts[n], f2.center, sizeof(pts[n]));
        advs[n] = a2;
        if (n > 0) hd[n] = std::atan2(pts[n][0] - pts[n - 1][0], pts[n][2] - pts[n - 1][2]);
        ++n;
    }
    float preview = n * kStep;
    g_st.preview = preview;
    for (int i = 0; i < n; ++i) {
        float d = (i + 1) * kStep;
        float limit = advs[i] * sp.advice;
        if (i >= 2 && i + 1 < n) {
            float k = std::fabs(WrapPi(hd[i + 1] - hd[i - 1])) / (2.0f * kStep);
            if (k > 1e-4f) limit = std::fmin(limit, std::sqrt(sp.latAcc / k));
        }
        float allowed = std::sqrt(limit * limit + 2.0f * sp.decel * std::fmax(0.0f, d - 5.0f));
        if (allowed < plan) plan = allowed;
    }
    if (n < 4 && preview < 45.0f) {  // the road really ends here (no further samples)
        float allowed = std::sqrt(2.0f * sp.decel * std::fmax(0.0f, preview - 10.0f));
        if (allowed < plan) plan = allowed;
    }
    // point-to-point road in Free Roam: stop before the finish line (behind it the road ends at a wall)
    float rem = util::ReadOr<float>(e + E_REMAIN, -1.0f);
    g_st.remaining = rem;
    bool endZone = false;
    if (cfg.freeRoam && !game::IsRaceTrackLoop() && rem > -1.0e5f && std::isfinite(rem)) {
        float stopAt = rem - 25.0f;
        float allowed = std::sqrt(2.0f * sp.decel * std::fmax(0.0f, stopAt));
        if (allowed < plan) plan = allowed;
        endZone = stopAt < 15.0f;
    }
    if (align < 0.5f) plan = std::fmin(plan, 6.0f + 20.0f * std::fmax(0.0f, align));  // turning back onto the road

    // ---- obstacles (the game's own avoidance, AIPlayer has its handler 0x4A66E0) ----
    if (cfg.avoid && plan > 1.0f) {
        float adj[3] = {target[0], target[1], target[2]}, adjSp = plan;
        bool changed = ((AvoidFn)kAvoid)(e, 0, target, adj, plan, &adjSp, 5.0f);
        if (Finite3(adj) && std::isfinite(adjSp) && DistXZ(adj, target) < 25.0f) {
            if (changed) {  // only a real obstacle may change the line or the speed
                g_st.avoiding = true;
                memcpy(target, adj, sizeof(target));
                if (adjSp < plan) plan = std::fmax(0.0f, adjSp);
            }
        }
    }
    g_st.planned = plan;

    // ---- recovery ----
    bool wantMove = plan > 3.0f;
    if (g_st.state == ST_REORIENT) {
        bool pressReset = false;
        RecoverFn rec = (RecoverFn)kRecover;
        rec(e, 0, &cmd, 6.70545f);
        if (align > 0.8f && fwd > 3.0f) {
            g_st.state = ST_DRIVE;
            g_stuckTicks = g_misTicks = 0;
        } else if (tick - g_recoverStart > 240 && tick - g_lastReset > 180) {
            // the game's own reset key (input event 5 -> 0x52D1B0 -> Car::Reset) in this one command: it is part of
            // the recording, so a replay resets at the same moment (a direct Car::Reset call made replays stop here)
            pressReset = true;
            g_lastReset = tick;
            util::Log("Autopilot: festgefahren - Reset-Taste des Spiels (Versuch %d)", g_resets + 1);
            if (++g_resets >= 3) {
                cfg.on = false;
                g_gaveUp = true;
                util::Log("Autopilot: aufgegeben nach 3 Resets");
            }
            ResetController();
            g_lastTick = tick;
        }
        g_st.steer = cmd.steer, g_st.throttle = cmd.throttle, g_st.brake = cmd.brake;
        cmd.buttons |= 0xE000;
        if (pressReset) cmd.buttons |= kResetButton;
        *out = cmd;
        return true;
    }
    g_stuckTicks = (wantMove && std::fabs(fwd) < 1.0f) ? g_stuckTicks + dt : 0;
    g_misTicks = (align < 0.0f && std::fabs(fwd) < 10.0f) ? g_misTicks + dt : 0;
    if (g_stuckTicks > 120 || g_misTicks > 30) {
        g_st.state = ST_REORIENT;
        g_recoverStart = tick;
        g_integral = 0;
        util::Log("Autopilot: %s - Aufrichten", g_stuckTicks > 120 ? "steckt fest" : "steht falsch herum");
        g_stuckTicks = g_misTicks = 0;
        *out = cmd;
        return true;
    }
    if (g_resets && (g_goodTicks += dt) > 1200) g_resets = 0, g_goodTicks = 0;  // 20 s of normal driving

    // ---- steering (native: target in AI space, writes cmd+4, honours reverse and the steering limit) ----
    ((SteerFn)kSteer)(e, 0, target, &cmd);
    int s = cmd.steer;
    if (sp.steerRate > 0.0f && !g_st.avoiding) {
        int maxStep = (int)(sp.steerRate * dt * 0.5f + 0.5f);
        if (s > g_lastSteer + maxStep) s = g_lastSteer + maxStep;
        if (s < g_lastSteer - maxStep) s = g_lastSteer - maxStep;
    }
    s = s < -127 ? -127 : s > 127 ? 127 : s;
    cmd.steer = (int8_t)s;
    g_lastSteer = s;

    // ---- pedals: PI on forward speed, brake only on real overspeed, no throttle and brake together ----
    float err = plan - fwd, thr = 0, brk = 0;
    if (std::fabs(err) < 6.0f) g_integral += err * 0.004f * dt;
    else if (err < 0) g_integral *= 0.9f;
    g_integral = Clamp(g_integral, 0.0f, 0.6f);
    if (err > -0.3f) thr = Clamp(err * 0.12f + g_integral, 0.0f, 1.0f);
    if (err < -1.5f) brk = Clamp((-err - 1.5f) * 0.12f, 0.0f, 1.0f);  // the plan already brakes ahead; small overspeed coasts
    float maxThr = g_lastThr + 0.1f * dt * 0.5f;
    if (thr > maxThr) thr = maxThr;
    g_lastThr = thr;
    bool hold = plan < 0.5f && std::fabs(fwd) < 1.5f;
    if (hold) {
        thr = brk = 0;
        g_integral = 0;
        cmd.buttons |= 2;  // handbrake: a held service brake would select reverse at a standstill
    }
    cmd.throttle = (uint8_t)(thr * 255.0f + 0.5f);
    cmd.brake = (uint8_t)(brk * 255.0f + 0.5f);

    g_st.state = hold ? (endZone ? ST_ENDSTOP : ST_HOLD) : ST_DRIVE;
    if (hold && endZone && cfg.atEnd == END_RETURN) g_returnReq = true;
    g_st.steer = cmd.steer, g_st.throttle = cmd.throttle, g_st.brake = cmd.brake;
    g_st.resets = g_resets;
    *out = cmd;
    return true;
}

void DriveGuarded(uintptr_t e, DriveCommand* out) {
    __try {
        Drive(e, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        static int n = 0;
        if (n++ < 5) util::Log("Autopilot: Ausnahme im Regler - aus");
        cfg.on = false;
    }
}

void __fastcall PlayerVf40Hook(uintptr_t e, int, DriveCommand* cmd) {
    uintptr_t pe = g_scopeEntity;
    DriveCommand* pc = g_scopeCmd;
    g_scopeEntity = e;
    g_scopeCmd = cmd;
    ((Vf40Fn)kPlayerVf40)(e, 0, cmd);
    g_scopeEntity = pe;
    g_scopeCmd = pc;
}

volatile DWORD g_hornMs = 0;

void __fastcall ReadInputHook(uintptr_t mgr, int, int device, DriveCommand* out) {
    ((ReadInputFn)kReadInput)(mgr, 0, device, out);  // the devices keep their own bookkeeping
    pad::ApplyDriving(device, out);                   // XInput pad (racer and cop), before replay recording
    if (g_scopeEntity && out == g_scopeCmd && (out->buttons & 0x200)) g_hornMs = GetTickCount();  // horn (decoder case 11)
    if (cfg.on && g_scopeEntity && out == g_scopeCmd) DriveGuarded(g_scopeEntity, out);
    world::OnRecordCommand();  // physics values the menu changes (wet grip) go in here, at a command boundary
    replay::DiagLive(device, out);
}

}  // namespace

bool HornHeld() { return g_hornMs && GetTickCount() - g_hornMs < 150; }

bool Install() {
    if (g_installed) return true;
    if (!game::Ok()) return false;
    static const uint8_t kCall[5] = {0xE8, 0xCA, 0x70, 0x08, 0x00};
    if (memcmp((const void*)kInputCallSite, kCall, 5) != 0 || util::ReadOr<uintptr_t>(kVf40Slot, 0) != kPlayerVf40) {
        util::Log("Autopilot: Code an 0x4A7731 / 0x6637D0 unbekannt - nicht installiert");
        return false;
    }
    uintptr_t hook = (uintptr_t)&PlayerVf40Hook;
    if (!game::WriteCode(kVf40Slot, &hook, 4)) return false;
    uint8_t call[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(call + 1) = (int32_t)((uintptr_t)&ReadInputHook - (kInputCallSite + 5));
    if (!game::WriteCode(kInputCallSite, call, 5)) return false;
    g_installed = true;
    util::Log("Autopilot: Eingabe-Hook installiert");
    return true;
}

bool Installed() { return g_installed; }

void PreTick() {
    if (g_returnReq) {
        g_returnReq = false;
        uintptr_t car = game::PlayerCar();
        game::Placement p;
        if (car && game::StartPlacement(game::PlayerIndex(), p)) {
            game::WarpResult r = game::WarpCar(car, p, true, -1, 1.0f);
            util::Log("Autopilot: Streckenende - zurück zum Start (%d)", (int)r);
        }
        ResetController();
    }
    if (!cfg.on) {
        g_st.state = ST_OFF;
        if (g_autoSaved) {
            if (g_autoCar && g_autoCar == game::PlayerCar() && util::ReadOr<uint8_t>(g_autoCar + C_AUTOMATIC, g_autoOrig) != g_autoOrig) {
                util::Write<uint8_t>(g_autoCar + C_AUTOMATIC, g_autoOrig);
                replay::NoteGearbox(g_autoOrig);
            }
            g_autoSaved = false;
        }
        g_car = 0;
    }
}

Status GetStatus() { return g_st; }

const char* StateName(State s, bool de) {
    switch (s) {
    case ST_OFF: return de ? "aus" : "off";
    case ST_WAIT: return de ? "wartet (kein Rennen / Start)" : "waiting (no race / start)";
    case ST_DRIVE: return de ? "fährt" : "driving";
    case ST_REORIENT: return de ? "richtet sich aus" : "recovering";
    case ST_HOLD: return de ? "hält" : "holding";
    case ST_ENDSTOP: return de ? "Streckenende" : "end of road";
    case ST_NOROAD: return de ? "kein Fahrpfad" : "no road path";
    }
    return "?";
}

}  // namespace ap
