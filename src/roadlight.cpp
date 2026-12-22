#include "roadlight.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "d3d8min.h"
#include "util.h"

namespace roadlight {
namespace {

// EAGL's state after a part was drawn (see bakedlight.cpp for the command stream)
constexpr uintptr_t kDevice = 0x847068, kWorldVp = 0x722C08, kModel = 0x8465F8, kView = 0x846678;
constexpr uintptr_t kPrimType = 0x847944, kVerts = 0x8474FC, kPrims = 0x847504, kIndexObj = 0x847960, kTextures = 0x846954;
constexpr int VP_PROJ = 0x34, VP_VIEW = 0x74;
constexpr int RM_STREAMS = 0x04, RM_VARIANTS = 0x28, VB_D3D = 0x04, VB_BYTES = 0x0C, VB_STRIDE = 0x10, VB_SOURCE = 0x18;
constexpr uintptr_t kFogOn = 0x847E78, kFogDensity = 0x847594;  // gFogParameters.w = density x 1.4427 (the shader's power is 2)
// The four materials of the tracks, told apart by their vertices (pixel programs in EAGL/eaglrm.o, uv = pair of the vertex):
//   0x142 NamedTexture       t0(uv0) x colour, holes and glass by its alpha
//   0x242 ShadowTexture      t0(uv0) x shade t1(uv1) x colour
//   0x342 BlendedOverlay     from t0(uv1) to t1(uv2) by the alpha of t2(uv0), x colour
//   0x442 BlendedWithShadow  the same x shade t3(uv3)
// The shade belongs to the sun and is left out here.
constexpr uint32_t FVF_ONE = 0x142, FVF_SHADE = 0x242, FVF_BLEND = 0x342, FVF_BLEND_SHADE = 0x442;
constexpr int MAX_OPS = 48, MAX_PARTS = 6000, MAX_LIGHTS = 16;
constexpr float SKY_SIZE = 2500.0f;

// how the beam opens: tangents of the angles to the side, up and down
constexpr float SIDE = 0.85f, TOP = 0.15f, BOTTOM = 0.38f;
constexpr int COOKIE_W = 128, COOKIE_H = 256, FADE_W = 128;
// The second picture is drawn a hair nearer, so it passes the depth test on the surface it belongs to: the game draws
// the track with a vertex shader, this pass with the fixed pipeline, and the two do not round the same way.
constexpr float NEARER = 3e-5f;

struct Bounds { float lo[3], hi[3]; int count; uint32_t probe; };
float g_view[16];            // the camera the parts below were drawn for
std::vector<Part> g_parts;
std::unordered_map<uintptr_t, Bounds> g_bounds;  // by the source of the vertices
Source g_source = nullptr;
int g_lightN = 0, g_lastParts = 0, g_lastDrawn = 0;
bool g_failed = false, g_told = false;

IDirect3DDevice8* g_dev = nullptr;  // owner of the following
IDirect3DTexture8 *g_cookie = nullptr, *g_fade = nullptr, *g_disc = nullptr;
DWORD g_saved = 0;

float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
float Smooth(float a, float b, float x) {
    x = Clamp01((x - a) / (b - a));
    return x * x * (3.0f - 2.0f * x);
}
float Bell(float x, float w) { return std::exp(-(x / w) * (x / w)); }

const Bounds& BoundsOf(uintptr_t src, int count, int stride) {
    uint32_t probe = *(uint32_t*)src ^ *(uint32_t*)(src + 8) * 31u ^ *(uint32_t*)(src + (count - 1) * stride) * 17u;
    if (g_bounds.size() > 20000) g_bounds.clear();
    Bounds& b = g_bounds[src];
    if (b.count == count && b.probe == probe) return b;
    b.count = count, b.probe = probe;
    for (int a = 0; a < 3; ++a) b.lo[a] = 1e9f, b.hi[a] = -1e9f;
    for (int i = 0; i < count; ++i) {
        const float* p = (const float*)(src + i * stride);
        for (int a = 0; a < 3; ++a) b.lo[a] = (std::min)(b.lo[a], p[a]), b.hi[a] = (std::max)(b.hi[a], p[a]);
    }
    return b;
}

void CollectPart(uintptr_t rm, uintptr_t block) {
    if (*(int*)(rm + RM_VARIANTS) >= 0) return;
    uint32_t* c = **(uint32_t***)(rm + RM_STREAMS);
    uint32_t* vtx = nullptr;
    c += *c & 0xFFFF;
    for (int k = 0; k < MAX_OPS && *c; ++k, c += *c & 0xFFFF) {
        unsigned op = *c >> 16;
        if (op == 4) {
            vtx = c;
            uint32_t fvf = c[3];
            if ((int)c[8] >= 0 || (fvf & 0xE) != D3DFVF_XYZ || !(fvf & D3DFVF_DIFFUSE)) return;  // animated or without colours
        } else if (op == 0x4B) {
            return;  // cars and people
        }
    }
    if (!vtx) return;
    // the mirror picture of the paint, the sky and the rear view are drawn with cameras of their own: not wanted here
    const float *view = (const float*)kView, *world = (const float*)(*(uintptr_t*)kWorldVp + VP_VIEW);
    if (memcmp(view, world, 64)) return;
    if (memcmp(view, g_view, 64)) memcpy(g_view, view, 64), g_parts.clear();
    if (g_parts.size() >= MAX_PARTS) return;
    uintptr_t list = vtx[4], vb = list && list != 0xFFFFFFFF ? *(uintptr_t*)(list + 4) : 0;
    uintptr_t io = *(uintptr_t*)kIndexObj, src = vb ? *(uintptr_t*)(vb + VB_SOURCE) : 0;
    if (!vb || !io || !src) return;
    int stride = *(int*)(vb + VB_STRIDE), bytes = *(int*)(vb + VB_BYTES);
    if (stride < 16 || stride > 64 || bytes < stride) return;
    const Bounds& b = BoundsOf(src, bytes / stride, stride);
    if ((std::max)((std::max)(-b.lo[0], b.hi[0]), (std::max)(-b.lo[2], b.hi[2])) > SKY_SIZE) return;
    Part p = {};
    p.vb = *(void**)(vb + VB_D3D), p.ib = *(void**)io;
    p.fvf = vtx[3];
    if (p.fvf != FVF_ONE && p.fvf != FVF_SHADE && p.fvf != FVF_BLEND && p.fvf != FVF_BLEND_SHADE) return;
    p.stride = (unsigned)stride;
    p.prim = *(unsigned*)kPrimType, p.verts = *(unsigned*)kVerts, p.prims = *(unsigned*)kPrims;
    if (!p.vb || !p.ib || p.verts == 0 || p.verts > (unsigned)(bytes / stride) || p.prims == 0 || p.prims > 100000 || p.prim < 4 || p.prim > 6) return;
    int pictures = p.fvf >= FVF_BLEND ? 3 : 1;
    for (int i = 0; i < pictures; ++i)
        if (!(p.tex[i] = *(void**)(kTextures + i * 4))) return;
    memcpy(p.lo, b.lo, 12), memcpy(p.hi, b.hi, 12);
    memcpy(p.model, (const void*)kModel, 64);
    static const float I[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    p.moved = false;
    for (int i = 0; i < 16; ++i) p.moved = p.moved || std::fabs(p.model[i] - I[i]) > 1e-6f;
    g_parts.push_back(p);
}

// ---- the pictures of the light ----

float BeamAt(float side, float height) {  // tangents of the angles to the axis of the lamps
    float hot = Bell(side - 0.09f, 0.16f) + Bell(side + 0.09f, 0.16f), wide = Bell(side, 0.50f);
    float across = 0.55f * (std::min)(hot, 1.25f) + 0.45f * wide;
    float v = height < -0.012f ? 0.42f + 0.58f * std::exp((height + 0.012f) / 0.14f)  // the road right in front of the car: less
                               : 0.90f * Bell(height + 0.012f, 0.040f) + 0.10f;       // dipped light ends at the height of the lamps
    float edge = Smooth(0.0f, 0.16f, SIDE - std::fabs(side)) * Smooth(0.0f, 0.05f, TOP - height) * Smooth(0.0f, 0.12f, BOTTOM + height);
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

bool Prepare(IDirect3DDevice8* d) {
    if (d != g_dev) g_cookie = g_fade = g_disc = nullptr, g_saved = 0, g_dev = d;  // the old ones went with the old device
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
    if (!g_saved && FAILED(d->CreateStateBlock(D3DSBT_ALL, &g_saved))) g_saved = 0;
    return g_cookie && g_fade && g_disc && g_saved;
}

// row vectors: out = a x b
void Mul(const float* a, const float* b, float* out) {
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 4; ++k) r[i * 4 + k] = a[i * 4] * b[k] + a[i * 4 + 1] * b[4 + k] + a[i * 4 + 2] * b[8 + k] + a[i * 4 + 3] * b[12 + k];
    memcpy(out, r, sizeof(r));
}

bool InvertView(const float* m, float* out) {  // rows 0..2 any 3x3, row 3 the offset, last column 0 0 0 1
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    float A = e * i - f * h, B = f * g - d * i, C = d * h - e * g, det = a * A + b * B + c * C;
    if (!(std::fabs(det) > 1e-8f)) return false;
    float s = 1.0f / det;
    float r[16] = {A * s, (c * h - b * i) * s, (b * f - c * e) * s, 0, B * s, (a * i - c * g) * s, (c * d - a * f) * s, 0,
                   C * s, (b * g - a * h) * s, (a * e - b * d) * s, 0, 0, 0, 0, 1};
    for (int k = 0; k < 3; ++k) r[12 + k] = -(m[12] * r[k] + m[13] * r[4 + k] + m[14] * r[8 + k]);
    memcpy(out, r, sizeof(r));
    return true;
}

struct Frame3 { float p[3], r[3], u[3], f[3]; };
Frame3 ToRenderer(const Light& l) {
    Frame3 o;
    for (int i = 0; i < 3; ++i) {
        float s = i == 2 ? -1.0f : 1.0f;
        o.p[i] = l.pos[i] * s, o.r[i] = l.right[i] * s, o.u[i] = l.up[i] * s, o.f[i] = l.fwd[i] * s;
    }
    return o;
}
float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// column c of m = x * (axis . place) + y, for places in the renderer's world
void Column(float* m, int c, const float* axis, float scale, const float* origin, float add) {
    for (int i = 0; i < 3; ++i) m[i * 4 + c] = axis[i] * scale;
    m[12 + c] = -Dot(axis, origin) * scale + add;
}

void LightMatrices(const Light& l, const float* invView, float* shape, float* fade) {
    Frame3 f = ToRenderer(l);
    float m[16] = {}, n[16] = {};
    m[15] = n[15] = 1.0f;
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
        Column(n, 0, f.u, 0.5f / 6.0f, f.p, 0.5f);
        n[13] = 0.75f;
    }
    Mul(invView, m, shape);
    Mul(invView, n, fade);
}

bool Reaches(const Light& l, const Frame3& f, const Part& p) {
    float c[3], r = l.range;
    for (int i = 0; i < 3; ++i) c[i] = f.p[i];
    if (l.kind == BEAM) {
        r = l.range * 0.62f;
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
        if (best < 0.0f) return false;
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

void Filter(IDirect3DDevice8* d, DWORD s, DWORD address, DWORD mip) {
    d->SetTextureStageState(s, D3DTSS_ADDRESSU, address);
    d->SetTextureStageState(s, D3DTSS_ADDRESSV, address);
    d->SetTextureStageState(s, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    d->SetTextureStageState(s, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    d->SetTextureStageState(s, D3DTSS_MIPFILTER, mip);
}

void DrawSafe(uintptr_t vp) {
    __try {
        IDirect3DDevice8* d = *(IDirect3DDevice8**)kDevice;
        static Light lights[MAX_LIGHTS];
        g_lightN = g_source(lights, MAX_LIGHTS);
        if (g_lightN <= 0) return;
        const float *view = (const float*)(vp + VP_VIEW), *proj = (const float*)(vp + VP_PROJ);
        if (d && !g_parts.empty() && !memcmp(g_view, view, 64)) DrawParts(d, view, proj, g_parts.data(), (int)g_parts.size(), lights, g_lightN,
                                                                                           *(uint8_t*)kFogOn ? *(float*)kFogDensity / 1.442695f : 0.0f);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fail();
    }
}

}  // namespace

void Fail() {
    if (!g_failed) util::Log("Licht auf der Straße: abgebrochen (Ausnahme) - bleibt bis zum Neustart aus");
    g_failed = true;
}

void Collect(uintptr_t rm, uintptr_t block) { CollectPart(rm, block); }

void Use(Source s) {
    g_source = s;
    if (!s) g_parts.clear(), g_lightN = 0;
}

bool Wanted() { return g_source && !g_failed; }

void Draw(uintptr_t vp) {
    if (Wanted()) DrawSafe(vp);
    g_parts.clear();
}

void DrawParts(IDirect3DDevice8* d, const float view[16], const float proj[16], const Part* parts, int n, const Light* lights, int lightN, float fog) {
    float inv[16];
    g_lastParts = n, g_lastDrawn = 0;
    if (!InvertView(view, inv) || !Prepare(d)) return;
    d->CaptureStateBlock(g_saved);
    IUnknown *vb = nullptr, *ib = nullptr;
    UINT stride = 0, base = 0;
    d->GetStreamSource(0, &vb, &stride);
    d->GetIndices(&ib, &base);
    float p[16];
    memcpy(p, proj, sizeof(p));
    for (int i = 0; i < 4; ++i) p[i * 4 + 2] -= p[i * 4 + 3] * NEARER;
    static const float I[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    d->SetTransform(D3DTS_WORLD, I);
    d->SetTransform(D3DTS_VIEW, view);
    d->SetTransform(D3DTS_PROJECTION, p);
    d->SetPixelShader(0);
    bool foggy = std::isfinite(fog) && fog > 0.0f;  // light in the distance drowns in the fog: fog towards black, as it is added
    static const DWORD kStates[][2] = {{D3DRS_ZENABLE, TRUE}, {D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_LIGHTING, FALSE},
        {D3DRS_FOGCOLOR, 0}, {D3DRS_FOGTABLEMODE, D3DFOG_NONE}, {D3DRS_FOGVERTEXMODE, D3DFOG_EXP}, {D3DRS_RANGEFOGENABLE, FALSE},
        {D3DRS_SPECULARENABLE, FALSE}, {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_STENCILENABLE, FALSE}, {D3DRS_FILLMODE, D3DFILL_SOLID},
        {D3DRS_SHADEMODE, D3DSHADE_GOURAUD}, {D3DRS_CLIPPING, TRUE}, {D3DRS_COLORWRITEENABLE, 7}, {D3DRS_ALPHABLENDENABLE, TRUE},
        {D3DRS_DESTBLEND, D3DBLEND_ONE}, {D3DRS_BLENDOP, D3DBLENDOP_ADD}, {D3DRS_ALPHAREF, 16}, {D3DRS_ALPHAFUNC, D3DCMP_GREATER}};
    for (auto& s : kStates) d->SetRenderState(s[0], s[1]);
    d->SetRenderState(D3DRS_FOGENABLE, foggy);
    if (foggy) d->SetRenderState(D3DRS_FOGDENSITY, *(DWORD*)&fog);
    for (DWORD s = 0; s < 3; ++s) Filter(d, s, D3DTADDRESS_WRAP, D3DTEXF_LINEAR);
    const void *lastTex[3] = {}, *lastVb = nullptr, *lastIb = nullptr;
    unsigned lastFvf = 0;
    bool moved = false;
    for (int blend = 0; blend < 2; ++blend) {
        DWORD s = 0;  // the stages: the picture of the part, then x lamp x reach x colour
        if (blend) {
            Stage(d, s++, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_TEXTURE, 0, D3DTTFF_DISABLE);
            Stage(d, s++, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, 1, D3DTTFF_DISABLE);
            Stage(d, s++, D3DTOP_BLENDCURRENTALPHA, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, 2, D3DTTFF_DISABLE);
        } else {
            Stage(d, s++, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_MODULATE, D3DTA_TEXTURE, 0, D3DTTFF_DISABLE);
            d->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        }
        const DWORD lamp = s++, reach = s++;
        Stage(d, lamp, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, D3DTSS_TCI_CAMERASPACEPOSITION | lamp, D3DTTFF_DISABLE);
        Stage(d, reach, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, D3DTSS_TCI_CAMERASPACEPOSITION | reach, D3DTTFF_COUNT2);
        Filter(d, lamp, D3DTADDRESS_CLAMP, D3DTEXF_NONE);
        Filter(d, reach, D3DTADDRESS_CLAMP, D3DTEXF_NONE);
        d->SetTexture(reach, g_fade);
        d->SetTexture(s, nullptr);
        Stage(d, s++, D3DTOP_MODULATE, D3DTA_TFACTOR, D3DTA_CURRENT, D3DTOP_SELECTARG1, D3DTA_CURRENT, 0, D3DTTFF_DISABLE);
        Stage(d, s, D3DTOP_DISABLE, D3DTA_CURRENT, D3DTA_CURRENT, D3DTOP_DISABLE, D3DTA_CURRENT, 0, D3DTTFF_DISABLE);
        lastTex[0] = lastTex[1] = lastTex[2] = nullptr;
        for (int k = 0; k < lightN; ++k) {
            const Light& l = lights[k];
            if (!((std::max)(l.colour[0], (std::max)(l.colour[1], l.colour[2])) > 0.01f && l.range > 1.0f)) continue;
            auto part = [&](int i) { return (DWORD)(Clamp01(l.colour[i]) * 255.0f + 0.5f); };
            d->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFF000000u | part(0) << 16 | part(1) << 8 | part(2));
            float shape[16], fade[16];
            LightMatrices(l, inv, shape, fade);
            d->SetTexture(lamp, l.kind == BEAM ? g_cookie : g_disc);
            d->SetTextureStageState(lamp, D3DTSS_TEXTURETRANSFORMFLAGS, l.kind == BEAM ? D3DTTFF_COUNT3 | D3DTTFF_PROJECTED : D3DTTFF_COUNT2);
            d->SetTransform(D3DTS_TEXTURE0 + lamp, shape);
            d->SetTransform(D3DTS_TEXTURE0 + reach, fade);
            Frame3 f = ToRenderer(l);
            for (int i = 0; i < n; ++i) {
                const Part& q = parts[i];
                if ((q.fvf >= FVF_BLEND) != (blend != 0) || !Reaches(l, f, q)) continue;
                if (blend) {  // stage 0 the mask t2, then t0 and t1
                    for (int t = 0; t < 3; ++t) {
                        void* tex = q.tex[(t + 2) % 3];
                        if (tex != lastTex[t]) d->SetTexture(t, (IDirect3DTexture8*)tex), lastTex[t] = tex;
                    }
                } else if (q.tex[0] != lastTex[0]) {
                    d->SetTexture(0, (IDirect3DTexture8*)q.tex[0]), lastTex[0] = q.tex[0];
                }
                if (q.moved || moved) d->SetTransform(D3DTS_WORLD, q.model), moved = q.moved;
                if (q.fvf != lastFvf) {
                    d->SetVertexShader(q.fvf), lastFvf = q.fvf;
                    d->SetRenderState(D3DRS_ALPHATESTENABLE, q.fvf == FVF_ONE);
                    d->SetRenderState(D3DRS_SRCBLEND, q.fvf == FVF_ONE ? D3DBLEND_SRCALPHA : D3DBLEND_ONE);
                }
                if (q.vb != lastVb) d->SetStreamSource(0, (IUnknown*)q.vb, q.stride), lastVb = q.vb;
                if (q.ib != lastIb) d->SetIndices((IUnknown*)q.ib, 0), lastIb = q.ib;
                d->DrawIndexedPrimitive(q.prim, 0, q.verts, 0, q.prims);
                ++g_lastDrawn;
            }
        }
    }
    d->ApplyStateBlock(g_saved);
    d->SetStreamSource(0, vb, stride);
    d->SetIndices(ib, base);
    if (vb) vb->Release();
    if (ib) ib->Release();
    if (!g_told && g_lastDrawn) {
        g_told = true;
        util::Log("Licht auf der Straße: aktiv - %d Lichter, %d von %d Streckenteilen beleuchtet", lightN, g_lastDrawn, n);
    }
}

void OnLostDevice() {
    if (g_saved && g_dev) g_dev->DeleteStateBlock(g_saved);
    g_saved = 0;
    g_parts.clear();
}

State Info() { return {g_failed, g_lightN, g_lastParts, g_lastDrawn}; }

}  // namespace roadlight
