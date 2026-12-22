#include "snowcover.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "d3d8min.h"
#include "snowcover_tables.h"
#include "util.h"

// Where the textures are: the Track object (Game+0x24) holds PersistentTrack at +0x4C, whose +0x14 is track.fsh in memory
// (PersistentTrack::Load 0x4382A0): 'SHPI', count at +8, then name and offset per picture. The renderer hangs its shared
// data on a picture's 'i' chunk (0x5E6E30 / 0x555410): "USED", then width +4, height +8, levels +0xC, format +0x14,
// Direct3D texture +0x18 (managed, so it can be locked), pixels in memory +0x2C.
namespace snowcover {
float shadeGrey = 200.0f;

namespace {

constexpr int T_TRACK_FSH = 0x4C + 0x14;
constexpr int MAX_TEX = 1024, STEPS = 48;
constexpr uint32_t DXT1 = 0x31545844, DXT3 = 0x33545844;
// without DXT (card or settings) the game unpacks the textures while loading: 8888, 565, 1555, 4444
struct Plain { uint32_t fmt; int bytes, rs, rb, gs, gb, bs, bb; };  // shift and bits per colour
constexpr Plain kPlain[] = {{0x15, 4, 16, 8, 8, 8, 0, 8}, {0x16, 4, 16, 8, 8, 8, 0, 8}, {0x17, 2, 11, 5, 5, 6, 0, 5}, {0x19, 2, 10, 5, 5, 5, 0, 5},
                            {0x1A, 2, 8, 4, 4, 4, 0, 4}};

struct Tex { uint8_t cls; int16_t step; uintptr_t d3d; };  // step: amount written last (-1 = unknown)
Tex g_tex[MAX_TEX];
int g_n = 0, g_listed = 0, g_next = 0, g_white = 0, g_pending = 0;
uintptr_t g_fsh = 0;
const snowtab::Env* g_env = nullptr;
bool g_touched = false, g_failed = false, g_told = false;

float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

}  // namespace

void Whiten(float& r, float& g, float& b, int cls, float s) {
    float l = (0.30f * r + 0.59f * g + 0.11f * b) * (1.0f / 255.0f), a;
    if (cls == snowtab::TREE || cls == snowtab::ROCK) {  // frost: the colour goes first (autumn leaves, moss)
        float grey = l * 255.0f, k = s * (cls == snowtab::TREE ? 0.92f : 0.6f);
        r += (grey - r) * k, g += (grey - g) * k, b += (grey - b) * k;
    }
    if (cls == snowtab::SHADE) {  // sunny and shaded parts meet at the same grey
        r += (shadeGrey - r) * s, g += (shadeGrey - g) * s, b += (shadeGrey - b) * s;
        return;
    }
    switch (cls) {  // bright texels are the ones on top: they catch the snow first
        case snowtab::ROCK: a = s * (std::min)(0.85f, (std::max)(0.05f, l * 1.7f - 0.15f)); break;
        case snowtab::TREE: a = s * (std::min)(0.85f, (std::max)(0.16f, l * 3.0f - 0.2f)); break;
        default: a = (std::min)(0.95f, Clamp01(s * 1.3f - (1.0f - s) * 0.45f * (1.0f - Clamp01(l * 1.5f)))); break;
    }
    float t = 255.0f * (0.70f + 0.30f * (std::min)(1.0f, l * 1.5f));
    r += (t * 0.95f - r) * a, g += (t * 0.975f - g) * a, b += (t - b) * a;
}

namespace {

int ShadeAlpha(int a, float s) { return (int)((a * 17.0f + (shadeGrey - a * 17.0f) * s) * (1.0f / 17.0f) + 0.5f); }  // 0..15

uint16_t Colour(uint16_t c, int cls, float s) {
    float r = (float)((c >> 11) * 255 / 31), g = (float)(((c >> 5) & 63) * 255 / 63), b = (float)((c & 31) * 255 / 31);
    Whiten(r, g, b, cls, s);
    return (uint16_t)(((int)(r * 31.0f / 255.0f + 0.5f) << 11) | ((int)(g * 63.0f / 255.0f + 0.5f) << 5) | (int)(b * 31.0f / 255.0f + 0.5f));
}

void PlainRow(const uint8_t* s, uint8_t* d, int n, const Plain& p, int cls, float amount) {
    for (int i = 0; i < n; ++i, s += p.bytes, d += p.bytes) {
        uint32_t v = 0;
        memcpy(&v, s, p.bytes);
        uint32_t rm = (1u << p.rb) - 1, gm = (1u << p.gb) - 1, bm = (1u << p.bb) - 1;
        float r = ((v >> p.rs) & rm) * 255.0f / rm, g = ((v >> p.gs) & gm) * 255.0f / gm, b = ((v >> p.bs) & bm) * 255.0f / bm;
        Whiten(r, g, b, cls, amount);
        v &= ~((rm << p.rs) | (gm << p.gs) | (bm << p.bs));
        v |= (uint32_t)(r * rm / 255.0f + 0.5f) << p.rs | (uint32_t)(g * gm / 255.0f + 0.5f) << p.gs | (uint32_t)(b * bm / 255.0f + 0.5f) << p.bs;
        if (cls == snowtab::SHADE && p.fmt == 0x15) v = (v & 0xFFFFFF) | (uint32_t)((v >> 24) + (shadeGrey - (v >> 24)) * amount + 0.5f) << 24;
        if (cls == snowtab::SHADE && p.fmt == 0x1A) v = (v & 0xFFF) | (uint32_t)ShadeAlpha((int)(v >> 12 & 15), amount) << 12;
        memcpy(d, &v, p.bytes);
    }
}

int StepOf(const Look& w, int cls) {
    float v = cls == snowtab::GROUND ? w.ground : cls == snowtab::ROAD ? w.road : cls == snowtab::ROCK ? w.rock : cls == snowtab::TREE ? w.tree : cls == snowtab::SHADE ? w.shade : 0.0f;
    return (int)(Clamp01(v) * STEPS + 0.5f);
}

uintptr_t Shared(uintptr_t pic) {  // the renderer's data of a picture, 0 = not in use
    for (int i = 0; i < 16; ++i) {
        uint32_t head = *(uint32_t*)pic;
        if ((head & 0xFF) == 'i') return (*(uint8_t*)(pic + 6) & 0x10) && memcmp((void*)(pic + 0x10), "USED", 4) == 0 ? pic + 0x14 : 0;
        if (!(head >> 8)) return 0;
        pic += head >> 8;
    }
    return 0;
}

void Open(uintptr_t fsh) {
    g_fsh = fsh, g_n = g_listed = g_next = 0, g_env = nullptr;
    if (memcmp((void*)fsh, "SHPI", 4) != 0) return;
    int n = *(int*)(fsh + 8);
    if (n <= 0 || n > MAX_TEX) return;
    for (const auto& e : snowtab::kEnvs)
        if (e.textures == n) g_env = &e;
    util::Log("Schnee: %d Streckentexturen - %s", n, g_env ? g_env->name : "Gegend nicht erkannt, der Boden bleibt wie er ist");
    if (!g_env) return;
    g_n = n;
    for (int i = 0; i < n; ++i) g_tex[i] = {snowtab::NONE, -1, 0};
    for (int c = 1; c < snowtab::CLASSES; ++c)
        for (int k = 0; k < g_env->list[c].n; ++k) g_tex[g_env->list[c].v[k]].cls = (uint8_t)c, g_listed += c != snowtab::SHADE;
}

// writes one texture; returns the work done in blocks, 0 = nothing to do for it
int Write(uintptr_t sh, int cls, int step) {
    auto* tex = *(IDirect3DTexture8**)(sh + 0x18);
    const uint8_t* src = *(const uint8_t**)(sh + 0x2C);
    int w = *(int*)(sh + 4), h = *(int*)(sh + 8), levels = *(int*)(sh + 0xC);
    uint32_t fmt = *(uint32_t*)(sh + 0x14);
    if (!tex || !src || w < 1 || h < 1 || w > 2048 || h > 2048 || levels < 1 || levels > 12) return 0;
    bool d3 = fmt == DXT3, dxt = d3 || fmt == DXT1;
    const Plain* pl = nullptr;
    for (const auto& p : kPlain)
        if (p.fmt == fmt) pl = &p;
    if (!g_told) {
        g_told = true;
        util::Log("Schnee: Texturen im Format %s, %d Stufen", dxt ? (d3 ? "DXT3" : "DXT1") : pl ? "ohne DXT" : "unbekannt - bleiben wie sie sind", levels);
    }
    if (!dxt && !pl) return 0;
    if (cls == snowtab::SHADE) {  // every shadow picture fades to its own mean: next to it lies road without one
        unsigned sum = 0, n = 0;
        if (d3) {
            for (int b = (w + 3) / 4 * ((h + 3) / 4); n < (unsigned)b * 16; src += 16)
                for (int k = 0; k < 8; ++k) sum += (src[k] & 15) + (src[k] >> 4), n += 2;
            src -= n;
            shadeGrey = sum * 17.0f / n;
        } else {
            shadeGrey = 200.0f;
        }
    }
    int total = 0;
    int gw = fmt == DXT1 ? (w + 3) / 4 : w, gh = fmt == DXT1 ? (h + 3) / 4 : h;  // the level sizes as the game counts them (0x5E7C00)
    int gbytes = pl ? pl->bytes : d3 ? 1 : 8;
    for (int lv = 0; lv < levels; ++lv) {
        int lw = (std::max)(1, w >> lv), lh = (std::max)(1, h >> lv);
        int cols = dxt ? (lw + 3) / 4 : lw, rows = dxt ? (lh + 3) / 4 : lh, bytes = dxt ? (d3 ? 16 : 8) : pl->bytes;
        D3DLOCKED_RECT lr = {};
        if (FAILED(tex->LockRect((UINT)lv, &lr, nullptr, 0)) || !lr.pBits) break;
        for (int y = 0; y < rows; ++y) {
            uint8_t* dst = (uint8_t*)lr.pBits + y * lr.Pitch;
            const uint8_t* s = src + y * cols * bytes;
            if (step <= 0) memcpy(dst, s, (size_t)cols * bytes);
            else if (dxt) Recolour(s, dst, cols, d3, cls, (float)step / STEPS);
            else PlainRow(s, dst, cols, *pl, cls, (float)step / STEPS);
        }
        tex->UnlockRect((UINT)lv);
        total += dxt ? cols * rows : cols * rows / 2;
        src += gw * gh * gbytes;
        gw = (std::max)(1, gw >> 1), gh = (std::max)(1, gh >> 1);
    }
    return total;
}

void Run(uintptr_t track, const Look& want, bool fast) {
    uintptr_t fsh = track ? util::Ptr(track + T_TRACK_FSH) : 0;
    if (!fsh) return;
    bool any = want.ground > 0.0f || want.road > 0.0f || want.rock > 0.0f || want.tree > 0.0f || want.shade > 0.0f;
    if (!any && !g_touched) return;
    if (fsh != g_fsh) Open(fsh);
    if (!g_n) return;
    int steps[snowtab::CLASSES];
    for (int c = 0; c < snowtab::CLASSES; ++c) steps[c] = StepOf(want, c);
    int budget = fast ? 60000 : 9000, pending = 0, white = 0, first = g_next;
    for (int k = 0; k < g_n; ++k) {
        int i = (first + k) % g_n;
        Tex& t = g_tex[i];
        if (t.cls == snowtab::NONE) continue;
        uintptr_t sh = Shared(fsh + *(uint32_t*)(fsh + 0x14 + i * 8)), d = sh ? *(uintptr_t*)(sh + 0x18) : 0;
        if (d != t.d3d) t.d3d = d, t.step = -1;  // made again since
        if (!d) continue;
        if (t.step != steps[t.cls]) {
            if (budget <= 0) {
                ++pending;
                continue;
            }
            int n = Write(sh, t.cls, steps[t.cls]);
            budget -= n;
            t.step = (int16_t)steps[t.cls];
            g_touched = true;
            if (budget <= 0) g_next = (i + 1) % g_n;
        }
        if (t.step > 0 && t.cls != snowtab::SHADE) ++white;
    }
    g_pending = pending, g_white = white;
    if (!any && !pending) g_touched = false;  // everything is the original again
}

}  // namespace

void Recolour(const uint8_t* src, uint8_t* dst, int blocks, bool dxt3, int cls, float amount) {
    for (int i = 0; i < blocks; ++i) {
        if (dxt3) {
            memcpy(dst, src, 8);  // the transparency stays; in the shadow pictures it holds the same grey once more
            if (cls == snowtab::SHADE)
                for (int k = 0; k < 8; ++k) dst[k] = (uint8_t)(ShadeAlpha(src[k] & 15, amount) | ShadeAlpha(src[k] >> 4, amount) << 4);
            src += 8, dst += 8;
        }
        uint16_t a, b;
        uint32_t bits;
        memcpy(&a, src, 2), memcpy(&b, src + 2, 2), memcpy(&bits, src + 4, 4);
        uint16_t na = Colour(a, cls, amount), nb = Colour(b, cls, amount);
        if (!dxt3) {  // the order of the two colours says how DXT1 reads the block: keep it
            if (a > b) {
                if (na < nb) std::swap(na, nb), bits ^= 0x55555555u;
                else if (na == nb) bits = 0;  // one colour: index 3 would turn transparent
            } else if (na > nb) {
                std::swap(na, nb), bits ^= ~(bits >> 1) & 0x55555555u;  // three colours + transparent: only 0 and 1 change places
            }
        }
        memcpy(dst, &na, 2), memcpy(dst + 2, &nb, 2), memcpy(dst + 4, &bits, 4);
        src += 8, dst += 8;
    }
}

void Frame(uintptr_t track, const Look& want, bool fast) {
    if (g_failed) return;
    __try {
        Run(track, want, fast);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_failed = true;
        util::Log("Schnee: Boden abgebrochen (Ausnahme) - bleibt bis zum Neustart aus");
    }
}

void Forget() {
    g_fsh = 0, g_n = g_listed = g_white = g_pending = 0, g_env = nullptr;
}

int ClassOf(uintptr_t ref) {
    if (!g_n || !ref) return snowtab::NONE;
    const char* tag = (const char*)(ref + 4);  // "0014"
    int i = 0;
    for (int k = 0; k < 4; ++k) {
        if (tag[k] < '0' || tag[k] > '9') return snowtab::NONE;
        i = i * 10 + tag[k] - '0';
    }
    if (i >= g_n || g_tex[i].cls == snowtab::NONE) return snowtab::NONE;
    // signs and barriers use the same numbers for the pictures of level.fsh: only the same picture counts
    return Shared(g_fsh + *(uint32_t*)(g_fsh + 0x14 + i * 8)) == *(uintptr_t*)(ref + 0x24) ? g_tex[i].cls : snowtab::NONE;
}

State Info() { return {g_n, g_listed, g_white, g_pending, g_env ? g_env->name : nullptr, g_failed}; }

}  // namespace snowcover
