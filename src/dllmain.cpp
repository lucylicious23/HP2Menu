// HP2Menu - in-game mod menu for Need for Speed: Hot Pursuit 2 (PC).
// Loaded as scripts\HP2Menu.asi by the Ultimate ASI Loader (d3d8.dll in the game folder).
#include "features.h"
#include "game.h"
#include "hooks.h"
#include "util.h"
#include "version.h"
#include <cstdio>
#include <cstring>

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);

    char base[MAX_PATH];
    GetModuleFileNameA(module, base, MAX_PATH);
    char* dot = strrchr(base, '.');
    if (dot) *dot = 0;
    char logPath[MAX_PATH], iniPath[MAX_PATH];
    sprintf_s(logPath, "%s.log", base);
    sprintf_s(iniPath, "%s.ini", base);

    util::LogInit(logPath);
    util::Log("HP2Menu v" HP2MENU_VERSION " geladen (%s)", base);
    game::CheckExe();
    features::Init(iniPath);

    hooks::Callbacks cb = {};
    cb.onFrame = features::OnFrame;
    cb.onLostDevice = features::OnLostDevice;
    cb.onPreTick = features::OnPreTick;
    cb.onPostTick = features::OnPostTick;
    cb.onRaceInit = features::OnRaceInit;
    hooks::Install(cb);
    return TRUE;
}
