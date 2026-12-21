// HP2Menu - menu pages, per-tick cheats, overlay and settings.
#pragma once
#include "d3d8min.h"

namespace features {

void Init(const char* iniPath);
void OnFrame(IDirect3DDevice8* dev);
void OnLostDevice();
void OnPreTick(int tick);
void OnPostTick(int tick);
void OnRaceInit();  // before the game builds the cars of a race

}  // namespace features
