#include "world.h"
#include <mutex>
#include "game.h"
#include "util.h"
#include "autopilot.h"
#include "replay.h"
#include "bakedlight.h"
#include "roadlight.h"
#include "snowcover.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace world {

FogCfg fog;
LightCfg light;
VisCfg vis;
FxCfg fx;
TrafficCfg traffic;
TrackLightCfg trackLight;
LampCfg lamps;
DayCfg day;
StormCfg storm;
RainCfg rain;
SnowCfg snow;
float shadowMinSun = 15.0f;

namespace {

// what fog and light get this frame: the user's settings, then time of day, storm and lightning on top (render thread)
struct Eff {
    bool fogOn = false, fogEnabled = true;
    float r = 128, g = 128, b = 128, density = 0.3f, sky = 0.1f;
    bool lightOn = false;
    float amb[3] = {1, 1, 1}, sun[3] = {1, 1, 1};  // multipliers on the level's ambient and sun colour
    float az = 0.0f, el = 45.0f;
    float track[3] = {1, 1, 1}, noSun = 0.0f;      // on the baked light of the track; noSun 0..1
};
Eff g_eff;

// ---- addresses (world_render_report.md, original bytes checked against the exe) ----
constexpr uintptr_t kFogApply   = 0x436640;  // FogSystem::Apply(sky, enabled) thiscall ret 8; entry 55 8B EC 8A 45 0C
constexpr uintptr_t kGlowSet    = 0x431090;  // GlowController::SetGroup(group, enabled) thiscall ret 8
constexpr uintptr_t kHeadCall   = 0x42C08A;  // call in 0x42C040: SetGroup(2 headlights, 0) - the game always passes "off"
constexpr uintptr_t kCopCall    = 0x42C0D1;  // call in 0x42C040: SetGroup(1 cop lights, car+0x62B != 0)
constexpr uintptr_t kVisCall    = 0x42B988;  // call in 0x42B940: VehicleModel::IsVisible(director) thiscall ret 4
constexpr uintptr_t kVisFn      = 0x42BA50;
constexpr uintptr_t kNoParticles = 0x83A660; // int, the -noparticles switch (world effects, 0x4A3C00)

constexpr int G_WORLDLIGHT = 0x38, G_LOD = 0x8C, G_FOG = 0x80;
constexpr int FOG_ARGB = 0x44, FOG_DENSITY = 0x5C, FOG_SKY = 0x60, FOG_QUALITY = 0x71;
constexpr int MODEL_CAR = 0xF88, MODEL_GLOW = 0x50, GLOW_GROUPS = 0x48, GLOW_STRIDE = 0xA8, GROUP_COUNT = 0x14;

typedef void(__fastcall* FogApplyFn)(uintptr_t f, int edx, int sky, int enabled);
typedef void(__fastcall* GlowSetFn)(uintptr_t h, int edx, int group, int enabled);
typedef bool(__fastcall* VisibleFn)(uintptr_t model, int edx, uintptr_t director);

uint8_t* g_fogTramp = nullptr;
unsigned g_installed = 0;
volatile uintptr_t g_fogObj = 0, g_player = 0;

float Clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
int Clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---- fog: the override goes in right before the game pushes the values to EAGL and comes out right after ----
void __fastcall FogApplyHook(uintptr_t f, int, int sky, int enabled) {
    FogApplyFn orig = (FogApplyFn)g_fogTramp;
    if (!g_eff.fogOn || f != g_fogObj) {
        orig(f, 0, sky, enabled);
        return;
    }
    int saveC[4];
    memcpy(saveC, (void*)(f + FOG_ARGB), sizeof(saveC));
    float saveD = *(float*)(f + FOG_DENSITY), saveS = *(float*)(f + FOG_SKY);
    uint8_t saveQ = *(uint8_t*)(f + FOG_QUALITY);
    int c[4] = {255, Clampi((int)(g_eff.r + 0.5f), 0, 255), Clampi((int)(g_eff.g + 0.5f), 0, 255), Clampi((int)(g_eff.b + 0.5f), 0, 255)};
    memcpy((void*)(f + FOG_ARGB), c, sizeof(c));
    *(float*)(f + FOG_DENSITY) = Clampf(g_eff.density, 0.0f, 100.0f);
    *(float*)(f + FOG_SKY) = Clampf(g_eff.sky, 0.0f, 5.0f);
    *(uint8_t*)(f + FOG_QUALITY) = 1;
    orig(f, 0, sky, (enabled && g_eff.fogEnabled) ? 1 : 0);
    memcpy((void*)(f + FOG_ARGB), saveC, sizeof(saveC));
    *(float*)(f + FOG_DENSITY) = saveD;
    *(float*)(f + FOG_SKY) = saveS;
    *(uint8_t*)(f + FOG_QUALITY) = saveQ;
}

// ---- glows: replace the "enabled" argument of the game's own per-frame switch ----
bool GroupUsable(uintptr_t h, int group) {
    uintptr_t g = h + GLOW_GROUPS + group * GLOW_STRIDE;
    return util::ReadOr<uint8_t>(g, 0) != 0 && util::ReadOr<int>(g + GROUP_COUNT, 0) > 0;
}

// The game loads a glow group from vehicle.ini ([headlights]); 8 more models carry the bones LIGHT_HEAD_LEFT1/RIGHT1
// (global bone ids 22/23, table 0x692C20) but their ini says glow_num=0. Filling the group the way AttachGroup 0x430CF0
// would makes their headlights work too. Skeleton = H+0x300: byte [skel+id] = bone exists, node [skel+0x30+id*8].
constexpr int GLOW_DEFCOUNT = 0x44, GLOW_DEFS = 0x2E8, GLOW_INIT = 0x2EC, GLOW_SKEL = 0x300, GLOWDEF_STRIDE = 0xF8;
constexpr int BONE_HEAD_L = 22, BONE_HEAD_R = 23;
constexpr uintptr_t kBoneResolve = 0x42EFB0;  // Skeleton::ResolveBone thiscall(id) ret 4
typedef void(__fastcall* BoneResolveFn)(uintptr_t skel, int edx, int id);

uintptr_t g_triedH[64];
int g_triedN = 0;

bool ResolveBones(uintptr_t skel) {
    __try {
        for (int id = BONE_HEAD_L; id <= BONE_HEAD_R; ++id)
            if (!util::ReadOr<uintptr_t>(skel + 0x30 + id * 8, 0)) ((BoneResolveFn)kBoneResolve)(skel, 0, id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return util::ReadOr<uintptr_t>(skel + 0x30 + BONE_HEAD_L * 8, 0) && util::ReadOr<uintptr_t>(skel + 0x30 + BONE_HEAD_R * 8, 0);
}

void InjectHeadlights(uintptr_t h) {
    uintptr_t g = h + GLOW_GROUPS + 2 * GLOW_STRIDE;
    if (util::ReadOr<int>(g + GROUP_COUNT, 0) > 0) return;
    for (int i = 0; i < g_triedN; ++i)
        if (g_triedH[i] == h) return;
    g_triedH[g_triedN++ % 64] = h;
    if (g_triedN > 64) g_triedN = 64;
    if (!util::ReadOr<uint8_t>(h + GLOW_INIT, 0)) return;
    int ndef = util::ReadOr<int>(h + GLOW_DEFCOUNT, 0);
    uintptr_t defs = util::ReadOr<uintptr_t>(h + GLOW_DEFS, 0), skel = util::ReadOr<uintptr_t>(h + GLOW_SKEL, 0);
    if (ndef <= 0 || ndef > 32 || !defs || !skel) return;
    if (!util::ReadOr<uint8_t>(skel + BONE_HEAD_L, 0) || !util::ReadOr<uint8_t>(skel + BONE_HEAD_R, 0)) return;  // no headlight bones
    int best = -1;
    float bestSize = 1e9f;
    for (int i = 0; i < ndef; ++i) {  // a steady white glow of the car's own set (not the flashing cop strobe)
        uintptr_t d = defs + i * GLOWDEF_STRIDE;
        uint8_t c[3];
        if (!util::Read(d + 0xE0, c)) continue;
        float flash = util::ReadOr<float>(d, 1.0f), sx = util::ReadOr<float>(d + 0x0C, 0.0f);
        if (c[0] >= 200 && c[1] >= 200 && c[2] >= 200 && flash == 0.0f && sx > 0.0f && sx < bestSize) best = i, bestSize = sx;
    }
    if (best < 0 || !ResolveBones(skel)) return;
    const float facing[3] = {0.0f, 0.0f, 1.0f};  // the game's default for group 2 (table 0x693380)
    const int bones[2] = {BONE_HEAD_L, BONE_HEAD_R}, idx[2] = {best, best};
    util::Write(g + 4, facing);
    util::Write(g + 0x18, bones);
    util::Write(g + 0x34, idx);
    util::Write<int>(g + GROUP_COUNT, 2);
    util::Write<uint8_t>(g, 1);
    util::Log("Welt: Scheinwerfer an Modell %08X ergänzt (Glow %d)", (unsigned)(h - MODEL_GLOW), best);
}

// glow size/opacity: the definition's quad (6 vertices at +0x14, stride 0x10, x at +0 and z at +8), size +0x0C/+0x10,
// alpha byte +0xE3, alpha float +0xE8, packed ARGB +0xD4 (loader 0x430900). Definitions belong to one car model.
struct GlowSnap {
    uintptr_t h, def;
    float q[12], sx, sy, af;
    uint8_t a;
    uint32_t argb;
    float wScale;
    int wAlpha;
};
GlowSnap g_glow[64];
int g_glowN = 0;

void WriteGlow(GlowSnap& e, float scale, int alpha) {
    for (int k = 0; k < 6; ++k) {
        util::Write<float>(e.def + 0x14 + k * 0x10, e.q[k * 2] * scale);
        util::Write<float>(e.def + 0x1C + k * 0x10, e.q[k * 2 + 1] * scale);
    }
    util::Write<float>(e.def + 0x0C, e.sx * scale);
    util::Write<float>(e.def + 0x10, e.sy * scale);
    uint8_t a = (uint8_t)(alpha < 0 ? e.a : alpha);
    util::Write<uint8_t>(e.def + 0xE3, a);
    util::Write<float>(e.def + 0xE8, a * 0.003921569f);
    util::Write<uint32_t>(e.def + 0xD4, (e.argb & 0x00FFFFFFu) | ((uint32_t)a << 24));
    e.wScale = scale, e.wAlpha = alpha;
}

void StyleGlow(uintptr_t h, uintptr_t def, float scale, int alpha) {
    GlowSnap* e = nullptr;
    for (int i = 0; i < g_glowN; ++i)
        if (g_glow[i].h == h && g_glow[i].def == def) e = &g_glow[i];
    float sx = util::ReadOr<float>(def + 0x0C, 0.0f);
    if (e && std::fabs(sx - e->sx * e->wScale) > 1e-4f) e = nullptr;  // rebuilt in place: snapshot it again below
    if (!e) {
        int slot = -1;
        for (int i = 0; i < g_glowN; ++i)
            if (g_glow[i].h == h && g_glow[i].def == def) slot = i;
        if (slot < 0) slot = g_glowN < 64 ? g_glowN++ : (int)(def / GLOWDEF_STRIDE % 64);
        e = &g_glow[slot];
        e->h = h, e->def = def;
        for (int k = 0; k < 6; ++k) {
            e->q[k * 2] = util::ReadOr<float>(def + 0x14 + k * 0x10, 0.0f);
            e->q[k * 2 + 1] = util::ReadOr<float>(def + 0x1C + k * 0x10, 0.0f);
        }
        e->sx = sx, e->sy = util::ReadOr<float>(def + 0x10, 0.0f);
        e->a = util::ReadOr<uint8_t>(def + 0xE3, 255);
        e->af = util::ReadOr<float>(def + 0xE8, 1.0f);
        e->argb = util::ReadOr<uint32_t>(def + 0xD4, 0);
        e->wScale = 1.0f, e->wAlpha = -1;
    }
    if (e->wScale != scale || e->wAlpha != alpha) WriteGlow(*e, scale, alpha);
}

void StyleHeadlights(uintptr_t h, float scale, int alpha) {
    uintptr_t g = h + GLOW_GROUPS + 2 * GLOW_STRIDE, defs = util::ReadOr<uintptr_t>(h + GLOW_DEFS, 0);
    int n = util::ReadOr<int>(g + GROUP_COUNT, 0), ndef = util::ReadOr<int>(h + GLOW_DEFCOUNT, 0);
    if (!defs || n <= 0 || n > 7 || ndef <= 0 || ndef > 32) return;
    for (int i = 0; i < n; ++i) {
        int idx = util::ReadOr<int>(g + 0x34 + i * 4, -1);
        if (idx >= 0 && idx < ndef) StyleGlow(h, defs + idx * GLOWDEF_STRIDE, scale, alpha);
    }
}

void UnstyleHeadlights(uintptr_t h) {
    for (int i = 0; i < g_glowN; ++i)
        if (g_glow[i].h == h && (g_glow[i].wScale != 1.0f || g_glow[i].wAlpha != -1)) WriteGlow(g_glow[i], 1.0f, -1);
}

void __fastcall HeadlightHook(uintptr_t h, int, int group, int enabled) {
    uintptr_t car = util::ReadOr<uintptr_t>(h - MODEL_GLOW + MODEL_CAR, 0);
    bool mine = car && car == g_player;
    bool flash = mine && vis.hornFlash && ap::HornHeld();
    bool on = vis.headlights == 2 || (vis.headlights == 1 && mine);
    if (on || flash) {
        if (vis.headlightsBones) InjectHeadlights(h);
        if (GroupUsable(h, group)) {
            enabled = 1;
            float scale = Clampf(vis.headSize, 0.25f, 8.0f) * (on && flash ? 1.8f : 1.0f);  // horn with lights on = high beam
            StyleHeadlights(h, scale, vis.headFull ? 255 : -1);
        }
    } else {
        UnstyleHeadlights(h);
    }
    ((GlowSetFn)kGlowSet)(h, 0, group, enabled);
}

void __fastcall CopLightHook(uintptr_t h, int, int group, int enabled) {
    if (vis.coplights) {
        uintptr_t car = util::ReadOr<uintptr_t>(h - MODEL_GLOW + MODEL_CAR, 0);
        if ((vis.coplights == 1 || (car && car == g_player)) && GroupUsable(h, group)) enabled = 1;
    }
    ((GlowSetFn)kGlowSet)(h, 0, group, enabled);
}

// ---- visibility: a hidden car skips its model, shadow and glows; physics and collision stay ----
bool __fastcall VisibleHook(uintptr_t model, int, uintptr_t director) {
    if (vis.hidePlayer || vis.hideOthers) {
        uintptr_t car = util::ReadOr<uintptr_t>(model + MODEL_CAR, 0);
        if (car && g_player) {
            bool mine = car == g_player;
            if ((mine && vis.hidePlayer) || (!mine && vis.hideOthers)) return false;
        }
    }
    return ((VisibleFn)kVisFn)(model, 0, director);
}

// ---- track glows (street lamps etc.): Track::DrawGlows thiscall(director) ret 4, called once per viewport ----
constexpr uintptr_t kTrackGlowCall = 0x4D788D, kTrackGlowFn = 0x4399F0;
typedef void(__fastcall* TrackGlowFn)(uintptr_t track, int edx, uintptr_t director);
void __fastcall TrackGlowHook(uintptr_t track, int, uintptr_t director) {
    if (!vis.trackGlows) return;
    ((TrackGlowFn)kTrackGlowFn)(track, 0, director);
}

// ---- sun glow (RE-4 A.6): the game loads a sun ([SunGlow] in lighting.ini, sun.fsh, object at Track+0xA4, built by
// 0x436D30) and has a real draw routine for it (SunGlow::Draw 0x437010, thiscall(director, matrix) ret 8, ends in the
// glow renderer 0x540660) - but nothing ever calls it: the race path 0x4D78FE -> 0x439A60 ends in an empty `ret 4`.
// Experiment: after that call, draw the sun ourselves with the matrix the track glows get.
constexpr uintptr_t kSunCall = 0x4D78FE, kSunPass = 0x439A60, kSunDraw = 0x437010;
typedef void(__fastcall* SunPassFn)(uintptr_t track, int edx, uintptr_t director);
typedef void(__fastcall* SunDrawFn)(uintptr_t sun, int edx, uintptr_t director, const float* matrix);
bool g_sunFailed = false;
uintptr_t g_sunLogged = 1;

void __fastcall SunHook(uintptr_t track, int, uintptr_t director) {
    ((SunPassFn)kSunPass)(track, 0, director);
    if (!vis.sunGlow || g_sunFailed || !track) return;
    uintptr_t sun = util::ReadOr<uintptr_t>(track + 0xA4, 0);
    if (sun != g_sunLogged) {
        g_sunLogged = sun;
        util::Log("Sonne: Objekt %08X (Flag +0x105 = %d)", (unsigned)sun, sun ? (int)util::ReadOr<uint8_t>(sun + 0x105, 0) : -1);
    }
    if (!sun) return;
    // the 3x3 the game's own glow pass uses (0x437D10 copies 9 floats from 0x66EAE0 for TrackGlowManager::Draw)
    const float* glowMatrix = (const float*)0x66EAE0;
    __try {
        ((SunDrawFn)kSunDraw)(sun, 0, director, glowMatrix);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_sunFailed = true;
        vis.sunGlow = false;
        util::Log("Sonne: SunGlow::Draw 0x437010 abgestürzt - abgeschaltet");
    }
}

// ---- frozen reflections (RE-4 D.4): the race render updates the dynamic environment map at 0x4D7985
// (thiscall 0x53E7E0(director, position), callee pops 8). Replaced by `add esp, 8`, the cars keep the last picture.
constexpr uintptr_t kReflCall = 0x4D7985;
const uint8_t kReflOrig[5] = {0xE8, 0x56, 0x6E, 0x06, 0x00}, kReflOff[5] = {0x83, 0xC4, 0x08, 0x90, 0x90};
bool g_reflFrozen = false, g_reflBad = false;
void ApplyReflections(bool restoreOnly) {
    bool want = !restoreOnly && vis.freezeReflections && !g_reflBad;
    if (want == g_reflFrozen) return;
    if (memcmp((void*)kReflCall, want ? kReflOrig : kReflOff, 5) != 0) {
        g_reflBad = true;
        vis.freezeReflections = false;
        util::Log("Welt: Spiegelungs-Aufruf bei %08X unbekannt - nicht angefasst", (unsigned)kReflCall);
        return;
    }
    if (game::WriteCode(kReflCall, want ? kReflOff : kReflOrig, 5)) g_reflFrozen = want;
}

// ---- sky: the EAGL sky draw 0x54E390 does nothing while sky+0xC8 is 0 ----
uintptr_t g_skyObj = 0;
int g_skySaved = 0;
bool g_skyOff = false;
void ApplySky(uintptr_t G, bool restoreOnly) {
    uintptr_t T = G ? util::Ptr(G + 0x24) : 0, sky = T ? util::Ptr(T + 0xA0) : 0;
    bool want = !restoreOnly && !vis.sky && sky;
    if (g_skyOff && (g_skyObj != sky || !want)) {  // hand back (a new level brings a new sky object)
        if (g_skyObj == sky) util::Write<int>(sky + 0xC8, g_skySaved);
        g_skyOff = false;
    }
    if (want && !g_skyOff) {
        g_skyObj = sky;
        g_skySaved = util::ReadOr<int>(sky + 0xC8, 1);
        g_skyOff = true;
    }
    if (g_skyOff) util::Write<int>(sky + 0xC8, 0);
}

// ---- background (viewport clear colour, RenderContext+0x30, set once by 0x55EDB0 from 0x4D6BE0 with 0xFF3A4D3A) ----
constexpr uintptr_t kMainContext = 0x722C10;
uintptr_t g_clearCtx = 0;
uint32_t g_clearSnap = 0, g_clearLast = 0;
bool g_clearOn = false;
void ApplyBackground(uintptr_t G, bool restoreOnly) {
    uintptr_t ctx = util::Ptr(kMainContext);
    int mode = restoreOnly ? 0 : vis.background;
    if (g_clearOn && (ctx != g_clearCtx || mode == 0)) {
        if (ctx == g_clearCtx && util::ReadOr<uint32_t>(ctx + 0x30, 0) == g_clearLast) util::Write<uint32_t>(ctx + 0x30, g_clearSnap);
        g_clearOn = false;
    }
    if (mode == 0 || !ctx) return;
    uint32_t cur = util::ReadOr<uint32_t>(ctx + 0x30, 0);
    if (!g_clearOn) {
        g_clearSnap = cur, g_clearCtx = ctx, g_clearOn = true;
    } else if (cur != g_clearLast) {
        g_clearSnap = cur;
    }
    uint32_t want = 0xFF000000u;
    if (mode == 1) {
        int c[3] = {(int)g_eff.r, (int)g_eff.g, (int)g_eff.b};
        uintptr_t f = G ? util::Ptr(G + G_FOG) : 0;
        if (!g_eff.fogOn && f) util::Read(f + FOG_ARGB + 4, c);
        want |= (uint32_t)(Clampi(c[0], 0, 255) << 16 | Clampi(c[1], 0, 255) << 8 | Clampi(c[2], 0, 255));
    }
    if (cur != want) util::Write<uint32_t>(ctx + 0x30, want);
    g_clearLast = want;
}

bool PatchCall(uintptr_t site, uintptr_t expectTarget, void* hook, const char* name) {
    uint8_t want[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(want + 1) = (int32_t)(expectTarget - (site + 5));
    if (memcmp((void*)site, want, 5) != 0) {
        util::Log("Welt: %s - Aufruf bei %08X unbekannt, nicht installiert", name, (unsigned)site);
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)hook - (site + 5));
    return game::WriteCode(site + 1, &rel, 4);
}

bool InstallFog() {
    static const uint8_t kEntry[6] = {0x55, 0x8B, 0xEC, 0x8A, 0x45, 0x0C};
    if (memcmp((void*)kFogApply, kEntry, 6) != 0) {
        util::Log("Welt: Nebel - Einsprung 0x436640 unbekannt, nicht installiert");
        return false;
    }
    g_fogTramp = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_fogTramp) return false;
    memcpy(g_fogTramp, kEntry, 6);
    g_fogTramp[6] = 0xE9;
    *(int32_t*)(g_fogTramp + 7) = (int32_t)((kFogApply + 6) - ((uintptr_t)g_fogTramp + 11));
    FlushInstructionCache(GetCurrentProcess(), g_fogTramp, 16);
    uint8_t jmp[6] = {0xE9, 0, 0, 0, 0, 0x90};
    *(int32_t*)(jmp + 1) = (int32_t)((uintptr_t)&FogApplyHook - (kFogApply + 5));
    return game::WriteCode(kFogApply, jmp, 6);
}

// ---- light (WorldLightManager) and LOD flags: written every frame, the level's values are kept to restore ----
const int kLightOff[5] = {0x0C, 0x18, 0x24, 0x40, 0x4C};  // ambient sky, ambient ground, sun position, car light dir, sun colour
const float kTint[TINT_COUNT][3] = {{1, 1, 1}, {1.0f, 0.85f, 0.7f}, {1.0f, 0.62f, 0.4f}, {0.8f, 0.9f, 1.05f}, {0.45f, 0.6f, 1.0f}};

uintptr_t g_lightW = 0;
bool g_lightWritten = false;
float g_lightSnap[15], g_lightLast[15];

bool ReadLight(uintptr_t W, float v[15]) {
    for (int i = 0; i < 5; ++i)
        if (!util::Read(W + kLightOff[i], *(float(*)[3])(v + i * 3))) return false;
    return true;
}

void SunDir(float azDeg, float elDeg, float d[3]) {  // renderer space, pointing towards the sun
    float az = azDeg * 0.017453293f, el = Clampf(elDeg, 1.0f, 89.0f) * 0.017453293f;
    d[0] = std::sin(az) * std::cos(el);
    d[1] = std::sin(el);
    d[2] = -std::cos(az) * std::cos(el);
}

// angles of the upward version of v; sign says whether the game stores it pointing up (+1) or down (-1)
bool VecAngles(const float v[3], float& az, float& el, float& len, float& sign) {
    sign = v[1] >= 0.0f ? 1.0f : -1.0f;
    float x = v[0] * sign, y = v[1] * sign, z = v[2] * sign;
    len = std::sqrt(x * x + y * y + z * z);
    if (len < 1e-4f) return false;
    el = std::asin(Clampf(y / len, -1.0f, 1.0f)) * 57.29578f;
    az = std::atan2(x, -z) * 57.29578f;
    if (az < 0) az += 360.0f;
    return true;
}

// light.on: level values * settings; off: hand back what is still ours. Each vector keeps its own snapshot, so a
// value the game writes again (new level, track section) becomes the new base instead of being scaled twice.
void ApplyLight(uintptr_t W, bool on) {
    if (W != g_lightW) {
        g_lightW = W;
        g_lightWritten = false;
    }
    float cur[15];
    if (!W || !ReadLight(W, cur)) return;
    if (!on) {
        if (g_lightWritten)
            for (int v = 0; v < 5; ++v)
                if (memcmp(cur + v * 3, g_lightLast + v * 3, 12) == 0) util::Write(W + kLightOff[v], *(float(*)[3])(g_lightSnap + v * 3));
        g_lightWritten = false;
        return;
    }
    for (int v = 0; v < 5; ++v)
        if (!g_lightWritten || memcmp(cur + v * 3, g_lightLast + v * 3, 12) != 0) memcpy(g_lightSnap + v * 3, cur + v * 3, 12);
    {  // log the level's sun angles whenever the game hands us new ones (shadow length diagnosis)
        static float lastLogged[6] = {-999, -999, -999, -999, -999, -999};
        float a0, e0, l0, s0, a1, e1, l1, s1;
        if (VecAngles(g_lightSnap + 6, a0, e0, l0, s0) && VecAngles(g_lightSnap + 9, a1, e1, l1, s1) &&
            (std::fabs(e0 - lastLogged[0]) > 0.5f || std::fabs(a0 - lastLogged[1]) > 0.5f || std::fabs(e1 - lastLogged[3]) > 0.5f ||
             std::fabs(a1 - lastLogged[4]) > 0.5f)) {
            lastLogged[0] = e0, lastLogged[1] = a0, lastLogged[3] = e1, lastLogged[4] = a1;
            util::Log("Licht: Level-Sonne Schatten (+0x24) %.1f° hoch / %.0f° Richtung, Länge %.0f, %s · Autolicht (+0x40) %.1f° / %.0f°",
                      e0, a0, l0, s0 > 0 ? "nach oben" : "nach unten", e1, a1);
        }
    }
    float w[15];
    memcpy(w, g_lightSnap, sizeof(w));
    for (int i = 0; i < 3; ++i) {  // g_eff holds scale x tint (and time of day / storm / lightning)
        float a = Clampf(g_eff.amb[i], 0.0f, 8.0f), s = Clampf(g_eff.sun[i], 0.0f, 8.0f);
        w[i] = g_lightSnap[i] * a;
        w[3 + i] = g_lightSnap[3 + i] * a;
        w[12 + i] = g_lightSnap[12 + i] * s;
    }
    // the car light direction (+0x40) is the reference the menu angles mean; the sun position (+0x24) keeps its offset to it.
    // +0x24 is what the projected car shadow is cast along (ShadowManager::DrawProjected 0x5427D0: y x4, normalise,
    // planar projection 0x5429A0). The level's sun position sits lower than its car light, so a low sun (sunset, night,
    // the day cycle) pushed it to the horizon and the shadows ran across the map or flipped on slopes. Its elevation gets
    // a floor - never above the level's own value, so the game's default shadow stays exactly as it was.
    float refAz, refEl, refLen, refSign;
    if (VecAngles(g_lightSnap + 9, refAz, refEl, refLen, refSign)) {
        const int vecs[2] = {6, 9};
        for (int k = 0; k < 2; ++k) {
            float az, el, len, sg;
            if (!VecAngles(g_lightSnap + vecs[k], az, el, len, sg)) continue;
            float d[3], want = g_eff.el + (el - refEl);
            if (k == 0) {
                float floorEl = (std::min)(Clampf(shadowMinSun, 1.0f, 89.0f), el);
                if (want < floorEl) want = floorEl;
            }
            SunDir(g_eff.az + (az - refAz), want, d);
            for (int i = 0; i < 3; ++i) w[vecs[k] + i] = d[i] * len * sg;
        }
    }
    for (int v = 0; v < 5; ++v)
        if (memcmp(w + v * 3, cur + v * 3, 12) != 0) util::Write(W + kLightOff[v], *(float(*)[3])(w + v * 3));
    memcpy(g_lightLast, w, sizeof(w));
    g_lightWritten = true;
}

// render hook (call 0x4D7ECE -> 0x4D7710 per viewport, cdecl): the light goes in right before the world is drawn
typedef void(__cdecl* RenderViewFn)(uintptr_t director);
constexpr uintptr_t kRenderCall = 0x4D7ECE, kRenderView = 0x4D7710;
void __cdecl RenderViewHook(uintptr_t director) {
    if (g_player) {
        uintptr_t G = util::Ptr(game::kGame);
        ApplyLight(G ? util::Ptr(G + G_WORLDLIGHT) : 0, g_eff.lightOn);
    }
    ((RenderViewFn)kRenderView)(director);
}

// LOD bytes: -1 = the game's value
const int kLodOff[8] = {0x04, 0x05, 0x06, 0x07, 0x0C, 0x0D, 0x0E, 0x14};
uintptr_t g_lodL = 0;
int g_lodLast[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
uint8_t g_lodSnap[8];
int g_npLast = -1, g_npSnap = 0;

int LodWant(int off) {
    switch (off) {
    case 0x04: return vis.sunSprite == 1 ? 1 : vis.sunSprite == 2 ? 0 : -1;
    case 0x05: return vis.shadows ? 0 : -1;
    case 0x06: return vis.shadows == 1 ? 0 : vis.shadows == 2 ? 1 : -1;
    case 0x07: return vis.skidGenerate ? -1 : 0;
    case 0x0C: return vis.skidDraw ? -1 : 0;
    default: return vis.carParticles ? -1 : 0;  // 0x0D, 0x0E generate, 0x14 draw
    }
}

void ApplyLod(uintptr_t L, bool restoreOnly) {
    if (L != g_lodL) {
        g_lodL = L;
        for (int& v : g_lodLast) v = -1;
    }
    if (!L) return;
    for (int i = 0; i < 8; ++i) {
        uint8_t cur;
        if (!util::Read(L + kLodOff[i], cur)) return;
        int want = restoreOnly ? -1 : LodWant(kLodOff[i]);
        if (g_lodLast[i] < 0) {
            if (want < 0) continue;
            g_lodSnap[i] = cur;
        } else if (cur != (uint8_t)g_lodLast[i]) {
            g_lodSnap[i] = cur;  // the game set it up again (quality change, new level)
        }
        if (want < 0) {
            util::Write<uint8_t>(L + kLodOff[i], g_lodSnap[i]);
            g_lodLast[i] = -1;
        } else {
            util::Write<uint8_t>(L + kLodOff[i], (uint8_t)want);
            g_lodLast[i] = want;
        }
    }
    int cur = util::ReadOr<int>(kNoParticles, 0);
    int want = (!restoreOnly && !vis.worldParticles) ? 1 : -1;
    if (g_npLast < 0) {
        if (want < 0) return;
        g_npSnap = cur;
    } else if (cur != g_npLast) {
        g_npSnap = cur;
    }
    util::Write<int>(kNoParticles, want < 0 ? g_npSnap : want);
    g_npLast = want;
}

// ---- v0.23: street lamp glows, world particles, skid marks, traffic (RE-4 B.4/C.3/C.5, RE-7 F.2-F.4) ----
constexpr uintptr_t kGlowDistScale = 0x83EF98, kGlowScale = 0x6A6648;  // lighting.ini [TrackGlows], Glow::DrawWorld 0x540660
constexpr uintptr_t kSkidFinish = 0x4CE340;   // SkidNode::Finish fastcall(node): node+0x48 = 1
constexpr uintptr_t kSkidRemove = 0x4CED50;   // SkidSystem::RemoveNode thiscall(node) ret 4: unlink + free
constexpr int G_SKIDS = 0x74, SKID_OLDEST = 0x08;
constexpr int CAR_WHEELSKID = 0x8C0, WHEEL_STRIDE = 0x128, CAR_SKIDA = 0x69F, CAR_SKIDB = 0x6B4;  // as Car::UpdateWheelSkid 0x4183E0
constexpr int AI_TRAFFIC = 0x14978, TM_COUNT = 0x04, TM_CARS = 0x08, TM_LASTSPAWN = 0x28, TM_INTERVAL = 0x2C, TM_MAX = 8;
constexpr int TE_CAR = 0x170, TE_ACTIVE = 0x238;
constexpr uintptr_t kTrafficDir = 0x4CC11E;   // jne in TrafficCar spawn 0x4CBED0: 75 16 random, 90 90 with you, EB 16 oncoming
constexpr uintptr_t kDisablePhysics = 0x4A6090;  // AIEntity::DisableVehiclePhysics fastcall(entity); vf03 0x4CB620 then recycles it

typedef void(__fastcall* SkidFinishFn)(uintptr_t node);
typedef void(__fastcall* SkidRemoveFn)(uintptr_t sys, int edx, uintptr_t node);
typedef void(__fastcall* DisablePhysicsFn)(uintptr_t entity);

// a float the menu overrides: a value the game wrote itself becomes the new base (same rule as the LOD bytes)
struct FloatHold { float orig = 0, written = 0; bool held = false; };
void HoldFloat(uintptr_t a, FloatHold& h, bool on, float factor, float absolute = -1.0f) {
    float cur;
    if (!util::Read(a, cur)) return;
    if (!h.held || cur != h.written) {
        if (!on) {
            h.held = false;
            return;
        }
        if (!std::isfinite(cur)) return;
        h.orig = cur;
    }
    if (!on) {
        util::Write<float>(a, h.orig);
        h.held = false;
        return;
    }
    float w = absolute >= 0.0f ? absolute : h.orig * factor;
    util::Write<float>(a, w);
    h.written = w, h.held = true;
}

FloatHold g_glowDist, g_glowScale, g_wp[5], g_trafficInt;
uintptr_t g_wpL = 0, g_trafficMgr = 0;
int g_dirApplied = 0;
volatile int g_skidReq = 0, g_respawnReq = 0;

void ApplyGlowSize(bool restoreOnly) {
    float k = Clampf(vis.glowSize, 0.25f, 6.0f);
    bool on = !restoreOnly && k != 1.0f;
    HoldFloat(kGlowDistScale, g_glowDist, on, k);
    HoldFloat(kGlowScale, g_glowScale, on, 1.0f / k);  // a divisor, stays > 0
}

void ApplyWorldParticles(uintptr_t L, bool restoreOnly) {
    if (L != g_wpL) {
        g_wpL = L;
        for (FloatHold& h : g_wp) h = FloatHold();
    }
    if (!L) return;
    uintptr_t W = L + 0x18;  // WorldParticleLOD (pointer 0x703040 = [G+0x8C] + 0x18, set by 0x4A3C00)
    float d = Clampf(vis.wpDensity, 0.25f, 4.0f), r = Clampf(vis.wpRange, 0.5f, 4.0f);
    float k[5] = {1.0f / d, Clampf(vis.wpLife, 0.25f, 4.0f), Clampf(vis.wpSize, 0.25f, 4.0f), r, r};
    bool on = !restoreOnly && (d != 1.0f || k[1] != 1.0f || k[2] != 1.0f || r != 1.0f);
    bool any = on;
    for (FloatHold& h : g_wp) any |= h.held;
    if (!any) return;
    for (int i = 0; i < 5; ++i) HoldFloat(W + 4 * i, g_wp[i], on, k[i]);
    float fi = util::ReadOr<float>(W + 0x0C, 300.0f), fo = util::ReadOr<float>(W + 0x10, 325.0f);
    util::Write<float>(W + 0x14, fi * fi);  // the derived values WorldParticleLOD::Load 0x4A3920 keeps
    util::Write<float>(W + 0x18, fo * fo);
    if (fi != fo) util::Write<float>(W + 0x1C, 1.0f / (fi - fo));
}

void DoClearSkids() {
    uintptr_t G = util::Ptr(game::kGame), S = G ? util::Ptr(G + G_SKIDS) : 0;
    if (!S) return;
    int removed = 0;
    __try {
        for (int i = 0, n = game::CarCount(); i < n; ++i) {  // first let go of the skids the wheels still draw into
            uintptr_t car = game::CarAt(i);
            if (!car) continue;
            for (int w = 0; w < 4; ++w) {
                uintptr_t p = car + CAR_WHEELSKID + w * WHEEL_STRIDE;
                uintptr_t node = util::Ptr(p);
                if (node) ((SkidFinishFn)kSkidFinish)(node);
                util::Write<uintptr_t>(p, 0);
                util::Write<uint8_t>(car + CAR_SKIDA + w, 0);
                util::Write<uint8_t>(car + CAR_SKIDB + w, 0);
            }
        }
        for (int guard = 0; guard < 20000; ++guard) {
            uintptr_t oldest = util::Ptr(S + SKID_OLDEST);
            if (!oldest) break;
            ((SkidRemoveFn)kSkidRemove)(S, 0, oldest);
            ++removed;
            if (util::Ptr(S + SKID_OLDEST) == oldest) break;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Welt: Bremsspuren löschen abgebrochen (Ausnahme nach %d)", removed);
        return;
    }
    util::Log("Welt: %d Bremsspuren gelöscht", removed);
}

uintptr_t TrafficMgr(int* count) {
    uintptr_t A = game::AISystem();
    uintptr_t T = A ? A + AI_TRAFFIC : 0;
    int n = T ? util::ReadOr<int>(T + TM_COUNT, -1) : -1;
    if (n < 0 || n > TM_MAX) T = 0, n = -1;
    if (count) *count = n;
    return T;
}

void ApplyTrafficDir(bool restoreOnly) {
    int want = restoreOnly ? 0 : traffic.direction;
    if (want < 0 || want > 2) want = 0;
    if (want == g_dirApplied) return;
    static const uint8_t kBytes[3][2] = {{0x75, 0x16}, {0x90, 0x90}, {0xEB, 0x16}};
    uint8_t cur[2];
    if (!util::Read(kTrafficDir, cur) || memcmp(cur, kBytes[g_dirApplied], 2) != 0) {
        util::Log("Welt: Verkehrsrichtung - unerwartete Bytes bei %08X, Patch aus", (unsigned)kTrafficDir);
        traffic.direction = g_dirApplied;
        return;
    }
    if (game::WriteCode(kTrafficDir, kBytes[want], 2)) g_dirApplied = want;
}

void ApplyTraffic() {
    int n;
    uintptr_t T = TrafficMgr(&n);
    if (T != g_trafficMgr) {
        g_trafficMgr = T;
        g_trafficInt = FloatHold();
    }
    ApplyTrafficDir(false);
    if (!T || n <= 0) return;
    static const float kInterval[5] = {0.0f, 25.0f, 5.0f, 2.0f, 0.7f};
    int dsel = traffic.density < 0 || traffic.density > 4 ? 0 : traffic.density;
    HoldFloat(T + TM_INTERVAL, g_trafficInt, dsel > 0, 1.0f, kInterval[dsel]);
    if (g_respawnReq) {
        g_respawnReq = 0;
        int parked = 0;
        __try {
            for (int i = 0; i < n; ++i) {
                uintptr_t e = util::Ptr(T + TM_CARS + 4 * i);
                if (!e || !util::ReadOr<int>(e + TE_ACTIVE, 0)) continue;
                uintptr_t car = util::Ptr(e + TE_CAR);
                if (!car || !util::Ptr(car + game::CAR_BODY)) continue;
                ((DisablePhysicsFn)kDisablePhysics)(e);  // the traffic update recycles cars without an active body
                ++parked;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            util::Log("Welt: Verkehr neu verteilen abgebrochen (Ausnahme)");
        }
        util::Write<int>(T + TM_LASTSPAWN, 0);  // the spawner may try again right away
        util::Log("Welt: %d Verkehrsautos geparkt, sie kommen neu", parked);
    }
}

bool g_wasInRace = false;

// ---- native car particles ----
constexpr uintptr_t kSpawnParticle = 0x41C6A0;  // CarParticle::Spawn, cdecl, 8 args, returns the pool slot or 0
constexpr uintptr_t kParticleDefs = 0x6D20F8, kParticleDefCount = 0x6E2010, kZeroVec = 0x6653FC;
constexpr int DEF_STRIDE = 0x98;
typedef void*(__cdecl* SpawnFn)(uintptr_t def, const float* pos, float scale, const float* dir, const float* lateral, const float* vel,
                                int obeyDelay, int alphaScale);

uintptr_t FindEmitter(int id) {
    int n = util::ReadOr<int>(kParticleDefCount, 0);
    n = n < 0 ? 0 : n > 32 ? 32 : n;
    for (int i = 0; i < n; ++i) {
        uintptr_t d = kParticleDefs + i * DEF_STRIDE;
        int did = util::ReadOr<int>(d + 4, 0);
        if (did == 0) break;
        if (did != id) continue;
        uintptr_t art = util::ReadOr<uintptr_t>(d + 0x6C, 0);
        if (!art || !util::ReadOr<uintptr_t>(art + 8, 0) || !util::ReadOr<uintptr_t>(d + 0x60, 0)) return 0;
        return d;
    }
    return 0;
}

volatile int g_burstReq = 0;
int g_fxTick = 0;

void EmitAt(uintptr_t car, uintptr_t def, int count) {
    uintptr_t b = game::Body(car);
    float pos[3], vel[3], rot[9];
    if (!b || !util::Read(b + game::BODY_POS, pos) || !util::Read(b + game::BODY_VEL, vel) || !util::Read(b + game::BODY_ROT, rot)) return;
    if (!util::ReadOr<uint8_t>(b + game::BODY_ACTIVE, 0)) return;
    static const float kSpot[FX_SPOT_COUNT][2] = {{1.4f, 0.7f}, {-1.9f, 0.6f}, {0.0f, 1.5f}, {0.0f, 0.3f}};  // forward, up (m)
    const float* o = kSpot[Clampi(fx.spot, 0, FX_SPOT_COUNT - 1)];
    const float* up = rot + 3;
    const float* fw = rot + 6;
    float p[3], d[3], v[3];
    for (int i = 0; i < 3; ++i) {
        p[i] = pos[i] + fw[i] * o[0] + up[i] * o[1];
        d[i] = fw[i];
        v[i] = vel[i];
    }
    p[2] = -p[2], d[2] = -d[2], v[2] = -v[2];  // physics -> renderer space
    int id = util::ReadOr<int>(def + 4, 0);
    int alpha = (id == 1 || id == 5 || id == 13 || id == 15) ? 1 : 0;  // like the game's own wheel emitter
    float scale = Clampf(fx.size, 0.05f, 4.0f);
    for (int k = 0; k < count; ++k)
        ((SpawnFn)kSpawnParticle)(def, p, scale, d, (const float*)kZeroVec, v, 0, alpha);
}

// one-off shots at a point relative to the player car (fireworks): queued by the render thread, fired in PreTick
struct ShowReq { int emitter, count; float off[3], size; };
std::mutex g_showLock;
ShowReq g_show[32];
int g_showN = 0;

void EmitShow(const ShowReq& r) {
    uintptr_t car = g_player, def = FindEmitter(r.emitter), b = car ? game::Body(car) : 0;
    float pos[3], rot[9];
    if (!def || !b || !util::Read(b + game::BODY_POS, pos) || !util::Read(b + game::BODY_ROT, rot)) return;
    const float *rt = rot, *up = rot + 3, *fw = rot + 6;
    float p[3], d[3] = {0.0f, 1.0f, 0.0f}, v[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 3; ++i) p[i] = pos[i] + fw[i] * r.off[0] + up[i] * r.off[1] + rt[i] * r.off[2];
    p[2] = -p[2];  // physics -> renderer space
    float scale = Clampf(r.size, 0.05f, 4.0f);
    for (int k = 0; k < r.count; ++k) ((SpawnFn)kSpawnParticle)(def, p, scale, d, (const float*)kZeroVec, v, 0, 0);
}

void SafeEmitShow(const ShowReq& r) {
    __try { EmitShow(r); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("Welt: Feuerwerk-Schuss abgebrochen (Ausnahme)"); }
}

void DrainShow() {
    ShowReq q[32];
    int n;
    {
        std::lock_guard<std::mutex> lk(g_showLock);
        n = g_showN;
        for (int i = 0; i < n; ++i) q[i] = g_show[i];
        g_showN = 0;
    }
    for (int i = 0; i < n; ++i) SafeEmitShow(q[i]);
}

void EmitFor(uintptr_t def, int count) {
    uintptr_t player = g_player;
    if (fx.target == FX_MINE) {
        if (player) EmitAt(player, def, count);
        return;
    }
    int n = game::CarCount();
    for (int i = 0; i < n; ++i) {
        uintptr_t c = game::CarAt(i);
        if (!c || (fx.target == FX_OTHERS && c == player)) continue;
        EmitAt(c, def, count);
    }
}

}  // namespace

// ---- car LOD (RE-4: VehicleRenderer::UpdateLOD 0x432500, called once from VehicleModel::PrepareVisible at 0x42BED1).
// The game measures the distance from the active camera controller's eye (0x40D5E0) to the car and maps it to a
// detail value; we hand it a point closer to the eye on the same line, so the game's own thresholds and models
// decide - just at a longer distance (and with a zoomed lens counted as closer).
constexpr uintptr_t kLodCall = 0x42BED1, kLodFn = 0x432500;
constexpr int MODEL_DETAIL = 0xC34;  // VehicleModel+0x3EC (renderer) +0x848: the detail the game chose
typedef void(__fastcall* LodFn)(uintptr_t self, int edx, uintptr_t dir, float* pos);

void __fastcall LodHook(uintptr_t self, int, uintptr_t dir, float* pos) {
    int mode = vis.carLod;
    if (mode > 0 || vis.carLodZoom) {
        float eye[3], fov = 60.0f;
        if (pos && game::DirectorView(dir, eye, &fov) && std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2])) {
            static const float kScale[4] = {1.0f, 0.5f, 0.25f, 0.0f};
            float k = kScale[mode < 0 ? 0 : mode > 3 ? 3 : mode];
            if (vis.carLodZoom && k > 0.0f && fov > 1.0f && fov < 55.0f)  // the picture size of the car, not its distance
                k *= std::tan(fov * 0.5f * 0.017453293f) / std::tan(55.0f * 0.5f * 0.017453293f);
            float e[3] = {eye[0], eye[1], -eye[2]};  // 0x432500 negates the eye's z before measuring
            float q[3];
            for (int i = 0; i < 3; ++i) q[i] = e[i] + (pos[i] - e[i]) * k;
            ((LodFn)kLodFn)(self, 0, dir, q);
            return;
        }
    }
    ((LodFn)kLodFn)(self, 0, dir, pos);
}

// ---- time of day, thunderstorm and lightning (v0.33): only steer the fog and light overrides (render thread) ----
namespace {

// key frames of a day; fog -1 = the track's own fog (colour, density or sky part)
// track = the light on the track itself (bakedlight), noSun = how far sunny patches and hard shadows are gone
struct DayKey { float h; float fog[3]; float dens, sky; float amb; float ambC[3]; float sun; float sunC[3]; float track[3]; float noSun; };
const DayKey kDay[] = {
    {0.0f, {14, 20, 36}, 0.40f, 0.15f, 0.30f, {0.45f, 0.60f, 1.00f}, 0.25f, {0.45f, 0.60f, 1.00f}, {0.52f, 0.58f, 0.78f}, 1.0f},       // midnight
    {4.75f, {18, 24, 44}, 0.40f, 0.14f, 0.32f, {0.50f, 0.62f, 1.00f}, 0.25f, {0.45f, 0.60f, 1.00f}, {0.53f, 0.59f, 0.79f}, 1.0f},      // late night
    {5.9f, {72, 70, 100}, 0.40f, 0.08f, 0.50f, {0.75f, 0.75f, 1.00f}, 0.45f, {0.90f, 0.60f, 0.60f}, {0.70f, 0.68f, 0.84f}, 0.8f},      // dawn
    {6.9f, {215, 150, 110}, 0.35f, 0.03f, 0.75f, {1.00f, 0.70f, 0.50f}, 1.00f, {1.00f, 0.62f, 0.40f}, {1.00f, 0.80f, 0.68f}, 0.3f},    // sunrise
    {9.0f, {-1, -1, -1}, -1.0f, -1.0f, 0.95f, {1.00f, 0.93f, 0.86f}, 1.00f, {1.00f, 0.90f, 0.80f}, {1.02f, 0.98f, 0.93f}, 0.0f},       // morning
    {12.5f, {-1, -1, -1}, -1.0f, -1.0f, 1.00f, {1.00f, 1.00f, 1.00f}, 1.00f, {1.00f, 1.00f, 1.00f}, {1.00f, 1.00f, 1.00f}, 0.0f},      // noon = the track
    {16.5f, {-1, -1, -1}, -1.0f, -1.0f, 1.00f, {1.00f, 0.92f, 0.82f}, 1.05f, {1.00f, 0.88f, 0.75f}, {1.03f, 0.96f, 0.87f}, 0.0f},      // afternoon
    {19.0f, {215, 140, 95}, 0.30f, 0.015f, 0.80f, {1.00f, 0.62f, 0.40f}, 1.10f, {1.00f, 0.62f, 0.40f}, {1.05f, 0.78f, 0.60f}, 0.3f},   // sunset
    {20.25f, {60, 50, 80}, 0.38f, 0.10f, 0.45f, {0.60f, 0.60f, 1.00f}, 0.35f, {0.60f, 0.55f, 0.90f}, {0.68f, 0.64f, 0.82f}, 0.8f},     // dusk
    {21.5f, {14, 20, 36}, 0.40f, 0.15f, 0.30f, {0.45f, 0.60f, 1.00f}, 0.25f, {0.45f, 0.60f, 1.00f}, {0.52f, 0.58f, 0.78f}, 1.0f},      // night
    {24.0f, {14, 20, 36}, 0.40f, 0.15f, 0.30f, {0.45f, 0.60f, 1.00f}, 0.25f, {0.45f, 0.60f, 1.00f}, {0.52f, 0.58f, 0.78f}, 1.0f},
};
constexpr int kDayKeys = sizeof(kDay) / sizeof(kDay[0]);

float g_dayBaseAz = -1.0f;   // the level's sun azimuth = noon
float g_lastSimClock = -1.0f;
bool g_dayLights = false;    // the clock (or the storm) switched the headlights on
float g_stormAmt = 0.0f;     // storm fade 0..1
float g_rainAmt = 0.0f;      // rain fade 0..1 (4 s)
double g_lastAtmos = 0.0, g_flashAt = -10.0, g_nextFlash = 0.0, g_flash2At = -1.0;

float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float Rnd(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }

// brightness envelope of one lightning strike: flash, dim, second flash, decay (~0.6 s)
float FlashEnv(double t) {
    if (t < 0.0) return 0.0f;
    if (t < 0.06) return 1.0f;
    if (t < 0.10) return 0.25f;
    if (t < 0.16) return 0.85f;
    if (t < 0.75) return 0.85f * std::exp(-(float)(t - 0.16) / 0.09f);
    return 0.0f;
}

bool g_snowKind = false;    // what falls is snow (kept while it fades out)
float g_snowCover = 0.0f;   // how far the ground has turned white (0..1)

void UpdateAtmos() {
    double now = util::Seconds();
    float rdt = (float)(now - g_lastAtmos);
    g_lastAtmos = now;
    if (rdt < 0.0f || rdt > 0.5f) rdt = 0.0f;

    // 1. the user's own settings
    Eff e;
    e.fogOn = fog.on, e.fogEnabled = fog.enabled;
    e.r = (float)fog.r, e.g = (float)fog.g, e.b = (float)fog.b, e.density = fog.density, e.sky = fog.sky;
    e.lightOn = light.on;
    const float* ta = kTint[Clampi(light.ambientTint, 0, TINT_COUNT - 1)];
    const float* ts = kTint[Clampi(light.sunTint, 0, TINT_COUNT - 1)];
    for (int i = 0; i < 3; ++i) e.amb[i] = ta[i] * Clampf(light.ambient, 0.0f, 4.0f), e.sun[i] = ts[i] * Clampf(light.sun, 0.0f, 4.0f);
    e.az = light.azimuth, e.el = light.elevation;
    if (light.on) {
        const float* tt = kTint[Clampi(light.trackTint, 0, TINT_COUNT - 1)];
        for (int i = 0; i < 3; ++i) e.track[i] = tt[i] * Clampf(light.track, 0.05f, 2.0f);
        e.noSun = Clampf((0.85f - (0.30f * e.track[0] + 0.59f * e.track[1] + 0.11f * e.track[2])) * 2.2f, 0.0f, 1.0f);
    }

    // the track's own fog (the fog detour hands the original values back after every use)
    int trgb[3] = {128, 128, 128};
    float td = 0.3f, tsky = 0.02f;
    bool tq;
    TrackFog(trgb, td, tsky, tq);

    // 2. time of day
    float simClock = util::ReadOr<float>(game::kSimClock, 0.0f);
    float sdt = g_lastSimClock >= 0.0f ? simClock - g_lastSimClock : 0.0f;
    g_lastSimClock = simClock;
    if (!(sdt > 0.0f && sdt < 1.0f)) sdt = 0.0f;
    bool night = false;
    if (day.on) {
        if (g_dayBaseAz < 0.0f) {
            float az, el;
            g_dayBaseAz = LevelSun(az, el) ? az : 0.0f;
        }
        if (day.run && day.minutes > 0.05f) day.hour += sdt * 24.0f / (day.minutes * 60.0f);
        while (day.hour >= 24.0f) day.hour -= 24.0f;
        while (day.hour < 0.0f) day.hour += 24.0f;
        float h = day.hour;
        int k = 0;
        while (k < kDayKeys - 2 && h >= kDay[k + 1].h) ++k;
        const DayKey &A = kDay[k], &B = kDay[k + 1];
        float t = Clampf((h - A.h) / (B.h - A.h), 0.0f, 1.0f);
        t = t * t * (3.0f - 2.0f * t);
        auto fogOf = [&](const DayKey& K, int c) { return K.fog[c] < 0 ? (float)trgb[c] : K.fog[c]; };
        e.fogOn = e.lightOn = true, e.fogEnabled = true;
        e.r = Lerp(fogOf(A, 0), fogOf(B, 0), t), e.g = Lerp(fogOf(A, 1), fogOf(B, 1), t), e.b = Lerp(fogOf(A, 2), fogOf(B, 2), t);
        e.density = Lerp(A.dens < 0 ? td : A.dens, B.dens < 0 ? td : B.dens, t);
        e.sky = Lerp(A.sky < 0 ? tsky : A.sky, B.sky < 0 ? tsky : B.sky, t);
        for (int i = 0; i < 3; ++i) {
            e.amb[i] = Lerp(A.amb * A.ambC[i], B.amb * B.ambC[i], t);
            e.sun[i] = Lerp(A.sun * A.sunC[i], B.sun * B.sunC[i], t);
            e.track[i] = Lerp(A.track[i], B.track[i], t);
        }
        e.noSun = Lerp(A.noSun, B.noSun, t);
        // the sun rises at 6:30 in the east (base - 90°), stands over the track's own sun direction at noon and sets
        // at 19:30 in the west; the moon takes over from there along the same circle, so the azimuth never jumps
        if (h >= 6.5f && h < 19.5f) {
            float u = (h - 6.5f) / 13.0f;
            e.el = 2.0f + 63.0f * std::sin(3.14159265f * u);
            e.az = g_dayBaseAz - 90.0f + 180.0f * u;
        } else {
            float hn = h < 6.5f ? h + 24.0f : h, u = (hn - 19.5f) / 11.0f;
            e.el = 2.0f + 40.0f * std::sin(3.14159265f * u);
            e.az = g_dayBaseAz + 90.0f + 180.0f * u;
        }
        night = h >= 19.9f || h < 6.2f;
    } else {
        g_dayBaseAz = -1.0f;  // seed again next time (another track)
    }

    // 3. storm: fades in and out over ~3 s, greys and darkens everything, lightning at random; rain alone greys a bit less
    g_stormAmt = Clampf(g_stormAmt + (storm.on ? rdt : -rdt) / 3.0f, 0.0f, 1.0f);
    bool rainWant = rain.on || snow.on || (storm.on && storm.rain);
    if (snow.on) g_snowKind = true;
    else if (rainWant || (g_rainAmt <= 0.0f && g_snowCover <= 0.0f)) g_snowKind = false;
    g_rainAmt = Clampf(g_rainAmt + (rainWant ? rdt : -rdt) / 4.0f, 0.0f, 1.0f);
    float rainGrey = g_snowKind ? (snow.grey ? g_rainAmt * 0.7f : 0.0f) : rain.grey ? g_rainAmt * 0.55f : 0.0f;
    if (g_stormAmt > 0.0f || rainGrey > 0.0f) {
        float a = (std::max)(g_stormAmt * Clampf(storm.dark, 0.0f, 1.0f), rainGrey);
        if (!e.fogOn) {  // start from the track's fog
            e.fogOn = true, e.fogEnabled = true;
            e.r = (float)trgb[0], e.g = (float)trgb[1], e.b = (float)trgb[2], e.density = td, e.sky = tsky;
        }
        e.lightOn = true;
        float grey = (e.r + e.g + e.b) / 3.0f * 0.45f + 30.0f, dim = 0.55f, dimSun = 0.22f, dens = 0.9f;
        if (g_snowKind) {  // snow clouds are bright: the light comes from everywhere, a storm takes it away again
            float dark = g_stormAmt * Clampf(storm.dark, 0.0f, 1.0f);
            grey = (e.r + e.g + e.b) / 3.0f * 0.6f + (night ? 14.0f : 84.0f) * (1.0f - 0.45f * dark);
            dim = 0.92f - 0.25f * dark, dimSun = 0.4f - 0.18f * dark, dens = 0.9f + 0.7f * dark;
        }
        e.r = Lerp(e.r, grey * 0.94f, a * 0.85f), e.g = Lerp(e.g, grey, a * 0.85f), e.b = Lerp(e.b, grey * 1.1f, a * 0.85f);
        e.density = Lerp(e.density, (std::max)(e.density, dens), a);
        e.sky = Lerp(e.sky, (std::max)(e.sky, 0.12f), a);
        static const float kCool[3] = {0.82f, 0.9f, 1.0f};
        for (int i = 0; i < 3; ++i) e.amb[i] *= Lerp(1.0f, dim * kCool[i], a), e.sun[i] *= Lerp(1.0f, dimSun, a);
        // the track under clouds: no sunny patches, cooler and darker (snow clouds stay bright); at night little changes
        static const float kCloud[3] = {0.70f, 0.75f, 0.82f};
        float cloudy = Clampf(a * 1.4f, 0.0f, 1.0f), d = (g_snowKind ? 0.35f * g_stormAmt * Clampf(storm.dark, 0.0f, 1.0f) : a) * (night ? 0.4f : 1.0f);
        for (int i = 0; i < 3; ++i) e.track[i] *= Lerp(1.0f, kCloud[i], d);
        e.noSun = (std::max)(e.noSun, cloudy);
        if (storm.on) {
            if (g_nextFlash <= 0.0) g_nextFlash = now + Rnd(0.3f, 1.0f) * storm.every;
            if (now >= g_nextFlash) {
                g_flashAt = now;
                g_flash2At = rand() % 100 < 35 ? now + Rnd(0.25f, 0.8f) : -1.0;  // sometimes a second strike
                g_nextFlash = now + Rnd(0.4f, 1.6f) * (std::max)(storm.every, 2.0f);
            }
        } else {
            g_nextFlash = 0.0;
        }
        night = night || a > 0.5f;
    } else {
        g_nextFlash = 0.0;
    }
    if (g_flash2At > 0.0 && now >= g_flash2At) g_flashAt = now, g_flash2At = -1.0;

    // 4. lightning: a short burst of light on everything plus a bright, blue-white fog
    float f = FlashEnv(now - g_flashAt);
    if (f > 0.0f) {
        if (!e.fogOn) {
            e.fogOn = true, e.fogEnabled = true;
            e.r = (float)trgb[0], e.g = (float)trgb[1], e.b = (float)trgb[2], e.density = td, e.sky = tsky;
        }
        e.lightOn = true;
        static const float kFlash[3] = {0.86f, 0.92f, 1.0f};
        for (int i = 0; i < 3; ++i) e.amb[i] += f * 2.4f * kFlash[i], e.sun[i] += f * 1.6f * kFlash[i];
        e.r = Lerp(e.r, 226.0f, f * 0.85f), e.g = Lerp(e.g, 232.0f, f * 0.85f), e.b = Lerp(e.b, 255.0f, f * 0.85f);
        e.sky = Lerp(e.sky, (std::max)(e.sky, 0.2f), f);
    }

    // headlights from dusk to dawn and in a storm, unless the user already chose a headlight setting
    bool wantLights = (day.on || storm.on || rainWant) && day.autoLights && night;
    if (wantLights && !g_dayLights && vis.headlights == 0) vis.headlights = 2, g_dayLights = true;
    if (!wantLights && g_dayLights) {
        if (vis.headlights == 2) vis.headlights = 0;
        g_dayLights = false;
    }
    g_eff = e;
}

// ---- rain (v0.33) ----
// One more car-particle definition, kept in our own memory: the game zeroes its table at every unload while screen
// splatters may still point at a definition (their aging divides by its splatter life). Streaky like the sparks, with
// no speed, gravity, drag, growth or colour change of its own: the game only draws it. The drops are moved here once
// per drawn frame (the game moves its particles at 30 Hz, streaks would flicker) inside a box around the camera that is
// really drawn, mostly in front of it, and wrap around when the camera moves - so it also rains around the freecam.
// Every placement asks the ground below for its height and acoustic code: drops stop on the ground (and on bridges)
// and stay away where it is covered (tunnels). Lens drops are the game's own screen splatters (DrawViewport 0x41D760):
// a particle 0..2 m behind the camera inside the screen box leaves one with chance def+0x8C per frame.
constexpr int RAIN_MAX = 3000, RAIN_LIFE = 24, RAIN_ID = 0x40;  // id > 0x13: no per-emitter splatter count; short life:
                                                                // when the pool is full the game's own effects win
constexpr uintptr_t kArtTable = 0x6E1E08, kEmitterTable = 0x65D978;
constexpr int POOL_STRIDE = 0x7C, ART_N = 32, ART_STRIDE = 0x10;

// ---- a bigger particle pool (v0.34) ----
// CarParticle keeps all its particles in one static array: 450 x 0x7C at 0x6D42B0 up to 0x6E1CA8 (the 64 bytes there
// are a matrix of its own, used by the draw). Only the particle code addresses the array, always by immediates: the base
// (and base +0xC / +0x18 / +0x78 where a loop starts at a field), the end (and end +0x78), the count 450 in two loops
// (CarParticle::Update, DrawViewport) and its size 0xD9F8 in the three resets. A full sweep of the code finds no other
// reference and the data holds no pointer into it. The draw batches through the engine's vertex buffer, which flushes
// itself every 16,384 vertices, so any count draws. Moved once at start, while no race runs.
constexpr uintptr_t kGamePool = 0x6D42B0, kGamePoolEnd = 0x6E1CA8;
constexpr int GAME_POOL_N = 450, BIG_POOL = 4096;
uintptr_t g_pool = kGamePool;
int g_poolN = GAME_POOL_N;
int g_poolFree = GAME_POOL_N;
struct PoolImm { uintptr_t at; uint32_t was; char kind; };  // b: base + offset, e: end + offset, n: count, s: size in bytes
const PoolImm kPoolImms[] = {
    {0x41C731, 0x6D42B0, 'b'}, {0x41C752, 0x6E1CA8, 'e'}, {0x41C75D, 0x6D42B0, 'b'},  // Spawn: free (or oldest) slot
    {0x41D045, 0x6D42C8, 'b'}, {0x41D04D, 0x6D42B0, 'b'}, {0x41D054, 0x6D42BC, 'b'}, {0x41D05E, 0x1C2, 'n'},  // Update
    {0x41D447, 0x6D42B0, 'b'}, {0x41D462, 0x6E1CA8, 'e'},  // 0x41D440: forget the streak starts of one view
    {0x41D802, 0x6D42B0, 'b'}, {0x41D807, 0x1C2, 'n'}, {0x41D8B4, 0x6D4328, 'b'}, {0x41DCC1, 0x6E1D20, 'e'},  // DrawViewport
    {0x41E701, 0xD9F8, 's'}, {0x41E706, 0x6D42B0, 'b'}, {0x41E931, 0xD9F8, 's'}, {0x41E936, 0x6D42B0, 'b'},  // resets
    {0x41E973, 0xD9F8, 's'}, {0x41E97A, 0x6D42B0, 'b'},
};

void BigPool() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    for (const PoolImm& m : kPoolImms)
        if (util::ReadOr<uint32_t>(m.at, 0) != m.was) {
            util::Log("Partikel: Pool-Verweis an %08X unbekannt - bleibt bei %d", (unsigned)m.at, GAME_POOL_N);
            return;
        }
    uint8_t* mem = (uint8_t*)VirtualAlloc(nullptr, (size_t)BIG_POOL * POOL_STRIDE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem) {
        util::Log("Partikel: kein Speicher für den großen Pool - bleibt bei %d", GAME_POOL_N);
        return;
    }
    uintptr_t nb = (uintptr_t)mem, ne = nb + (uintptr_t)BIG_POOL * POOL_STRIDE;
    if ((nb ^ (ne - 1)) & 0x80000000u) {  // the loops compare addresses signed (jl): the block may not cross 2 GB
        VirtualFree(mem, 0, MEM_RELEASE);
        util::Log("Partikel: Speicher liegt über der 2-GB-Grenze - bleibt bei %d", GAME_POOL_N);
        return;
    }
    memcpy(mem, (const void*)kGamePool, (size_t)GAME_POOL_N * POOL_STRIDE);  // whatever lives there (normally nothing yet)
    for (const PoolImm& m : kPoolImms) {
        uint32_t v = m.kind == 'b' ? (uint32_t)(nb + (m.was - kGamePool))
                   : m.kind == 'e' ? (uint32_t)(ne + (m.was - kGamePoolEnd))
                   : m.kind == 'n' ? (uint32_t)BIG_POOL
                                   : (uint32_t)(BIG_POOL * POOL_STRIDE);
        game::WriteCode(m.at, &v, 4);
    }
    g_pool = nb, g_poolN = BIG_POOL, g_poolFree = BIG_POOL;
    util::Log("Partikel: Pool von %d auf %d Plätze vergrößert (%08X, %.0f KB, %d Stellen im Code)", GAME_POOL_N, BIG_POOL, (unsigned)nb,
              BIG_POOL * POOL_STRIDE / 1024.0, (int)(sizeof(kPoolImms) / sizeof(kPoolImms[0])));
}
constexpr int P_DEF = 0x00, P_LIFE = 0x04, P_POS = 0x0C, P_SIZE = 0x24, P_GROW = 0x2C, P_SPIN = 0x30, P_COL = 0x48, P_PREV = 0x58, P_SEEN = 0x70;  // P_PREV / P_SEEN: per view (0x0C / 1 byte)
constexpr int ZONE_COVERED = 4;
alignas(16) uint8_t g_rainDef[DEF_STRIDE];
alignas(16) uint8_t g_flakeDef[DEF_STRIDE];  // the same without streaks: the game draws it as a round picture (0x41DD60)
const char kRainName[] = "emitter_rain";
struct Drop { uintptr_t slot; float p[3], floorY, k, tip[3]; bool hidden, midAir, tipSet; };
Drop g_drop[RAIN_MAX];
int g_dropN = 0, g_rainWant = 0;
bool g_fellSnow = false;  // what the particles in g_drop are
RainCfg g_fall;           // the rain, or the snow in the rain's terms
uint8_t g_mine[BIG_POOL];
float g_rainClock = -1.0f, g_lensAcc = 0.0f;
bool g_rainCovered = false, g_rainDefOk = false, g_rainLodOk = true, g_rainLensOk = false, g_lensEver = false, g_rainFailed = false;
bool g_rainLogged = false, g_rainSpawnLogged = false;
// long streaks: we write the streak start ourselves; checked first against what the game's own draw stores
int g_streakGood = 0, g_streakBad = 0, g_streakState = 0;  // 0 checking, 1 confirmed, -1 off (mismatch)
double g_camT = 0.0;
float g_camPrev[3], g_camVel[3];
bool g_camHave = false;
float g_streakErr[6];
unsigned g_rainSeed = 0x2545F491u;

float Frand() {  // own generator: the game's GameRandom stays untouched
    g_rainSeed = g_rainSeed * 1664525u + 1013904223u;
    return (float)(g_rainSeed >> 8) * (1.0f / 16777216.0f);
}
float Smooth(float a, float b, float x) {
    float t = Clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
uint32_t Argb(float a, float r, float g, float b) {
    return ((uint32_t)Clampi((int)a, 0, 255) << 24) | ((uint32_t)Clampi((int)r, 0, 255) << 16) | ((uint32_t)Clampi((int)g, 0, 255) << 8) |
           (uint32_t)Clampi((int)b, 0, 255);
}

// the art entry of texture "00nn" (the particle loader makes one per texture of particle.fsh and carfx.fsh: name,
// +8 texture, +0xC draw list)
uintptr_t ArtEntry(int tex) {
    char want[8];
    sprintf_s(want, "%04d", tex);
    for (int i = 0; i < ART_N; ++i) {
        uintptr_t a = kArtTable + i * ART_STRIDE;
        char nm[8];
        if (!util::Read(a, nm) || !util::ReadOr<uintptr_t>(a + 8, 0)) continue;
        if (memcmp(nm, want, 4) == 0 && nm[4] == 0) return a;
    }
    return 0;
}

// written every frame (cheap, and a new level brings new art): material of a loaded emitter (water first), our
// texture and colour, the splatter fields for the lens
bool BuildRainDef(uint32_t argb, uint32_t lensArgb) {
    uintptr_t water = FindEmitter(7), base = water;
    for (int id = 1; !base && id <= FX_EMITTERS; ++id) base = FindEmitter(id);
    if (!base) return false;
    uintptr_t mat = util::ReadOr<uintptr_t>(base + 0x60, 0), smat = util::ReadOr<uintptr_t>(base + 0x7C, 0);
    // No emitter of the game has splatters in its data (+0x7C/+0x90 are only set when the ini names a `splatterArt`,
    // and none does - log 21.12.). The material itself is fixed: the loader's emitter table 0x65D978 (16 B: name, id,
    // material, splatter material) gives every emitter 0x6E1D30, built at start-up (0x41C620).
    if (!smat)
        for (uintptr_t e = kEmitterTable; e < kEmitterTable + 32 * 16; e += 16) {
            if (!util::ReadOr<uintptr_t>(e, 0)) break;
            if (util::ReadOr<int>(e + 4, 0) != 7) continue;  // emitter_water
            uintptr_t m = util::ReadOr<uintptr_t>(e + 12, 0);
            if (m >= 0x6E1C00 && m < 0x6E1E00) smat = m;
            break;
        }
    uintptr_t art = g_fall.art < 0 ? (water ? util::ReadOr<uintptr_t>(water + 0x6C, 0) : 0) : ArtEntry(g_fall.art);
    if (!art || !util::ReadOr<uintptr_t>(art + 8, 0)) art = ArtEntry(3);
    if (!mat || !art) return false;
    uintptr_t lensArt = 0;
    if (g_fall.lensArt < 0 && water && util::ReadOr<int>(water + 0x74, 0) > 0) lensArt = util::ReadOr<uintptr_t>(water + 0x90, 0);
    if (!lensArt || !util::ReadOr<uintptr_t>(lensArt + 8, 0)) lensArt = ArtEntry(g_fall.lensArt < 0 ? 3 : g_fall.lensArt);
    uint8_t* d = g_rainDef;
    auto I = [d](int off, uint32_t v) { memcpy(d + off, &v, 4); };
    auto F = [d](int off, float v) { memcpy(d + off, &v, 4); };
    I(0x00, (uint32_t)(uintptr_t)kRainName);
    I(0x04, RAIN_ID), I(0x08, 1), I(0x0C, RAIN_LIFE);
    F(0x40, 1.0f);                                             // drag: none (the speeds stay 0)
    F(0x48, Clampf(g_fall.size, 0.003f, 0.2f)), F(0x50, 0.35f);  // width, variance
    I(0x54, argb), I(0x58, argb);                              // start = end: the game leaves the colour alone
    I(0x60, (uint32_t)mat), F(0x64, 1.0f), F(0x68, 80.0f), I(0x6C, (uint32_t)art);
    // the splatter fields stay valid once set (the aging divides by +0x78); the lens switch is only the count
    if (lensArt && smat) {
        I(0x78, 40), I(0x7C, (uint32_t)smat), F(0x80, Clampf(g_fall.lensSize, 0.02f, 0.4f)), F(0x84, 0.0f);
        I(0x88, lensArgb), F(0x8C, 0.12f), I(0x90, (uint32_t)lensArt), I(0x94, 50);
        g_lensEver = true;
    }
    g_rainLensOk = g_lensEver && lensArt && smat;
    I(0x74, g_fall.lens && g_rainLensOk ? 1 : 0);
    memcpy(g_flakeDef, g_rainDef, sizeof(g_flakeDef));
    memset(g_flakeDef + 0x64, 0, 4);
    if (!g_rainLogged) {
        g_rainLogged = true;
        char an[8] = {}, ln[8] = {};
        util::Read(art, an), an[7] = 0;
        if (lensArt) util::Read(lensArt, ln), ln[7] = 0;
        util::Log("Regen: eigene Partikel-Definition bei %08X (Material %08X, Textur '%s', Linse '%s', Spritzer-Material %08X)",
                  (unsigned)(uintptr_t)g_rainDef, (unsigned)mat, an, ln, (unsigned)smat);
        if (water)
            util::Log("Regen: Wasser-Emitter hat %d Spritzer, Leben %d, Größe %.3f, ARGB %08X, Chance %.2f, Textur-Eintrag %08X, streaky %.1f",
                      util::ReadOr<int>(water + 0x74, 0), util::ReadOr<int>(water + 0x78, 0), util::ReadOr<float>(water + 0x80, 0.0f),
                      util::ReadOr<unsigned>(water + 0x88, 0), util::ReadOr<float>(water + 0x8C, 0.0f), util::ReadOr<unsigned>(water + 0x90, 0),
                      util::ReadOr<float>(water + 0x64, 0.0f));
    }
    return true;
}

// ground height and cover below a drop (the ground query is in game space: renderer z negated)
void Probe(Drop& d, float bottom) {
    float q[3] = {d.p[0], d.p[1], -d.p[2]}, gy = 0.0f;
    int z = game::GroundZone(q, &gy);
    d.hidden = z == ZONE_COVERED;
    if (z >= 0 && std::isfinite(gy)) {
        d.floorY = (std::max)(gy, bottom);
        d.midAir = gy < bottom;
    } else {
        d.floorY = bottom, d.midAir = true;
    }
}

bool AddDrop(const Drop& tmp) {
    if (g_dropN >= RAIN_MAX) return false;
    static const float kDown[3] = {0.0f, -1.0f, 0.0f};
    void* r = ((SpawnFn)kSpawnParticle)((uintptr_t)g_rainDef, tmp.p, 1.0f, kDown, (const float*)kZeroVec, (const float*)kZeroVec, 0, 0);
    if (!r) return false;
    uintptr_t s = (uintptr_t)r;
    int k = (int)((s - g_pool) / POOL_STRIDE);
    if (s < g_pool || k >= g_poolN) return false;
    if (g_mine[k]) return true;  // took one of our own drops: that one goes on with its own position
    g_mine[k] = 1;
    Drop& d = g_drop[g_dropN++];
    d = tmp;
    d.slot = s;
    d.k = 0.85f + 0.3f * Frand();
    return true;
}

void RainReset() {
    g_dropN = 0, g_rainWant = 0;
    memset(g_mine, 0, sizeof(g_mine));
    g_rainClock = -1.0f, g_lensAcc = 0.0f, g_rainCovered = false;
    g_camHave = false, g_camT = 0.0;
}

// what falls right now: the rain's settings, or the snow's
void SetFall() {
    g_fall = rain;
    if (!g_snowKind) return;
    g_fall.maxDrops = snow.maxFlakes, g_fall.amount = snow.amount, g_fall.radius = snow.radius;
    g_fall.speed = snow.speed, g_fall.size = snow.size, g_fall.opacity = snow.opacity, g_fall.art = snow.art;
    g_fall.wind = snow.wind, g_fall.windDir = snow.windDir, g_fall.lens = false, g_fall.motion = 1.0f;
    g_fall.streak = (std::max)(0.02f, snow.speed / 45.0f);  // a flake's streak: what it does in 1/45 s
}

void RainFrame(uintptr_t L) {
    SetFall();
    if (g_fellSnow != g_snowKind) {  // from rain to snow or back: the old ones go at once
        for (int i = 0; i < g_dropN; ++i) {
            uintptr_t s = g_drop[i].slot, own = *(uintptr_t*)(s + P_DEF);
            if (own == (uintptr_t)g_rainDef || own == (uintptr_t)g_flakeDef) *(short*)(s + P_LIFE) = 0;
        }
        g_dropN = 0;
        memset(g_mine, 0, sizeof(g_mine));
        g_fellSnow = g_snowKind;
    }
    const bool flakes = g_snowKind;
    float simClock = util::ReadOr<float>(game::kSimClock, 0.0f);
    float sdt = g_rainClock >= 0.0f ? simClock - g_rainClock : 0.0f;
    g_rainClock = simClock;
    if (!(sdt > 0.0f && sdt < 0.25f)) sdt = 0.0f;
    g_rainWant = (int)(Clampi(g_fall.maxDrops, 20, RAIN_MAX) * Clampf(g_fall.amount, 0.05f, 1.0f) * g_rainAmt + 0.5f);
    if (g_rainWant == 0 && g_dropN == 0) {
        g_rainCovered = false, g_lensAcc = 0.0f;
        return;
    }
    g_rainLodOk = L && util::ReadOr<uint8_t>(L + 0x14, 0) && (util::ReadOr<uint8_t>(L + 0x0D, 0) || util::ReadOr<uint8_t>(L + 0x0E, 0));

    // colour: the light of the scene (fog colour, also through lightning), lifted toward a cool grey
    float fr = 128.0f, fg = 128.0f, fb = 128.0f;
    if (g_eff.fogOn) {
        fr = g_eff.r, fg = g_eff.g, fb = g_eff.b;
    } else {
        int t[3];
        float dd, ss;
        bool qq;
        if (TrackFog(t, dd, ss, qq)) fr = (float)t[0], fg = (float)t[1], fb = (float)t[2];
    }
    float lift = 0.35f + 0.65f * std::sqrt(Clampf((fr + fg + fb) / 765.0f, 0.0f, 1.0f));
    // brighter than the fog behind them (test 21.12.: barely visible against the fog colour)
    float cr = Lerp(fr, 240.0f * lift, 0.85f), cg = Lerp(fg, 245.0f * lift, 0.85f), cb = Lerp(fb, 255.0f * lift, 0.85f);
    float baseA = Clampf(g_fall.opacity, 0.05f, 1.0f) * 255.0f;
    if (flakes) cr = Lerp(fr, 255.0f, 0.55f + 0.4f * lift), cg = Lerp(fg, 255.0f, 0.55f + 0.4f * lift), cb = Lerp(fb, 255.0f, 0.58f + 0.4f * lift);
    uint32_t argb = Argb(baseA, cr, cg, cb);
    g_rainDefOk = BuildRainDef(argb, Argb(150.0f, Lerp(cr, 255.0f, 0.35f), Lerp(cg, 255.0f, 0.35f), Lerp(cb, 255.0f, 0.35f)));
    if (!g_rainDefOk) return;  // our drops die on their own (short life)

    float eye[3], tgt[3], up[3];
    if (!game::RenderedView(eye, tgt, up)) return;
    float ge;
    g_rainCovered = game::GroundZone(eye, &ge) == ZONE_COVERED;
    // camera frame in renderer space (z negated)
    float C[3] = {eye[0], eye[1], -eye[2]};
    float f[3] = {tgt[0] - eye[0], tgt[1] - eye[1], -(tgt[2] - eye[2])};
    float u[3] = {up[0], up[1], -up[2]};
    float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (!(fl > 1e-4f)) f[0] = 0.0f, f[1] = 0.0f, f[2] = 1.0f, fl = 1.0f;
    for (float& v : f) v /= fl;
    float uf = u[0] * f[0] + u[1] * f[1] + u[2] * f[2];
    for (int i = 0; i < 3; ++i) u[i] -= f[i] * uf;
    float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!(ul > 1e-4f)) u[0] = 0.0f, u[1] = 1.0f, u[2] = 0.0f, ul = 1.0f;
    for (float& v : u) v /= ul;
    float r[3] = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]};
    // the game's own camera rows for particles (FUN_0040c630): F = target - eye, R = up x F, U = F x R in game space
    // (a x b = 0x600C1E); DrawViewport negates z and takes -F. The streak start the draw keeps per particle (+0x58,
    // view 0) is (d.R, d.U, d.-F) of particle minus eye (transpose 0x5FF4B0); the streak runs from there to the
    // particle (0x41E3B0), drawn while that third value (depth, + = behind) is below 1.
    float gF[3] = {tgt[0] - eye[0], tgt[1] - eye[1], tgt[2] - eye[2]};
    float gFl = std::sqrt(gF[0] * gF[0] + gF[1] * gF[1] + gF[2] * gF[2]);
    if (!(gFl > 1e-4f)) gF[0] = 0.0f, gF[1] = 0.0f, gF[2] = 1.0f, gFl = 1.0f;
    for (float& v : gF) v /= gFl;
    float gR[3] = {up[1] * gF[2] - up[2] * gF[1], up[2] * gF[0] - up[0] * gF[2], up[0] * gF[1] - up[1] * gF[0]};
    float gRl = std::sqrt(gR[0] * gR[0] + gR[1] * gR[1] + gR[2] * gR[2]);
    bool camOk = gRl > 1e-4f;
    if (camOk) for (float& v : gR) v /= gRl;
    float gU[3] = {gF[1] * gR[2] - gF[2] * gR[1], gF[2] * gR[0] - gF[0] * gR[2], gF[0] * gR[1] - gF[1] * gR[0]};
    const float MR[3] = {gR[0], gR[1], -gR[2]}, MU[3] = {gU[0], gU[1], -gU[2]}, MB[3] = {-gF[0], -gF[1], gF[2]};
    auto CamSpace = [&](const float w[3], float o[3]) {
        float t[3] = {w[0] - C[0], w[1] - C[1], w[2] - C[2]};
        o[0] = t[0] * MR[0] + t[1] * MR[1] + t[2] * MR[2];
        o[1] = t[0] * MU[0] + t[1] * MU[1] + t[2] * MU[2];
        o[2] = t[0] * MB[0] + t[1] * MB[1] + t[2] * MB[2];
    };
    float streakLen = Clampf(g_fall.streak, 0.0f, 4.0f);
    bool longStreaks = camOk && streakLen > 0.01f && g_streakState >= 0;
    // camera speed (real time, smoothed): a streak is what the drop does relative to the camera over a short
    // "exposure" - standing still they fall straight, driving they rush at you (like the game's own one-frame streak,
    // only longer)
    double rnow = util::Seconds();
    float rdt = g_camT > 0.0 ? (float)(rnow - g_camT) : 0.0f;
    g_camT = rnow;
    {
        float dC[3] = {C[0] - g_camPrev[0], C[1] - g_camPrev[1], C[2] - g_camPrev[2]};
        float jumpD = std::sqrt(dC[0] * dC[0] + dC[1] * dC[1] + dC[2] * dC[2]);
        bool ok = g_camHave && rdt > 0.002f && rdt < 0.2f && jumpD < 15.0f;
        for (int a = 0; a < 3; ++a) {
            float v = ok ? Clampf(dC[a] / rdt, -90.0f, 90.0f) : 0.0f;
            g_camVel[a] = ok ? g_camVel[a] + (v - g_camVel[a]) * (std::min)(1.0f, rdt * 12.0f) : 0.0f;
            g_camPrev[a] = C[a];
        }
        g_camHave = true;
    }
    float motion = Clampf(g_fall.motion, 0.0f, 2.0f);

    // the box: mostly in front of the camera (what is behind is not seen), from the ground to a few metres above
    float R = Clampf(g_fall.radius, 5.0f, 20.0f), top = C[1] + 6.0f, bottom = C[1] - 7.0f;
    float fh[2] = {f[0], f[2]}, fhl = std::sqrt(fh[0] * fh[0] + fh[1] * fh[1]);
    float shift = fhl > 0.2f ? 0.55f * R : 0.0f;
    float B[3] = {C[0] + (fhl > 0.2f ? fh[0] / fhl * shift : 0.0f), 0.0f, C[2] + (fhl > 0.2f ? fh[1] / fhl * shift : 0.0f)};
    float wind = Clampf(g_fall.wind, 0.0f, 40.0f) + (storm.on ? (flakes ? 9.0f : 3.0f) * g_stormAmt : 0.0f), wa = g_fall.windDir * 0.01745329f;
    float wx = std::sin(wa) * wind, wz = -std::cos(wa) * wind, fall = Clampf(g_fall.speed, flakes ? 0.3f : 2.0f, 40.0f);
    uintptr_t def = (uintptr_t)g_rainDef, round = (uintptr_t)g_flakeDef;
    float vl = std::sqrt(wx * wx + fall * fall + wz * wz), vd[3] = {wx / vl, -fall / vl, wz / vl};  // fall direction

    for (int i = g_dropN - 1; i >= 0; --i) {
        Drop& d = g_drop[i];
        uintptr_t s = d.slot;
        int k = (int)((s - g_pool) / POOL_STRIDE);
        uintptr_t own = *(uintptr_t*)(s + P_DEF);
        if ((own != def && own != round) || *(short*)(s + P_LIFE) == 0) {  // the game took the slot
            g_mine[k] = 0;
            g_drop[i] = g_drop[--g_dropN];
            continue;
        }
        // did the game's draw store what we expect? (where it kept our start, it did not draw the drop)
        if (g_streakState == 0 && camOk && d.tipSet && !d.hidden && *(uint8_t*)(s + P_SEEN) == 1) {
            const float* st = (const float*)(s + P_PREV);
            bool untouched = std::fabs(st[0] - d.tip[0]) < 1e-4f && std::fabs(st[1] - d.tip[1]) < 1e-4f && std::fabs(st[2] - d.tip[2]) < 1e-4f;
            if (!untouched) {
                float want[3];
                CamSpace(d.p, want);
                float err = (std::max)((std::max)(std::fabs(st[0] - want[0]), std::fabs(st[1] - want[1])), std::fabs(st[2] - want[2]));
                if (err < 0.05f) ++g_streakGood;
                else if (++g_streakBad <= 1)
                    for (int a = 0; a < 3; ++a) g_streakErr[a] = st[a], g_streakErr[a + 3] = want[a];
            }
            if (g_streakGood + g_streakBad >= 300) {
                g_streakState = g_streakGood >= 240 ? 1 : -1;
                util::Log("Regen: lange Schlieren %s (%d von %d Proben passen%s)", g_streakState > 0 ? "bestätigt" : "aus - Kamera-Rechnung passt nicht",
                          g_streakGood, g_streakGood + g_streakBad, g_streakBad ? "" : ", alle");
                if (g_streakBad)
                    util::Log("Regen: Beispiel Spiel %.3f %.3f %.3f / erwartet %.3f %.3f %.3f", g_streakErr[0], g_streakErr[1], g_streakErr[2],
                              g_streakErr[3], g_streakErr[4], g_streakErr[5]);
                if (g_streakState < 0) longStreaks = false;
            }
        }
        d.tipSet = false;
        float vx = wx, vy = fall * d.k, vz = wz, var = 1.0f;
        if (flakes) {  // every flake has its own size, speed and way of drifting (from its slot, so it keeps them)
            float q = (float)((k * 40503u) & 0xFFFF) / 65536.0f, ph = q * 6.2831853f;
            var = 0.55f + 0.9f * q * q + 0.2f * (d.k - 1.0f);
            vy *= 0.75f + 0.5f * q;
            vx += snow.sway * std::sin(simClock * (1.1f + q) + ph), vz += snow.sway * std::cos(simClock * (0.9f + 0.7f * q) + ph * 1.7f);
        }
        d.p[0] += vx * sdt, d.p[1] -= vy * sdt, d.p[2] += vz * sdt;
        bool jump = false;
        for (int a = 0; a < 3; a += 2) {  // wrap around the box when the camera moves on
            float rel = d.p[a] - B[a];
            if (rel > R || rel < -R) {
                rel -= 2.0f * R * std::floor((rel + R) / (2.0f * R));
                d.p[a] = B[a] + rel;
                jump = true;
            }
        }
        if (jump) Probe(d, bottom);
        if (d.p[1] < d.floorY || d.p[1] > top + 2.0f || d.p[1] < bottom - 2.0f) {
            if (g_dropN > g_rainWant) {  // the rain eases off: drops that land are gone
                *(short*)(s + P_LIFE) = 0;
                g_mine[k] = 0;
                g_drop[i] = g_drop[--g_dropN];
                continue;
            }
            bool jumped = d.p[1] > top + 2.0f || d.p[1] < bottom - 2.0f;  // the camera jumped up or down
            d.p[0] = B[0] + (Frand() * 2.0f - 1.0f) * R, d.p[2] = B[2] + (Frand() * 2.0f - 1.0f) * R;
            d.p[1] = jumped ? bottom + Frand() * (top - bottom) : top - 2.0f * Frand();
            Probe(d, bottom);
            if (d.p[1] < d.floorY) d.p[1] = d.floorY + Frand() * (std::max)(top - d.floorY, 0.5f);
            jump = true;
        }
        float* sp = (float*)(s + P_POS);
        if (d.hidden) {  // covered: parked far below, never drawn, no splatter
            sp[0] = C[0], sp[1] = C[1] - 400.0f, sp[2] = C[2];
            *(uint16_t*)(s + P_SEEN) = 0;
        } else {
            sp[0] = d.p[0], sp[1] = d.p[1], sp[2] = d.p[2];
            float here[3];
            CamSpace(d.p, here);
            bool streak = longStreaks;
            if (flakes) {  // a round flake; only when it flies past fast it smears into a short streak
                float half = Clampf(g_fall.size, 0.003f, 0.2f) * var, rx = vx - g_camVel[0], ry = -vy - g_camVel[1], rz = vz - g_camVel[2];
                streak = longStreaks && here[2] <= -0.6f && std::sqrt(rx * rx + ry * ry + rz * rz) * (streakLen / fall) > 5.0f * half;
                *(uintptr_t*)(s + P_DEF) = streak ? def : round;
                ((float*)(s + P_SIZE))[0] = ((float*)(s + P_SIZE))[1] = streak ? half * 0.7f : half;
                *(float*)(s + P_GROW) = 0.0f;
                *(float*)(s + P_SPIN) = d.k * 7.0f + simClock * (d.k - 1.0f) * 2.5f;
            }
            if (streak && here[2] > -0.6f) {
                // at or behind the camera: no streak of ours - the game's draw then takes its "not drawn" path,
                // where a drop 0..2 m behind the camera leaves a splatter on the lens
                *(uint16_t*)(s + P_SEEN) = 0;
            } else if (streak) {
                // start = where the drop was, seen from the moving camera, one exposure ago (T = length / fall speed)
                float T = streakLen / fall, w[3], len2 = 0.0f;
                float rel[3] = {vx - g_camVel[0] * motion, -vy - g_camVel[1] * motion, vz - g_camVel[2] * motion};
                for (int a = 0; a < 3; ++a) w[a] = -rel[a] * T, len2 += w[a] * w[a];
                float maxLen = (std::min)(6.0f, (std::max)(1.0f, streakLen * 5.0f));
                if (len2 > maxLen * maxLen) {
                    float k = maxLen / std::sqrt(len2);
                    for (float& v : w) v *= k;
                }
                for (int a = 0; a < 3; ++a) w[a] += d.p[a];
                CamSpace(w, d.tip);
                memcpy((void*)(s + P_PREV), d.tip, sizeof(d.tip));
                *(uint8_t*)(s + P_SEEN) = 1;
                d.tipSet = true;
            } else if (jump) {
                *(uint16_t*)(s + P_SEEN) = 0;  // no streak across the box
            }
        }
        *(short*)(s + P_LIFE) = RAIN_LIFE;
        float ex = std::fabs(d.p[0] - B[0]), ez = std::fabs(d.p[2] - B[2]);
        float fade = (1.0f - Smooth(0.72f * R, R, ex)) * (1.0f - Smooth(0.72f * R, R, ez)) * (1.0f - Smooth(top - 2.5f, top, d.p[1]));
        if (d.midAir) fade *= Smooth(bottom, bottom + 2.5f, d.p[1]);
        if (flakes) {  // no big blobs right in front of the lens
            float dx = d.p[0] - C[0], dy = d.p[1] - C[1], dz = d.p[2] - C[2];
            fade *= Smooth(0.5f, 2.0f, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        *(uint32_t*)(s + P_COL) = (argb & 0x00FFFFFFu) | ((uint32_t)(baseA * fade) << 24);
    }

    // new drops up to the wanted number: anywhere in the box (the first fill), above the ground below them; only into
    // free pool slots, some always left free (32 of the game's 450, 256 of the big pool), so the game's own effects
    // (spray, sparks, smoke) never lose theirs
    int freeSlots = 0;
    for (int k = 0; k < g_poolN; ++k)
        if (*(short*)(g_pool + k * POOL_STRIDE + P_LIFE) <= 0) ++freeSlots;
    g_poolFree = freeSlots;
    int add = (std::min)((std::min)(g_rainWant - g_dropN, 60), freeSlots - (std::max)(32, g_poolN / 16));
    for (int n = 0; n < add && g_rainLodOk; ++n) {
        Drop t = {};
        t.p[0] = B[0] + (Frand() * 2.0f - 1.0f) * R, t.p[2] = B[2] + (Frand() * 2.0f - 1.0f) * R, t.p[1] = top;
        Probe(t, bottom);
        t.p[1] = t.floorY + Frand() * (std::max)(top - t.floorY, 0.5f);
        if (!AddDrop(t)) {
            if (!g_rainSpawnLogged) g_rainSpawnLogged = true, util::Log("Regen: das Spiel nimmt gerade keine Partikel an (Auto-Partikel aus?)");
            break;
        }
    }
    // drops for the lens: right behind the camera, at the top of the screen box, so they fall through all of it
    if (g_fall.lens && g_rainLensOk && !g_rainCovered && g_rainAmt > 0.0f && g_rainLodOk)
        g_lensAcc += Clampf(g_fall.lensRate, 0.0f, 10.0f) * sdt * g_rainAmt;
    else
        g_lensAcc = 0.0f;
    while (g_lensAcc >= 1.0f) {
        g_lensAcc -= 1.0f;
        float back = 0.4f + 1.3f * Frand(), side = (Frand() * 2.0f - 1.0f) * 0.8f, upo = 0.7f + 0.2f * Frand();
        Drop t = {};
        for (int i = 0; i < 3; ++i) t.p[i] = C[i] - f[i] * back + r[i] * side + u[i] * upo;
        Probe(t, bottom);
        if (t.p[1] < t.floorY) continue;
        AddDrop(t);
    }
}

void SafeRainFrame(uintptr_t L) {
    if (g_rainFailed) return;
    __try {
        RainFrame(L);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_rainFailed = true;
        util::Log("Regen: abgebrochen (Ausnahme) - Regen bleibt bis zum Neustart aus");
    }
}

// ---- snow (v0.35) ----
// particle.mpb has a finished record "emitter_snow", but the loader's list of names (0x65D978: name, id, material, splatter
// material, up to a zero row) leaves it out. CarParticle::LoadDefinitions 0x41ED00 is the only code that uses the list, by
// two immediates: it gets a copy with one more row before the first race. The record's picture is the mud one ("0007"), so
// it gets the soft cloud and white here; how it flies stays as the developers left it.
constexpr int SNOW_ID = 0x41, POWDER_ID = 0x42, EMITTER_ROWS = 19;  // the same record twice: thrown grains and a low cloud
constexpr uintptr_t kListImmA = 0x41EDC7, kListImmB = 0x41EDD0;
uint32_t g_emitterList[(EMITTER_ROWS + 3) * 4];
const char kSnowName[] = "emitter_snow";
bool g_snowListed = false, g_snowEmitterLogged = false;

void InstallSnowEmitter() {
    if (util::ReadOr<uint32_t>(kListImmA, 0) != kEmitterTable || util::ReadOr<uint32_t>(kListImmB, 0) != kEmitterTable) {
        util::Log("Schnee: Partikel-Liste des Spiels unerwartet - ohne emitter_snow");
        return;
    }
    memset(g_emitterList, 0, sizeof(g_emitterList));
    memcpy(g_emitterList, (const void*)kEmitterTable, EMITTER_ROWS * 16);
    uint32_t* last = g_emitterList + (EMITTER_ROWS - 1) * 4;
    if (!last[0] || last[1] != EMITTER_ROWS || *(const uint32_t*)(kEmitterTable + EMITTER_ROWS * 16) != 0) {
        util::Log("Schnee: Partikel-Liste hat nicht %d Zeilen - ohne emitter_snow", EMITTER_ROWS);
        return;
    }
    for (int i = 0; i < 2; ++i) {
        uint32_t* r = last + 4 + i * 4;
        r[0] = (uint32_t)(uintptr_t)kSnowName, r[1] = SNOW_ID + i, r[2] = g_emitterList[6 * 4 + 2], r[3] = g_emitterList[6 * 4 + 3];  // like the water
    }
    uint32_t at = (uint32_t)(uintptr_t)g_emitterList;
    g_snowListed = game::WriteCode(kListImmA, &at, 4) && game::WriteCode(kListImmB, &at, 4);
    util::Log("Schnee: emitter_snow %s", g_snowListed ? "in die Liste des Spiels eingetragen (ab der nächsten geladenen Strecke)" : "nicht eingetragen");
}

// An emitter record: +0x08 number, +0x0C life (ticks), +0x14/18/1C speed up/back/sideways, +0x20 how much the speeds vary,
// +0x24 spread, +0x34 gravity (x 30 = m/s^2), +0x3C share of the car's own speed, +0x40 drag, +0x48/4C/50 size, growth and
// how much the size varies, +0x54/58 colour at birth and death, +0x6C picture. The record as the makers left it throws
// dark clods 6.6 m/s up and lets them drop like stones.
struct SprayLook { int number, life, art; float up, back, side, vary, spread, gravity, carry, drag, size, grow, sizeVary, alpha; };

void SetSpray(uintptr_t d, const SprayLook& s, float l) {
    *(int*)(d + 8) = s.number, *(int*)(d + 0xC) = s.life;
    *(float*)(d + 0x14) = s.up, *(float*)(d + 0x18) = s.back, *(float*)(d + 0x1C) = s.side, *(float*)(d + 0x20) = s.vary, *(float*)(d + 0x24) = s.spread;
    *(float*)(d + 0x34) = s.gravity, *(float*)(d + 0x3C) = s.carry, *(float*)(d + 0x40) = s.drag;
    *(float*)(d + 0x48) = s.size, *(float*)(d + 0x4C) = s.grow, *(float*)(d + 0x50) = s.sizeVary;
    *(uint32_t*)(d + 0x54) = Argb(s.alpha, 238.0f * l, 244.0f * l, 255.0f * l);
    *(uint32_t*)(d + 0x58) = Argb(0.0f, 238.0f * l, 244.0f * l, 255.0f * l);
    uintptr_t art = ArtEntry(s.art);
    if (art) *(uint32_t*)(d + 0x6C) = (uint32_t)art;
}

void SnowEmitterLook() {
    // picture 0 is a white splash with single grains around it, 3 a soft cloud
    static const SprayLook kGrains = {2, 13, 0, 3.0f, 6.5f, 0.8f, 0.9f, 0.16f, -0.36f, 0.45f, 0.97f, 0.12f, 0.50f, 1.0f, 235.0f};
    static const SprayLook kPowder = {1, 20, 3, 0.7f, 2.5f, 0.4f, 0.8f, 0.20f, -0.02f, 0.60f, 0.94f, 0.18f, 0.95f, 0.6f, 72.0f};
    uintptr_t d = FindEmitter(SNOW_ID), p = FindEmitter(POWDER_ID);
    if (!d) return;
    if (!g_snowEmitterLogged) {
        g_snowEmitterLogged = true;
        util::Log("Schnee: emitter_snow geladen (%s) - %d Partikel, Leben %d, Größe %.2f (+%.2f), Farbe %08X", p ? "Körner und Wolke" : "nur Körner", *(int*)(d + 8),
                  *(int*)(d + 0xC), *(float*)(d + 0x48), *(float*)(d + 0x4C), *(unsigned*)(d + 0x54));
    }
    float l = g_eff.fogOn ? Clampf((g_eff.r + g_eff.g + g_eff.b) / 480.0f, 0.3f, 1.0f) : 1.0f;
    SetSpray(d, kGrains, l);
    if (p) SetSpray(p, kPowder, l);
}

// ---- lamps on the track (v0.37) ----
// Which cars throw light right now; asked by roadlight.cpp at the end of the world scene, so the light sits on the car of
// this very picture. Cars whose model has no headlight points get their light all the same.
constexpr int CAR_LIGHTBAR = 0x62B;       // Car: the police lights are on (read by VehicleModel::UpdateLightStates, 0x42C040)
constexpr int MOST_BEAMS = 7, MOST_BARS = 6;
constexpr float LAMP_NEAR = 170.0f;       // metres from the camera
constexpr float LAMP[3] = {1.0f, 0.93f, 0.78f};
float g_dark = 0.0f;                      // 0 day .. 1 night

int RoadLightsNow(roadlight::Light* out, int most) {
    float view[16];
    uintptr_t vp = util::ReadOr<uintptr_t>(0x722C08, 0);
    if (!vp || !util::Read(vp + 0x74, view)) return 0;
    float eye[3];
    for (int i = 0; i < 3; ++i) eye[i] = -(view[12] * view[i * 4] + view[13] * view[i * 4 + 1] + view[14] * view[i * 4 + 2]);
    eye[2] = -eye[2];  // the renderer's z points the other way
    struct Near { float d; int i; } near_[game::kMaxCars];
    int n = 0, cars = game::CarCount();
    for (int i = 0; i < cars && i < game::kMaxCars; ++i) {
        uintptr_t car = game::CarAt(i);
        float p[3];
        if (!car || !game::CarActive(car) || !game::CarPos(car, p)) continue;
        float x = p[0] - eye[0], y = p[1] - eye[1], z = p[2] - eye[2], d = std::sqrt(x * x + y * y + z * z);
        if (d < LAMP_NEAR || car == g_player) near_[n++] = {car == g_player ? -1.0f : d, i};
    }
    std::sort(near_, near_ + n, [](const Near& a, const Near& b) { return a.d < b.d; });
    int k = 0, beams = 0, bars = 0;
    float t = util::ReadOr<int>(game::kSimTick, 0) / 60.0f, power = Clampf(lamps.power, 0.0f, 2.0f) * g_dark;
    for (int j = 0; j < n && k < most; ++j) {
        uintptr_t car = game::CarAt(near_[j].i);
        bool mine = car == g_player, flash = mine && vis.hornFlash && ap::HornHeld();
        bool lit = vis.headlights == 2 || (vis.headlights == 1 && mine) || flash;
        bool bar = lamps.cops && (util::ReadOr<uint8_t>(car + CAR_LIGHTBAR, 0) || (vis.coplights == 1 && game::CarIsCop(near_[j].i)) || (vis.coplights == 2 && mine));
        if (!(lit && beams < MOST_BEAMS) && !(bar && bars < MOST_BARS)) continue;
        float pos[3], R[3], U[3], F[3];
        if (!game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) continue;
        game::CarSize size;
        game::GetCarSize(car, size);
        float far_ = 1.0f - Clampf((near_[j].d - 0.75f * LAMP_NEAR) / (0.25f * LAMP_NEAR), 0.0f, 1.0f);  // no light pops up at the edge
        if (lit && beams < MOST_BEAMS && k < most) {
            ++beams;
            bool high = flash && vis.headlights;
            roadlight::Light& l = out[k++];
            l = {};
            l.kind = roadlight::BEAM, l.range = Clampf(lamps.reach, 20.0f, 150.0f) * (high ? 1.6f : 1.0f);
            float ahead = size.wheelBase * 0.5f + 0.70f, up = 0.66f - size.cgHeight, tilt = high ? 0.045f : -0.012f;
            for (int a = 0; a < 3; ++a) {
                l.pos[a] = pos[a] + F[a] * ahead + U[a] * up;
                l.right[a] = R[a], l.fwd[a] = F[a] + U[a] * tilt, l.up[a] = U[a] - F[a] * tilt;
                l.colour[a] = (std::min)(LAMP[a] * 0.95f * power * (high ? 1.4f : 1.0f), 1.0f) * far_ * (mine ? 1.0f : 0.8f);
            }
        }
        if (bar && bars < MOST_BARS && k < most) {
            ++bars;
            float s = std::sin(6.2831853f * (t * 1.7f + 0.37f * near_[j].i)), on = std::sqrt(std::fabs(s)) * power * far_;
            const float kRed[3] = {0.95f, 0.05f, 0.03f}, kBlue[3] = {0.04f, 0.14f, 1.0f};
            roadlight::Light& l = out[k++];
            l = {};
            l.kind = roadlight::BEACON, l.range = 15.0f;
            for (int a = 0; a < 3; ++a) {
                l.pos[a] = pos[a] + R[a] * (s > 0.0f ? 0.35f : -0.35f) + U[a] * 0.9f;
                l.right[a] = R[a], l.up[a] = U[a], l.fwd[a] = F[a];
                l.colour[a] = (s > 0.0f ? kRed : kBlue)[a] * on * 0.8f;
            }
        }
    }
    return k;
}

int RoadLights(roadlight::Light* out, int most) {
    __try {
        return RoadLightsNow(out, most);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        roadlight::Fail();
        return 0;
    }
}

float g_coverClock = -1.0f;
int g_coverFrames = 0;
bool g_snowFailed = false;

void SnowFrame(uintptr_t track, bool first) {
    float now = util::ReadOr<float>(game::kSimClock, 0.0f), dt = g_coverClock >= 0.0f ? now - g_coverClock : 0.0f;
    g_coverClock = now;
    if (!(dt > 0.0f && dt < 0.25f)) dt = 0.0f;
    if (first) g_coverFrames = 0, g_snowCover = snow.on && snow.ground ? 1.0f : 0.0f;
    ++g_coverFrames;
    if (snow.on && snow.ground) g_snowCover = snow.settle < 0.5f ? 1.0f : (std::min)(1.0f, g_snowCover + dt / snow.settle);
    else g_snowCover = (std::max)(0.0f, g_snowCover - dt / 15.0f);
    __try {
        if (g_snowKind && !g_snowFailed) SnowEmitterLook();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_snowFailed = true;
    }
    float c = g_snowCover * Clampf(snow.cover, 0.0f, 1.0f), tr = Clampf(snow.trees, 0.0f, 1.0f), rd = Clampf(snow.road, 0.0f, 1.0f);
    float amt = trackLight.on ? Clampf(trackLight.amount, 0.0f, 1.5f) : 0.0f, noSun = g_eff.noSun * (std::min)(amt, 1.0f);
    bool fast = g_coverFrames < 240;
    snowcover::Frame(track, {c, c * rd, c * tr, c * tr, 0.85f * noSun}, fast);

    bakedlight::Look l;
    float grey = 0.35f * noSun;  // little light, little colour
    l.tone[0] = (std::max)(grey, 0.7f * c), l.tone[1] = (std::max)(grey, c), l.tone[2] = (std::max)(grey, 0.9f * c);
    l.tone[3] = (std::max)(grey, c * (std::min)(1.0f, tr * 1.2f)), l.tone[4] = (std::max)(0.6f * noSun, c * (std::min)(1.0f, tr * 1.25f));
    l.lift[1] = c, l.lift[2] = c * (std::min)(1.0f, rd * 1.2f), l.lift[3] = l.lift[4] = c * tr;
    l.flat = 0.5f * noSun;
    for (int i = 0; i < 3; ++i) {
        float t = Clampf(1.0f + (g_eff.track[i] - 1.0f) * amt, 0.06f, 1.5f);
        l.tint[i] = t * (1.0f + 0.08f * c), l.sky[i] = (std::min)(1.0f, t * std::sqrt(t));  // the sky loses its light first
    }
    bakedlight::Frame(l, fast);
    float lum = trackLight.on ? 0.30f * l.tint[0] + 0.59f * l.tint[1] + 0.11f * l.tint[2] : 1.0f;
    g_dark = Clampf((0.80f - lum) / 0.45f, 0.0f, 1.0f);
    roadlight::Use(lamps.on && g_dark > 0.02f ? &RoadLights : nullptr);
}

// ---- wet roads (v0.33) ----
// The game has its own wet road: kSurface_WetPaved, entry 14 of the surface table 0x6943A8 (23 x 0x30; the same values
// as water: grip 0.5 / 0.3, wheel spray = particle 7 from 2.24 m/s, full at +13.4 m/s). Car::UpdateWheelEffects
// (0x4171A0) emits that spray behind every wheel through Car::EmitSurfaceParticles; Car::UpdateDynamics (0x425000)
// takes the grip from the same table (AI cars always read entry 1, the paved road). While it rains the hard surfaces
// (grip >= 0.85, no spray of their own: paved, wood, cobble, slabs, concrete, metal ...) borrow from entry 14: its spray
// (weaker in rain, stronger in the storm). The table is static data: it is put back as soon as the rain is gone or the
// race ends. The lower grip is not a matter of the table any more (v0.36), see LimitTyres below.
constexpr uintptr_t kSurfaces = 0x6943A8;
constexpr int SURF_N = 23, SURF_STRIDE = 0x30, SURF_WET = 14, SURF_WATER = 6, SURF_ICE = 8, SURF_SNOW = 9;
constexpr int S_GRIP = 0x04, S_SLIDE = 0x08, S_SMOKE = 0x20, S_SPRAY = 0x24, S_FROM = 0x28, S_RANGE = 0x2C;
struct SurfSave { float grip, slide, from, range; int spray, smoke; };  // smoke: the emitter while the wheel slides
SurfSave g_surf[SURF_N];
int g_surfState = 0;  // 0 not read, 1 read and fine, -1 the table is not what we expect
bool g_surfTouched = false;
float g_wetSpray = 0.0f, g_wetGrip = 0.0f, g_wetClock = -1.0f;
float g_noiseLevel = 0.0f, g_noisePitch = 52.0f;

bool ReadSurfaces() {
    for (int i = 0; i < SURF_N; ++i) {
        uintptr_t e = kSurfaces + i * SURF_STRIDE;
        g_surf[i] = {*(float*)(e + S_GRIP), *(float*)(e + S_SLIDE), *(float*)(e + S_FROM), *(float*)(e + S_RANGE), *(int*)(e + S_SPRAY), *(int*)(e + S_SMOKE)};
    }
    const SurfSave& w = g_surf[SURF_WET];
    bool ok = w.spray > 0 && w.spray < 32 && w.grip > 0.2f && w.grip < 1.0f && w.range > 1.0f && w.range < 100.0f && w.from >= 0.0f &&
              w.from < 20.0f && g_surf[1].grip > 0.85f && g_surf[1].spray == 0;
    util::Log("Nasse Straße: Belag 14 (WetPaved) Haftung %.2f / %.2f, Gischt Partikel %d ab %.2f m/s (+%.1f) - %s", w.grip, w.slide, w.spray, w.from,
              w.range, ok ? "passt" : "unerwartet, bleibt aus");
    return ok;
}

bool HardSurface(int i) { return i != SURF_WET && g_surf[i].spray == 0 && g_surf[i].grip >= 0.85f; }

// The grip is a physics value, and the number of simulation steps per frame varies: a change written per frame
// would land at a different step and command each time. So the render thread only says what it wants
// (g_gripWant); the simulation thread writes it right before a command is recorded (0x4A76D0 reads the input, then
// Replay::Record), and the replay journal notes it with that command. A playback writes the noted value at the same
// point (right before Replay::ReadDrivingCommand), so the replay drives on exactly the grip of the recording - whatever
// the rain does while it plays. Without commands (paused, no hook) the render thread writes it itself.
volatile float g_gripWant = 0.0f, g_gripNow = 0.0f;  // wanted by the rain / in the table now (0 = dry)
volatile DWORD g_lastCmdMs = 0;

// The share of cornering grip that is lost: 0..0.6 = rain, GRIP_SNOW + 0..0.6 = snow. One number, so the replay journal
// keeps both.
constexpr float GRIP_SNOW = 10.0f, GRIP_MAX = 0.6f;

// Why not the friction values of the table: they only cap the tyre force (Wheel::LimitCombinedForce 0x427C50, force >
// limit x load), and TyreSpec::CalculateLateralForce (0x423F30) grows more slowly than the load while the downforce adds
// load with speed. So at speed the tyre never reaches the cap, and 8 % less friction was 1-2 % less grip on the road.
// Instead the cap follows what the tyre can really do at the load it carries right now: right after Car::ApplyDownforce
// (0x424530, the last thing that changes the loads before the forces are worked out) every wheel's limit becomes
// share x (peak of its curve x ForceScale x load curve) / load.
// The share 1 - loss / 0.6 was measured with the game's formulas: 0.15 -> 15 %, 0.3 -> 30 % less side force.
// Lengthwise the tyre has no curve: ABS brakes right up to the cap (0x424950), so the same share cost about 50 % of the
// braking at 0.3 (test v0.36: "the car just does not stop"). There the cap is the dry one x (1 - loss). The drivetrain
// (0x4290C0) runs with that one; before the brakes (0x424DB0) the side force of the step is known, and the cap becomes
// the ellipse between the two: what the tyre already gives sideways is no longer there for braking.
constexpr uintptr_t kDownforceCall = 0x42665C, kDownforce = 0x424530, kBrakesCall = 0x42667A, kBrakes = 0x424DB0, kIsAiCar = 0x414160;
constexpr int CAR_WHEELS = 0x79C, WHEEL_SIZE = 0x128;
constexpr int W_SPEC = 0x04, W_SURF = 0x84, W_LIMIT = 0x88, W_SLIDE = 0x8C, W_LOAD = 0xE8, W_HEALTH = 0x10C;
constexpr int W_FSIDE = 0xE4;  // side force of this step, known after Car::UpdateTyreForces (0x4279F0)
constexpr int TS_SCALE = 0x24, TS_CURVE = 0x38, TS_CURVE_N = 26;
bool g_gripHooked = false, g_brakesHooked = false, g_gripFailed = false, g_gripLogged = false;
struct WheelGrip { float side = 0.0f, along = 0.0f, dry = 0.0f, slide = 0.0f, slip = 0.0f; };
WheelGrip g_wheelGrip[4];      // caps of the car that is being worked out right now
uintptr_t g_wheelGripCar = 0;  // 0 = dry

void LimitTyres(uintptr_t car, float gk) {
    bool snowy = gk >= GRIP_SNOW;
    float loss = Clampf(snowy ? gk - GRIP_SNOW : gk, 0.0f, GRIP_MAX);
    if (!(loss > 0.0f)) return;
    // AI cars plan their corners for a dry road: half the effect, so that they stay on it
    bool ai = (((unsigned(__thiscall*)(uintptr_t))kIsAiCar)(car) & 0xFF) != 0;
    if (ai) loss *= 0.5f;
    float logLoad = 0.0f;
    for (int i = 0; i < 4; ++i) {
        uintptr_t w = car + CAR_WHEELS + i * WHEEL_SIZE;
        g_wheelGrip[i] = {};
        int surf = *(int*)(w + W_SURF);
        float load = *(float*)(w + W_LOAD);
        uintptr_t spec = *(uintptr_t*)(w + W_SPEC);
        if (surf <= 0 || surf == SURF_WATER || surf == SURF_WET || surf == SURF_ICE || surf == SURF_SNOW || !(load > 1.0f) || !spec) continue;
        float l = loss;
        if (!snowy && !(g_surfState == 1 && HardSurface(surf))) l *= 0.5f;  // grass, gravel and earth are slippery already
        float peak = 0.0f;
        for (int k = 0; k < TS_CURVE_N; ++k) peak = (std::max)(peak, *(float*)(spec + TS_CURVE + k * 4));
        float x = (std::min)(load * 0.00025f, 2.5f);
        float byLoad = Clampf((1.24533f - 0.242574f * x) * x + 0.00726f, 0.0f, 1.65f);  // the load curve of 0x423F30
        float share = (std::max)(1.0f - l / GRIP_MAX, 0.1f);
        float ease = (std::min)(l * 10.0f, 1.0f);           // the finer parts fade in with the first 10 %
        if (i < 2) share *= 1.0f - 0.08f * ease;            // the front gives way first, like on the dry road
        float dry = *(float*)(w + W_LIMIT);
        float side = (std::min)(share * peak * *(float*)(spec + TS_SCALE) * byLoad * *(float*)(w + W_HEALTH) / load, dry);
        float along = dry * (1.0f - l);
        if (!(side > 0.0f && along > 0.0f)) continue;
        WheelGrip& g = g_wheelGrip[i];
        g.side = side, g.along = along, g.dry = dry, g.slide = *(float*)(w + W_SLIDE), g.slip = 0.95f - (snowy ? 0.05f : 0.03f) * ease;
        if (!i) logLoad = load;
        float limit = g_brakesHooked ? along : side;
        *(float*)(w + W_LIMIT) = limit;
        *(float*)(w + W_SLIDE) = (std::min)(g.slide, limit * g.slip);
        g_wheelGripCar = car;
    }
    if (!ai && logLoad > 0.0f && !g_gripLogged) {
        g_gripLogged = true;
        util::Log("Haftung: %s, %.0f %% weniger - Reifen vorn links bei %.0f N Last: Grenze quer %.2f, längs %.2f statt %.2f", snowy ? "Schnee" : "Regen",
                  loss * 100.0f, logLoad, g_wheelGrip[0].side, g_wheelGrip[0].along, g_wheelGrip[0].dry);
    }
}

// what is left for braking next to the side force F: along x sqrt(1 - (F / side)^2)
void LimitForBraking(uintptr_t car) {
    for (int i = 0; i < 4; ++i) {
        const WheelGrip& g = g_wheelGrip[i];
        if (!(g.dry > 0.0f)) continue;
        uintptr_t w = car + CAR_WHEELS + i * WHEEL_SIZE;
        float load = *(float*)(w + W_LOAD), limit = g.side;
        if (!(load > 1.0f)) continue;
        float f = std::fabs(*(float*)(w + W_FSIDE)) / load;
        if (f < g.side) {
            float used = f / g.side;
            limit = std::sqrt(f * f + g.along * g.along * (1.0f - used * used));
        }
        limit = (std::min)(limit, g.dry);
        *(float*)(w + W_LIMIT) = limit;
        *(float*)(w + W_SLIDE) = (std::min)(g.slide, limit * g.slip);
    }
}

void __cdecl DownforceHook(uintptr_t car) {  // simulation thread, every car in every step
    ((void(__cdecl*)(uintptr_t))kDownforce)(car);
    g_wheelGripCar = 0;
    float gk = g_gripNow;
    if (!(gk > 0.0f) || g_gripFailed) return;
    __try {
        LimitTyres(car, gk);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_gripFailed = true;
        util::Log("Haftung: abgebrochen (Ausnahme)");
    }
}

void __cdecl BrakesHook(uintptr_t car) {  // simulation thread, same step, after the side forces
    if (g_wheelGripCar == car && car && !g_gripFailed) {
        __try {
            LimitForBraking(car);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_gripFailed = true;
            util::Log("Haftung: abgebrochen (Ausnahme, Bremsen)");
        }
    }
    ((void(__cdecl*)(uintptr_t))kBrakes)(car);
}

void WriteGrip(float gk) {
    if (gk <= 0.0f) g_gripLogged = false;  // the next rain or snow writes its line again
    g_gripNow = gk;
}

void __cdecl ReplayGrip(float gk) {  // simulation thread, playback: the value noted for this command
    __try {
        WriteGrip(gk);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void RestoreSurfaces() {
    if (g_gripNow > 0.0f) WriteGrip(0.0f);
    if (!g_surfTouched) return;
    for (int i = 0; i < SURF_N; ++i) {
        uintptr_t e = kSurfaces + i * SURF_STRIDE;
        *(int*)(e + S_SPRAY) = g_surf[i].spray, *(float*)(e + S_FROM) = g_surf[i].from, *(float*)(e + S_RANGE) = g_surf[i].range;
        *(int*)(e + S_SMOKE) = g_surf[i].smoke;
    }
    g_surfTouched = false;
}

void WetFrame(bool inRace) {
    float now = util::ReadOr<float>(game::kSimClock, 0.0f);
    float dt = g_wetClock >= 0.0f ? now - g_wetClock : 0.0f;
    g_wetClock = now;
    if (!(dt > 0.0f && dt < 0.25f)) dt = 0.0f;
    bool stormy = storm.on && storm.rain;
    // spray (only looks): follows the rain and dries in tunnels; grip (driving): follows the rain only, no tunnel
    // switch in the middle of a corner
    // snow that lies on the ground counts even when none is falling any more
    bool snowy = g_snowKind;
    float amt = snowy ? (std::max)(g_rainAmt, g_snowCover) : g_rainAmt;
    float sprayT = inRace && (snowy ? snow.spray : rain.spray) ? amt * (g_rainCovered ? 0.0f : 1.0f) : 0.0f;
    float gripT = inRace ? amt : 0.0f;
    g_wetSpray += (sprayT - g_wetSpray) * (std::min)(1.0f, dt * 1.5f);
    g_wetGrip = gripT;
    if ((sprayT == 0.0f && g_wetSpray < 0.02f) || !inRace) g_wetSpray = 0.0f;  // outside a race the sim clock stands still
    // the rain noise: the game's own wind loop (sound slot 0, tunnels and bridges), quieter and lower
    float nl = inRace && rain.noise && !g_rainCovered ? Clampf(rain.noiseVol, 0.0f, 1.0f) * g_rainAmt : 0.0f;
    if (stormy) nl *= 1.0f + 0.35f * g_stormAmt * (0.5f + 0.5f * std::sin(now * 0.7f) * std::sin(now * 0.23f + 1.0f));
    if (snowy) {  // snow makes no noise: only the wind, in gusts
        float gust = 0.6f + 0.4f * std::sin(now * 0.31f) * std::sin(now * 0.83f + 2.0f);
        nl = inRace && snow.noise && !g_rainCovered ? g_rainAmt * gust * (0.10f + 0.02f * Clampf(snow.wind, 0.0f, 15.0f) + 0.45f * g_stormAmt) : 0.0f;
    }
    g_noiseLevel = Clampf(nl, 0.0f, 1.0f);
    g_noisePitch = (float)Clampi(rain.noisePitch, 16, 100) + (stormy ? 6.0f * g_stormAmt * std::sin(now * 0.9f) : 0.0f);

    // the grip in 1/32 steps of the fade, so a fade is a few dozen noted changes, not one per frame
    float fade = std::floor(g_wetGrip * 32.0f + 0.5f) / 32.0f;
    float gWant = (std::min)(Clampf(rain.wetGrip, 0.0f, GRIP_MAX) * (stormy ? 1.4f : 1.0f), GRIP_MAX) * fade;
    if (snowy) gWant = Clampf(snow.slip, 0.0f, GRIP_MAX) * fade > 0.0f ? GRIP_SNOW + Clampf(snow.slip, 0.0f, GRIP_MAX) * fade : 0.0f;
    g_gripWant = gWant;
    bool played = replay::GripReplayed();  // a playback sets the grip of the recording
    bool cmds = !played && GetTickCount() - g_lastCmdMs < 400;  // the simulation takes it at its next command
    float gk = played || cmds ? g_gripNow : gWant;
    if (g_wetSpray <= 0.0f && gk <= 0.0f && (played || gWant <= 0.0f)) {
        RestoreSurfaces();
        return;
    }
    if (g_surfState == 0) g_surfState = ReadSurfaces() ? 1 : -1;
    if (g_surfState < 0) return;
    if (!played && !cmds && gk != g_gripNow) WriteGrip(gk);
    float k = Clampf(snowy ? snow.sprayAmt : rain.sprayAmt, 0.0f, 2.0f) * (stormy && !snowy ? 1.6f : 1.0f) * g_wetSpray;
    const SurfSave& w = g_surf[SURF_WET];
    int powder = snowy && FindEmitter(SNOW_ID) ? SNOW_ID : 0, spray = powder;
    if (powder && FindEmitter(POWDER_ID)) {  // rolling wheels throw grains and leave a low cloud: in turns, step by step
        static int lastTick = 0;
        static bool cloud = false;
        int tick = util::ReadOr<int>(game::kSimTick, 0);
        if (tick != lastTick) lastTick = tick, cloud = !cloud;
        if (cloud) spray = POWDER_ID;
    }
    for (int i = 0; i < SURF_N; ++i) {
        const SurfSave& o = g_surf[i];
        uintptr_t e = kSurfaces + i * SURF_STRIDE;
        bool mine = k >= 0.05f && (snowy ? i != SURF_WATER && i != SURF_WET : HardSurface(i));
        *(int*)(e + S_SPRAY) = !mine ? o.spray : powder ? spray : w.spray;
        *(float*)(e + S_FROM) = mine ? w.from / (std::min)(k, 1.0f) : o.from;
        *(float*)(e + S_RANGE) = mine ? w.range / k : o.range;
        *(int*)(e + S_SMOKE) = mine && powder ? powder : o.smoke;  // sliding wheels throw grains, no tyre smoke on snow
    }
    g_surfTouched = true;
}

// simulation thread, right before a command is recorded (autopilot's input hook): the rain's wanted grip goes in now
void RecordCommand() {
    g_lastCmdMs = GetTickCount();
    __try {
        float want = g_gripWant;
        if (want != g_gripNow) WriteGrip(want);
        replay::NoteGrip(g_gripNow);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool g_wetFailed = false;
void SafeWetFrame(bool inRace) {
    if (g_wetFailed) return;
    __try {
        WetFrame(inRace);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_wetFailed = true;
        util::Log("Nasse Straße: abgebrochen (Ausnahme)");
    }
}

// VehicleAudio::UpdatePlayerSounds (0x51A670, called from UpdateViewports at 0x51A057) plays sound slot 0 - a wind
// loop - in tunnels (pitch 0x40) and on bridges above 45 mph (gusting). Where it does not use the slot this frame, the
// rain plays the same loop through VehicleAudio::UpdateSoundSlot (0x51CAB0) and marks it active like the game does
// (flags 0x7EED10 + viewport * 0x7C: 1 = played this frame, else stopped at the end of the frame).
constexpr uintptr_t kPlayerSoundsCall = 0x51A057, kPlayerSounds = 0x51A670, kSoundSlot = 0x51CAB0;
constexpr uintptr_t kAudioViewport = 0x7F07D4, kAudioViewports = 0x69F9F0, kSoundFlags = 0x7EED10;
typedef void(__cdecl* SoundSlotFn)(unsigned id, int voice, int pitch, int volume, int pan, int full);
bool g_noiseHooked = false, g_noiseFailed = false, g_noiseLogged = false;

void RainNoise() {
    if (g_noiseLevel <= 0.01f || g_noiseFailed) return;
    __try {
        int vp = *(int*)kAudioViewport;
        if (vp < 0 || vp > 1) return;
        uint8_t* flag = (uint8_t*)(kSoundFlags + vp * 0x7C);
        if (*flag == 1) return;  // tunnel or bridge: the game plays it itself
        int pan = 0;
        if (*(int*)kAudioViewports == 2) pan = vp == 0 ? 0xC000 : 0x3FFF;
        ((SoundSlotFn)kSoundSlot)((unsigned)vp << 8, 0, (int)g_noisePitch, Clampi((int)(g_noiseLevel * 127.0f), 0, 127), pan, 0);
        *flag = 1;
        if (!g_noiseLogged) g_noiseLogged = true, util::Log("Regenrauschen: Wind-Schleife des Spiels spielt (Tonhöhe %d)", (int)g_noisePitch);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_noiseFailed = true;
        util::Log("Regenrauschen: abgebrochen (Ausnahme)");
    }
}

// The track's own water loop: the sound points of audiopts.ini (table 0x7EC2F8, 0x40 each, count 0x7EBD40) are put
// into a per-viewport candidate list every audio frame through 0x518AC0 (cdecl, 12 dwords: pos, vel, handle, flags,
// sample, dist, maxvol, minvol; loops use flags 0x1101); after UpdatePlayerSounds the 12 nearest are played (0x518EB0)
// and the list is cleared. One more point 2.5 m above the listener (0x7EEE08) plays the river / dam / waterfall
// loop of the track everywhere while it rains. The track is recognised by its number of sound points.
constexpr uintptr_t kSoundPoints = 0x7EC2F8, kSoundPointN = 0x7EBD40, kEmitLoop = 0x518AC0, kListener = 0x7EEE08;
constexpr int SP_STRIDE = 0x40, SP_MAX = 120;
struct LoopReq { float pos[3], vel[3]; int handle, flags, sample, dist, maxvol, minvol; };
int g_loopSfx = -1, g_loopFor = -1;  // chosen sample and for which point count it was chosen
const char* g_loopTrack = "";
bool g_loopFailed = false, g_loopLogged = false;

bool HasLoopSfx(int n, int sfx) {
    for (int i = 0; i < n; ++i) {
        uintptr_t e = kSoundPoints + i * SP_STRIDE;
        if (*(int*)e == sfx && *(int*)(e + 8) == 0) return true;
    }
    return false;
}

int TrackLoopSfx() {
    int n = *(int*)kSoundPointN;
    if (n <= 0 || n > SP_MAX) return -1;
    if (rain.noiseSfx >= 0) return HasLoopSfx(n, rain.noiseSfx) ? rain.noiseSfx : -1;
    if (n == g_loopFor) return g_loopSfx;
    static const struct { int count; const char* name; int sfx[4]; } kTracks[] = {
        {63, "Alpine (dam / river)", {4, 5, 2, 3}},
        {104, "Tropics (waterfall)", {2, 1, -1, -1}},
        {72, "Parkland (river / stream)", {20, 21, 18, 19}},
        {89, "Mediterranean (waves)", {65, 66, 64, -1}}};
    g_loopFor = n, g_loopSfx = -1, g_loopTrack = "?";
    for (const auto& t : kTracks) {
        if (t.count != n) continue;
        for (int sfx : t.sfx)
            if (sfx >= 0 && HasLoopSfx(n, sfx)) {
                g_loopSfx = sfx, g_loopTrack = t.name;
                break;
            }
        break;
    }
    util::Log("Regenrauschen: %d Klang-Punkte -> %s, Wasser-Klang %d", n, g_loopTrack, g_loopSfx);
    return g_loopSfx;
}

void RainLoop() {
    if (g_noiseLevel <= 0.01f || g_loopFailed || g_snowKind) return;
    __try {
        int sfx = TrackLoopSfx();
        if (sfx < 0) return;
        LoopReq q = {};
        const float* L = (const float*)kListener;
        q.pos[0] = L[0], q.pos[1] = L[1] + 2.5f, q.pos[2] = L[2];
        q.handle = 0x7A1E0001, q.flags = 0x1101, q.sample = sfx, q.dist = 60;
        q.maxvol = Clampi((int)(127.0f * g_noiseLevel), 0, 127), q.minvol = 0;
        ((void(__cdecl*)(LoopReq*))kEmitLoop)(&q);
        if (!g_loopLogged) g_loopLogged = true, util::Log("Regenrauschen: Wasser-Klang %d der Strecke spielt an der Kamera", sfx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_loopFailed = true;
        util::Log("Regenrauschen (Strecke): abgebrochen (Ausnahme)");
    }
}

void __cdecl PlayerSoundsHook() {
    ((void(__cdecl*)())kPlayerSounds)();
    RainLoop();
    if (g_snowKind ? snow.noise : rain.noiseWind) RainNoise();
}

}  // namespace

bool TrackIsDark() { return g_dark > 0.02f; }

void DeviceReset() {
    bakedlight::Renew();
    roadlight::OnLostDevice();
}

void Lightning() { g_flashAt = util::Seconds(); }

SnowState SnowInfo() {
    snowcover::State c = snowcover::Info();
    return {g_snowCover, c.listed, c.white, c.pending, c.area, FindEmitter(SNOW_ID) != 0, c.failed};
}

RainState RainInfo() {
    RainState s;
    s.snow = g_snowKind;
    s.live = g_dropN, s.want = g_rainWant, s.streaks = g_streakState, s.intensity = g_rainAmt;
    s.covered = g_rainCovered, s.defOk = g_rainDefOk, s.lodOk = g_rainLodOk, s.lensOk = g_rainLensOk, s.failed = g_rainFailed;
    s.wet = g_wetSpray, s.surfOk = g_surfState, s.noiseHooked = g_noiseHooked && !g_noiseFailed && !g_loopFailed, s.noise = g_noiseLevel;
    s.loopSfx = g_loopFor >= 0 || rain.noiseSfx >= 0 ? g_loopSfx : -2, s.loopTrack = g_loopTrack;
    s.pool = g_poolN, s.poolFree = g_poolFree, s.grip = !g_gripHooked || g_gripFailed ? -1.0f : g_gripNow >= GRIP_SNOW ? g_gripNow - GRIP_SNOW : (float)g_gripNow;
    return s;
}

const char* DayPhase(bool de) {
    float h = day.hour;
    static const struct { float to; const char *de, *en; } kPh[] = {
        {5.0f, "Nacht", "night"}, {6.5f, "Morgendämmerung", "dawn"}, {8.0f, "Sonnenaufgang", "sunrise"}, {11.0f, "Vormittag", "morning"},
        {14.5f, "Mittag", "noon"}, {18.0f, "Nachmittag", "afternoon"}, {19.6f, "Sonnenuntergang", "sunset"},
        {21.0f, "Abenddämmerung", "dusk"}, {24.1f, "Nacht", "night"}};
    for (const auto& p : kPh)
        if (h < p.to) return de ? p.de : p.en;
    return de ? "Nacht" : "night";
}

bool Install() {
    if (g_installed || !game::Ok()) return g_installed != 0;
    if (!game::PlayerCar()) BigPool();  // only while no race runs: the simulation thread walks the pool every tick
    else util::Log("Partikel: Rennen läuft schon - Pool bleibt bei %d", GAME_POOL_N);
    replay::SetGripSink(&ReplayGrip);
    InstallSnowEmitter();
    if (InstallFog()) g_installed |= 1;
    if (PatchCall(kHeadCall, kGlowSet, (void*)&HeadlightHook, "Scheinwerfer")) g_installed |= 2;
    if (PatchCall(kCopCall, kGlowSet, (void*)&CopLightHook, "Blaulicht")) g_installed |= 4;
    if (PatchCall(kVisCall, kVisFn, (void*)&VisibleHook, "Sichtbarkeit")) g_installed |= 8;
    if (PatchCall(kRenderCall, kRenderView, (void*)&RenderViewHook, "Licht")) g_installed |= 16;
    if (PatchCall(kTrackGlowCall, kTrackGlowFn, (void*)&TrackGlowHook, "Streckenlichter")) g_installed |= 32;
    if (PatchCall(kLodCall, kLodFn, (void*)&LodHook, "Auto-LOD")) g_installed |= 64;
    if (PatchCall(kSunCall, kSunPass, (void*)&SunHook, "Sonne")) g_installed |= 128;
    if (PatchCall(kPlayerSoundsCall, kPlayerSounds, (void*)&PlayerSoundsHook, "Regenrauschen")) g_installed |= 256, g_noiseHooked = true;
    if (!bakedlight::Install()) util::Log("Streckenlicht: nicht installiert");
    g_gripHooked = PatchCall(kDownforceCall, kDownforce, (void*)&DownforceHook, "Haftung bei Nässe und Schnee");
    g_brakesHooked = g_gripHooked && PatchCall(kBrakesCall, kBrakes, (void*)&BrakesHook, "Bremsen bei Nässe und Schnee");
    util::Log("Welt: Hooks installiert (Nebel %d, Scheinwerfer %d, Blaulicht %d, Sichtbarkeit %d, Licht %d, Auto-LOD %d, Sonne %d)", g_installed & 1,
              (g_installed >> 1) & 1, (g_installed >> 2) & 1, (g_installed >> 3) & 1, (g_installed >> 4) & 1, (g_installed >> 6) & 1,
              (g_installed >> 7) & 1);
    return g_installed != 0;
}

unsigned Installed() { return g_installed; }

void OnRecordCommand() { RecordCommand(); }

float CarDetail(uintptr_t car) {
    uintptr_t m = car ? util::Ptr(car + game::CAR_MODEL) : 0;
    float d = m ? util::ReadOr<float>(m + MODEL_DETAIL, -1.0f) : -1.0f;
    return std::isfinite(d) && d >= 0.0f && d <= 200.0f ? d : -1.0f;
}

void OnFrame() {
    uintptr_t G = util::Ptr(game::kGame);
    uintptr_t player = game::Ok() ? game::PlayerCar() : 0;
    g_player = player;
    g_fogObj = G ? util::Ptr(G + G_FOG) : 0;
    uintptr_t W = G ? util::Ptr(G + G_WORLDLIGHT) : 0, L = G ? util::Ptr(G + G_LOD) : 0;
    if (!player) {  // front end or loading: hand everything back once
        g_eff.fogOn = g_eff.lightOn = false;
        if (g_dropN) RainReset();  // the pool belongs to the next race
        SafeWetFrame(false);       // the surface table back as it was
        if (g_wasInRace) {
            ApplyLight(W, false);
            ApplyReflections(true);
            ApplyLod(L, true);
            ApplySky(G, true);
            ApplyBackground(G, true);
            ApplyGlowSize(true);
            ApplyWorldParticles(L, true);
            snowcover::Forget();        // the textures go with the track
            bakedlight::Frame({}, true);  // the front end is drawn as it is
            roadlight::Use(nullptr), g_dark = 0.0f;
            g_snowCover = 0.0f;
            g_triedN = 0, g_glowN = 0;  // the car models are rebuilt for the next race
            g_wasInRace = false;
        }
        return;
    }
    bool first = !g_wasInRace;
    g_wasInRace = true;
    UpdateAtmos();
    SnowFrame(util::Ptr(G + 0x24), first);
    if (!(g_installed & 16) || !g_eff.lightOn) ApplyLight(W, g_eff.lightOn);  // without the render hook: once per frame
    ApplyLod(L, false);
    ApplyReflections(false);
    ApplySky(G, false);
    ApplyBackground(G, false);
    ApplyGlowSize(false);
    ApplyWorldParticles(L, false);
    game::SetFarScale(vis.viewDist);
    SafeRainFrame(L);
    SafeWetFrame(true);
}

void PreTick() {
    if (!g_player) {
        g_burstReq = 0, g_skidReq = 0, g_respawnReq = 0;
        ApplyTrafficDir(false);  // a code patch: may stay in place for the next race
        return;
    }
    ApplyTraffic();
    if (g_skidReq) {
        g_skidReq = 0;
        DoClearSkids();
    }
    DrainShow();
    int burst = g_burstReq;
    bool stream = fx.stream && (++g_fxTick >= (fx.interval < 1 ? 1 : fx.interval));
    if (!burst && !stream) return;
    uintptr_t def = FindEmitter(fx.emitter);
    if (!def) {
        g_burstReq = 0;
        return;
    }
    __try {
        if (burst) {
            g_burstReq = 0;
            EmitFor(def, Clampi(fx.burst, 1, 80));
        }
        if (stream) {
            g_fxTick = 0;
            EmitFor(def, 1);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fx.stream = false;
        util::Log("Welt: Partikel-Effekt %d abgebrochen (Ausnahme)", fx.emitter);
    }
}

void FxTrigger() { g_burstReq = 1; }

void FxShot(int emitter, float fwd, float up, float right, int count, float size) {
    std::lock_guard<std::mutex> lk(g_showLock);
    if (g_showN >= 32) return;
    g_show[g_showN++] = {emitter, count < 1 ? 1 : count > 80 ? 80 : count, {fwd, up, right}, size};
}

void ClearSkids() { g_skidReq = 1; }
void RespawnTraffic() { g_respawnReq = 1; }
int TrafficCount(int* active) {
    int n;
    uintptr_t T = TrafficMgr(&n);
    if (active) {
        *active = 0;
        for (int i = 0; T && i < n; ++i) {
            uintptr_t e = util::Ptr(T + TM_CARS + 4 * i);
            if (e && util::ReadOr<int>(e + TE_ACTIVE, 0)) ++*active;
        }
    }
    return n;
}
float GameFar() { return game::FarSeen(); }

bool SunInfo(uintptr_t* sunOut) {
    uintptr_t G = util::Ptr(game::kGame), T = G ? util::Ptr(G + 0x24) : 0, sun = T ? util::ReadOr<uintptr_t>(T + 0xA4, 0) : 0;
    if (sunOut) *sunOut = sun;
    return sun != 0;
}

bool EmitterLoaded(int id) { return FindEmitter(id) != 0; }

const char* EmitterName(int id, bool de) {
    static const char* const kDe[FX_EMITTERS + 1] = {"?", "Dreck", "Funken", "Kies", "Gras", "Rauch", "Feuer", "Wasser", "Schlamm", "Blätter",
                                                      "Mulch", "Glassplitter", "Crash-Trümmer", "Auspuff", "Holz", "Rauchbombe", "Explosion",
                                                      "Burst", "Bomben-Funken", "Gischt"};
    static const char* const kEn[FX_EMITTERS + 1] = {"?", "Dirt", "Sparks", "Gravel", "Grass", "Smoke", "Fire", "Water", "Mud", "Leaves",
                                                      "Mulch", "Glass", "Crash debris", "Exhaust", "Wood", "Smoke bomb", "Explosion",
                                                      "Burst", "Bomb sparks", "Spray"};
    return id >= 1 && id <= FX_EMITTERS ? (de ? kDe[id] : kEn[id]) : "?";
}

bool TrackFog(int rgb[3], float& density, float& sky, bool& quality) {
    uintptr_t f = g_fogObj;
    int c[4];
    if (!f || !util::Read(f + FOG_ARGB, c)) return false;
    rgb[0] = c[1], rgb[1] = c[2], rgb[2] = c[3];
    density = util::ReadOr<float>(f + FOG_DENSITY, 0.0f);
    sky = util::ReadOr<float>(f + FOG_SKY, 0.0f);
    quality = util::ReadOr<uint8_t>(f + FOG_QUALITY, 0) != 0;
    return true;
}

bool LevelSun(float& az, float& el) {
    float v[3], len, sg;
    if (g_lightWritten) {
        memcpy(v, g_lightSnap + 9, sizeof(v));
    } else {
        uintptr_t G = util::Ptr(game::kGame), W = G ? util::Ptr(G + G_WORLDLIGHT) : 0;
        if (!W || !util::Read(W + 0x40, v)) return false;
    }
    return VecAngles(v, az, el, len, sg);
}

void SeedFog() {
    int rgb[3];
    float d, s;
    bool q;
    if (!TrackFog(rgb, d, s, q)) return;
    fog.r = rgb[0], fog.g = rgb[1], fog.b = rgb[2];
    fog.density = d, fog.sky = s;
    fog.enabled = true;
}

void SeedLight() {
    float az, el;
    if (LevelSun(az, el)) light.azimuth = az, light.elevation = el < 2.0f ? 2.0f : el;
    light.ambient = light.sun = 1.0f;
    light.ambientTint = light.sunTint = TINT_NEUTRAL;
}

void ApplyPreset(int p) {
    if (p <= PRESET_ORIGINAL || p >= PRESET_COUNT) {
        fog.on = light.on = false;
        vis.headlights = 0;
        return;
    }
    SeedFog();
    SeedLight();
    fog.on = light.on = fog.enabled = true;
    vis.headlights = 0;
    light.track = 1.0f, light.trackTint = TINT_NEUTRAL;
    auto setFog = [](int r, int g, int b, float d, float s) { fog.r = r, fog.g = g, fog.b = b, fog.density = d, fog.sky = s; };
    switch (p) {
    case PRESET_HAZE:
        setFog(200, 205, 215, 0.45f, 0.02f);
        light.ambient = 1.05f, light.sun = 0.85f;
        break;
    case PRESET_SUNSET:
        setFog(215, 140, 95, 0.3f, 0.015f);
        light.ambient = 0.8f, light.ambientTint = TINT_SUNSET;
        light.sun = 1.1f, light.sunTint = TINT_SUNSET, light.elevation = 10.0f;
        light.track = 1.05f, light.trackTint = TINT_WARM;
        break;
    case PRESET_OVERCAST:
        setFog(150, 155, 165, 0.7f, 0.04f);
        light.ambient = 0.8f, light.ambientTint = TINT_COOL;
        light.sun = 0.4f, light.sunTint = TINT_COOL;
        light.track = 0.6f, light.trackTint = TINT_NEUTRAL;
        break;
    case PRESET_FOG:
        setFog(175, 180, 185, 1.6f, 0.25f);
        light.ambient = 0.9f, light.sun = 0.5f;
        break;
    case PRESET_NIGHT:
        setFog(14, 20, 36, 0.4f, 0.15f);
        light.ambient = 0.3f, light.ambientTint = TINT_MOON;
        light.sun = 0.25f, light.sunTint = TINT_MOON, light.elevation = 35.0f;
        light.track = 0.65f, light.trackTint = TINT_COOL;
        vis.headlights = 2;
        break;
    }
}

const char* PresetName(int p, bool de) {
    static const char* const kDe[PRESET_COUNT] = {"Original", "Dunst", "Abendrot", "Bewölkt", "Nebelsuppe", "Nacht"};
    static const char* const kEn[PRESET_COUNT] = {"Original", "Haze", "Sunset", "Overcast", "Thick fog", "Night"};
    return p >= 0 && p < PRESET_COUNT ? (de ? kDe[p] : kEn[p]) : "?";
}

const char* TintName(int t, bool de) {
    static const char* const kDe[TINT_COUNT] = {"neutral", "warm", "Abendrot", "kühl", "Mondlicht"};
    static const char* const kEn[TINT_COUNT] = {"neutral", "warm", "sunset", "cool", "moonlight"};
    return t >= 0 && t < TINT_COUNT ? (de ? kDe[t] : kEn[t]) : "?";
}

}  // namespace world
