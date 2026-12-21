#include "physics.h"
#include "game.h"
#include "util.h"
#include "replay.h"
#include <windows.h>
#include <cmath>
#include <cstring>

namespace phys {

Cfg cfg;

namespace {

// ---- addresses (physics_report.md, ABIs from Appendix 2) ----
constexpr uintptr_t kDerived     = 0x415A30;  // Car::InitializeDerivedState T0 -> int (calls 0x415570 inertia, 0x419550 gear
                                              // speeds, 0x419830 brake balance, 0x419A40 handling, 0x419D70 top speed)
constexpr uintptr_t kShiftSpeed  = 0x415780;  // Car::CalculateShiftSpeed T4(gear) -> ST0
constexpr uintptr_t kDrivetrain  = 0x415D30;  // Car::RefreshDrivetrainConstants T0: flywheel, gear inertia, wheel shares
constexpr uintptr_t kStepCall    = 0x4D0206;  // Sim::Step: call Physics::StepBodies (C4)
constexpr uintptr_t kStepBodies  = 0x4D5340;
constexpr uintptr_t kTyreTable   = 0x691890;  // TyreTemplate[13]: name[28], class, force[25], aligning[25]
constexpr int TYRE_TPL = 0xE8;
constexpr uintptr_t kFixA = 0x421015, kFixB = 0x421030;  // fstp [ebx+270] / [ebx+274] for FrontAntiRoll / RearAntiRoll

// car
constexpr int C_ENGINE_W = 0x04, C_RPMCAP = 0x1C, C_GEAR = 0x60, C_SHIFTCNT = 0x64;
constexpr int S_DRAG = 0x1F4, S_FRONTDRIVE = 0x230, S_DRIVEN = 0x238, S_HANDBRAKE = 0x244, S_TURNIN = 0x250,
              S_TURNOUT = 0x254, S_DAMPLIMIT = 0x260, S_YAW = 0x264, S_ANTI = 0x270, S_MINRPM = 0x290, S_REDLINE = 0x294,
              S_TORQUE = 0x29C, S_FLYWHEEL = 0x300, S_WARN = 0x304, S_GEARS = 0x30C, S_SHIFTDELAY = 0x310,
              S_SHIFTPTS = 0x354, S_FINALR = 0x374, S_FINALF = 0x378, S_OUTPUT = 0x37C, S_TYRE = 0x390, TYRE_LEN = 0x114,
              S_BRAKE = 0x5B8, BRAKE_LEN = 0x10;
constexpr int S_COG = 0x220, S_ROLL = 0x268, S_ANTIROLL = 0x278, S_DAMPER = 0x280;
constexpr int C_PITCHK = 0x154, C_ROLLK = 0x158;  // derived spring terms (0x415A30); must stay positive (sqrt in 0x42A850)
constexpr int SPEC = 0x1F4, SPEC_LEN = 0x428;
constexpr int T_ROLL = 0x14, T_PEAK = 0x18, T_FORCE = 0x24, T_SLIP = 0x28, T_ALIGN = 0x2C, T_CURVE = 0x38, T_ACURVE = 0xA0,
              T_TRACTION = 0x10C, T_CLASS = 0x110;
constexpr int B_MAT = 0x04, B_DIAM = 0x08, B_ABS = 0x0C;
constexpr int WHEEL0 = 0x79C, WHEEL_STRIDE = 0x128, W_DRIVEN = 0xDD, W_PEAK = 0x110, W_CLASS = 0x120;
constexpr int BODY_DRAG = 0x1D0, BODY_PAIRCOOL = 0x2DC;
constexpr int kTorqueN = 25, kRedMax = 11500;

typedef int(__fastcall* DerivedFn)(uintptr_t car, int edx);
typedef float(__fastcall* ShiftFn)(uintptr_t car, int edx, int gear);
typedef void(__fastcall* VoidFn)(uintptr_t car, int edx);
typedef void(__cdecl* StepBodiesFn)(int pass);

// the fields the menu writes, restored from the snapshot before every re-apply
struct Range { int off, len; };
const Range kRanges[] = {
    {S_DRAG, 4}, {S_FRONTDRIVE, 4}, {S_DRIVEN, 4}, {S_HANDBRAKE, 4}, {S_TURNIN, 8}, {S_DAMPLIMIT, 8}, {S_REDLINE, 4},
    {S_TORQUE, kTorqueN * 4}, {S_FLYWHEEL, 8}, {S_SHIFTDELAY, 4}, {S_FINALR, 12}, {S_TYRE, 2 * TYRE_LEN},
    {S_BRAKE + 4, 12}, {S_BRAKE + BRAKE_LEN + 4, 12}, {S_COG, 4}, {S_ROLL, 8}, {S_ANTIROLL, 8}, {S_DAMPER, 8}};
// fields only the loader writes: when these differ from what we wrote, a (possibly other) car was loaded here
const Range kLoader[] = {{S_TORQUE, kTorqueN * 4}, {S_FINALR, 12}, {S_GEARS, 4}, {S_MINRPM, 4},
                         {S_TYRE + T_CURVE, 26 * 4}, {S_TYRE + TYRE_LEN + T_CURVE, 26 * 4}};
constexpr int kRangeN = sizeof(kRanges) / sizeof(kRanges[0]), kLoaderN = sizeof(kLoader) / sizeof(kLoader[0]);

struct Snap {
    uintptr_t car = 0;
    uint8_t spec[SPEC_LEN];
    uint8_t wDriven[4];
    float wPeak[4];
    int wClass[4];
    int rpmCap;
    float bodyDrag;
    float pitchK, rollK;  // derived spring terms of the loaded car
};
Snap g_s;
uintptr_t g_activeOn = 0;   // car the current cfg is applied to
uintptr_t g_dirtyCar = 0;   // car that carries writes of ours (also while a re-apply is pending)
Cfg g_applied;              // what was applied (memcmp with cfg, copied with memcpy so padding matches)
uint8_t g_written[SPEC_LEN];  // the spec right after our last apply
DWORD g_lastReapply = 0;
int g_reapplies = 0;
uintptr_t g_failOn = 0;     // car + cfg that failed to apply: no retry every tick until something changes
Cfg g_failCfg;
bool g_hooked = false, g_fix = false;
volatile uintptr_t g_ghostBody = 0;

template <class T> T SnapVal(int off) {
    T v;
    memcpy(&v, g_s.spec + (off - SPEC), sizeof(T));
    return v;
}
float Clampf(float v, float lo, float hi) { return !(v >= lo) ? lo : v > hi ? hi : v; }

bool Matches(const uint8_t* now, const Range* r, int n) {
    for (int i = 0; i < n; ++i)
        if (memcmp(now + (r[i].off - SPEC), g_written + (r[i].off - SPEC), r[i].len) != 0) return false;
    return true;
}

bool Wants(const Cfg& c) {
    static const Cfg def;
    return c.torque != def.torque || c.driveForce != def.driveForce || c.flywheel != def.flywheel || c.redlineAdd != 0 ||
           c.instantShift || c.drive != DRIVE_GAME || c.tyre[0] >= 0 || c.tyre[1] >= 0 || c.grip[0] != 1 || c.grip[1] != 1 ||
           c.force[0] != 1 || c.force[1] != 1 || c.slip[0] != 1 || c.slip[1] != 1 || c.align[0] != 1 || c.align[1] != 1 ||
           c.traction[0] != 1 || c.traction[1] != 1 || c.steerSpeed != 1 || c.steerHigh != 1 || c.yaw != 1 ||
           c.brake != 1 || c.abs != ABS_GAME || c.handbrake != 1 || c.noDrag || c.roll != 1 || c.damper != 1 ||
           c.cog != 1 || c.antiRollOn || c.finalDrive != 1;
}

bool TakeSnap(uintptr_t car) {
    uintptr_t b = game::Body(car);
    if (!b) return false;
    __try {
        memcpy(g_s.spec, (const void*)(car + SPEC), SPEC_LEN);
        for (int i = 0; i < 4; ++i) {
            uintptr_t w = car + WHEEL0 + i * WHEEL_STRIDE;
            g_s.wDriven[i] = *(uint8_t*)(w + W_DRIVEN);
            g_s.wPeak[i] = *(float*)(w + W_PEAK);
            g_s.wClass[i] = *(int*)(w + W_CLASS);
        }
        g_s.rpmCap = *(int*)(car + C_RPMCAP);
        g_s.bodyDrag = *(float*)(b + BODY_DRAG);
        g_s.pitchK = *(float*)(car + C_PITCHK);
        g_s.rollK = *(float*)(car + C_ROLLK);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    int gears = SnapVal<int>(S_GEARS), red = SnapVal<int>(S_REDLINE);
    if (gears < 3 || gears > 8 || red < 1000 || red > 20000) return false;  // not a loaded car
    g_s.car = car;
    return true;
}

bool Refresh(uintptr_t car) {
    int n = util::ReadOr<int>(car + S_GEARS, 0);
    if (n < 3 || n > 8) return false;
    __try {
        if (!((DerivedFn)kDerived)(car, 0)) return false;
        for (int i = 0; i < 8; ++i) {  // the shift-point loop of Car::FinishInitialization 0x415500-0x415534
            float p = i < 2 ? -10000.0f : i < n - 1 ? ((ShiftFn)kShiftSpeed)(car, 0, i) : 12000.0f;
            if (!std::isfinite(p)) p = 12000.0f;
            *(float*)(car + S_SHIFTPTS + 4 * i) = p;
        }
        ((VoidFn)kDrivetrain)(car, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

void WriteTyre(uintptr_t car, int axle, const Cfg& c) {
    uintptr_t t = car + S_TYRE + axle * TYRE_LEN;
    const uint8_t* orig = g_s.spec + (S_TYRE + axle * TYRE_LEN - SPEC);
    float origForce, origPeak, f;
    memcpy(&origForce, orig + T_FORCE, 4);
    memcpy(&origPeak, orig + T_PEAK, 4);
    float peak = origPeak;
    if (c.tyre[axle] >= 0 && c.tyre[axle] < TYRE_TYPES) {
        const uint8_t* src = (const uint8_t*)(kTyreTable + c.tyre[axle] * TYRE_TPL);
        // what the loader 0x422550 does: zero first samples, copy both curves, class; peak = max(ini, curve * scale / 4000)
        float curvePeak = 0.0f;
        for (int i = 1; i <= 25; ++i) {
            memcpy(&f, orig + T_CURVE + 4 * i, 4);
            curvePeak = f * origForce / 4000.0f > curvePeak ? f * origForce / 4000.0f : curvePeak;
        }
        float iniPeak = origPeak > curvePeak + 1e-4f ? origPeak : 0.0f;  // the car.ini value only if it won
        *(float*)(t + T_CURVE) = 0.0f;
        *(float*)(t + T_ACURVE) = 0.0f;
        memcpy((void*)(t + T_CURVE + 4), src + 0x20, 100);
        memcpy((void*)(t + T_ACURVE + 4), src + 0x84, 100);
        *(int*)(t + T_CLASS) = *(const int*)(src + 0x1C);
        peak = iniPeak;
        for (int i = 0; i < 25; ++i) {
            memcpy(&f, src + 0x20 + 4 * i, 4);
            if (f * origForce / 4000.0f > peak) peak = f * origForce / 4000.0f;
        }
    }
    peak *= Clampf(c.grip[axle], 0.1f, 4.0f);
    *(float*)(t + T_PEAK) = peak;
    *(float*)(t + T_FORCE) = origForce * Clampf(c.force[axle], 0.1f, 4.0f);
    float v;
    memcpy(&v, orig + T_SLIP, 4), *(float*)(t + T_SLIP) = v * Clampf(c.slip[axle], 0.1f, 4.0f);
    memcpy(&v, orig + T_ALIGN, 4), *(float*)(t + T_ALIGN) = v * Clampf(c.align[axle], 0.0f, 4.0f);
    memcpy(&v, orig + T_TRACTION, 4), *(float*)(t + T_TRACTION) = v * Clampf(c.traction[axle], 0.1f, 4.0f);
    int cls = *(int*)(t + T_CLASS);
    for (int i = axle * 2; i < axle * 2 + 2; ++i) {  // wheels 0/1 front, 2/3 rear
        uintptr_t w = car + WHEEL0 + i * WHEEL_STRIDE;
        *(float*)(w + W_PEAK) = peak;
        *(int*)(w + W_CLASS) = cls;
    }
}

void RestoreFields(uintptr_t car) {
    for (const Range& r : kRanges) memcpy((void*)(car + r.off), g_s.spec + (r.off - SPEC), r.len);
    for (int i = 0; i < 4; ++i) {
        uintptr_t w = car + WHEEL0 + i * WHEEL_STRIDE;
        *(uint8_t*)(w + W_DRIVEN) = g_s.wDriven[i];
        *(float*)(w + W_PEAK) = g_s.wPeak[i];
        *(int*)(w + W_CLASS) = g_s.wClass[i];
    }
    *(int*)(car + C_RPMCAP) = g_s.rpmCap;
    uintptr_t b = game::Body(car);
    if (b) *(float*)(b + BODY_DRAG) = g_s.bodyDrag;
}

void ClampEngine(uintptr_t car) {
    int cap = *(int*)(car + C_RPMCAP);
    float wmax = cap * 0.104719755f;
    float* w = (float*)(car + C_ENGINE_W);
    if (cap > 0 && *w > wmax) *w = wmax;
}

// writes the full desired state from the snapshot and rebuilds; restoreOnly = back to the loaded car
bool Apply(uintptr_t car, const Cfg& c, bool restoreOnly) {
    __try {
        RestoreFields(car);
        if (!restoreOnly) {
            // engine
            float k = Clampf(c.torque, 0.1f, 10.0f);
            for (int i = 0; i < kTorqueN; ++i) *(float*)(car + S_TORQUE + 4 * i) = SnapVal<float>(S_TORQUE + 4 * i) * k;
            *(float*)(car + S_OUTPUT) = SnapVal<float>(S_OUTPUT) * Clampf(c.driveForce, 0.1f, 10.0f);
            *(float*)(car + S_FLYWHEEL) = SnapVal<float>(S_FLYWHEEL) * Clampf(c.flywheel, 0.2f, 4.0f);
            if (c.redlineAdd) {
                int red = SnapVal<int>(S_REDLINE) + c.redlineAdd;
                red = red < SnapVal<int>(S_MINRPM) + 1000 ? SnapVal<int>(S_MINRPM) + 1000 : red > kRedMax ? kRedMax : red;
                int warn = SnapVal<int>(S_WARN) + c.redlineAdd;
                *(int*)(car + S_REDLINE) = red;
                *(int*)(car + S_WARN) = warn > red ? red : warn < 0 ? 0 : warn;
                *(int*)(car + C_RPMCAP) = red < 12000 ? red : 12000;  // the limiter cache of 0x42A2E0
            }
            // gearbox
            if (c.instantShift) {
                *(int*)(car + S_SHIFTDELAY) = 0;
                *(int*)(car + C_SHIFTCNT) = 0;  // 0x429190 divides by +310 while +64 runs: never leave it running
            }
            if (c.drive != DRIVE_GAME) {
                float fr = SnapVal<float>(S_FINALR), ff = SnapVal<float>(S_FINALF);
                float fd = fr > 0.0f ? fr : ff;  // the driven axle's ratio for an axle that had none
                if (fd > 0.0f) {
                    static const uint8_t kFlags[DRIVE_COUNT][4] = {{0}, {0, 0, 1, 1}, {1, 1, 0, 0}, {1, 1, 1, 1}};
                    float front = c.drive == DRIVE_RWD ? 0.0f : c.drive == DRIVE_FWD ? 1.0f : Clampf(c.awdFront, 0.05f, 0.95f);
                    if (c.drive != DRIVE_FWD && fr <= 0.0f) *(float*)(car + S_FINALR) = fd;
                    if (c.drive != DRIVE_RWD && ff <= 0.0f) *(float*)(car + S_FINALF) = fd;
                    *(float*)(car + S_FRONTDRIVE) = front;
                    for (int i = 0; i < 4; ++i) {
                        *(uint8_t*)(car + S_DRIVEN + i) = kFlags[c.drive][i];
                        *(uint8_t*)(car + WHEEL0 + i * WHEEL_STRIDE + W_DRIVEN) = kFlags[c.drive][i];
                    }
                }
            }
            if (c.finalDrive != 1.0f) {  // after the layout, which may have copied a ratio to the other axle
                float k = Clampf(c.finalDrive, 0.4f, 2.5f);
                for (int off : {S_FINALR, S_FINALF}) {
                    float v = *(float*)(car + off);
                    if (v > 0.0f) *(float*)(car + off) = v * k;
                }
            }
            // tyres
            WriteTyre(car, 0, c);
            WriteTyre(car, 1, c);
            // steering and chassis
            *(float*)(car + S_TURNIN) = SnapVal<float>(S_TURNIN) * Clampf(c.steerSpeed, 0.2f, 4.0f);
            *(float*)(car + S_TURNOUT) = SnapVal<float>(S_TURNOUT) * Clampf(c.steerSpeed, 0.2f, 4.0f);
            *(float*)(car + S_DAMPLIMIT) = Clampf(SnapVal<float>(S_DAMPLIMIT) * c.steerHigh, 0.05f, 1.0f);
            *(float*)(car + S_YAW) = Clampf(SnapVal<float>(S_YAW) * c.yaw, 0.3f, 2.0f);
            // suspension
            for (int a = 0; a < 2; ++a) {
                *(float*)(car + S_ROLL + 4 * a) = SnapVal<float>(S_ROLL + 4 * a) * Clampf(c.roll, 0.25f, 4.0f);
                *(float*)(car + S_DAMPER + 4 * a) = SnapVal<float>(S_DAMPER + 4 * a) * Clampf(c.damper, 0.25f, 4.0f);
                if (c.antiRollOn) *(float*)(car + S_ANTIROLL + 4 * a) = Clampf(c.antiRoll[a], 0.0f, 0.95f);
            }
            *(float*)(car + S_COG) = SnapVal<float>(S_COG) * Clampf(c.cog, 0.3f, 2.0f);
            // brakes: torque ~ diameter^2
            float dk = std::sqrt(Clampf(c.brake, 0.1f, 4.0f));
            for (int a = 0; a < 2; ++a) {
                int rec = S_BRAKE + a * BRAKE_LEN;
                *(float*)(car + rec + B_DIAM) = SnapVal<float>(rec + B_DIAM) * dk;
                if (c.abs != ABS_GAME) *(int*)(car + rec + B_ABS) = c.abs == ABS_ON ? 1 : 0;
            }
            *(float*)(car + S_HANDBRAKE) = SnapVal<float>(S_HANDBRAKE) * Clampf(c.handbrake, 0.0f, 4.0f);
            // aero
            if (c.noDrag) {
                *(float*)(car + S_DRAG) = 0.0f;
                uintptr_t b = game::Body(car);
                if (b) *(float*)(b + BODY_DRAG) = 0.0f;  // copied there by 0x414450
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Physik: Schreiben fehlgeschlagen (Ausnahme)");
        return false;
    }
    if (!Refresh(car)) {
        util::Log("Physik: Neuberechnung 0x415A30 fehlgeschlagen");
        return false;
    }
    if (!restoreOnly) {  // a softer setup must not turn the derived springs negative (NaN in the solver)
        float pk = util::ReadOr<float>(car + C_PITCHK, 0), rk = util::ReadOr<float>(car + C_ROLLK, 0);
        if (!std::isfinite(pk) || !std::isfinite(rk) || (g_s.pitchK > 0 && pk <= 0) || (g_s.rollK > 0 && rk <= 0)) {
            util::Log("Physik: Fahrwerk zu weich (Federterme %.1f/%.1f) - abgelehnt", pk, rk);
            return false;
        }
    }
    __try {
        ClampEngine(car);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return true;
}

void __cdecl StepBodiesHook(int pass) {
    uintptr_t b = g_ghostBody;
    int orig = 0;
    bool set = false;
    if (b && pass && util::Read(b + BODY_PAIRCOOL, orig) && orig < 2) {
        util::Write<int>(b + BODY_PAIRCOOL, 2);  // 0x4D5520 skips pair collisions of bodies with this timer running
        set = true;
    }
    ((StepBodiesFn)kStepBodies)(pass);
    if (set) util::Write<int>(b + BODY_PAIRCOOL, orig);  // AI avoidance and damage never see the artificial value
}

bool PatchCall(uintptr_t site, uintptr_t expect, void* hook) {
    uint8_t cur[5];
    if (!util::Read(site, cur) || cur[0] != 0xE8 || (int32_t)(expect - (site + 5)) != *(int32_t*)(cur + 1)) return false;
    int32_t rel = (int32_t)((uintptr_t)hook - (site + 5));
    return game::WriteCode(site + 1, &rel, 4);
}

}  // namespace

bool Install() {
    if (!g_hooked && game::Ok()) {
        g_hooked = PatchCall(kStepCall, kStepBodies, (void*)&StepBodiesHook);
        util::Log("Physik: Geist-Hook bei %08X %s", (unsigned)kStepCall, g_hooked ? "aktiv" : "NICHT installiert (unerwartete Bytes)");
    }
    return g_hooked;
}

void Tick(uintptr_t car) {
    g_ghostBody = (car && cfg.ghost && g_hooked) ? game::Body(car) : 0;
    if (!car) {
        g_activeOn = 0, g_s.car = 0, g_dirtyCar = 0;
        return;
    }
    if (car != g_s.car) g_s.car = 0, g_activeOn = 0, g_dirtyCar = 0;  // another car: its own snapshot
    static uint8_t now[SPEC_LEN];
    if (g_activeOn == car && util::SafeCopy(now, (const void*)(car + SPEC), SPEC_LEN) && !Matches(now, kRanges, kRangeN)) {
        if (!Matches(now, kLoader, kLoaderN)) {
            util::Log("Physik: Auto %08X wurde neu geladen - Originalwerte neu erfasst", (unsigned)car);
            g_activeOn = 0, g_s.car = 0, g_dirtyCar = 0;  // what is there now is the freshly loaded car
        } else if (GetTickCount() - g_lastReapply > 2000) {
            // same car, but the game rewrote a field we own (a reload of the same model also lands here): write it again
            if (g_reapplies++ < 5) util::Log("Physik: Spiel hat Werte von Auto %08X überschrieben - neu angewendet", (unsigned)car);
            g_lastReapply = GetTickCount();
            g_activeOn = 0;  // re-apply from the existing snapshot below
        }
    }
    if (replay::Playing()) return;  // the recording re-simulates: change nothing while it plays
    bool want = Wants(cfg);
    if (!want) {
        if (g_dirtyCar == car && g_s.car == car) {
            Apply(car, cfg, true);
            util::Log("Physik: Originalwerte von Auto %08X wiederhergestellt", (unsigned)car);
        }
        g_activeOn = 0, g_s.car = 0, g_dirtyCar = 0;  // take a fresh snapshot next time
        return;
    }
    if (g_activeOn != car || memcmp(&cfg, &g_applied, sizeof(Cfg)) != 0) {
        if (g_failOn == car && memcmp(&cfg, &g_failCfg, sizeof(Cfg)) == 0) return;
        if (!g_s.car && !TakeSnap(car)) return;
        Cfg c;
        memcpy(&c, &cfg, sizeof(Cfg));
        if (Apply(car, c, false)) {
            memcpy(&g_applied, &c, sizeof(Cfg));
            g_activeOn = g_dirtyCar = car;
            if (!util::SafeCopy(g_written, (const void*)(car + SPEC), SPEC_LEN)) g_activeOn = 0;
            replay::Note(replay::CH_TUNING);
        } else {
            Apply(car, c, true);
            g_activeOn = 0, g_s.car = 0, g_dirtyCar = 0;
            g_failOn = car;
            memcpy(&g_failCfg, &c, sizeof(Cfg));
        }
        return;
    }
    if (cfg.instantShift && util::ReadOr<int>(car + S_SHIFTDELAY, 1) == 0 && util::ReadOr<int>(car + C_SHIFTCNT, 0) != 0)
        util::Write<int>(car + C_SHIFTCNT, 0);
}

bool Active() { return g_activeOn != 0 || g_ghostBody != 0; }

void ApplyPreset(int p) {
    Cfg c;
    switch (p) {
    case PRESET_BALANCED:
        c.torque = 1.15f, c.flywheel = 0.95f, c.redlineAdd = 250;
        c.grip[0] = c.grip[1] = 1.05f, c.force[0] = c.force[1] = 1.05f;
        c.yaw = 0.95f, c.steerSpeed = 1.05f, c.brake = 1.1f, c.roll = 1.05f, c.damper = 1.05f;
        break;
    case PRESET_EXTREME:
        c.torque = 1.8f, c.flywheel = 0.7f, c.redlineAdd = 1000, c.instantShift = true;
        c.drive = DRIVE_AWD, c.awdFront = 0.4f;
        c.grip[0] = c.grip[1] = 1.3f, c.force[0] = c.force[1] = 1.3f;
        c.yaw = 0.85f, c.steerSpeed = 1.25f, c.brake = 1.5f, c.handbrake = 1.2f, c.roll = 1.2f, c.damper = 1.15f;
        break;
    case PRESET_CHAOS:
        c.torque = 3.0f, c.flywheel = 0.5f, c.redlineAdd = 3000, c.instantShift = true;
        c.drive = DRIVE_AWD, c.awdFront = 0.5f, c.noDrag = true;
        c.force[0] = 0.8f, c.force[1] = 0.65f, c.grip[0] = 0.85f, c.grip[1] = 0.65f;
        c.yaw = 0.65f, c.steerSpeed = 1.5f, c.brake = 1.75f, c.handbrake = 2.0f, c.roll = 0.75f, c.damper = 0.65f;
        break;
    case PRESET_DRIFT:
        c.torque = 1.3f, c.flywheel = 0.85f, c.redlineAdd = 500, c.drive = DRIVE_RWD;
        c.force[0] = 1.05f, c.force[1] = 0.72f, c.grip[0] = 1.05f, c.grip[1] = 0.78f;
        c.slip[1] = 1.15f, c.align[1] = 0.75f, c.traction[1] = 0.85f;
        c.yaw = 0.82f, c.steerSpeed = 1.2f, c.handbrake = 1.3f;
        break;
    case PRESET_TIGHT:  // against the "water tank" feel: anti-roll bars the PC loader drops, firmer and lower body
        c.antiRollOn = true, c.antiRoll[0] = 0.8f, c.antiRoll[1] = 0.7f;
        c.roll = 1.4f, c.damper = 1.5f, c.cog = 0.85f;
        c.yaw = 0.9f, c.steerSpeed = 1.15f, c.force[0] = c.force[1] = 1.1f;
        break;
    default: break;
    }
    c.ghost = cfg.ghost;  // not part of the driving presets
    cfg = c;
}

const char* PresetName(int p, bool de) {
    static const char* const kDe[] = {"Standard (car.ini)", "Ausgewogen", "Extrem", "Chaos", "Drift", "Straff (nicht schwammig)"};
    static const char* const kEn[] = {"Standard (car.ini)", "Balanced", "Extreme", "Chaos", "Drift", "Tight (not spongy)"};
    return p >= 0 && p < PRESET_COUNT ? (de ? kDe[p] : kEn[p]) : "?";
}

const char* TyreName(int t) {
    static char names[TYRE_TYPES][29];
    if (t < 0 || t >= TYRE_TYPES) return "car.ini";
    if (!names[t][0]) {
        if (!util::Read(kTyreTable + t * TYRE_TPL, names[t]) || !names[t][0]) strcpy_s(names[t], "?");
        names[t][28] = 0;
    }
    return names[t];
}

bool SetChassisFix(bool on) {
    static const uint8_t kOrigA[6] = {0xD9, 0x9B, 0x70, 0x02, 0x00, 0x00}, kOrigB[6] = {0xD9, 0x9B, 0x74, 0x02, 0x00, 0x00};
    uint8_t a[6], b[6];
    if (!util::Read(kFixA, a) || !util::Read(kFixB, b)) return false;
    uint8_t wantA = on ? 0x78 : 0x70, wantB = on ? 0x7C : 0x74;
    bool okA = (memcmp(a, kOrigA, 6) == 0 || (memcmp(a, kOrigA, 2) == 0 && a[2] == 0x78 && memcmp(a + 3, kOrigA + 3, 3) == 0));
    bool okB = (memcmp(b, kOrigB, 6) == 0 || (memcmp(b, kOrigB, 2) == 0 && b[2] == 0x7C && memcmp(b + 3, kOrigB + 3, 3) == 0));
    if (!okA || !okB) {
        util::Log("Physik: Fahrwerks-Fix - unerwartete Bytes bei %08X/%08X", (unsigned)kFixA, (unsigned)kFixB);
        return false;
    }
    if (!game::WriteCode(kFixA + 2, &wantA, 1) || !game::WriteCode(kFixB + 2, &wantB, 1)) return false;
    if (g_fix != on) util::Log("Physik: AntiDive/AntiSquat-Fix %s (gilt für Autos, die danach geladen werden)", on ? "an" : "aus");
    g_fix = on;
    return true;
}
bool ChassisFix() { return g_fix; }

Info CarInfo(uintptr_t car) {
    Info r;
    if (!car) return r;
    uint8_t spec[SPEC_LEN];
    if (g_s.car == car) memcpy(spec, g_s.spec, SPEC_LEN);
    else if (!util::SafeCopy(spec, (const void*)(car + SPEC), SPEC_LEN)) return r;
    auto I = [&](int off) { int v; memcpy(&v, spec + (off - SPEC), 4); return v; };
    auto Fl = [&](int off) { float v; memcpy(&v, spec + (off - SPEC), 4); return v; };
    r.redline = I(S_REDLINE), r.minRpm = I(S_MINRPM), r.forwardGears = I(S_GEARS) - 2, r.shiftDelay = I(S_SHIFTDELAY);
    for (int i = 0; i < 4; ++i) r.driven |= spec[S_DRIVEN + i - SPEC] ? 1 << i : 0;
    if (!r.driven) r.driven = 0xC;  // the loader drives the rear pair when no flag is set
    r.frontDrive = Fl(S_FRONTDRIVE), r.finalRear = Fl(S_FINALR), r.finalFront = Fl(S_FINALF);
    for (int i = 0; i < kTorqueN; ++i) {
        float t = Fl(S_TORQUE + 4 * i);
        if (t > r.peakTorque && i * 500 <= r.redline) r.peakTorque = t, r.peakRpm = i * 500;
    }
    r.brakeF = Fl(S_BRAKE + B_DIAM), r.brakeR = Fl(S_BRAKE + BRAKE_LEN + B_DIAM);
    r.absF = I(S_BRAKE + B_ABS), r.absR = I(S_BRAKE + BRAKE_LEN + B_ABS);
    r.antiDive = util::ReadOr<float>(car + S_ANTI, 0), r.antiSquat = util::ReadOr<float>(car + S_ANTI + 4, 0);
    r.antiRollF = util::ReadOr<float>(car + S_ANTI + 8, 0), r.antiRollR = util::ReadOr<float>(car + S_ANTI + 12, 0);
    r.rpm = (int)(util::ReadOr<float>(car + C_ENGINE_W, 0) * 9.549296f + 0.5f);
    r.gear = util::ReadOr<int>(car + C_GEAR, 1) - 1;
    r.valid = r.forwardGears >= 1 && r.forwardGears <= 6;
    return r;
}

}  // namespace phys
