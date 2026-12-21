// HP2Menu - menu input: keyboard (GetAsyncKeyState, the game's keyboard is non-exclusive) + XInput pad.
#pragma once
#include "util.h"

struct MenuInput {
    bool toggle = false;                       // open/close
    bool up = false, down = false, left = false, right = false;  // with key repeat
    bool accept = false, back = false;
    bool fast = false;                         // Shift / pad trigger held: bigger value steps
    bool boostHeld = false;                    // boost hotkey held (works while menu is closed)
    bool slowHeld = false;                     // bullet-time hotkey held
    bool jumpPressed = false;                  // jump hotkey went down this frame
    bool freecamPressed = false;               // freecam hotkey (or pad RB + D-pad right) went down this frame
    bool screenshotPressed = false;            // screenshot hotkey (or pad RB + D-pad down) went down this frame
    bool autopilotPressed = false;             // autopilot hotkey (or pad RB + D-pad up) went down this frame
    bool padConnected = false;
};

// raw pad state of the last Poll, sticks with dead zone in -1..1, triggers 0..1
struct PadState {
    bool ok = false;
    WORD buttons = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
    SHORT rawLx = 0, rawLy = 0, rawRx = 0, rawRy = 0;  // unfiltered sticks (driving uses its own dead zone)
    BYTE rawLt = 0, rawRt = 0;                          // unfiltered triggers 0..255
};
enum : WORD {
    PAD_UP = 0x0001, PAD_DOWN = 0x0002, PAD_LEFT = 0x0004, PAD_RIGHT = 0x0008, PAD_START = 0x0010, PAD_BACK = 0x0020,
    PAD_LS = 0x0040, PAD_RS = 0x0080, PAD_LB = 0x0100, PAD_RB = 0x0200, PAD_A = 0x1000, PAD_B = 0x2000, PAD_X = 0x4000, PAD_Y = 0x8000
};

namespace input {

void Init();
void SetGameWindow(HWND hwnd);
HWND GameWindow();
void SetBindings(int toggleVk, int boostVk, int slowVk, int jumpVk);
MenuInput Poll(bool menuOpen, double now);  // call once per frame
void SetFreecamKey(int vk);
void SetScreenshotKey(int vk);
void SetAutopilotKey(int vk);
void AddWheel(int delta);   // WM_MOUSEWHEEL from the game window (120 per notch)
int TakeWheel();            // notches since the last call (+ = away from you)
PadState Pad();                             // from the last Poll (empty while the game is in the background)
bool KeyHeld(int vk);                       // GetAsyncKeyState, false while the game is in the background

}  // namespace input
