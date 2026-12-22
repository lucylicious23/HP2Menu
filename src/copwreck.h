#pragma once
// Cops that can be put out of action, as in the PlayStation 2 version. The PC version has no such rule, but it has
// everything around it: the damage meter of the "Be the Cop" suspects (Perp::OnCollision 0x4C0270), the engine smoke
// of a badly hit car, a stopping mode, the clean-up of parked cops (AICop::UpdateWaitingControls 0x4A9680) and the
// recordings of the police radio. Notes: ROADMAP 3.4.
#include <cstdint>

namespace copwreck {

extern bool on;     // [Police] WreckCops
extern int tough;   // [Police] WreckCopsTough: 0 little, 1 normal, 2 a lot
extern bool radio;  // [Police] WreckCopsRadio: the matching radio lines

bool Install();             // two entries of the AICop function table and one radio call
void OnPostTick();          // simulation thread, after each step
bool Wreck(uintptr_t car);  // from the menu: works without the switch; false = not a cop on duty
bool IsWreck(uintptr_t car);
int Damage(uintptr_t car);  // 0..100 %, -1 = not a cop
int Wrecked();              // so far in this race

// one message for the screen: how many cops are left in the pursuit (0 = it is over)
bool TakeNews(int& left);

}  // namespace copwreck
