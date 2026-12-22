#include "lightcheck.h"

#include <windows.h>

#include <cmath>
#include <cstdio>

#include "game.h"
#include "roadlight.h"
#include "screenshot.h"
#include "util.h"

namespace lightcheck {

bool withShot = false;
int view = 0;

namespace {

std::string g_folder, g_name, g_done;
int g_step = -1;  // the picture that is being drawn now
bool g_ok = true, g_have = false;

const char* const kNames[roadlight::CHECKS] = {"0_normal", "1_parts", "2_depth", "3_all", "4_flat", "5_dark", "6_ids"};

void WriteList() {
    std::string s = "HP2Menu light check " + g_name + "\r\n";
    char b[400];
    uintptr_t car = game::PlayerCar();
    float p[3], R[3], U[3], F[3];
    if (car && game::CarFrame(car, game::CAMFRAME_RIGID, p, R, U, F)) {
        sprintf_s(b, "car at %.2f %.2f %.2f right %.4f %.4f %.4f up %.4f %.4f %.4f fwd %.4f %.4f %.4f\r\n", p[0], p[1], p[2], R[0], R[1], R[2], U[0], U[1], U[2], F[0], F[1], F[2]);
        s += b;
    }
    float v[16];
    uintptr_t vp = util::ReadOr<uintptr_t>(0x722C08, 0);
    if (vp && util::Read(vp + 0x74, v)) {
        s += "view";
        for (float x : v) sprintf_s(b, " %.6f", x), s += b;
        s += "\r\n";
    }
    if (util::Read(0x8465B8, v)) {
        s += "projection";
        for (float x : v) sprintf_s(b, " %.6f", x), s += b;
        s += "\r\n";
    }
    s += roadlight::Records();
    FILE* f = nullptr;
    if (fopen_s(&f, (g_folder + "\\" + g_name + ".txt").c_str(), "wb") || !f) {
        g_ok = false;
        return;
    }
    g_ok = fwrite(s.data(), 1, s.size(), f) == s.size() && g_ok;
    fclose(f);
}

}  // namespace

void Init(const char* folder) { g_folder = folder; }

void Start() {
    if (g_step >= 0) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[64];
    sprintf_s(b, "Light_%04d%02d%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    g_name = b, g_ok = true, g_step = 0;
    CreateDirectoryA(g_folder.c_str(), nullptr);
    roadlight::SetCheck(roadlight::CHECK_OFF);
    roadlight::Record(true);
}

void OnPresent(IDirect3DDevice8* dev) {
    static int last = -1;
    if (g_step < 0) {
        if (last != view) last = view, roadlight::SetCheck(view);
        return;
    }
    g_ok = shot::SaveSmall(dev, g_folder + "\\" + g_name + "_" + kNames[g_step] + ".png") && g_ok;
    if (g_step == 0) roadlight::Record(false), WriteList();
    if (++g_step < roadlight::CHECKS) {
        roadlight::SetCheck(g_step);
        return;
    }
    g_step = -1, last = view;
    roadlight::SetCheck(view);
    g_done = g_name, g_have = true;
    util::Log("Licht-Prüfung: %s (%s)", g_name.c_str(), g_ok ? "ok" : "FEHLER");
}

bool TakeResult(std::string& name, bool& ok) {
    if (!g_have) return false;
    g_have = false, name = g_done, ok = g_ok;
    return true;
}

}  // namespace lightcheck
