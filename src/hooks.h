// HP2Menu - hooks into the game: D3D8 Present/Reset, DirectInput reads, window messages, Sim::Step.
#pragma once
#include "util.h"
#include "d3d8min.h"

namespace hooks {

struct Callbacks {
    void (*onFrame)(IDirect3DDevice8* dev);  // inside Present, before the frame is shown
    void (*onLostDevice)();                  // before IDirect3DDevice8::Reset
    void (*onPreTick)(int tick);             // sim thread, before Sim::Step
    void (*onPostTick)(int tick);            // sim thread, after Sim::Step
    void (*onRaceInit)();                    // right before AISystem::InitializeRace builds the cars
};

bool Install(const Callbacks& cb);  // called from DllMain
void SetBlockGameInput(bool block);  // swallow keyboard/joystick/window key input while the menu is open
void PollDeviceHooks();              // (re)hook DirectInput devices; call once per frame
// keys the pad holds for the game's own menus: 256 DirectInput scan codes, non-zero = held. They are OR-ed into the
// keyboard state the game reads with GetDeviceState (front-end pump 0x45F670 -> GUI key state 0x5A0FD0).
void SetInjectedKeys(const uint8_t keys[256]);
// release the buttons and POV hats of the game's own DirectInput joysticks (the axes stay). Used while HP2Menu drives
// with the XInput pad, so the game's default pad mapping (button 0 = brake, button 1 = gas) cannot fire twice.
void SetMuteJoystickButtons(bool mute);

}  // namespace hooks
