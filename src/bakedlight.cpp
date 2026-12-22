#include "bakedlight.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "game.h"
#include "roadlight.h"
#include "snowcover.h"
#include "util.h"

// How the game draws a mesh (EAGL): EAGLObject::Draw (0x54E390) walks the model's list and calls the executor 0x55E550
// (this = render method, argument = draw block) for every part. The render method's command stream ([+4][0]; word = op <<
// 16 | length in dwords) names the vertex buffer (op 4: stride +8, format +0xC, {first, buffer} list +0x10, vertex count
// +0x1C, frames +0x20), and the draw block has one pair (count, pointer) per command after the first: for op 0x20 the
// pointer is the picture reference. EAGL::VertexBuffer: Direct3D buffer +4, bytes +0xC, stride +0x10, source +0x18; +0x14
// is set to 0 by the constructor and never read again: this module keeps its version number there, so a buffer the game
// makes anew (streaming, reset of the race) is recognised by itself.
namespace bakedlight {
namespace {

constexpr uintptr_t kExecutor = 0x55E550, kCalls[] = {0x54E52F, 0x54E773, 0x54F287};
constexpr uintptr_t kLock = 0x5636F0, kUnlock = 0x563710;
constexpr int RM_STREAMS = 0x04, RM_VARIANTS = 0x28;
constexpr int VB_D3D = 0x04, VB_BYTES = 0x0C, VB_STRIDE = 0x10, VB_MARK = 0x14, VB_SOURCE = 0x18;
constexpr uint32_t FVF_XYZ = 2, FVF_DIFFUSE = 0x40;
constexpr int COLOUR_AT = 12, MAX_OPS = 48;
constexpr float SKY_SIZE = 2500.0f;  // the tracks reach 1970 m from the origin, the sky meshes 3500 and more

typedef void(__thiscall* ExecFn)(uintptr_t rm, uintptr_t block);

Look g_now;
int g_version = 1;            // of g_now; a buffer without a mark is the original
bool g_neutral = true;        // g_now changes nothing
bool g_hooked = false, g_failed = false, g_told = false;
int g_left = 0, g_leftNew = 0;  // vertices that may still be written this frame: changes / buffers just made
int g_done = 0, g_wait = 0, g_lastDone = 0, g_lastWait = 0;
bool g_busy = false;          // there may be buffers that are not up to date

float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

void Write(uintptr_t vb, const uint8_t* src, int count, int stride, Share share) {
    int bytes = count * stride;
    uint8_t* dst = nullptr;
    ((void(__thiscall*)(uintptr_t, int, int, uint8_t**, unsigned))kLock)(vb, 0, bytes, &dst, 0);
    if (!dst) return;
    if (g_neutral) {
        memcpy(dst, src, bytes);
    } else {
        float far2 = 0.0f;
        for (int i = 0; i < count; i += 7) {
            const float* p = (const float*)(src + i * stride);
            far2 = (std::max)(far2, (std::max)(std::fabs(p[0]), std::fabs(p[2])));
        }
        Look sky;
        if (far2 > SKY_SIZE) memcpy(sky.tint, g_now.sky, sizeof(sky.tint)), share = {};
        const Look& l = far2 > SKY_SIZE ? sky : g_now;
        uint32_t last = 0, out = 0;
        bool have = false;
        static uint8_t row[64];
        for (int i = 0; i < count; ++i, src += stride, dst += stride) {
            memcpy(row, src, stride);
            uint32_t c;
            memcpy(&c, src + COLOUR_AT, 4);
            if (!have || c != last) last = c, out = Shade(c, l, share), have = true;
            memcpy(row + COLOUR_AT, &out, 4);
            memcpy(dst, row, stride);  // write-combined memory: whole rows, in order, never read
        }
    }
    ((void(__thiscall*)(uintptr_t))kUnlock)(vb);
}

void Prepare(uintptr_t rm, uintptr_t block) {
    if (*(int*)(rm + RM_VARIANTS) >= 0) return;
    uint32_t* c = **(uint32_t***)(rm + RM_STREAMS);
    uintptr_t pair = block + 4;
    c += *c & 0xFFFF;
    int cls[8], n = 0;
    uint32_t* vtx = nullptr;
    for (int k = 0; k < MAX_OPS && *c; ++k, c += *c & 0xFFFF, pair += 8) {
        unsigned op = *c >> 16;
        if (op == 4) {
            vtx = c;
            uint32_t fvf = c[3];
            if ((int)c[8] >= 0 || (fvf & 0xE) != FVF_XYZ || !(fvf & FVF_DIFFUSE)) return;  // animated or without colours
            uintptr_t list = c[4], vb = list && list != 0xFFFFFFFF ? *(uintptr_t*)(list + 4) : 0;
            if (!vb || *(int*)(vb + VB_MARK) == (g_neutral ? 0 : g_version)) return;  // up to date: the usual case
        } else if (op == 0x4B) {
            return;  // cars and people: rebuilt every frame, lit by the game
        } else if (op == 0x20 && n < 8) {
            cls[n++] = snowcover::ClassOf(*(uintptr_t*)(pair + 4));
        }
    }
    if (!vtx) return;
    uintptr_t vb = *(uintptr_t*)(vtx[4] + 4);
    int stride = *(int*)(vb + VB_STRIDE), bytes = *(int*)(vb + VB_BYTES);
    const uint8_t* src = *(const uint8_t**)(vb + VB_SOURCE);
    if (!src || !*(uintptr_t*)(vb + VB_D3D) || stride < 16 || stride > 64 || bytes < stride) return;
    int count = bytes / stride, &left = *(int*)(vb + VB_MARK) == 0 ? g_leftNew : g_left;
    if (left <= 0) {
        ++g_wait;
        return;
    }
    left -= count + 60;  // the lock costs about as much as 60 vertices
    Write(vb, src, count, stride, ShareOf(g_now, cls, n));
    *(int*)(vb + VB_MARK) = g_neutral ? 0 : g_version;
    ++g_done;
}

void CollectSafe(uintptr_t rm, uintptr_t block) {
    __try {
        roadlight::Collect(rm, block);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        roadlight::Fail();
    }
}

void __fastcall DrawHook(uintptr_t rm, void*, uintptr_t block) {
    if (g_busy && !g_failed) {
        __try {
            Prepare(rm, block);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_failed = true;
            util::Log("Streckenlicht: abgebrochen (Ausnahme) - bleibt bis zum Neustart aus");
        }
    }
    ((ExecFn)kExecutor)(rm, block);
    if (roadlight::Wanted()) CollectSafe(rm, block);
}

bool Same(const Look& a, const Look& b, float eps) {
    const float *x = (const float*)&a, *y = (const float*)&b;
    for (size_t i = 0; i < sizeof(Look) / sizeof(float); ++i)
        if (std::fabs(x[i] - y[i]) > eps) return false;
    return true;
}

}  // namespace

Share ShareOf(const Look& l, const int* cls, int n) {
    Share s = {};
    int k = 0;
    for (int i = 0; i < n; ++i)
        if (cls[i] > 0 && cls[i] < 5) s.tone += l.tone[cls[i]], s.lift += l.lift[cls[i]], ++k;
    if (!k) return {l.tone[0], l.lift[0]};  // shade and blend masks have no class of their own
    return {s.tone / k, s.lift / k};
}

uint32_t Shade(uint32_t c, const Look& l, Share s) {
    float r = (float)((c >> 16) & 255) * (1.0f / 255.0f), g = (float)((c >> 8) & 255) * (1.0f / 255.0f), b = (float)(c & 255) * (1.0f / 255.0f);
    float lum = 0.30f * r + 0.59f * g + 0.11f * b;
    if (s.tone > 0.0f && lum > 0.0f) {  // white in the light, bluish in the shade
        float v = lum + ((std::min)(1.0f, 1.10f * std::pow(lum, 0.42f)) - lum) * s.lift;
        r += (v * (0.92f + 0.08f * v) - r) * s.tone, g += (v * (0.96f + 0.04f * v) - g) * s.tone, b += (v - b) * s.tone;
        lum = 0.30f * r + 0.59f * g + 0.11f * b;
    }
    if (l.flat > 0.0f && lum > 0.02f) {
        float k = std::pow((0.5f + 0.35f * s.lift) / lum, l.flat);
        r *= k, g *= k, b *= k;
    }
    r *= l.tint[0], g *= l.tint[1], b *= l.tint[2];
    return (c & 0xFF000000u) | (uint32_t)(Clamp01(r) * 255.0f + 0.5f) << 16 | (uint32_t)(Clamp01(g) * 255.0f + 0.5f) << 8 | (uint32_t)(Clamp01(b) * 255.0f + 0.5f);
}

bool Install() {
    if (g_hooked) return true;
    for (uintptr_t at : kCalls) {
        int32_t rel = (int32_t)(kExecutor - (at + 5));
        if (util::ReadOr<uint8_t>(at, 0) != 0xE8 || util::ReadOr<int32_t>(at + 1, 0) != rel) {
            util::Log("Streckenlicht: Aufruf bei %08X unbekannt, nicht installiert", (unsigned)at);
            return false;
        }
    }
    g_hooked = true;
    for (uintptr_t at : kCalls) {
        int32_t rel = (int32_t)((uintptr_t)&DrawHook - (at + 5));
        g_hooked = game::WriteCode(at + 1, &rel, 4) && g_hooked;
    }
    return g_hooked;
}

void Frame(const Look& want, bool fast) {
    if (!g_hooked) return;
    static const Look kNone;
    bool none = Same(want, kNone, 0.004f);
    if (none ? !g_neutral : g_neutral || !Same(want, g_now, 0.016f)) {
        g_now = none ? kNone : want, g_neutral = none;
        ++g_version;
        g_busy = true;  // stays on: hidden parts come into view later
        if (!g_told && !none) g_told = true, util::Log("Streckenlicht: eingebackene Farben werden angepasst (Tönung %.2f %.2f %.2f)", want.tint[0], want.tint[1], want.tint[2]);
    }
    g_lastDone = g_done, g_lastWait = g_wait;
    g_done = g_wait = 0;
    g_left = fast ? 2000000 : 16000, g_leftNew = fast ? 2000000 : 120000;
}

void Renew() { ++g_version; }

State Info() { return {g_hooked, g_failed, !g_neutral, g_lastDone, g_lastWait}; }

}  // namespace bakedlight
