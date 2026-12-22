// HP2Menu - lines in the 3D world. See overlay3d.h.
#include "overlay3d.h"

#include <cmath>
#include <cstring>
#include <vector>

#include "d3d8min.h"
#include "game.h"
#include "roadlight.h"
#include "util.h"

namespace overlay3d {

Config cfg;

namespace {

constexpr uintptr_t kEndCall = 0x4D7922;      // call EAGL viewport EndScene for the world viewport
constexpr uintptr_t kEndViewport = 0x550260;  // void __thiscall Viewport::End()
constexpr uintptr_t kWorldVp = 0x722C08;      // Viewport* main world viewport
constexpr uintptr_t kDevice = 0x847068;       // IDirect3DDevice8*
constexpr int VP_PROJ = 0x34, VP_VIEW = 0x74, VP_ACTIVE = 0x168;

constexpr uintptr_t kSampleAhead = 0x4BE990;  // bool __thiscall PathCursor::SampleAhead(...) ret 0x1C (as in cinema.cpp)
constexpr int ENT_CURSOR = 0xDC;
struct RoadFrame {
    float center[3], tangent[3], flat[3], lateral[3], posEdge[3], negEdge[3], racing[3];
};
static_assert(sizeof(RoadFrame) == 0x54, "road frame layout");
typedef bool(__fastcall* SampleFn)(uintptr_t cursor, int edx, float* target, float* speed, void** sample, RoadFrame* frame,
                                   float dist, const float* posAI, int rev);
typedef void(__fastcall* EndFn)(uintptr_t vp, int edx);

struct V {
    float x, y, z;
    DWORD c;
};
std::vector<V> g_tri, g_line;
bool g_installed = false, g_inHook = false, g_loggedFault = false;
DWORD g_sb = 0;
IDirect3DDevice8* g_sbDev = nullptr;
uintptr_t g_watched = 0;
int g_prims = 0, g_paths = 0;

DWORD Argb(int a, int r, int g, int b) { return ((DWORD)a << 24) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b; }
DWORD WithAlpha(DWORD c, float a) {
    int v = (int)(a * 255.0f);
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    return (c & 0x00FFFFFF) | ((DWORD)v << 24);
}
bool Finite3(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

// game coordinates -> renderer coordinates: z negated
void Push(std::vector<V>& v, const float p[3], DWORD c) { v.push_back({p[0], p[1], -p[2], c}); }
void Line(const float a[3], const float b[3], DWORD c) {
    Push(g_line, a, c);
    Push(g_line, b, c);
}
// a flat band from a to b on the ground plane, width w
void Ribbon(const float a[3], const float b[3], float w, DWORD ca, DWORD cb) {
    float dx = b[0] - a[0], dz = b[2] - a[2], l = std::sqrt(dx * dx + dz * dz);
    if (l < 1e-3f) return;
    float sx = -dz / l * w * 0.5f, sz = dx / l * w * 0.5f;
    float a0[3] = {a[0] + sx, a[1], a[2] + sz}, a1[3] = {a[0] - sx, a[1], a[2] - sz};
    float b0[3] = {b[0] + sx, b[1], b[2] + sz}, b1[3] = {b[0] - sx, b[1], b[2] - sz};
    Push(g_tri, a0, ca), Push(g_tri, a1, ca), Push(g_tri, b0, cb);
    Push(g_tri, b0, cb), Push(g_tri, a1, ca), Push(g_tri, b1, cb);
}

bool Sample(uintptr_t ent, float dist, const float posAI[3], RoadFrame& f) {
    float target[3] = {}, speed = 0;
    void* smp = nullptr;
    memset(&f, 0, sizeof(f));
    __try {
        if (!((SampleFn)kSampleAhead)(ent + ENT_CURSOR, 0, target, &speed, &smp, &f, dist, posAI, 0)) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return Finite3(f.center) && Finite3(f.posEdge) && Finite3(f.negEdge);
}

DWORD CarColor(int i) {
    if (i == game::PlayerIndex()) return Argb(255, 80, 255, 110);
    if (game::CarIsCop(i)) return Argb(255, 80, 150, 255);
    return Argb(255, 255, 165, 50);
}

void BuildPath(uintptr_t car, int i) {
    uintptr_t ent = util::ReadOr<uintptr_t>(car + game::CAR_RACER, 0);
    float P[3];
    if (!ent || !game::CarPos(car, P)) return;
    const float posAI[3] = {P[0], P[1], -P[2]};
    DWORD col = CarColor(i);
    bool edges = cfg.edges && car == g_watched;
    float len = cfg.pathLen < 20.0f ? 20.0f : cfg.pathLen > 400.0f ? 400.0f : cfg.pathLen;
    float prev[3], prevL[3], prevR[3];
    int have = 0;
    for (float d = 1.0f; d <= len; d += 5.0f) {
        RoadFrame f;
        if (!Sample(ent, d, posAI, f)) break;
        float c[3] = {f.center[0], f.center[1] + 0.2f, -f.center[2]};  // AI coordinates have z negated
        if (have) {
            float dx = c[0] - prev[0], dz = c[2] - prev[2];
            if (dx * dx + dz * dz > 25.0f * 25.0f) break;  // the cursor jumped to another part of the path
        }
        float fade = 1.0f - 0.75f * (d / len);
        float L[3] = {c[0] + f.posEdge[0], c[1] + f.posEdge[1], c[2] - f.posEdge[2]};
        float R[3] = {c[0] + f.negEdge[0], c[1] + f.negEdge[1], c[2] - f.negEdge[2]};
        if (have) {
            Ribbon(prev, c, 0.35f, WithAlpha(col, 0.85f * fade), WithAlpha(col, 0.85f * fade));
            if (edges) {
                Ribbon(prevL, L, 0.25f, Argb((int)(200 * fade), 255, 255, 255), Argb((int)(200 * fade), 255, 255, 255));
                Ribbon(prevR, R, 0.25f, Argb((int)(200 * fade), 255, 255, 255), Argb((int)(200 * fade), 255, 255, 255));
            }
        }
        memcpy(prev, c, sizeof(c)), memcpy(prevL, L, sizeof(L)), memcpy(prevR, R, sizeof(R));
        ++have;
    }
    if (have > 1) ++g_paths;
}

void Ring(const float C[3], float r, float w, DWORD col, int segs) {
    if (r < 0.5f) return;
    float baseY = C[1], p0[3] = {};
    for (int k = 0; k <= segs; ++k) {
        float a = 6.2831853f * k / segs;
        float p[3] = {C[0] + r * std::cos(a), baseY, C[2] + r * std::sin(a)};
        float gy;
        if (game::GroundHeight(p, gy) && std::fabs(gy - baseY) < 15.0f) p[1] = gy;
        p[1] += 0.25f;
        if (k) Ribbon(p0, p, w, col, col);
        memcpy(p0, p, sizeof(p));
    }
}

void BuildCopRings(uintptr_t car) {
    uintptr_t ai = game::AISystem();
    if (!ai) return;
    float bust = util::ReadOr<float>(ai + game::AI_BUST_RADIUS, 0.0f), threat = util::ReadOr<float>(ai + game::AI_THREAT_RADIUS, 0.0f);
    float P[3];
    if (!game::CarPos(car, P)) return;
    game::CarSize cs;
    game::GetCarSize(car, cs);
    float C[3] = {P[0], P[1] - cs.cgHeight, P[2]}, gy;
    if (game::GroundHeight(P, gy) && gy < P[1] + 1.0f && gy > P[1] - 4.0f) C[1] = gy;
    if (std::isfinite(threat) && threat > 0.5f && threat < 500.0f) Ring(C, threat, 0.5f, Argb(150, 255, 220, 60), 48);
    if (std::isfinite(bust) && bust > 0.5f && bust < 200.0f) Ring(C, bust, 0.4f, Argb(200, 255, 60, 60), 32);
}

void BuildBox(uintptr_t car, int i) {
    float pos[3], R[3], U[3], F[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) return;
    game::CarSize cs;
    game::GetCarSize(car, cs);
    float hw = (cs.frontTrack > cs.rearTrack ? cs.frontTrack : cs.rearTrack) * 0.5f + 0.15f;
    float hl = cs.wheelBase * 0.5f + 0.9f, lo = -cs.cgHeight, hi = cs.height - cs.cgHeight;
    float c[8][3];
    for (int k = 0; k < 8; ++k) {
        float sx = (k & 1) ? hw : -hw, sz = (k & 2) ? hl : -hl, sy = (k & 4) ? hi : lo;
        for (int a = 0; a < 3; ++a) c[k][a] = pos[a] + R[a] * sx + U[a] * sy + F[a] * sz;
    }
    DWORD col = CarColor(i);
    static const int e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (auto& ed : e) Line(c[ed[0]], c[ed[1]], col);
    // velocity: where the car is in one second
    uintptr_t body = util::ReadOr<uintptr_t>(car + game::CAR_BODY, 0);
    float v[3];
    if (body && util::Read(body + game::BODY_VEL, v) && Finite3(v)) {
        float a[3] = {pos[0], pos[1] + hi + 0.3f, pos[2]}, b[3] = {a[0] + v[0], a[1] + v[1], a[2] + v[2]};
        Line(a, b, Argb(255, 255, 255, 255));
    }
}

void Build() {
    g_tri.clear(), g_line.clear(), g_paths = 0;
    int n = game::CarCount();
    for (int i = 0; i < n && i < game::kMaxCars; ++i) {
        uintptr_t car = game::CarAt(i);
        if (!car || !game::CarActive(car)) continue;  // parked cops and despawned traffic wait somewhere off-screen
        if (cfg.paths || (cfg.edges && car == g_watched)) BuildPath(car, i);
        if (cfg.copRadius && game::CarIsCop(i)) BuildCopRings(car);
        if (cfg.boxes) BuildBox(car, i);
    }
}

bool BuildSafe() {
    __try {
        Build();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (!g_loggedFault) util::Log("3D-Anzeige: Ausnahme beim Aufbauen der Linien");
        g_loggedFault = true;
        return false;
    }
}

bool SaneMatrix(const float* m) {
    float sum = 0;
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(m[i])) return false;
        sum += std::fabs(m[i]);
    }
    return sum > 1e-3f;
}

void Submit(uintptr_t vp) {
    IDirect3DDevice8* d = util::ReadOr<IDirect3DDevice8*>(kDevice, nullptr);
    if (!d || (g_tri.empty() && g_line.empty())) return;
    float view[16], proj[16];
    if (!util::Read(vp + VP_VIEW, view) || !util::Read(vp + VP_PROJ, proj) || !SaneMatrix(view) || !SaneMatrix(proj)) return;
    if (d != g_sbDev) g_sb = 0, g_sbDev = d;  // a new device: the old block went with the old one
    if (!g_sb && FAILED(d->CreateStateBlock(D3DSBT_ALL, &g_sb))) {
        g_sb = 0;
        return;
    }
    d->CaptureStateBlock(g_sb);
    IUnknown* vb = nullptr;
    UINT stride = 0;
    d->GetStreamSource(0, &vb, &stride);  // DrawPrimitiveUP unbinds stream 0; the game's state cache expects it back
    static const float I[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    d->SetTransform(D3DTS_WORLD, I);
    d->SetTransform(D3DTS_VIEW, view);
    d->SetTransform(D3DTS_PROJECTION, proj);
    d->SetVertexShader(D3DFVF_XYZ | D3DFVF_DIFFUSE);
    d->SetPixelShader(0);
    d->SetTexture(0, nullptr);
    d->SetTexture(1, nullptr);
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    d->SetRenderState(D3DRS_ZFUNC, cfg.xray ? D3DCMP_ALWAYS : D3DCMP_LESSEQUAL);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    d->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    d->SetRenderState(D3DRS_CLIPPING, TRUE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    g_prims = 0;
    if (!g_tri.empty()) {
        UINT n = (UINT)(g_tri.size() / 3);
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, n, g_tri.data(), sizeof(V));
        g_prims += (int)n;
    }
    if (!g_line.empty()) {
        UINT n = (UINT)(g_line.size() / 2);
        d->DrawPrimitiveUP(D3DPT_LINELIST, n, g_line.data(), sizeof(V));
        g_prims += (int)n;
    }
    d->ApplyStateBlock(g_sb);
    d->SetStreamSource(0, vb, stride);
    if (vb) vb->Release();
}

void SubmitSafe(uintptr_t vp) {
    __try {
        Submit(vp);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (!g_loggedFault) util::Log("3D-Anzeige: Ausnahme beim Zeichnen");
        g_loggedFault = true;
    }
}

void __fastcall EndWorldHook(uintptr_t vp, int edx) {
    if (vp && vp == util::ReadOr<uintptr_t>(kWorldVp, 0) && util::ReadOr<uint8_t>(vp + VP_ACTIVE, 0)) roadlight::EndWorld();
    if (!g_inHook && Any() && vp && vp == util::ReadOr<uintptr_t>(kWorldVp, 0) && util::ReadOr<uint8_t>(vp + VP_ACTIVE, 0)) {
        g_inHook = true;
        if (BuildSafe()) SubmitSafe(vp);
        g_inHook = false;
    } else if (!Any()) {
        g_prims = 0, g_paths = 0;
    }
    ((EndFn)kEndViewport)(vp, edx);
}

}  // namespace

bool Install() {
    if (g_installed) return true;
    uint8_t want[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(want + 1) = (int32_t)(kEndViewport - (kEndCall + 5));
    if (memcmp((void*)kEndCall, want, 5) != 0) {
        util::Log("3D-Anzeige: Aufruf bei %08X unbekannt - aus", (unsigned)kEndCall);
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)&EndWorldHook - (kEndCall + 5));
    if (!game::WriteCode(kEndCall + 1, &rel, 4)) return false;
    g_installed = true;
    util::Log("3D-Anzeige: Hook am Ende der Welt-Szene (%08X) aktiv", (unsigned)kEndCall);
    return true;
}

bool Installed() { return g_installed; }
bool Any() { return cfg.paths || cfg.edges || cfg.copRadius || cfg.boxes; }
void SetWatched(uintptr_t car) { g_watched = car; }
int LastPrims() { return g_prims; }
int LastPaths() { return g_paths; }

void OnLostDevice() {
    if (g_sb && g_sbDev) g_sbDev->DeleteStateBlock(g_sb);
    g_sb = 0;
}

}  // namespace overlay3d
