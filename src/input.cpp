#include "input.h"

namespace {

// minimal XInput declarations (loaded at runtime, no SDK lib needed)
struct XPad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XState { DWORD packet; XPad pad; };
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, XState*);
enum : WORD {
    XB_UP = 0x0001, XB_DOWN = 0x0002, XB_LEFT = 0x0004, XB_RIGHT = 0x0008, XB_START = 0x0010, XB_BACK = 0x0020,
    XB_LS = 0x0040, XB_RS = 0x0080, XB_LB = 0x0100, XB_RB = 0x0200, XB_A = 0x1000, XB_B = 0x2000, XB_X = 0x4000, XB_Y = 0x8000
};

XInputGetStateFn g_xget = nullptr;
HWND g_hwnd = nullptr;
int g_toggleVk = VK_F8, g_boostVk = VK_LCONTROL, g_slowVk = 'Q', g_jumpVk = 'X', g_freecamVk = VK_F7, g_shotVk = VK_F12, g_apVk = VK_F6;
bool prevJump = false, prevFreecam = false, prevShot = false, prevAp = false;
volatile LONG g_wheel = 0;
PadState g_padState;

float Stick(SHORT v) {
    const float dz = 7849.0f;  // XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE
    float f = (float)v;
    if (f > dz) return (f - dz) / (32767.0f - dz);
    if (f < -dz) return (f + dz) / (32768.0f - dz);
    return 0.0f;
}

// repeat helper for one direction
struct Repeat {
    bool was = false;
    double next = 0;
    bool Step(bool held, double now) {
        if (!held) { was = false; return false; }
        if (!was) { was = true; startT = now; next = now + 0.32; return true; }
        if (now >= next) {
            double heldFor = now - startT;
            next = now + (heldFor > 1.5 ? 0.025 : 0.065);
            return true;
        }
        return false;
    }
    double startT = 0;
};

Repeat rUp, rDown, rLeft, rRight;
bool prevAccept = false, prevBack = false, prevToggle = false;
WORD prevPad = 0;
double padRetry = 0;
bool padOk = false;

bool Key(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool Foreground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (g_hwnd) return fg == g_hwnd || GetAncestor(fg, GA_ROOTOWNER) == g_hwnd;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

}  // namespace

namespace input {

void Init() {
    const char* dlls[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
    for (const char* d : dlls) {
        HMODULE m = LoadLibraryA(d);
        if (m) {
            g_xget = (XInputGetStateFn)GetProcAddress(m, "XInputGetState");
            if (g_xget) { util::Log("XInput: %s", d); break; }
        }
    }
    if (!g_xget) util::Log("XInput nicht verfuegbar - nur Tastatur");
}

void SetGameWindow(HWND hwnd) { g_hwnd = hwnd; }
void SetFreecamKey(int vk) { g_freecamVk = vk; }
void SetScreenshotKey(int vk) { g_shotVk = vk; }
void SetAutopilotKey(int vk) { g_apVk = vk; }
void AddWheel(int delta) { InterlockedExchangeAdd(&g_wheel, delta); }
int TakeWheel() {
    static int rest = 0;
    rest += (int)InterlockedExchange(&g_wheel, 0);
    int n = rest / 120;
    rest -= n * 120;
    return n;
}
PadState Pad() { return g_padState; }
bool KeyHeld(int vk) { return vk && Foreground() && Key(vk); }
HWND GameWindow() { return g_hwnd; }

void SetBindings(int toggleVk, int boostVk, int slowVk, int jumpVk) {
    g_toggleVk = toggleVk;
    g_boostVk = boostVk;
    g_slowVk = slowVk;
    g_jumpVk = jumpVk;
}

MenuInput Poll(bool menuOpen, double now) {
    static bool inited = false;
    if (!inited) {  // XInput is loaded here, not in DllMain (loader lock)
        inited = true;
        Init();
    }
    MenuInput in;
    g_padState = PadState();
    if (!Foreground()) {
        prevAccept = prevBack = prevToggle = prevJump = prevFreecam = prevShot = prevAp = false;
        InterlockedExchange(&g_wheel, 0);
        prevPad = 0;
        rUp = rDown = rLeft = rRight = Repeat();
        return in;
    }

    // --- pad (re-probe a missing pad only twice per second) ---
    WORD pad = 0;
    if (g_xget && (padOk || now >= padRetry)) {
        XState st = {};
        padOk = g_xget(0, &st) == 0;
        if (padOk) {
            pad = st.pad.buttons;
            g_padState.ok = true;
            g_padState.buttons = st.pad.buttons;
            g_padState.lx = Stick(st.pad.lx);
            g_padState.ly = Stick(st.pad.ly);
            g_padState.rx = Stick(st.pad.rx);
            g_padState.ry = Stick(st.pad.ry);
            g_padState.lt = st.pad.lt > 30 ? (st.pad.lt - 30) / 225.0f : 0.0f;
            g_padState.rt = st.pad.rt > 30 ? (st.pad.rt - 30) / 225.0f : 0.0f;
            g_padState.rawLx = st.pad.lx;
            g_padState.rawLy = st.pad.ly;
            g_padState.rawRx = st.pad.rx;
            g_padState.rawRy = st.pad.ry;
            g_padState.rawLt = st.pad.lt;
            g_padState.rawRt = st.pad.rt;
            const SHORT dz = 16000;
            if (st.pad.ly > dz) pad |= XB_UP;
            if (st.pad.ly < -dz) pad |= XB_DOWN;
            if (st.pad.lx < -dz) pad |= XB_LEFT;
            if (st.pad.lx > dz) pad |= XB_RIGHT;
            if (st.pad.lt > 100 || st.pad.rt > 100) in.fast = true;
        } else {
            padRetry = now + 0.5;
        }
    }
    in.padConnected = padOk;
    WORD padDown = pad & ~prevPad;
    // RB combos only react to the real D-pad, not to the stick (RB + stick is fast flying in the freecam)
    static WORD prevRaw = 0;
    WORD raw = padOk ? g_padState.buttons : 0;
    WORD rawDown = raw & ~prevRaw;
    prevRaw = raw;

    // --- toggle: keyboard key, or pad RB + D-pad left (Menyoo style) ---
    bool toggleKey = Key(g_toggleVk);
    in.toggle = (toggleKey && !prevToggle) || ((raw & XB_RB) && (rawDown & XB_LEFT));
    prevToggle = toggleKey;
    bool fcKey = g_freecamVk && Key(g_freecamVk);
    in.freecamPressed = (fcKey && !prevFreecam) || ((raw & XB_RB) && (rawDown & XB_RIGHT));
    prevFreecam = fcKey;
    bool shotKey = g_shotVk && Key(g_shotVk);
    in.screenshotPressed = (shotKey && !prevShot) || ((raw & XB_RB) && (rawDown & XB_DOWN));
    prevShot = shotKey;
    bool apKey = g_apVk && Key(g_apVk);
    in.autopilotPressed = (apKey && !prevAp) || ((raw & XB_RB) && (rawDown & XB_UP));
    prevAp = apKey;

    in.boostHeld = g_boostVk && Key(g_boostVk);
    in.slowHeld = g_slowVk && Key(g_slowVk);
    bool jump = g_jumpVk && Key(g_jumpVk);
    in.jumpPressed = jump && !prevJump;
    prevJump = jump;

    if (menuOpen) {
        bool kUp = Key(VK_UP) || Key(VK_NUMPAD8), kDown = Key(VK_DOWN) || Key(VK_NUMPAD2);
        bool kLeft = Key(VK_LEFT) || Key(VK_NUMPAD4), kRight = Key(VK_RIGHT) || Key(VK_NUMPAD6);
        bool padNav = !(pad & XB_RB);  // RB is the toggle modifier
        in.up = rUp.Step(kUp || (padNav && (pad & XB_UP)), now);
        in.down = rDown.Step(kDown || (padNav && (pad & XB_DOWN)), now);
        in.left = rLeft.Step(kLeft || (padNav && (pad & XB_LEFT)), now);
        in.right = rRight.Step(kRight || (padNav && (pad & XB_RIGHT)), now);
        bool acc = Key(VK_RETURN) || Key(VK_NUMPAD5);
        bool bck = Key(VK_BACK) || Key(VK_NUMPAD0);
        in.accept = (acc && !prevAccept) || (padDown & XB_A);
        in.back = (bck && !prevBack) || (padDown & XB_B);
        prevAccept = acc;
        prevBack = bck;
        if (Key(VK_SHIFT)) in.fast = true;
    } else {
        prevAccept = Key(VK_RETURN) || Key(VK_NUMPAD5);
        prevBack = Key(VK_BACK) || Key(VK_NUMPAD0);
        rUp = rDown = rLeft = rRight = Repeat();
    }
    prevPad = pad;
    return in;
}

}  // namespace input
