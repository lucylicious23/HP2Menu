#include "pad.h"
#include "game.h"
#include "hooks.h"
#include "input.h"
#include <cmath>
#include <cstring>

namespace pad {

Config cfg;

namespace {

// ------------------------------------------------------------------------------------------------ driving
// The game builds one 8-byte command per human player and tick (InputManager::BuildCommand 0x52E150), records it for
// the replay and decodes it into input events (DecodeDrivingCommand 0x52EB20 -> VehicleInput listener 0x52D1B0,
// PlayerCop::ProcessTacticInput 0x4C1E00). We add the pad right after BuildCommand, before the recording.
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

enum : uint32_t {
    CMD_HANDBRAKE = 0x2,      // event 4 -> car+0x631 (held)
    CMD_CAMERA = 0x4,         // event 3 -> CameraDirector::CycleDrivingCamera (one-shot)
    CMD_SHIFTUP = 0x8,        // event 6 -> Car::RequestGearUp, manual gearbox only (one-shot)
    CMD_SHIFTDOWN = 0x10,     // event 7 -> Car::RequestGearDown (one-shot)
    CMD_RESET = 0x20,         // event 5 -> Car::Reset onto the road (one-shot)
    CMD_LOOKBACK = 0x40,      // event 8 -> director+0xA4 (held)
    CMD_LOOKLEFT = 0x80,      // event 9 (held; the game swaps left/right on mirrored tracks)
    CMD_LOOKRIGHT = 0x100,    // event 10 (held)
    CMD_HORN = 0x200,         // event 11 -> car+0x629; as a cop it also picks the pursuit target (held)
    CMD_BACKUP = 0x400,       // PlayerCop: RequestBackup (one-shot)
    CMD_ROADBLOCK = 0x800,    // PlayerCop: RequestRoadblock (one-shot)
    CMD_COPTER = 0x1000,      // PlayerCop: RequestHelicopter (one-shot)
    CMD_GAS_DIGITAL = 0x2000, // the value came from a key (car ramps it)
    CMD_BRAKE_DIGITAL = 0x4000,
    CMD_STEER_DIGITAL = 0x8000,
};
constexpr uintptr_t kThrottleIdleSince = 0x839D1C, kThrottleLastTick = 0x839D18;  // kept by BuildCommand

volatile bool g_driveOk = false;
volatile bool g_driveActive = false;
WORD g_suppress = 0;          // buttons held when driving started (e.g. A from the pause menu) until released
uint32_t g_prevOneShot = 0;
DWORD g_xSince = 0;
bool g_resetSent = false;
int g_lastDriveTick = -1;

int Trigger(BYTE raw) {
    float t = raw / 255.0f;
    float dz = cfg.triggerDz;
    if (t <= dz) return 0;
    t = (t - dz) / (1.0f - dz);
    int v = (int)lrintf(t * 255.0f);
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

int Steer(SHORT raw) {
    float x = raw / 32767.0f;
    if (x > 1.0f) x = 1.0f;
    if (x < -1.0f) x = -1.0f;
    float mag = fabsf(x), dz = cfg.deadzone;
    if (mag <= dz) return 0;
    float s = (mag - dz) / (1.0f - dz);
    s = powf(s, cfg.curve);
    int v = (int)lrintf(s * 127.0f);
    if (v > 127) v = 127;
    return x < 0 ? -v : v;
}

// ------------------------------------------------------------------------------------------------ menus
// The game's GUI (EAGL-style GWidget tree) only reads keys. The focus is a widget handle at 0x84BC0C, resolved by
// 0x5BCAA0 (thiscall on the handle manager 0x84BC08). Key events go to the focused widget's vf32 and bubble up.
// Every widget names the arrows that leave it (GWidget.mTabKeys at +0x104: 1 Tab, 2 left, 4 right, 8 up, 0x10 down).
constexpr uintptr_t kFocusHandle = 0x84BC0C, kHandleMgr = 0x84BC08;
constexpr uintptr_t kResolve = 0x5BCAA0;    // GWidget* __thiscall (manager) Resolve(handle) ret 4
constexpr uintptr_t kSendEvent = 0x5925F0;  // int __thiscall GWidget::SendEvent(event, a, b) ret 0xC
constexpr uintptr_t kFindChild = 0x58F4E0;  // GWidget* __thiscall GWidget::FindChild(name) ret 4
constexpr int W_PARENT = 0x38, W_STYLE = 0x3C, W_NAME = 0x4C, W_NAMEID = 0x50;
constexpr uint32_t GS_DISABLED = 0x1, GS_HIDDEN = 0x2;
constexpr int EV_KEYDOWN = 6;

// widget classes (vtables from the ctors)
constexpr uintptr_t VT_COLORWHEEL = 0x65E5D8, VT_IMGWHEEL = 0x65FB70;  // value on up/down, leave with left/right
constexpr uintptr_t VT_HPIMGLIST = 0x65F488, VT_GIMAGELIST = 0x66A7F8, VT_TOGGLE = 0x661290, VT_TYPESPIN = 0x661878,
                    VT_SLIDER = 0x65E518;  // pickers: Enter does nothing on them

enum { DIK_ESCAPE = 0x01, DIK_TAB = 0x0F, DIK_RETURN = 0x1C, DIK_LSHIFT = 0x2A, DIK_UP = 0xC8, DIK_LEFT = 0xCB,
       DIK_RIGHT = 0xCD, DIK_DOWN = 0xD0 };

typedef uintptr_t(__fastcall* ResolveFn)(uintptr_t mgr, int, uintptr_t handle);
typedef int(__fastcall* SendEventFn)(uintptr_t w, int, int evt, int a, int b);
typedef uintptr_t(__fastcall* FindFn)(uintptr_t w, int, const char* name);

const char* const kBackNames[] = {"Back", "<BACK>", "<CANCEL>", "Cancel", "CANC", "CNC", nullptr};
const char* const kNextNames[] = {"Next", "<NEXT>", "CONTINUE", "<CONTINUE>", "Accept", "ACC", "OK", "<OK>", nullptr};

uintptr_t Focused() {
    __try {
        uintptr_t h = util::ReadOr<uintptr_t>(kFocusHandle, 0), mgr = util::ReadOr<uintptr_t>(kHandleMgr, 0);
        if (!h || !mgr) return 0;
        return ((ResolveFn)kResolve)(mgr, 0, h);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

uintptr_t Vt(uintptr_t w) { return w ? util::ReadOr<uintptr_t>(w, 0) : 0; }
uintptr_t Parent(uintptr_t w) { return w ? util::ReadOr<uintptr_t>(w + W_PARENT, 0) : 0; }
uint32_t Style(uintptr_t w) { return util::ReadOr<uint32_t>(w + W_STYLE, GS_HIDDEN); }

bool IsWheel(uintptr_t w) {
    uintptr_t vt = Vt(w);
    return vt == VT_COLORWHEEL || vt == VT_IMGWHEEL;
}
bool IsPicker(uintptr_t w) {
    uintptr_t vt = Vt(w);
    return vt == VT_COLORWHEEL || vt == VT_IMGWHEEL || vt == VT_HPIMGLIST || vt == VT_GIMAGELIST || vt == VT_TOGGLE ||
           vt == VT_TYPESPIN || vt == VT_SLIDER;
}

const char* Name(uintptr_t w) {
    if (!w || util::ReadOr<uintptr_t>(w + W_NAMEID, 1) != 0) return "?";
    const char* n = (const char*)util::ReadOr<uintptr_t>(w + W_NAME, 0);
    return n && !IsBadReadPtr(n, 1) ? n : "?";
}

bool Usable(uintptr_t w) {
    if (!w || (Style(w) & GS_DISABLED)) return false;
    int depth = 0;
    for (uintptr_t x = w; x && depth < 40; x = Parent(x), ++depth)
        if (Style(x) & GS_HIDDEN) return false;
    return true;
}

uintptr_t FindNear(uintptr_t from, const char* const* names, const char** hit) {
    __try {
        int depth = 0;
        for (uintptr_t a = Parent(from); a && depth < 40; a = Parent(a), ++depth)
            for (int i = 0; names[i]; ++i) {
                uintptr_t w = ((FindFn)kFindChild)(a, 0, names[i]);
                if (w && Usable(w)) {
                    *hit = names[i];
                    return w;
                }
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0;
}

// press Enter on that button, exactly what the keyboard does on a focused button (GButton vf32 0x5A4AB0 -> click)
bool Press(uintptr_t w) {
    __try {
        ((SendEventFn)kSendEvent)(w, 0, EV_KEYDOWN, DIK_RETURN, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ClickNamed(const char* const* names, const char* what) {
    uintptr_t f = Focused();
    if (!f) return false;
    const char* hit = nullptr;
    uintptr_t w = FindNear(f, names, &hit);
    if (!w || !Press(w)) return false;
    static char last[64] = "";
    char now[64];
    sprintf_s(now, "%s:%s", what, hit);
    if (strcmp(now, last) != 0) {
        strcpy_s(last, now);
        util::Log("Pad: %s -> Knopf \"%s\" gedrückt", what, hit);
    }
    return true;
}

// key taps: 2 frames down, 1 frame up, so the game's own key repeat never kicks in and each tap is one step
struct Tap { uint8_t key; bool shift; };
Tap g_queue[6];
int g_qn = 0;
Tap g_cur = {};
int g_curFrames = 0;

void PushTap(uint8_t key, bool shift = false) {
    if (g_qn < 6) g_queue[g_qn++] = {key, shift};
}

struct Repeat {
    bool was = false;
    double next = 0, start = 0;
    bool Step(bool held, double now) {
        if (!held) { was = false; return false; }
        if (!was) { was = true; start = now; next = now + 0.38; return true; }
        if (now >= next) { next = now + (now - start > 1.6 ? 0.07 : 0.13); return true; }
        return false;
    }
};
Repeat g_rep[4];  // up, down, left, right
WORD g_prevMenuButtons = 0;
const char* g_ctx = "";

void Direction(int dir) {  // 0 up, 1 down, 2 left, 3 right
    uintptr_t f = Focused();
    if (f && IsWheel(f)) {
        // colour wheel (car select) and track direction wheel change their value with up/down and are left with
        // left/right (or Tab). On a pad up/down should move between rows, so swap: up/down leave, left/right pick.
        switch (dir) {
            case 0: PushTap(DIK_TAB, true); return;
            case 1: PushTap(DIK_TAB); return;
            case 2: PushTap(DIK_UP); return;
            case 3: PushTap(DIK_DOWN); return;
        }
    }
    static const uint8_t keys[4] = {DIK_UP, DIK_DOWN, DIK_LEFT, DIK_RIGHT};
    PushTap(keys[dir]);
}

void MenuFrame(bool inRace, bool driving, double now, const PadState& p, uint8_t* k) {
    WORD b = p.buttons;
    WORD down = b & ~g_prevMenuButtons;
    g_prevMenuButtons = b;
    if (driving) {
        // the game owns the pad in the race; Start pauses (the game has no pad binding for that)
        for (Repeat& r : g_rep) r = Repeat();
        if (down & PAD_START) PushTap(DIK_ESCAPE);
        g_ctx = "race";
    } else {
        g_ctx = inRace ? "pause" : "menu";
        bool dirs[4] = {(b & PAD_UP) || p.ly > 0.6f, (b & PAD_DOWN) || p.ly < -0.6f, (b & PAD_LEFT) || p.lx < -0.6f,
                        (b & PAD_RIGHT) || p.lx > 0.6f};
        for (int i = 0; i < 4; ++i)
            if (g_rep[i].Step(dirs[i], now)) Direction(i);
        if (down & PAD_A) {
            // A = confirm. On a picker (car list, colour, track, toggles) Enter does nothing, so A presses "Next".
            uintptr_t f = Focused();
            if (!(f && IsPicker(f) && ClickNamed(kNextNames, "A"))) PushTap(DIK_RETURN);
        }
        if (down & PAD_B) {
            if (!ClickNamed(kBackNames, "B")) PushTap(DIK_ESCAPE);
        }
        if (down & PAD_START) {
            if (inRace) PushTap(DIK_ESCAPE);  // pause menu: resume
            else if (!ClickNamed(kNextNames, "Start")) PushTap(DIK_RETURN);
        }
    }
    // play the tap queue
    if (g_curFrames <= 0 && g_qn > 0) {
        g_cur = g_queue[0];
        memmove(g_queue, g_queue + 1, sizeof(Tap) * (g_qn - 1));
        --g_qn;
        g_curFrames = 3;
    }
    if (g_curFrames > 0) {
        if (g_curFrames > 1) {
            k[g_cur.key] = 1;
            if (g_cur.shift) k[DIK_LSHIFT] = 1;
        }
        --g_curFrames;
    }
}

}  // namespace

void ApplyDriving(int device, void* cmdPtr) {
    if (device != 0) return;  // split screen: player 2 keeps the game's own devices
    if (!g_driveOk || !cmdPtr) {
        g_driveActive = false;
        return;
    }
    PadState p = input::Pad();
    if (!p.ok) {
        g_driveActive = false;
        return;
    }
    g_driveActive = true;
    DriveCommand* c = (DriveCommand*)cmdPtr;
    WORD b = p.buttons & ~g_suppress;
    bool mirror = game::MirroredView();

    int s = Steer(p.rawLx);
    if (s) {
        c->steer = (int8_t)(mirror ? -s : s);  // BuildCommand negates on mirrored tracks too
        c->buttons &= ~CMD_STEER_DIGITAL;
    }
    int gas = Trigger(p.rawRt), brake = Trigger(p.rawLt);
    if (gas > c->throttle) {
        c->throttle = (uint8_t)gas;
        c->buttons &= ~CMD_GAS_DIGITAL;
    }
    if (brake > c->brake) {
        c->brake = (uint8_t)brake;
        c->buttons &= ~CMD_BRAKE_DIGITAL;
    }
    int tick = util::ReadOr<int>(game::kSimTick, 0);
    if (gas) {
        util::Write<int>(kThrottleIdleSince, 0);
        util::Write<int>(kThrottleLastTick, tick);
    }

    uint32_t held = 0, oneShot = 0, edge = 0;
    if (b & PAD_A) held |= CMD_HANDBRAKE;
    if ((b & PAD_B) || p.ry < -0.6f) held |= CMD_LOOKBACK;
    if (p.rx < -0.6f) held |= mirror ? CMD_LOOKRIGHT : CMD_LOOKLEFT;
    if (p.rx > 0.6f) held |= mirror ? CMD_LOOKLEFT : CMD_LOOKRIGHT;
    if (b & PAD_LS) held |= CMD_HORN;
    if (b & PAD_Y) oneShot |= CMD_CAMERA;
    if (b & PAD_RB) oneShot |= CMD_SHIFTUP;
    if (b & PAD_LB) oneShot |= CMD_SHIFTDOWN;
    if (!(b & PAD_RB)) {  // RB + D-pad are HP2Menu's own combos
        if (b & PAD_UP) oneShot |= CMD_COPTER;
        if (b & PAD_LEFT) oneShot |= CMD_ROADBLOCK;
        if (b & PAD_RIGHT) oneShot |= CMD_BACKUP;
    }
    edge = oneShot & ~g_prevOneShot;
    g_prevOneShot = oneShot;
    // X = back onto the road, held for 0.4 s so a slip of the thumb does not reset the car
    if (b & PAD_X) {
        DWORD t = GetTickCount();
        if (!g_xSince) g_xSince = t ? t : 1;
        else if (!g_resetSent && t - g_xSince >= 400) {
            edge |= CMD_RESET;
            g_resetSent = true;
        }
    } else {
        g_xSince = 0;
        g_resetSent = false;
    }
    uint32_t add = held | edge;
    c->buttons |= add;
    if (add || s || gas || brake) g_lastDriveTick = tick;
    static uint32_t logged = 0;
    if (uint32_t fresh = add & ~logged) {
        logged |= fresh;
        util::Log("Pad fährt: Befehlsbit %04X zum ersten Mal ausgelöst", (unsigned)fresh);
    }
}

void Frame(bool overlayOpen, bool freecam, bool autopilot, bool inRace, bool driving, double now) {
    PadState p = input::Pad();
    bool drive = cfg.drive && p.ok && driving && !overlayOpen && !freecam && !autopilot;
    if (drive && !g_driveOk) {
        g_suppress = p.buttons;  // e.g. A that just confirmed "Resume" must not pull the handbrake
        g_prevOneShot = 0xFFFFFFFF;
    }
    g_suppress &= p.buttons;
    g_driveOk = drive;
    static bool loggedDrive = false;
    if (drive && !loggedDrive) {
        loggedDrive = true;
        util::Log("Pad fährt (XInput 1): RT Gas, LT Bremse, linker Stick Lenkung, A Handbremse, B Rückblick, Y Kamera, "
                  "LB/RB Gang, X halten Reset, L3 Hupe, Steuerkreuz Polizei-Rufe");
    }
    hooks::SetMuteJoystickButtons(cfg.drive && cfg.muteGamePad && p.ok);

    uint8_t k[256] = {};
    // Start pauses the race as part of driving, even with the menu support switched off
    bool menus = (cfg.menus || (driving && cfg.drive)) && p.ok && !overlayOpen && !freecam && !(p.buttons & PAD_RB);
    if (menus) {
        MenuFrame(inRace, driving, now, p, k);
    } else {
        g_ctx = "";
        g_qn = 0;
        g_curFrames = 0;
        g_prevMenuButtons = p.ok ? p.buttons : 0;  // a button held while the overlay closes does not fire
        for (Repeat& r : g_rep) r = Repeat();
    }
    static const char* logged = "";
    bool any = false;
    for (int i = 0; i < 256 && !any; ++i) any = k[i] != 0;
    if (any && strcmp(logged, g_ctx) != 0) {
        logged = g_ctx;
        util::Log("Pad -> Spielmenue-Tasten aktiv (Kontext %s)", g_ctx);
    }
    hooks::SetInjectedKeys(k);
}

const char* MenuContext() { return g_ctx; }
bool DrivingActive() { return g_driveActive && g_driveOk; }
int LastDriveTick() { return g_lastDriveTick; }

}  // namespace pad
