#include "roadlight.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "d3d8min.h"
#include "util.h"

namespace roadlight {
namespace {

// EAGL's state after a part was drawn (see bakedlight.cpp for the command stream)
constexpr uintptr_t kDevice = 0x847068, kWorldVp = 0x722C08, kModel = 0x8465F8, kView = 0x846678;
constexpr uintptr_t kPrimType = 0x847944, kVerts = 0x8474FC, kPrims = 0x847504, kTextures = 0x846954;
constexpr int VP_VIEW = 0x74;
constexpr int RM_STREAMS = 0x04, RM_VARIANTS = 0x28, VB_BYTES = 0x0C, VB_STRIDE = 0x10, VB_SOURCE = 0x18;
// The four materials of the tracks, told apart by their vertices (programs in EAGL/eaglrm.o; stage: picture(uv of the vertex)):
//   0x142 NamedTexture       0: t(0), x colour, holes and glass by its alpha
//   0x242 ShadowTexture      0: t(0), 1: shade(1), t x shade x colour
//   0x342 BlendedOverlay     0: a(1), 1: b(2), 2: mask(0), from a to b by the alpha of the mask, x colour
//   0x442 BlendedWithShadow  the same with 3: shade(3)
// The shade belongs to the sun and is left out here.
constexpr uint32_t FVF_ONE = 0x142, FVF_SHADE = 0x242, FVF_BLEND = 0x342, FVF_BLEND_SHADE = 0x442;
constexpr int MATERIALS = 4, MAX_OPS = 48, MAX_LIGHTS = 16;
constexpr float SKY_SIZE = 2500.0f;

// how the beam opens: tangents of the angles to the side, up and down
constexpr float SIDE = 0.85f, TOP = 0.34f, BOTTOM = 0.38f;
constexpr int COOKIE_W = 128, COOKIE_H = 256, FADE_W = 128;
constexpr float NEARER = 4e-6f;  // the place comes from the same sum as in the game's program; this is for safety only

struct Bounds { float lo[3], hi[3]; int count; uint32_t probe; };
std::unordered_map<uintptr_t, Bounds> g_bounds;  // by the source of the vertices
Source g_source = nullptr;
bool g_failed = false, g_open = false;           // open: the lights of this picture have been asked for
int g_parts = 0, g_drawn = 0, g_lastParts = 0, g_lastDrawn = 0;

struct Lamp { Light l; float p[3], r[3], u[3], f[3]; float shape[16], fade[16]; DWORD colour; };  // renderer coordinates
Lamp g_lamps[MAX_LIGHTS];
int g_lampN = 0;

struct Count { int seen, lit, noPicture, failed; };  // per material, for the log
Count g_count[MATERIALS];
int g_other = 0, g_frames = 0, g_reports = 0;
HRESULT g_hr = S_OK;

IDirect3DDevice8* g_dev = nullptr;  // owner of the following
IDirect3DTexture8 *g_cookie = nullptr, *g_fade = nullptr, *g_disc = nullptr, *g_flat = nullptr;
DWORD g_programs[MATERIALS] = {}, g_saved = 0;
bool g_noPrograms = false;

// the light check: what became of every part
enum Fate { LIT, FAR_AWAY, OTHER_VIEW, OTHER_KIND, SKY, BROKEN, FATES };
const char* const kFate[FATES] = {"lit", "far", "view", "kind", "sky", "broken"};
struct Note { int fate, id, material, lit; unsigned fvf, count; int frames, stride; uintptr_t rm, block, vb, src; Part p; HRESULT hr; float view[2]; bool odd; DWORD state[13]; };
constexpr DWORD kNoted[13] = {7, 14, 23, 27, 19, 20, 15, 24, 22, 47, 28, 9, 153};  // depth on, written, how; blending x3; alpha test x2; culling, bias, fog, shading, software vertices
int g_check = CHECK_OFF, g_id = 0, g_lastFates[FATES] = {}, g_fates[FATES] = {};
bool g_note = false;
std::vector<Note> g_notes, g_lastNotes;

int MaterialOf(unsigned fvf) { return fvf == FVF_ONE ? 0 : fvf == FVF_SHADE ? 1 : fvf == FVF_BLEND ? 2 : fvf == FVF_BLEND_SHADE ? 3 : -1; }

float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
float Smooth(float a, float b, float x) {
    x = Clamp01((x - a) / (b - a));
    return x * x * (3.0f - 2.0f * x);
}
float Bell(float x, float w) { return std::exp(-(x / w) * (x / w)); }

bool Sane(const float* lo, const float* hi) {
    for (int a = 0; a < 3; ++a)
        if (!(lo[a] > -20000.0f && hi[a] < 20000.0f && lo[a] <= hi[a])) return false;
    return true;
}

const Bounds& BoundsOf(uintptr_t src, int count, int stride) {
    uint32_t probe = *(uint32_t*)src ^ *(uint32_t*)(src + 8) * 31u ^ *(uint32_t*)(src + (count - 1) * stride) * 17u;
    if (g_bounds.size() > 20000) g_bounds.clear();
    Bounds& b = g_bounds[src];
    if (b.count == count && b.probe == probe) return b;
    b.count = count, b.probe = probe;
    // Written out by hand on purpose. With std::min and std::max on b.lo[a] and b.hi[a] in a loop over the three axes the
    // 32-bit compiler (19.44, /O2) keeps one register for all three and compares x and y with the limit of z. The boxes came
    // out too small or empty, and parts of the road stayed dark (v0.37 and v0.38).
    float x0 = 1e9f, y0 = 1e9f, z0 = 1e9f, x1 = -1e9f, y1 = -1e9f, z1 = -1e9f;
    for (int i = 0; i < count; ++i) {
        const float* p = (const float*)(src + i * stride);
        float x = p[0], y = p[1], z = p[2];
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
        if (z < z0) z0 = z;
        if (z > z1) z1 = z;
    }
    b.lo[0] = x0, b.lo[1] = y0, b.lo[2] = z0, b.hi[0] = x1, b.hi[1] = y1, b.hi[2] = z1;
    return b;
}

// ---- the pictures of the light ----

float BeamAt(float side, float height) {  // tangents of the angles to the axis of the lamps
    float hot = Bell(side - 0.09f, 0.16f) + Bell(side + 0.09f, 0.16f), wide = Bell(side, 0.50f);
    float across = 0.55f * (std::min)(hot, 1.25f) + 0.45f * wide;
    // Dipped light gets weaker above the height of the lamps, but it does not end there: a road that climbs in front of the
    // car stands above that line from its first metre on.
    float v = height < -0.012f ? 0.42f + 0.58f * std::exp((height + 0.012f) / 0.14f)  // the road right in front of the car: less
                               : 0.58f * Bell(height + 0.012f, 0.060f) + 0.42f * (1.0f - Smooth(0.0f, TOP + 0.012f, height + 0.012f));
    float edge = Smooth(0.0f, 0.16f, SIDE - std::fabs(side)) * Smooth(0.0f, 0.08f, TOP - height) * Smooth(0.0f, 0.12f, BOTTOM + height);
    return Clamp01(across * v * edge);
}

template <class F>
IDirect3DTexture8* Picture(IDirect3DDevice8* d, int w, int h, F at) {
    IDirect3DTexture8* t = nullptr;
    if (FAILED(d->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t)) || !t) return nullptr;
    D3DLOCKED_RECT lr;
    if (FAILED(t->LockRect(0, &lr, nullptr, 0))) {
        t->Release();
        return nullptr;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            DWORD v = (DWORD)(Clamp01(at(x, y)) * 255.0f + 0.5f);
            ((DWORD*)((char*)lr.pBits + y * lr.Pitch))[x] = 0xFF000000u | v << 16 | v << 8 | v;
        }
    t->UnlockRect(0);
    return t;
}

// ---- the vertex programs ----
// One for each material: place, fog, colour and pictures exactly as in the game's own program (its constants c0-c3 = camera
// and c16 = fog are still set), and the places in the pictures of the light for stage 4 (beam, projected) and 5 (reach).

constexpr DWORD R0 = 0x80000000, V0 = 0x90000000, C0 = 0xA0000000, O_POS = 0xC0000000, O_FOG = 0xC0000001, O_COLOUR = 0xD0000000, O_T0 = 0xE0000000;
constexpr DWORD X = 1 << 16, Y = 2 << 16, Z = 4 << 16, W = 8 << 16, ALL = 15 << 16, SAME = 0xE4 << 16, SX = 0, SZ = 0xAA << 16, SW = 0xFF << 16, MINUS = 1 << 24;
constexpr DWORD MOV = 1, MAD = 4, MUL = 5, DP4 = 9, EXP = 14, M4X4 = 20;
constexpr DWORD MY_CONST = 88;  // c88-c93

bool MakePrograms(IDirect3DDevice8* d) {
    static const int kUv[MATERIALS][4] = {{0, -1}, {0, 1, -1}, {1, 2, 0, -1}, {1, 2, 0, 3}};  // stage <- uv of the vertex
    for (int m = 0; m < MATERIALS; ++m) {
        DWORD decl[16], code[96], *q = decl;
        *q++ = 0x20000000;                       // stream 0
        *q++ = 0x40020000, *q++ = 0x40040001;    // v0 float3, v1 colour
        for (int k = 0; k <= m; ++k) *q++ = 0x40010002 + k;  // v2.. float2
        *q = 0xFFFFFFFF;
        q = code;
        auto op = [&](DWORD o, DWORD dst, DWORD a, DWORD b = 0, DWORD c = 0) {
            *q++ = o, *q++ = dst, *q++ = a;
            if (b) *q++ = b;
            if (c) *q++ = c;
        };
        const DWORD c = C0 + MY_CONST;
        *q++ = 0xFFFE0101;
        for (int s = 0; s < 4 && kUv[m][s] >= 0; ++s) op(MOV, O_T0 + s | ALL, V0 + 2 + kUv[m][s] | SAME);
        op(MOV, O_COLOUR | ALL, V0 + 1 | SAME);
        op(M4X4, R0 | ALL, V0 | SAME, C0 | SAME);
        op(MUL, R0 + 1 | W, C0 + 16 | SW, R0 | SW);
        op(EXP, O_FOG | X, R0 + 1 | SAME | MINUS);
        op(MAD, R0 | Z, R0 | SW, c + 5 | SX | MINUS, R0 | SZ);
        op(MOV, O_POS | ALL, R0 | SAME);
        op(DP4, O_T0 + 4 | X, V0 | SAME, c | SAME);
        op(DP4, O_T0 + 4 | Y, V0 | SAME, c + 1 | SAME);
        op(DP4, O_T0 + 4 | Z, V0 | SAME, c + 2 | SAME);
        op(DP4, O_T0 + 4 | W, V0 | SAME, c + 2 | SAME);
        op(DP4, O_T0 + 5 | X, V0 | SAME, c + 3 | SAME);
        op(DP4, O_T0 + 5 | Y, V0 | SAME, c + 4 | SAME);
        *q = 0x0000FFFF;
        HRESULT hr = d->CreateVertexShader(decl, code, &g_programs[m], 0);
        if (FAILED(hr) || !g_programs[m]) {
            util::Log("Licht auf der Straße: Vertexprogramm %d nicht angenommen (%08X)", m, (unsigned)hr);
            return false;
        }
    }
    return true;
}

bool Prepare(IDirect3DDevice8* d) {
    if (d != g_dev) g_cookie = g_fade = g_disc = g_flat = nullptr, g_saved = 0, g_noPrograms = false, memset(g_programs, 0, sizeof(g_programs)), g_dev = d;  // the old ones went with the old device
    if (!g_cookie)
        g_cookie = Picture(d, COOKIE_W, COOKIE_H, [](int x, int y) {
            if (x == 0 || y == 0 || x == COOKIE_W - 1 || y == COOKIE_H - 1) return 0.0f;
            return BeamAt(((x + 0.5f) / COOKIE_W * 2.0f - 1.0f) * SIDE, TOP - (y + 0.5f) / COOKIE_H * (TOP + BOTTOM));
        });
    if (!g_fade)  // upper half: along the beam; lower half: height above and below a beacon; both 0 at the ends
        g_fade = Picture(d, FADE_W, 4, [](int x, int y) {
            float u = (x + 0.5f) / FADE_W;
            if (x == 0 || x == FADE_W - 1) return 0.0f;
            if (y >= 2) return Smooth(0.0f, 0.42f, u) * Smooth(0.0f, 0.42f, 1.0f - u);
            return Smooth(0.015f, 0.09f, u) * (1.0f - u * u) * (1.0f - 0.55f * u);
        });
    if (!g_disc)
        g_disc = Picture(d, 64, 64, [](int x, int y) {
            float a = (x + 0.5f) / 32.0f - 1.0f, b = (y + 0.5f) / 32.0f - 1.0f, r = std::sqrt(a * a + b * b);
            return r >= 0.96f ? 0.0f : (1.0f - r) * (1.0f - r) * Smooth(0.0f, 0.10f, r + 0.05f);
        });
    if (!g_flat) g_flat = Picture(d, 4, 4, [](int, int) { return 1.0f; });
    if (!g_programs[0] && !g_noPrograms) g_noPrograms = !MakePrograms(d);
    return g_cookie && g_fade && g_disc && !g_noPrograms;
}

// row vectors: out = a x b
void Mul(const float* a, const float* b, float* out) {
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 4; ++k) r[i * 4 + k] = a[i * 4] * b[k] + a[i * 4 + 1] * b[4 + k] + a[i * 4 + 2] * b[8 + k] + a[i * 4 + 3] * b[12 + k];
    memcpy(out, r, sizeof(r));
}

float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// column c of m = x * (axis . place) + y, for places in the renderer's world
void Column(float* m, int c, const float* axis, float scale, const float* origin, float add) {
    for (int i = 0; i < 3; ++i) m[i * 4 + c] = axis[i] * scale;
    m[12 + c] = -Dot(axis, origin) * scale + add;
}

void LightMatrices(Lamp& f) {  // columns: 0 and 1 the place in the picture, 2 what it is divided by
    const Light& l = f.l;
    float *m = f.shape, *n = f.fade;
    memset(m, 0, 64), memset(n, 0, 64);
    if (l.kind == BEAM) {
        float s = 0.5f / SIDE, t = 1.0f / (TOP + BOTTOM);
        for (int i = 0; i < 3; ++i) {  // s = 0.5 + side / (2 SIDE), t = (TOP - height) / (TOP + BOTTOM), both x distance
            m[i * 4] = f.r[i] * s + f.f[i] * 0.5f;
            m[i * 4 + 1] = -f.u[i] * t + f.f[i] * TOP * t;
            m[i * 4 + 2] = f.f[i];
        }
        for (int c = 0; c < 3; ++c) m[12 + c] = -(f.p[0] * m[c] + f.p[1] * m[4 + c] + f.p[2] * m[8 + c]);
        Column(n, 0, f.f, 1.0f / l.range, f.p, 0.0f);
        n[13] = 0.25f;
    } else {
        Column(m, 0, f.r, 0.5f / l.range, f.p, 0.5f);
        Column(m, 1, f.f, 0.5f / l.range, f.p, 0.5f);
        m[14] = 1.0f;
        Column(n, 0, f.u, 0.5f / 6.0f, f.p, 0.5f);
        n[13] = 0.75f;
    }
}

bool Reaches(const Lamp& f, const Part& p) {
    const Light& l = f.l;
    float c[3], r = l.range;
    for (int i = 0; i < 3; ++i) c[i] = f.p[i];
    if (l.kind == BEAM) {  // some metres more than needed: a part too many costs little, one too few is a black box
        r = l.range * 0.68f + 10.0f;
        for (int i = 0; i < 3; ++i) c[i] += f.f[i] * l.range * 0.5f;
    }
    float lo[3], hi[3];
    memcpy(lo, p.lo, 12), memcpy(hi, p.hi, 12);
    if (p.moved) {
        float mid[3], half[3];
        for (int i = 0; i < 3; ++i) mid[i] = (lo[i] + hi[i]) * 0.5f, half[i] = (hi[i] - lo[i]) * 0.5f;
        for (int i = 0; i < 3; ++i) {
            const float* m = p.model;
            float q = mid[0] * m[i] + mid[1] * m[4 + i] + mid[2] * m[8 + i] + m[12 + i];
            float h = std::fabs(half[0] * m[i]) + std::fabs(half[1] * m[4 + i]) + std::fabs(half[2] * m[8 + i]);
            lo[i] = q - h, hi[i] = q + h;
        }
    }
    float d2 = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float d = c[i] < lo[i] ? lo[i] - c[i] : c[i] > hi[i] ? c[i] - hi[i] : 0.0f;
        d2 += d * d;
    }
    if (d2 > r * r) return false;
    if (l.kind == BEAM) {  // all of it behind the lamps?
        float best = -1e9f;
        for (int k = 0; k < 8; ++k) {
            float q[3] = {(k & 1 ? hi : lo)[0] - f.p[0], (k & 2 ? hi : lo)[1] - f.p[1], (k & 4 ? hi : lo)[2] - f.p[2]};
            best = (std::max)(best, Dot(q, f.f));
        }
        if (best < -1.0f) return false;
    }
    return true;
}

void Stage(IDirect3DDevice8* d, DWORD s, DWORD cop, DWORD c1, DWORD c2, DWORD aop, DWORD a1, DWORD coord, DWORD transform) {
    d->SetTextureStageState(s, D3DTSS_COLOROP, cop);
    d->SetTextureStageState(s, D3DTSS_COLORARG1, c1);
    d->SetTextureStageState(s, D3DTSS_COLORARG2, c2);
    d->SetTextureStageState(s, D3DTSS_ALPHAOP, aop);
    d->SetTextureStageState(s, D3DTSS_ALPHAARG1, a1);
    d->SetTextureStageState(s, D3DTSS_TEXCOORDINDEX, coord);
    d->SetTextureStageState(s, D3DTSS_TEXTURETRANSFORMFLAGS, transform);
}

// Everything that differs from the game's own state, apart from the numbers of the single light.
void Setup(IDirect3DDevice8* d, int material) {
    static const DWORD kStates[][2] = {{D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_FOGCOLOR, 0},
        {D3DRS_SPECULARENABLE, FALSE}, {D3DRS_STENCILENABLE, FALSE}, {D3DRS_COLORWRITEENABLE, 7}, {D3DRS_ALPHABLENDENABLE, TRUE},
        {D3DRS_DESTBLEND, D3DBLEND_ONE}, {D3DRS_BLENDOP, D3DBLENDOP_ADD}, {D3DRS_ALPHAREF, 16}, {D3DRS_ALPHAFUNC, D3DCMP_GREATER}};
    for (auto& s : kStates) d->SetRenderState(s[0], s[1]);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, material == 0);
    d->SetRenderState(D3DRS_SRCBLEND, material == 0 ? D3DBLEND_SRCALPHA : D3DBLEND_ONE);
    d->SetVertexShader(g_programs[material]);
    d->SetPixelShader(0);
    // stages 0-3 keep the game's pictures; what is not needed is passed over
    for (DWORD s = 0; s < 4; ++s) {
        bool mine = s == 0 || (material >= 2 && s == 1), mask = material >= 2 && s == 2;
        DWORD what = mine ? D3DTA_TEXTURE : D3DTA_CURRENT;
        Stage(d, s, mask ? D3DTOP_BLENDTEXTUREALPHA : D3DTOP_SELECTARG1, what, mask ? D3DTA_TEMP : D3DTA_CURRENT,
              s == 0 && material == 0 ? D3DTOP_MODULATE : D3DTOP_SELECTARG1, what, s, D3DTTFF_DISABLE);
        d->SetTextureStageState(s, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        d->SetTextureStageState(s, D3DTSS_RESULTARG, material >= 2 && s == 0 ? D3DTA_TEMP : D3DTA_CURRENT);
    }
    for (DWORD s = 4; s < 6; ++s) {
        Stage(d, s, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, s, s == 4 ? D3DTTFF_COUNT4 | D3DTTFF_PROJECTED : D3DTTFF_DISABLE);
        d->SetTextureStageState(s, D3DTSS_RESULTARG, D3DTA_CURRENT);
        d->SetTextureStageState(s, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetTextureStageState(s, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
        d->SetTextureStageState(s, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
        d->SetTextureStageState(s, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
        d->SetTextureStageState(s, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    }
    Stage(d, 6, D3DTOP_MODULATE2X, D3DTA_TFACTOR, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, 6, D3DTTFF_DISABLE);
    d->SetTextureStageState(6, D3DTSS_RESULTARG, D3DTA_CURRENT);
    Stage(d, 7, D3DTOP_DISABLE, D3DTA_CURRENT, D3DTA_CURRENT, D3DTOP_DISABLE, D3DTA_CURRENT, 7, D3DTTFF_DISABLE);
    d->SetTexture(5, g_fade);
}

void SetLamp(IDirect3DDevice8* d, const Lamp& f, const Part& p) {
    float a[16], b[16], c[6][4] = {};
    memcpy(a, f.shape, 64), memcpy(b, f.fade, 64);
    if (p.moved) Mul(p.model, f.shape, a), Mul(p.model, f.fade, b);
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 3; ++k) c[k][i] = a[i * 4 + k];
        for (int k = 0; k < 2; ++k) c[3 + k][i] = b[i * 4 + k];
    }
    c[5][0] = NEARER;
    d->SetVertexShaderConstant(MY_CONST, c, 6);
    d->SetTexture(4, f.l.kind != BEAM ? g_disc : g_check == CHECK_FLAT ? g_flat : g_cookie);
    d->SetRenderState(D3DRS_TEXTUREFACTOR, f.colour);
}

// A state block with nothing in it but what Setup and SetLamp change: small enough to be used for every part.
bool MakeSaved(IDirect3DDevice8* d) {
    if (g_saved) return true;
    static const Lamp kLamp = {};
    static const Part kPart = {};
    if (FAILED(d->BeginStateBlock())) return false;
    Setup(d, 0);
    SetLamp(d, kLamp, kPart);
    d->SetRenderState(D3DRS_FOGENABLE, TRUE);  // Paint changes it
    if (FAILED(d->EndStateBlock(&g_saved))) g_saved = 0;
    return g_saved != 0;
}

// The light check: the part once more in one colour, added to the picture or in place of it. own = with the vertex program of
// the light, otherwise with the one the game has just used.
void Paint(IDirect3DDevice8* d, const Part& p, int material, DWORD colour, bool own, bool replace) {
    DWORD vs = 0, ps = 0;
    bool know = SUCCEEDED(d->GetVertexShader(&vs)) && SUCCEEDED(d->GetPixelShader(&ps));
    if (!know || !Prepare(d) || !MakeSaved(d) || (own && (material < 0 || !g_lampN))) return;
    d->CaptureStateBlock(g_saved);
    Setup(d, material < 0 ? 1 : material);
    if (own) SetLamp(d, g_lamps[0], p);
    else d->SetVertexShader(vs);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    d->SetTextureStageState(0, D3DTSS_RESULTARG, D3DTA_CURRENT);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFF000000u | colour);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, replace ? D3DBLEND_ZERO : D3DBLEND_ONE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->DrawIndexedPrimitive(p.prim, 0, p.verts, 0, p.prims);
    d->ApplyStateBlock(g_saved);
    d->SetVertexShader(vs), d->SetPixelShader(ps);
}

DWORD IdColour(int id) { return (DWORD)((id * 37 + 60) & 255) << 16 | (DWORD)(id & 255) << 8 | (DWORD)((id >> 8) * 64 + 40); }  // green + blue give the number

// What becomes of a part, and the light for it.
void CollectPart(uintptr_t rm, uintptr_t block) {
    int variant = *(int*)(rm + RM_VARIANTS);
    uint32_t* c = (*(uint32_t***)(rm + RM_STREAMS))[variant < 0 ? 0 : **(short**)(block + 8 + variant * 8)];
    uint32_t* vtx = nullptr;
    c += *c & 0xFFFF;
    for (int k = 0; k < MAX_OPS && *c; ++k, c += *c & 0xFFFF) {
        if (*c >> 16 == 4) vtx = c;
        if (*c >> 16 == 0x4B) return;  // cars and people
    }
    // The mirror picture of the paint and the rear view look elsewhere: not wanted here. The camera only has to be about the
    // same: light belongs to places, not to a view, and the numbers of the camera that drew the part are still set.
    const float *view = (const float*)kView, *world = (const float*)(*(uintptr_t*)kWorldVp + VP_VIEW);
    float turn = 0.0f, shift = 0.0f;
    if (memcmp(view, world, 64)) {
        for (int i = 0; i < 12; ++i) turn = (std::max)(turn, std::fabs(view[i] - world[i]));
        for (int i = 0; i < 3; ++i) {  // where the cameras stand
            float a = 0.0f, b = 0.0f;
            for (int k = 0; k < 3; ++k) a -= view[12 + k] * view[i * 4 + k], b -= world[12 + k] * world[i * 4 + k];
            shift = (std::max)(shift, std::fabs(a - b));
        }
        if (!(turn < 0.6f && shift < 20.0f)) {
            ++g_fates[OTHER_VIEW];
            return;  // not even painted: this is another picture
        }
    }
    bool same = turn < 0.05f && shift < 3.0f;
    IDirect3DDevice8* d = *(IDirect3DDevice8**)kDevice;
    if (!d) return;
    if (!g_open) {
        static Light lights[MAX_LIGHTS];
        g_open = true;
        SetLights(lights, g_source(lights, MAX_LIGHTS));
    }
    Part p = {};
    p.prim = *(unsigned*)kPrimType, p.verts = *(unsigned*)kVerts, p.prims = *(unsigned*)kPrims;
    bool drawn = p.verts > 0 && p.verts <= 65535 && p.prims > 0 && p.prims <= 100000 && p.prim >= 4 && p.prim <= 6;
    int m = -1, fate = OTHER_KIND, stride = 0, bytes = 0;
    uintptr_t vb = 0, src = 0;
    bool odd = false;
    if (vtx) {
        p.fvf = vtx[3], m = MaterialOf(p.fvf);
        uintptr_t list = vtx[4];
        vb = list && list != 0xFFFFFFFF ? *(uintptr_t*)(list + 4) : 0, src = vb ? *(uintptr_t*)(vb + VB_SOURCE) : 0;
        stride = vb ? *(int*)(vb + VB_STRIDE) : 0, bytes = vb ? *(int*)(vb + VB_BYTES) : 0;
        if ((int)vtx[8] >= 0) m = -1;  // animated
        for (int i = 0; i < 3; ++i) p.lo[i] = -1e6f, p.hi[i] = 1e6f;  // size unknown: drawn for every light
        if (m >= 0 && src && stride >= 16 && stride <= 64 && bytes >= stride) {
            const Bounds& b = BoundsOf(src, bytes / stride, stride);
            odd = !Sane(b.lo, b.hi);
            if (!odd) memcpy(p.lo, b.lo, 12), memcpy(p.hi, b.hi, 12);
        }
    }
    memcpy(p.model, (const void*)kModel, 64);
    static const float I[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) p.moved = p.moved || std::fabs(p.model[i] - I[i]) > 1e-6f;
    Note n = {};
    if (g_note)
        for (int i = 0; i < 13; ++i) d->GetRenderState((D3DRENDERSTATETYPE)kNoted[i], &n.state[i]);
    int lit = 0;
    g_hr = S_OK;
    if (m < 0 || !drawn) {
        ++g_other;
    } else if (!same) {
        fate = OTHER_VIEW;
    } else if (p.hi[0] < 1e5f && (std::max)((std::max)(-p.lo[0], p.hi[0]), (std::max)(-p.lo[2], p.hi[2])) > SKY_SIZE) {
        fate = SKY;
    } else {
        ++g_parts, ++g_count[m].seen;
        if (!*(uintptr_t*)kTextures) ++g_count[m].noPicture;
        lit = g_lampN ? LightPart(d, p) : 0;
        g_drawn += lit, g_count[m].lit += lit > 0, g_count[m].failed += FAILED(g_hr);
        fate = FAILED(g_hr) ? BROKEN : lit ? LIT : FAR_AWAY;
    }
    ++g_fates[fate];
    int id = ++g_id;
    if (g_check == CHECK_PARTS && drawn) {
        static const DWORD kColour[FATES] = {0x004800, 0x000060, 0x505000, 0x600000, 0x500050, 0x606060};
        Paint(d, p, m, odd ? 0x005050 : kColour[fate], false, false);
    } else if (g_check == CHECK_DEPTH && m >= 0 && drawn) {
        Paint(d, p, m, 0x500000, false, false);  // red: what the game has drawn; green on it: where the light may go
        Paint(d, p, m, 0x005000, true, false);
    } else if (g_check == CHECK_IDS && drawn) {
        Paint(d, p, m, IdColour(id), false, true);
    }
    if (g_note && g_notes.size() < 4000) {
        n.fate = fate, n.id = id, n.material = m, n.lit = lit, n.fvf = p.fvf, n.count = stride > 0 ? bytes / stride : 0, n.frames = vtx ? (int)vtx[8] : 0, n.stride = stride;
        n.rm = rm, n.block = block, n.vb = vb, n.src = src, n.p = p, n.hr = g_hr, n.view[0] = turn, n.view[1] = shift, n.odd = odd;
        g_notes.push_back(n);
    }
}

void Report() {  // what became of the parts, summed over some pictures; a few times per start
    if (g_drawn) ++g_frames;
    if (g_reports >= 8 || g_frames < (g_reports ? 1800 : 180)) return;
    ++g_reports;
    const Count* c = g_count;
    util::Log("Licht auf der Straße: %d Lichter, gesehen/beleuchtet in %d Bildern: einfach %d/%d, Schatten %d/%d, Übergang %d/%d, Übergang+Schatten %d/%d, andere %d; ohne Bild %d %d %d %d, Fehler %d %d %d %d (%08X)",
              g_lampN, g_frames, c[0].seen, c[0].lit, c[1].seen, c[1].lit, c[2].seen, c[2].lit, c[3].seen, c[3].lit, g_other, c[0].noPicture, c[1].noPicture,
              c[2].noPicture, c[3].noPicture, c[0].failed, c[1].failed, c[2].failed, c[3].failed, (unsigned)g_hr);
    memset(g_count, 0, sizeof(g_count));
    g_other = g_frames = 0;
}

}  // namespace

void Fail() {
    if (!g_failed) util::Log("Licht auf der Straße: abgebrochen (Ausnahme) - bleibt bis zum Neustart aus");
    g_failed = true;
}

void Collect(uintptr_t rm, uintptr_t block) { CollectPart(rm, block); }

void Use(Source s) {
    g_source = s;
    if (!s) g_lampN = 0, g_open = false;
}

bool Wanted() { return g_source && !g_failed; }

void EndWorld() {
    if (Wanted()) Report();
    g_lastParts = g_parts, g_lastDrawn = g_drawn;
    g_parts = g_drawn = 0, g_open = false;
    memcpy(g_lastFates, g_fates, sizeof(g_fates)), memset(g_fates, 0, sizeof(g_fates));
    if (g_note) g_lastNotes.swap(g_notes);
    g_notes.clear(), g_id = 0;
}

void SetCheck(int mode) { g_check = mode < 0 || mode >= CHECKS ? CHECK_OFF : mode; }

void Record(bool on) { g_note = on; }

std::string Records() {
    std::string s;
    char b[640];
    for (int k = 0; k < g_lampN; ++k) {
        const Light& l = g_lamps[k].l;
        sprintf_s(b, "lamp %d kind %d at %.2f %.2f %.2f fwd %.4f %.4f %.4f up %.4f %.4f %.4f range %.1f colour %.3f %.3f %.3f\n", k, l.kind, l.pos[0], l.pos[1], l.pos[2],
                  l.fwd[0], l.fwd[1], l.fwd[2], l.up[0], l.up[1], l.up[2], l.range, l.colour[0], l.colour[1], l.colour[2]);
        s += b;
    }
    s += "id fate material lit | format vertices(buffer/drawn) primitives type frames | size lo..hi (z as in the renderer) | moved view(turn,shift) odd hr | render method, block, buffer, source | depth write func blend src dst atest aref cull bias fog shade software\n";
    for (const Note& n : g_lastNotes) {
        sprintf_s(b, "%d %s %d %d | %03X %u/%u %u %u %d | %.1f %.1f %.1f .. %.1f %.1f %.1f | %d %.4f %.2f %d %08X | %08X %08X %08X %08X |", n.id, kFate[n.fate], n.material, n.lit, n.fvf, n.count,
                  n.p.verts, n.p.prims, n.p.prim, n.frames, n.p.lo[0], n.p.lo[1], n.p.lo[2], n.p.hi[0], n.p.hi[1], n.p.hi[2], n.p.moved, n.view[0], n.view[1], n.odd, (unsigned)n.hr,
                  (unsigned)n.rm, (unsigned)n.block, (unsigned)n.vb, (unsigned)n.src);
        s += b;
        for (DWORD v : n.state) sprintf_s(b, " %u", (unsigned)v), s += b;
        if (n.p.moved) {
            s += " | model";
            for (float v : n.p.model) sprintf_s(b, " %.3f", v), s += b;
        }
        s += "\n";
    }
    return s;
}

bool SetLights(const Light* l, int n) {
    g_lampN = 0;
    for (int k = 0; k < n && g_lampN < MAX_LIGHTS; ++k) {
        if (!((std::max)(l[k].colour[0], (std::max)(l[k].colour[1], l[k].colour[2])) > 0.01f && l[k].range > 1.0f)) continue;
        Lamp& f = g_lamps[g_lampN++];
        f.l = l[k];
        for (int i = 0; i < 3; ++i) {
            float s = i == 2 ? -1.0f : 1.0f;
            f.p[i] = l[k].pos[i] * s, f.r[i] = l[k].right[i] * s, f.u[i] = l[k].up[i] * s, f.f[i] = l[k].fwd[i] * s;
        }
        auto part = [&](int i) { return (DWORD)(Clamp01(l[k].colour[i] * 0.5f) * 255.0f + 0.5f); };
        f.colour = 0xFF000000u | part(0) << 16 | part(1) << 8 | part(2);
        LightMatrices(f);
    }
    return g_lampN > 0;
}

int LightPart(IDirect3DDevice8* d, const Part& p) {
    int m = MaterialOf(p.fvf), lit = 0;
    if (m < 0) return 0;
    DWORD vs = 0, ps = 0;
    bool know = false;
    for (int k = 0; k < g_lampN; ++k) {
        if (g_check == CHECK_NONE || (g_check != CHECK_ALL && !Reaches(g_lamps[k], p))) continue;
        if (!lit) {
            know = SUCCEEDED(d->GetVertexShader(&vs)) && SUCCEEDED(d->GetPixelShader(&ps));  // first: recording a block confuses d3d8to9
            bool ready = Prepare(d) && MakeSaved(d);
            if (!ready) {
                if (know) d->SetVertexShader(vs), d->SetPixelShader(ps);
                return 0;
            }
            d->CaptureStateBlock(g_saved);
            Setup(d, m);
        }
        SetLamp(d, g_lamps[k], p);
        g_hr = d->DrawIndexedPrimitive(p.prim, 0, p.verts, 0, p.prims);
        ++lit;
    }
    if (lit) {
        d->ApplyStateBlock(g_saved);
        if (know) d->SetVertexShader(vs), d->SetPixelShader(ps);
    }
    return lit;
}

void OnLostDevice() {
    if (g_saved && g_dev) g_dev->DeleteStateBlock(g_saved);
    g_saved = 0;
}

State Info() { return {g_failed, g_lampN, g_lastParts, g_lastDrawn, g_lastFates[FAR_AWAY], g_lastFates[OTHER_KIND], g_lastFates[SKY]}; }

}  // namespace roadlight
