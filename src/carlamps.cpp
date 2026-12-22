#include "carlamps.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "carlamps_table.h"
#include "game.h"
#include "util.h"

namespace carlamps {
namespace {

constexpr uintptr_t kDrawCall = 0x42C02B, kDraw = 0x430FA0;  // VehicleGlow::Draw(director, facing matrix) thiscall ret 8
constexpr uintptr_t kDrawVehicle = 0x540AC0;                 // Glow::DrawVehicle(director, matrix, place, facing) thiscall ret 0x10
constexpr uintptr_t kTransform = 0x5FF0E0;                   // cdecl(place, matrix, out)
constexpr uintptr_t kFindPicture = 0x5E5C80, kPictureData = 0x5E6E30;  // cdecl(set, name); cdecl(picture) -> its 'i' chunk
constexpr uintptr_t kGlowPrim = 0x83EF78, kGlowState = 0x722C04, kBegin = 0x55CC70, kDepthWrite = 0x5575C0;
constexpr uintptr_t kCorners = 0x65DC88;                     // 6 x 4 floats: places in the picture
constexpr int CAR_MODEL = 0xD2C, MODEL_GLOW = 0x50, MODEL_CAR = 0xF88, MODEL_PLACE = 0x3A0;
constexpr int GLOW_DEFCOUNT = 0x44, GLOW_BRAKE = 0x48, GROUP_COUNT = 0x14, GLOW_DEFS = 0x2E8, GLOW_SET = 0x2FC, GLOW_NAME = 0x304;
constexpr int DEF_SIZE = 0xF8, DEF_PICTURE = 0xDC, PICTURE_SIZE = 0x30, PICTURE_DATA = 0x24, DATA_D3D = 0x18;

typedef void(__fastcall* DrawFn)(uintptr_t h, int edx, uintptr_t director, uintptr_t facing);
typedef void(__fastcall* DrawVehicleFn)(void* def, int edx, uintptr_t director, uintptr_t facing, const float* place, const float* dir);
typedef void(__cdecl* TransformFn)(const float* in, const float* m, float* out);

struct Def {  // the game's lamp (loader 0x430900)
    float flash, scale;
    uint32_t off;
    float sizeX, sizeY;
    float corner[6][4], uv[6][4];
    uint32_t argb;
    float time;
    void* picture;
    uint8_t r, g, b, a, fade, pad[3];
    float alpha;
    uint32_t rest[3];
};
static_assert(sizeof(Def) == DEF_SIZE, "size of a lamp");

Ask g_ask = nullptr;
bool g_installed = false, g_failed = false, g_told = false;
uintptr_t g_player = 0;
int g_cars = 0, g_lastCars = 0;
int g_borrowed = 0;  // 1 the picture is there, -1 no car has one
alignas(8) uint8_t g_picture[PICTURE_SIZE];
Def g_def;

// The game's reference to a lamp picture, taken from a car that has some (every drivable one) and pointed at "0003", the
// plain round one, if that is loaded.
bool BorrowFrom(uintptr_t car) {
    uintptr_t model = util::Ptr(car + CAR_MODEL), h = model ? model + MODEL_GLOW : 0;
    int n = h ? util::ReadOr<int>(h + GLOW_DEFCOUNT, 0) : 0;
    uintptr_t defs = h ? util::Ptr(h + GLOW_DEFS) : 0, from = n > 0 && n <= 32 && defs ? util::Ptr(defs + DEF_PICTURE) : 0;
    if (!from) return false;
    memcpy(g_picture, (const void*)from, PICTURE_SIZE);
    uintptr_t set = util::Ptr(h + GLOW_SET), pic = set ? ((uintptr_t(__cdecl*)(uintptr_t, const char*))kFindPicture)(set, "0003") : 0;
    uintptr_t data = pic ? ((uintptr_t(__cdecl*)(uintptr_t))kPictureData)(pic) : 0;
    if (data && !memcmp((const void*)data, "USED", 4) && *(uintptr_t*)(data + 4 + DATA_D3D)) *(uintptr_t*)(g_picture + PICTURE_DATA) = data + 4;
    uintptr_t used = *(uintptr_t*)(g_picture + PICTURE_DATA);
    return used && *(uintptr_t*)(used + DATA_D3D);
}

bool BorrowPicture() {  // once per picture on the screen
    if (g_borrowed) return g_borrowed > 0;
    bool ok = BorrowFrom(g_player);
    for (int i = 0, n = game::CarCount(); !ok && i < n; ++i)
        if (uintptr_t car = game::CarAt(i)) ok = BorrowFrom(car);
    g_borrowed = ok ? 1 : -1;
    return ok;
}

void MakeDef(float size, uint8_t r, uint8_t g, uint8_t b, int alpha) {
    Def& d = g_def;
    memset(&d, 0, sizeof(d));
    d.scale = 1.0f, d.sizeX = d.sizeY = size;
    static const float kSide[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};  // drawn as 0 1 2, 2 3 0; the other two are spare
    for (int i = 0; i < 4; ++i) d.corner[i][0] = kSide[i][0] * size * 0.5f, d.corner[i][2] = kSide[i][1] * size * 0.5f, d.corner[i][3] = 1.0f;
    memcpy(d.uv, (const void*)kCorners, sizeof(d.uv));
    d.r = r, d.g = g, d.b = b, d.a = (uint8_t)alpha, d.alpha = alpha / 255.0f;
    d.fade = 1;  // bright from the front, gone from the side: 0x540AC0 works out the colour itself
    d.picture = g_picture;
}

const Lamps* Find(uintptr_t h) {
    char name[16] = {};
    uintptr_t s = util::Ptr(h + GLOW_NAME);
    if (!s) return nullptr;
    for (int i = 0, n = 0; n < 15; ++i) {  // without the folders in front of it
        char c = util::ReadOr<char>(s + i, 0);
        if (!c || i > 200) break;
        if (c == '\\' || c == '/') n = 0, memset(name, 0, sizeof(name));
        else name[n++] = c;
    }
    for (const Lamps& l : kLamps)
        if (!_stricmp(l.name, name)) return &l;
    return nullptr;
}

void DrawPair(uintptr_t director, uintptr_t facing, const float* place, const float p[3], float z) {
    const float dir[3] = {0.0f, 0.0f, z};
    for (int side = -1; side <= 1; side += 2) {
        float local[3] = {p[0] * side, p[1], p[2]}, world[4] = {};
        ((TransformFn)kTransform)(local, place, world);
        ((DrawVehicleFn)kDrawVehicle)(&g_def, 0, director, facing, world, dir);
    }
}

void DrawLamps(uintptr_t h, uintptr_t director, uintptr_t facing) {
    uintptr_t model = h - MODEL_GLOW, car = util::Ptr(model + MODEL_CAR);
    if (!car || !g_ask || !g_player) return;
    Want w;
    bool ownBrakes = util::ReadOr<int>(h + GLOW_DEFCOUNT, 0) > 0 && util::ReadOr<int>(h + GLOW_BRAKE + GROUP_COUNT, 0) > 0;
    if (!g_ask(car, ownBrakes, w) || !(w.head || w.tail || w.brake) || !BorrowPicture()) return;
    const Lamps* l = Find(h);
    Lamps guess = {};
    if (!l) {  // a car that is not from the game: by its size
        game::CarSize s;
        if (!game::GetCarSize(car, s)) return;
        float half = s.wheelBase * 0.5f;
        guess = {nullptr, {0.62f, 0.0f, -half - 0.75f}, {0.60f, 0.10f, half + 0.80f}, {}};
        l = &guess;
    }
    const float* place = (const float*)(model + MODEL_PLACE);
    uintptr_t prim = util::Ptr(kGlowPrim), state = util::Ptr(kGlowState);
    if (!prim || !state) return;
    ((void(__thiscall*)(uintptr_t, uintptr_t))kBegin)(prim, h);
    ((int(__thiscall*)(uintptr_t, int))kDepthWrite)(state, 0);
    if (w.head) {
        MakeDef(w.headSize, 255, 246, 222, w.headAlpha);
        DrawPair(director, facing, place, l->head, 1.0f);
    }
    if (w.tail || w.brake) {
        MakeDef(w.brake ? 0.62f : 0.40f, 255, 18, 8, w.brake ? 230 : 120);
        DrawPair(director, facing, place, l->tail, -1.0f);
        if (l->inner[2] != 0.0f) DrawPair(director, facing, place, l->inner, -1.0f);
    }
    ((int(__thiscall*)(uintptr_t, int))kDepthWrite)(state, 1);
    ++g_cars;
    if (!g_told) g_told = true, util::Log("Autolampen: aktiv (%s)", l->name ? l->name : "nach Größe");
}

void DrawSafe(uintptr_t h, uintptr_t director, uintptr_t facing) {
    __try {
        DrawLamps(h, director, facing);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_failed = true;
        util::Log("Autolampen: abgebrochen (Ausnahme) - bleiben bis zum Neustart aus");
    }
}

void __fastcall DrawHook(uintptr_t h, int, uintptr_t director, uintptr_t facing) {
    ((DrawFn)kDraw)(h, 0, director, facing);
    if (!g_failed) DrawSafe(h, director, facing);
}

}  // namespace

bool Install(Ask ask) {
    g_ask = ask;
    if (g_installed) return true;
    int32_t was = (int32_t)(kDraw - (kDrawCall + 5)), now = (int32_t)((uintptr_t)&DrawHook - (kDrawCall + 5));
    if (util::ReadOr<uint8_t>(kDrawCall, 0) != 0xE8 || util::ReadOr<int32_t>(kDrawCall + 1, 0) != was) {
        util::Log("Autolampen: Aufruf bei %08X unbekannt, nicht installiert", (unsigned)kDrawCall);
        return false;
    }
    g_installed = game::WriteCode(kDrawCall + 1, &now, 4);
    return g_installed;
}

void Source(uintptr_t player) {
    g_player = player, g_borrowed = 0;
    g_lastCars = g_cars, g_cars = 0;
}

float Nose(uintptr_t car) {
    uintptr_t model = util::Ptr(car + CAR_MODEL);
    const Lamps* l = model ? Find(model + MODEL_GLOW) : nullptr;
    return l ? -l->head[2] : 0.0f;
}

State Info() { return {g_installed, g_failed, g_lastCars}; }

}  // namespace carlamps
