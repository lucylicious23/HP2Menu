#include "cinema.h"
#include "game.h"
#include "util.h"
#include "world.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace cinema {

Config cfg;

namespace {

constexpr uintptr_t kSampleAhead = 0x4BE990;  // bool __thiscall PathCursor::SampleAhead(target*, speed*, sample**, frame*, dist, posAI*, rev) ret 0x1C
constexpr int ENT_CURSOR = 0xDC;              // the entity's driving-path cursor (the jump camera samples E+0xDC)
constexpr float kTwoPi = 6.2831853f, kRad = 0.017453293f, kDeg = 57.29578f;

struct RoadFrame {
    float center[3], tangent[3], flat[3], lateral[3], posEdge[3], negEdge[3], racing[3];
};
static_assert(sizeof(RoadFrame) == 0x54, "road frame layout");
typedef bool(__fastcall* SampleFn)(uintptr_t cursor, int edx, float* target, float* speed, void** sample, RoadFrame* frame,
                                   float dist, const float* posAI, int rev);

enum Gesture { G_NONE, G_CREEP, G_PUSH, G_PULL };
enum Focus { F_NONE, F_TWO, F_PAN, F_TV };

struct Shot {
    bool valid = false, armed = false, road = false, rigid = false, follow = false;
    int type = SHOT_ROADSIDE, variant = 0;
    float p[4][3] = {};                             // world eye: roadside p[0], crane/scenery = Bezier p[0..3]
    float center[3] = {}, tangent[3] = {0, 0, 1};   // road point and driving direction for the passage test
    float off0[3] = {}, off1[3] = {};               // following shots: eye in the car's level frame (x right, y up, z forward)
    float look[3] = {};                             // rigid shots: target in the car's frame
    float view[2][3] = {};                          // scenery: look target at the start / end (world)
    float orbit0 = 0, orbitRate = 0, orbitR = 0, orbitH = 0;
    float posOmega = 2.0f;                          // camera-car spring of the following shots
    float dur = 5.0f, st = 0.0f;                    // planned length and elapsed shot time (game seconds)
    float fovBase = 35.0f, frame = 9.0f;
    int zoom = ZOOM_TV;
    float lift = 0.2f, lead = 0.0f, ahead = 0.0f;   // aim: height, seconds of car velocity ahead, metres ahead of the car
    float shake = 0.0f, shakeFreq = 1.0f, dutch = 0.0f;
    float omega = 0.0f, zeta = 0.85f;               // operator spring on the aim angles, 0 = rigid
    int gesture = G_NONE;
    float gAt = 0.0f, gDur = 2.0f, gAmount = 1.0f;
    float ph[10] = {};
    float score = -1.0f;                            // line of sight when placed (0..1), -1 = not checked
    // another car in the shot: aim weight on it goes from wFrom to wTo at panAt over panDur
    int focus = F_NONE;
    uintptr_t partner = 0;
    bool partnerCop = false;
    float wFrom = 0.0f, wTo = 0.0f, panAt = 0.0f, panDur = 1.0f;
};

// per-frame state of the director (lives in the camera hook)
struct Live {
    bool reset = true;                              // first frame of a shot
    float yaw = 0, pitch = 0, vyaw = 0, vpitch = 0;
    float dyPrev = 0, dpPrev = 0, ffy = 0, ffp = 0;
    float eye[3] = {}, ev[3] = {};
    float g = 1.0f, gv = 0.0f;                      // zoom factor on the fov (smoothed)
    float wide = 1.0f, wv = 0.0f;                   // the operator opens up when the car runs out of the picture
    float clock = -1.0f;
    float floorY = -1e30f;
    bool blending = false;
    float bt = 0.0f, bdur = 1.0f, fromEye[3] = {}, fromTgt[3] = {}, fromFov = 35.0f;
    bool haveOut = false;
    float outEye[3] = {}, outTgt[3] = {}, outFov = 35.0f;
    // live checks
    float sight = 1.0f, sightAt = -1.0f;            // last line-of-sight score and when (shot time)
    bool wall = false;                              // the game's collision blocked the last check
    float hiddenFor = 0.0f, outFor = 0.0f, nearFor = 0.0f;
    float pitchNow = 0.0f, distNow = 100.0f, offNow = 0.0f, nearNow = 9.0f;
    float focusW = 0.0f;                            // current aim weight on the other car
};

// per-shot numbers for the log
struct Stat {
    int frames = 0;
    float sumDist = 0, minDist = 1e9f, sumOff = 0, maxOff = 0, sumFov = 0, minPitch = 90.0f, time = 0;
    int outFrames = 0, offRoadFrames = 0;
    int checks = 0, walls = 0;
    float sumSight = 0, minSight = 1.0f;
    int lodN = 0;
    float sumLod = 0, minLod = 1e9f;
};

// the road corridor: path samples ahead of the car, kept behind it while it drives on (game coordinates)
struct RoadPt {
    float c[3], ax[3], tg[3];
    float wPos, wNeg;  // distance from the path line to the edge on the +ax / -ax side
};
struct RoadInfo {
    float lat = 0, w = 0, wp = 0, wn = 0, y = 0;
    float ax[3] = {1, 0, 0}, tg[3] = {0, 0, 1};
};
constexpr int kRoadMax = 80, kAheadN = 30;  // ahead: 0.5 .. 174.5 m every 6 m
RoadPt g_road[kRoadMax];
int g_roadN = 0, g_ahead0 = 0;
uintptr_t g_roadCar = 0;
double g_roadT = -1.0;
float g_carLat = 0.0f;

bool g_on = false;
uintptr_t g_car = 0;
Shot g_shot;
Live g_live;
Stat g_stat;
int g_shots = 0, g_lastSide = 1, g_axis = 0, g_size = 1, g_prevType = -1, g_lastScenery = -100;
const char* g_cutWhy = "";

bool Finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
float Len3(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
float Clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float Maxf(float a, float b) { return a > b ? a : b; }
float Minf(float a, float b) { return a < b ? a : b; }
float Frand() { return (float)rand() / (float)RAND_MAX; }
float Rnd(float a, float b) { return a + (b - a) * Frand(); }
float Sign() { return (rand() & 1) ? 1.0f : -1.0f; }
float Ease(float u) { u = Clampf(u, 0.0f, 1.0f); return u * u * (3.0f - 2.0f * u); }
float Smoother(float u) { u = Clampf(u, 0.0f, 1.0f); return u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f); }
float Wrap(float a) {  // to -pi..pi
    if (!std::isfinite(a)) return 0.0f;
    a = std::fmod(a + 3.14159265f, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a - 3.14159265f;
}
float Pace() { return Clampf(cfg.pace, 0.3f, 3.0f); }
bool Director() { return cfg.style == STYLE_DIRECTOR; }
bool Checked() { return Director() && cfg.keepOnRoad; }

void Bezier(const float p[4][3], float u, float o[3]) {
    float a = 1.0f - u;
    float b0 = a * a * a, b1 = 3.0f * a * a * u, b2 = 3.0f * a * u * u, b3 = u * u * u;
    for (int i = 0; i < 3; ++i) o[i] = b0 * p[0][i] + b1 * p[1][i] + b2 * p[2][i] + b3 * p[3][i];
}

// slow handheld sway of about -1..1: three incommensurate sines, nothing faster than half a second per swing
float Sway(float t, const float* ph) {
    return 0.5f * std::sin(t * 0.11f * kTwoPi + ph[0]) + 0.32f * std::sin(t * 0.23f * kTwoPi + ph[1]) +
           0.18f * std::sin(t * 0.47f * kTwoPi + ph[2]);
}

// heading frame of the car: forward and right on the ground plane
void LevelAxes(const float F[3], float fl[3], float rl[3]) {
    float n = std::sqrt(F[0] * F[0] + F[2] * F[2]);
    fl[0] = n > 1e-3f ? F[0] / n : 0.0f, fl[1] = 0.0f, fl[2] = n > 1e-3f ? F[2] / n : 1.0f;
    rl[0] = fl[2], rl[1] = 0.0f, rl[2] = -fl[0];
}

bool Sample(uintptr_t ent, float dist, const float posAI[3], RoadFrame& fr) {
    float target[3] = {}, speed = 0;
    void* smp = nullptr;
    memset(&fr, 0, sizeof(fr));
    __try {
        if (!((SampleFn)kSampleAhead)(ent + ENT_CURSOR, 0, target, &speed, &smp, &fr, dist, posAI, 0)) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return Finite3(fr.center) && Finite3(fr.posEdge) && Finite3(fr.negEdge) && Finite3(fr.tangent);
}

// ---- road corridor ----
bool MakePt(const RoadFrame& f, RoadPt& r) {
    r.c[0] = f.center[0], r.c[1] = f.center[1], r.c[2] = -f.center[2];  // AI coordinates have z negated
    float px = f.posEdge[0], pz = -f.posEdge[2], nx = f.negEdge[0], nz = -f.negEdge[2];
    float wp = std::sqrt(px * px + pz * pz), wn = std::sqrt(nx * nx + nz * nz);
    if (wp > 0.3f) r.ax[0] = px / wp, r.ax[2] = pz / wp;
    else if (wn > 0.3f) r.ax[0] = -nx / wn, r.ax[2] = -nz / wn;
    else return false;
    r.ax[1] = 0.0f;
    r.wPos = wp, r.wNeg = wn;
    float tx = f.tangent[0], tz = -f.tangent[2], tl = std::sqrt(tx * tx + tz * tz);
    if (tl < 1e-3f) return false;
    r.tg[0] = tx / tl, r.tg[1] = 0.0f, r.tg[2] = tz / tl;
    return r.wPos < 60.0f && r.wNeg < 60.0f;
}

void RefreshRoad(uintptr_t car, const float P[3], const float F[3]) {
    g_roadT = util::Seconds();
    uintptr_t ent = util::ReadOr<uintptr_t>(car + game::CAR_RACER, 0);
    if (car != g_roadCar) g_roadN = 0, g_ahead0 = 0;
    g_roadCar = car;
    if (!ent) {
        g_roadN = 0;
        return;
    }
    const float posAI[3] = {P[0], P[1], -P[2]};
    RoadPt ahead[kAheadN];
    int na = 0;
    for (int i = 0; i < kAheadN; ++i) {
        RoadFrame f;
        RoadPt r;
        if (!Sample(ent, 0.5f + 6.0f * i, posAI, f) || !MakePt(f, r)) break;
        if (na) {
            float dx = r.c[0] - ahead[na - 1].c[0], dz = r.c[2] - ahead[na - 1].c[2];
            if (dx * dx + dz * dz > 20.0f * 20.0f) break;  // the cursor jumped (another lane of the path, a gap)
        } else {
            float dx = r.c[0] - P[0], dz = r.c[2] - P[2];
            if (dx * dx + dz * dz > 40.0f * 40.0f) break;  // no path near the car (off the road, warped)
        }
        // the tangent points the way the car drives
        if (r.tg[0] * F[0] + r.tg[2] * F[2] < 0.0f && na == 0) {
            r.tg[0] = -r.tg[0], r.tg[2] = -r.tg[2];
        } else if (na && r.tg[0] * ahead[na - 1].tg[0] + r.tg[2] * ahead[na - 1].tg[2] < 0.0f) {
            r.tg[0] = -r.tg[0], r.tg[2] = -r.tg[2];
        }
        ahead[na++] = r;
    }
    if (na < 2) {
        g_roadN = 0;
        return;
    }
    // points the car has passed stay as the corridor behind it (chase and tracking cameras live there)
    RoadPt keep[kRoadMax];
    int nb = 0;
    for (int i = 0; i < g_roadN; ++i) {
        float d[3] = {g_road[i].c[0] - ahead[0].c[0], 0.0f, g_road[i].c[2] - ahead[0].c[2]};
        float along = d[0] * ahead[0].tg[0] + d[2] * ahead[0].tg[2], dd = std::sqrt(d[0] * d[0] + d[2] * d[2]);
        if (along < -2.0f && dd < 110.0f && nb < kRoadMax) keep[nb++] = g_road[i];
    }
    int room = kRoadMax - na, skip = nb > room ? nb - room : 0;
    int n = 0;
    for (int i = skip; i < nb; ++i) g_road[n++] = keep[i];
    g_ahead0 = n;
    for (int i = 0; i < na; ++i) g_road[n++] = ahead[i];
    g_roadN = n;
}

// where q is relative to the road: signed distance from the path line (+ = posEdge side), the edge distances and the
// road height. false = no corridor or q is far from it
bool RoadAt(const float q[3], RoadInfo& o) {
    if (g_roadN < 2) return false;
    float best = 1e30f, bt = 0.0f, braw = 0.0f, blen = 1.0f;
    int bs = -1;
    for (int i = 0; i + 1 < g_roadN; ++i) {
        const float* a = g_road[i].c;
        const float* b = g_road[i + 1].c;
        float ux = b[0] - a[0], uz = b[2] - a[2], L2 = ux * ux + uz * uz;
        if (L2 < 1e-4f) continue;
        float raw = ((q[0] - a[0]) * ux + (q[2] - a[2]) * uz) / L2, t = Clampf(raw, 0.0f, 1.0f);
        float px = a[0] + ux * t - q[0], pz = a[2] + uz * t - q[2], d2 = px * px + pz * pz;
        if (d2 < best) best = d2, bs = i, bt = t, braw = raw, blen = std::sqrt(L2);
    }
    if (bs < 0 || best > 70.0f * 70.0f) return false;
    if ((bs == 0 && braw < 0.0f && -braw * blen > 8.0f) || (bs == g_roadN - 2 && braw > 1.0f && (braw - 1.0f) * blen > 8.0f))
        return false;  // beyond the sampled ends
    const RoadPt& A = g_road[bs];
    const RoadPt& B = g_road[bs + 1];
    float c[3], ax[3], tg[3];
    for (int i = 0; i < 3; ++i) {
        c[i] = A.c[i] + (B.c[i] - A.c[i]) * bt;
        ax[i] = A.ax[i] + (B.ax[i] - A.ax[i]) * bt;
        tg[i] = A.tg[i] + (B.tg[i] - A.tg[i]) * bt;
    }
    float al = std::sqrt(ax[0] * ax[0] + ax[2] * ax[2]), tl = std::sqrt(tg[0] * tg[0] + tg[2] * tg[2]);
    if (al < 1e-3f || tl < 1e-3f) return false;
    o.ax[0] = ax[0] / al, o.ax[1] = 0.0f, o.ax[2] = ax[2] / al;
    o.tg[0] = tg[0] / tl, o.tg[1] = 0.0f, o.tg[2] = tg[2] / tl;
    o.lat = (q[0] - c[0]) * o.ax[0] + (q[2] - c[2]) * o.ax[2];
    o.wp = A.wPos + (B.wPos - A.wPos) * bt, o.wn = A.wNeg + (B.wNeg - A.wNeg) * bt;
    o.w = o.lat >= 0.0f ? o.wp : o.wn;
    o.y = c[1];
    return true;
}

// the road `dist` metres down the path from the car (interpolated ahead samples), shifted by `lat`
bool RoadAhead(float dist, float lat, float out[3], RoadInfo* info = nullptr) {
    int na = g_roadN - g_ahead0;
    if (na < 2) return false;
    float f = Clampf((dist - 0.5f) / 6.0f, 0.0f, (float)(na - 1) - 0.001f);
    int i = (int)f;
    float t = f - i;
    const RoadPt& A = g_road[g_ahead0 + i];
    const RoadPt& B = g_road[g_ahead0 + i + 1];
    float ax[3];
    for (int k = 0; k < 3; ++k) ax[k] = A.ax[k] + (B.ax[k] - A.ax[k]) * t;
    float al = std::sqrt(ax[0] * ax[0] + ax[2] * ax[2]);
    if (al < 1e-3f) return false;
    ax[0] /= al, ax[2] /= al, ax[1] = 0.0f;
    for (int k = 0; k < 3; ++k) out[k] = A.c[k] + (B.c[k] - A.c[k]) * t + ax[k] * lat;
    if (info) {
        for (int k = 0; k < 3; ++k) info->ax[k] = ax[k], info->tg[k] = A.tg[k] + (B.tg[k] - A.tg[k]) * t;
        float tl = std::sqrt(info->tg[0] * info->tg[0] + info->tg[2] * info->tg[2]);
        if (tl > 1e-3f) info->tg[0] /= tl, info->tg[2] /= tl;
        info->wp = A.wPos + (B.wPos - A.wPos) * t, info->wn = A.wNeg + (B.wNeg - A.wNeg) * t;
        info->w = lat >= 0.0f ? info->wp : info->wn;
        info->y = A.c[1] + (B.c[1] - A.c[1]) * t;
        info->lat = lat;
    }
    return true;
}
float AheadRange() { return g_roadN - g_ahead0 >= 2 ? 0.5f + 6.0f * (g_roadN - g_ahead0 - 1) : 0.0f; }

// Tunnels and rock (v0.31). Rock faces and tunnel ceilings have no collision, so the trace never saw them. The ground
// faces carry an acoustic code instead (audio report E, the game's own reverb switch): 4 = tunnel / covered,
// 3 = rock, canyon and tunnel mouths, 6 = bridge. Sampled under the car and 12 / 30 / 55 m ahead on the driving path;
// a covered or rocky stretch stays "on" for a second after the last sample that saw it.
int g_zoneCar = -1, g_zoneAhead[3] = {-1, -1, -1};
double g_coveredUntil = 0, g_rockUntil = 0, g_zoneT = 0;

void UpdateZones(const float P[3]) {
    double now = util::Seconds();
    g_zoneT = now;
    g_zoneCar = game::GroundZone(P);
    static const float kAhead[3] = {12.0f, 30.0f, 55.0f};
    bool covered = g_zoneCar == 4, rock = g_zoneCar == 3;
    for (int k = 0; k < 3; ++k) {
        float q[3];
        g_zoneAhead[k] = RoadAhead(kAhead[k], 0.0f, q) ? game::GroundZone(q) : -1;
        if (k < 2 && g_zoneAhead[k] == 4) covered = true;  // the tunnel mouth is near
        if (g_zoneAhead[k] == 3 || (k == 2 && g_zoneAhead[k] == 4)) rock = true;
    }
    if (covered) g_coveredUntil = now + 1.0;
    if (rock) g_rockUntil = now + 1.0;
}
bool Covered() { return util::Seconds() < g_coveredUntil; }
bool Rocky() { return util::Seconds() < g_rockUntil; }

// room on the road beside the car: side +1 = the car's right, -1 = its left (metres from the car's line to the edge)
float RoomBeside(const float P[3], const float rl[3], int side) {
    RoadInfo ri;
    if (!RoadAt(P, ri)) return 7.0f;
    float s = (ri.ax[0] * rl[0] + ri.ax[2] * rl[2] >= 0.0f ? 1.0f : -1.0f) * side;
    return s > 0.0f ? ri.wp - ri.lat : ri.wn + ri.lat;
}

// The estimate without the game: over the road a line is clear, beside the road it has to pass the higher the further
// out it runs (barriers, bushes, trees, rocks, houses); the ground mesh (probed from above) catches hills and banks.
// Points without corridor data count half.
float Heuristic(const float eye[3], const float tgt[3]) {
    const int K = 7;
    float good = 0.0f;
    for (int k = 0; k < K; ++k) {
        float t = 0.12f + 0.76f * k / (K - 1), q[3];
        for (int i = 0; i < 3; ++i) q[i] = eye[i] + (tgt[i] - eye[i]) * t;
        RoadInfo ri;
        bool known = RoadAt(q, ri);
        float m = known ? ri.w - std::fabs(ri.lat) : -2.0f;
        bool clear = true;
        if (known && m < -1.0f) {
            float need = Minf(3.0f + 0.55f * (-m - 1.0f), 14.0f);
            if (q[1] - ri.y < need) clear = false;
        }
        if (clear && m < 1.0f) {  // near or beyond the edge: is there ground above the line? (not under bridges on the road)
            float gy, p[3] = {q[0], q[1] + 20.0f, q[2]};
            if (game::GroundHeight(p, gy) && gy > q[1] + 0.3f && gy < q[1] + 20.5f) clear = false;
        }
        good += clear ? (known ? 1.0f : 0.5f) : 0.0f;
    }
    return good / K;
}

// Share (0..1) of the line from eye to target that is free. The game's own collision (from the target, where the track
// is loaded, to the eye) knows walls, bridge decks, terrain and track objects; the estimate adds what it does not know.
float SightScore(const float eye[3], const float tgt[3], bool* wall = nullptr) {
    bool w = game::TraceSegment(tgt, eye);
    if (wall) *wall = w;
    return w ? 0.0f : Heuristic(eye, tgt);
}

// a camera spot: free from its ground point (not inside a wall or a bridge deck) and nothing right above it
bool SpotFree(const float ground[3], const float eye[3]) {
    float g[3] = {ground[0], ground[1] + 0.3f, ground[2]}, top[3] = {eye[0], eye[1] + 2.5f, eye[2]};
    return !game::TraceSegment(g, eye) && !game::TraceSegment(eye, top);
}

float GroundBelow(const float p[3], float fallback) {
    float gy, q[3] = {p[0], p[1] + 2.0f, p[2]};
    return game::GroundHeight(q, gy) && gy < p[1] + 2.5f ? gy : fallback;
}

float BaseFov(const Shot& s, float d) {
    float b = s.fovBase;
    if (s.zoom == ZOOM_GAME && d > 1.0f) return b * (1.0f - 0.5f / d);
    if (s.zoom == ZOOM_TV && d > 0.5f) {
        float z = 2.0f * std::atan(s.frame / (2.0f * d)) * kDeg;
        return z < 3.0f ? 3.0f : z > b ? b : z;
    }
    return b;
}

float PickHeight() {
    float h = Clampf(cfg.height, 0.3f, 60.0f);
    if (!cfg.varied) return h;
    if (Director()) {  // low, normal or a little raised - never a tower looking down on the car
        float r = Frand();
        return r < 0.2f ? 1.0f : r < 0.85f ? h + Rnd(-0.3f, 0.4f) : h + Rnd(1.5f, 3.0f);
    }
    int r = rand() % 6;
    if (r == 0) return 0.9f;          // low, close to the tarmac
    if (r == 5) return h + 7.0f;      // elevated
    return h;
}

// side: +1 = the road edge in posEdge direction, -1 = negEdge
int ChooseSide(int carSide) {
    if (!Director()) {
        int s = carSide;
        if (cfg.side == SIDE_ALTERNATE) s = -g_lastSide;
        else if (cfg.side == SIDE_RANDOM) s = (rand() & 1) ? 1 : -1;
        g_lastSide = s;
        return s;
    }
    // director: one side of the road per sequence (180-degree rule), flipped only after a neutral shot
    if (cfg.side == SIDE_ALTERNATE) return g_axis = g_axis ? -g_axis : carSide;
    if (g_axis == 0) g_axis = cfg.side == SIDE_RANDOM ? ((rand() & 1) ? 1 : -1) : carSide;
    return g_axis;
}

// a point at the road edge `ahead` metres down the car's driving path, on the ground (the jump camera's placement).
// inset > 0 moves it onto the road, < 0 beyond the edge.
struct Spot {
    float base[3], center[3], tangent[3], across[3];
    float halfWidth;
    bool road;
};

bool FindSpot(const float P[3], const float F[3], float ahead, int side, float inset, Spot& sp) {
    sp.road = false;
    RoadInfo ri;
    float c[3];
    if (RoadAhead(ahead, 0.0f, c, &ri)) {
        float w = side > 0 ? ri.wp : ri.wn;
        float off = Clampf(w - inset, 0.0f, w + 40.0f);
        float cy;
        int zc = game::GroundZone(c, &cy);
        if (zc == 4 || zc == 3) {
            off = Minf(off, Maxf(w - 1.5f, 0.0f));  // tunnel / rock: the walls start at the road edge
            if (cy < c[1] + 1.0f) c[1] = cy;  // the driving path climbs to the tunnel ceiling (v0.27 3D view), the road does not
        }
        float p[3] = {c[0] + ri.ax[0] * off * side, c[1], c[2] + ri.ax[2] * off * side};
        float gy, q[3] = {p[0], p[1] + 3.0f, p[2]};
        // like the jump camera's surface test: only accept ground close to the road height (bridges, tunnels)
        if (game::GroundHeight(q, gy) && std::fabs(gy - p[1]) < 4.0f) p[1] = gy;
        for (int i = 0; i < 3; ++i) {
            sp.base[i] = p[i], sp.center[i] = c[i];
            sp.tangent[i] = ri.tg[i];
            sp.across[i] = ri.ax[i] * side;
        }
        sp.halfWidth = w;
        sp.road = true;
    } else {  // no driving path (traffic, off the road): along the car's heading, beside it
        float flat[3] = {F[0], 0.0f, F[2]}, fl = Len3(flat);
        if (fl < 0.1f) return false;
        for (int i = 0; i < 3; ++i) flat[i] /= fl;
        float right[3] = {flat[2], 0.0f, -flat[0]};
        for (int i = 0; i < 3; ++i) {
            sp.center[i] = P[i] + flat[i] * ahead;
            sp.base[i] = sp.center[i] + right[i] * side * Maxf(7.0f - inset, 2.0f);
            sp.tangent[i] = flat[i];
            sp.across[i] = right[i] * side;
        }
        sp.halfWidth = 6.0f;
        float gy, q[3] = {sp.base[0], P[1] + 5.0f, sp.base[2]};
        sp.base[1] = game::GroundHeight(q, gy) ? gy : P[1] - 0.4f;
    }
    float tl = std::sqrt(sp.tangent[0] * sp.tangent[0] + sp.tangent[2] * sp.tangent[2]);
    if (tl < 1e-3f) return false;
    sp.tangent[0] /= tl, sp.tangent[2] /= tl;
    if (sp.tangent[0] * F[0] + sp.tangent[2] * F[2] < 0.0f) sp.tangent[0] = -sp.tangent[0], sp.tangent[2] = -sp.tangent[2];
    return true;
}

// how well a camera at `eye` will see the car on its way along the road: from now until it is `past` metres beyond
// the spot `ahead` metres down the road (the car keeps its lateral offset). 0..1, minus a penalty for a camera the
// car would pass closer than 2.5 m
float PlacementScore(const float eye[3], float ahead, float past) {
    if (g_roadN - g_ahead0 < 2) return 0.5f;  // no corridor: unknown
    static const float kAt[4] = {0.05f, 0.4f, 0.75f, 1.0f};
    float sum = 0.0f;
    int n = 0;
    for (int i = 0; i < 4; ++i) {
        float d = i < 3 ? ahead * kAt[i] + 2.0f : ahead + past, q[3];
        if (!RoadAhead(d, g_carLat, q)) continue;
        q[1] += 0.7f;
        sum += SightScore(eye, q);
        ++n;
    }
    float s = n ? sum / n : 0.5f;
    RoadInfo ri;
    if (RoadAt(eye, ri) && std::fabs(ri.lat - g_carLat) < 2.5f) s -= 0.25f;
    return s;
}

void PickOperator(Shot& s, float shakeLevel) {
    for (float& v : s.ph) v = Rnd(0.0f, kTwoPi);
    s.shakeFreq = Rnd(0.85f, 1.25f);
    if (!Director()) {
        s.omega = 0.0f, s.shake = 0.0f;
        return;
    }
    float L = Clampf(cfg.operatorLag, 0.0f, 2.0f);
    s.omega = L < 0.02f ? 0.0f : 8.0f / (0.45f + L) * Rnd(0.85f, 1.15f);  // L = 1: about 5.5 rad/s
    s.zeta = Clampf(0.9f - 0.08f * L + (shakeLevel < 0.2f ? 0.05f : 0.0f), 0.65f, 0.97f);
    s.shake = shakeLevel;
}

// arrive: seconds until the car reaches the camera (a push-in lands around then)
void PickGesture(Shot& s, float arrive) {
    s.gesture = G_NONE, s.gAmount = 1.0f;
    float p = Clampf(0.65f * cfg.gestures, 0.0f, 0.95f);
    if (!Director() || s.rigid || Frand() >= p) return;
    float r = Frand();
    int g;
    switch (s.type) {
        case SHOT_ROADSIDE: g = r < 0.5f ? G_PUSH : r < 0.8f ? G_CREEP : G_PULL; break;
        case SHOT_CRANE: g = r < 0.55f ? G_CREEP : G_PULL; break;
        case SHOT_TRACK: g = r < 0.5f ? G_CREEP : G_PUSH; break;
        case SHOT_CHASE: g = r < 0.55f ? G_PUSH : G_CREEP; break;
        case SHOT_HELI: g = r < 0.4f ? G_PUSH : r < 0.75f ? G_CREEP : G_PULL; break;
        case SHOT_SCENERY: g = r < 0.6f ? G_CREEP : G_PULL; break;
        default: return;
    }
    s.gesture = g;
    if (g == G_PUSH) {  // a hand on the zoom ring: firm and visible, eased at both ends, no spring-back
        bool snap = Frand() < 0.2f;  // now and then a quick TV snap
        s.gDur = snap ? Rnd(0.45f, 0.7f) : Rnd(0.9f, 1.6f);
        s.gAt = Clampf(arrive * Rnd(0.2f, 0.6f), 0.3f, Maxf(0.4f, s.dur - s.gDur - 0.3f));
        s.gAmount = Frand() < 0.12f ? Rnd(1.3f, 1.5f) : Rnd(0.5f, 0.68f);
    } else if (g == G_CREEP) {  // slow push in over the whole shot
        s.gAmount = Rnd(0.58f, 0.78f);
    } else {  // starts tight, opens up
        s.gAt = Rnd(0.2f, 0.8f), s.gDur = Rnd(1.2f, 2.2f), s.gAmount = Rnd(0.5f, 0.65f);
    }
}

float GestureFactor(const Shot& s, float u) {
    switch (s.gesture) {
        case G_CREEP: return 1.0f - (1.0f - s.gAmount) * Smoother(u);
        case G_PUSH: return 1.0f + (s.gAmount - 1.0f) * Smoother((s.st - s.gAt) / Maxf(s.gDur, 0.2f));
        case G_PULL: return s.gAmount + (1.0f - s.gAmount) * Smoother((s.st - s.gAt) / Maxf(s.gDur, 0.2f));
        default: return 1.0f;
    }
}

int CarSide() { return g_carLat >= 0.0f ? 1 : -1; }

// hand-picked spots (v0.32)
float g_spots[kMaxSpots][3];
int g_spotN = 0, g_spotUses = 0, g_lastSpot = -1;

// a picked spot 20..140 m ahead of the car, near the road, with a free line to where the car will pass
bool PickedSpot(const float P[3], const float F[3], float hold, float out[3], float& along, int& which) {
    if (g_spotN <= 0 || !Director()) return false;
    float fl[3], rl[3];
    LevelAxes(F, fl, rl);
    float bestA = 1e9f;
    int best = -1;
    float maxA = Maxf(AheadRange(), 60.0f) + 60.0f;
    for (int k = 0; k < g_spotN; ++k) {
        if (k == g_lastSpot) continue;  // not the same one twice in a row
        float d[3] = {g_spots[k][0] - P[0], g_spots[k][1] - P[1], g_spots[k][2] - P[2]};
        float a = d[0] * fl[0] + d[2] * fl[2], lat = std::fabs(d[0] * rl[0] + d[2] * rl[2]);
        if (a < 20.0f || a > Minf(maxA, 140.0f) || lat > 70.0f || std::fabs(d[1]) > 45.0f) continue;
        if (Checked() && PlacementScore(g_spots[k], a, hold) < 0.4f) continue;
        if (a < bestA) bestA = a, best = k;
    }
    if (best < 0) return false;
    for (int i = 0; i < 3; ++i) out[i] = g_spots[best][i];
    along = bestA, which = best;
    return true;
}

bool BuildRoadside(Shot& s, const float P[3], const float F[3], float speed) {
    bool dir = Director();
    {  // a hand-picked spot ahead wins most of the time
        float e[3], a;
        int k;
        float hold0 = Clampf(cfg.hold, 3.0f, 150.0f);
        if (Frand() < 0.8f && PickedSpot(P, F, hold0, e, a, k)) {
            RoadInfo ri;
            float c[3];
            for (int i = 0; i < 3; ++i) s.p[0][i] = e[i];
            if (RoadAhead(a, 0.0f, c, &ri)) {
                for (int i = 0; i < 3; ++i) s.center[i] = c[i], s.tangent[i] = ri.tg[i];
                s.road = true;
            } else {
                float fl[3], rl[3];
                LevelAxes(F, fl, rl);
                for (int i = 0; i < 3; ++i) s.center[i] = P[i] + fl[i] * a, s.tangent[i] = fl[i];
            }
            s.variant = 3;  // picked spot
            s.zoom = cfg.zoom;
            static const float kSize[3] = {3.2f, 2.0f, 1.3f};
            s.frame = cfg.frame * kSize[g_size];
            s.fovBase = Maxf(cfg.fov, 45.0f);
            s.dur = (a + hold0) / Maxf(speed, 5.0f);
            PickOperator(s, Frand() < 0.5f ? 0.15f : 0.5f);
            s.lead = 0.04f;
            PickGesture(s, a / Maxf(speed, 5.0f));
            g_lastSpot = k;
            ++g_spotUses;
            return true;
        }
    }
    float v = Maxf(speed, 5.0f), hold = Clampf(cfg.hold, 3.0f, 150.0f);
    // director: further down the road, so the car approaches for a few seconds (long lens, the zoom has time)
    float ahead = dir ? Clampf(speed * Rnd(1.8f, 3.0f), 25.0f, Maxf(AheadRange() - 6.0f, 25.0f))
                      : Clampf(speed * 1.3f, 18.0f, 65.0f);  // RE-12 A.3
    int s0 = ChooseSide(CarSide());
    float h = PickHeight();
    Spot sp;
    if (!Checked()) {  // classic (and director without checks): the jump camera's spot, edge + the user's distance
        if (!FindSpot(P, F, ahead, s0, -Clampf(cfg.outward, 0.0f, 40.0f) - (dir ? Rnd(0.0f, 3.0f) : 0.0f), sp)) return false;
    } else {  // try both sides and three distances, take the best line of sight (the sequence's side wins a tie)
        float inset = 1.6f - Clampf(cfg.outward, 0.0f, 20.0f), bestScore = -10.0f, bestAhead = ahead;
        bool found = false;
        static const float kAhead[3] = {1.0f, 0.75f, 1.3f};
        for (int si = 0; si < 2; ++si)
            for (int ai = 0; ai < 3; ++ai) {
                int side = si ? -s0 : s0;
                float a = Clampf(ahead * kAhead[ai], 20.0f, Maxf(AheadRange() - 2.0f, 20.0f));
                Spot c;
                if (!FindSpot(P, F, a, side, inset, c)) continue;
                float e[3] = {c.base[0], c.base[1] + h, c.base[2]};
                if (!SpotFree(c.base, e)) continue;  // inside a wall, under a bridge deck
                float sc = PlacementScore(e, a, hold) - (si ? 0.1f : 0.0f) - (ai ? 0.03f : 0.0f);
                if (sc > bestScore) bestScore = sc, sp = c, bestAhead = a, found = true;
            }
        if (!found || bestScore < 0.55f) return false;  // nowhere a free view: another kind of shot
        s.score = bestScore;
        ahead = bestAhead;
    }
    for (int i = 0; i < 3; ++i) s.p[0][i] = sp.base[i], s.center[i] = sp.center[i], s.tangent[i] = sp.tangent[i];
    s.p[0][1] += h;
    s.road = sp.road;
    s.zoom = cfg.zoom, s.fovBase = cfg.fov, s.frame = cfg.frame;
    s.dur = (ahead + hold) / v;
    if (dir) {
        static const float kSize[3] = {3.2f, 2.0f, 1.3f};  // wide, medium, close: the car with the scenery around it
        s.variant = g_size;
        s.frame = cfg.frame * kSize[g_size];
        s.fovBase = Maxf(cfg.fov, 45.0f);
        float r = Frand(), lvl = r < 0.35f ? 0.15f : r < 0.7f ? 0.5f : 1.0f;  // tripod, light, handheld
        PickOperator(s, lvl);
        if (lvl >= 1.0f && Frand() < 0.2f) s.dutch = Rnd(2.0f, 4.0f) * Sign();
        s.lead = 0.04f;
    } else {
        PickOperator(s, 0.0f);
        s.lift = 0.6f;
    }
    PickGesture(s, ahead / v);
    return true;
}

bool BuildCrane(Shot& s, const float P[3], const float F[3], float speed) {
    float ahead = Clampf(speed * Rnd(1.5f, 2.4f), 25.0f, Maxf(AheadRange() - 10.0f, 25.0f)), hold = Clampf(cfg.hold, 3.0f, 150.0f);
    int v = rand() % 4;
    s.variant = v;
    float hi = Rnd(8.0f, 14.0f), lo = Rnd(1.2f, 2.0f);
    int s0 = ChooseSide(CarSide());
    float bestScore = -10.0f;
    bool found = false;
    for (int si = 0; si < (Checked() ? 2 : 1); ++si) {
        Spot sp;
        int side = si ? -s0 : s0;
        if (!FindSpot(P, F, ahead, side, Checked() ? 1.4f : -Clampf(cfg.outward, 0.0f, 40.0f) - Rnd(1.0f, 4.0f), sp)) continue;
        float pts[4][3];
        // out > 0 = beyond the edge (only for points high above the barriers), < 0 = over the road
        auto set = [&](int i, float up, float along, float out) {
            if (up < 6.0f && out > 0.0f && Checked()) out = 0.0f;
            for (int k = 0; k < 3; ++k) pts[i][k] = sp.base[k] + sp.tangent[k] * along + sp.across[k] * out;
            pts[i][1] += up;
        };
        switch (v) {
            case 0:  // crane up while the car arrives
                set(0, lo, 0, 0), set(1, lo + 3.0f, -1, -0.5f), set(2, hi - 2.0f, -3, 1.0f), set(3, hi, -4, 1.5f);
                break;
            case 1:  // crane down towards the car
                set(0, hi, 4, 1.5f), set(1, hi - 2.0f, 3, 1.0f), set(2, lo + 3.0f, 1, -0.5f), set(3, lo, 0, -0.5f);
                break;
            case 2: {  // dolly along the road edge, with the car
                float h = Clampf(cfg.height, 0.8f, 6.0f) + Rnd(-0.3f, 0.8f);
                set(0, h, -8, 0), set(1, h, -2, 0), set(2, h, 6, 0), set(3, h, 12, 0);
                break;
            }
            default: {  // high over the near lane, drifting away down the road while the car catches up
                float in = -sp.halfWidth * 0.45f;
                set(0, hi, -6, in), set(1, hi + 1.0f, 2, in), set(2, hi + 2.0f, 10, in), set(3, hi + 2.5f, 18, in);
                break;
            }
        }
        for (int i = 0; i < 4; ++i) {  // never below the ground under a control point
            float gy = GroundBelow(pts[i], sp.base[1]);
            if (pts[i][1] < gy + 0.8f) pts[i][1] = gy + 0.8f;
        }
        if (Checked()) {  // every control point reachable from the road without passing through walls or decks
            bool ok = true;
            float from[3] = {sp.center[0], sp.center[1] + 1.0f, sp.center[2]};
            for (int i = 0; i < 4 && ok; ++i) ok = !game::TraceSegment(from, pts[i]);
            if (!ok) continue;
        }
        float sc = Checked() ? 0.5f * (PlacementScore(pts[0], ahead, hold) + PlacementScore(pts[3], ahead, hold)) - (si ? 0.1f : 0.0f) : 1.0f;
        if (sc > bestScore) {
            bestScore = sc, found = true;
            memcpy(s.p, pts, sizeof(pts));
            for (int i = 0; i < 3; ++i) s.center[i] = sp.center[i], s.tangent[i] = sp.tangent[i];
            s.road = sp.road;
        }
    }
    if (!found || (Checked() && bestScore < 0.5f)) return false;
    if (Checked()) s.score = bestScore;
    s.zoom = ZOOM_TV, s.fovBase = Clampf(cfg.fov + 15.0f, 35.0f, 70.0f), s.frame = cfg.frame * Rnd(1.8f, 2.6f);
    float vv = Maxf(speed, 6.0f);
    s.dur = Clampf((ahead + hold * 1.2f) / vv, 2.5f, 9.0f);
    PickOperator(s, 0.25f);
    s.lead = 0.04f;
    PickGesture(s, ahead / vv);
    return true;
}

bool BuildTrack(Shot& s, const float P[3], const float F[3]) {
    float fl[3], rl[3];
    LevelAxes(F, fl, rl);
    // the side with the most road: a camera car squeezed against the edge would end up on top of the car
    float rR = RoomBeside(P, rl, 1), rL = RoomBeside(P, rl, -1);
    float side = rR > 9.0f && rL > 9.0f ? Sign() : (rR >= rL ? 1.0f : -1.0f), room = side > 0 ? rR : rL;
    float lat = Rnd(7.0f, 11.0f) + Clampf(cfg.outward, 0.0f, 20.0f) * 0.5f;
    if (Checked()) {
        lat = Minf(lat, room - 1.5f);  // barriers and rock right at the edge (v0.31: 1.5 m instead of 1 m)
        if (lat < 4.5f) return false;  // no room beside the car
    }
    float h = Rnd(0.7f, 1.6f);
    bool overtake = Frand() < 0.65f;  // the car overtakes the camera car / the camera car catches up
    float z0 = overtake ? Rnd(6.0f, 12.0f) : -Rnd(9.0f, 14.0f), z1 = overtake ? -Rnd(5.0f, 10.0f) : Rnd(1.0f, 5.0f);
    s.off0[0] = side * lat, s.off0[1] = h, s.off0[2] = z0;
    s.off1[0] = side * Maxf(lat + Rnd(-1.0f, 1.0f), 4.5f), s.off1[1] = h + Rnd(-0.2f, 0.5f), s.off1[2] = z1;
    s.variant = overtake ? 0 : 1;
    s.follow = true, s.posOmega = Rnd(1.6f, 2.3f);
    s.zoom = ZOOM_TV, s.frame = Rnd(11.0f, 15.0f), s.fovBase = 60.0f;
    s.dur = Rnd(3.5f, 6.0f) / Pace();
    PickOperator(s, 0.55f);
    s.lead = 0.03f, s.lift = 0.25f;
    PickGesture(s, s.dur * 0.5f);
    return true;
}

bool BuildChase(Shot& s) {
    bool tele = Frand() < 0.45f;
    float side = Sign();
    if (!tele) {
        s.off0[0] = side * Rnd(0.0f, 1.2f), s.off0[1] = Rnd(1.6f, 2.3f), s.off0[2] = -Rnd(9.0f, 12.0f);
        s.zoom = ZOOM_FIXED, s.fovBase = Rnd(50.0f, 60.0f), s.posOmega = Rnd(2.4f, 3.2f), s.lift = 0.5f, s.ahead = 2.0f;
    } else {  // long lens from far behind, like a TV chase
        s.off0[0] = side * Rnd(1.5f, 4.0f), s.off0[1] = Rnd(2.5f, 4.0f), s.off0[2] = -Rnd(25.0f, 40.0f);
        s.zoom = ZOOM_TV, s.frame = Rnd(13.0f, 18.0f), s.fovBase = 35.0f, s.posOmega = Rnd(1.4f, 2.0f), s.lift = 0.3f, s.ahead = 0.0f;
    }
    s.off1[0] = s.off0[0] + Rnd(-1.0f, 1.0f), s.off1[1] = s.off0[1] + Rnd(-0.3f, 0.4f), s.off1[2] = s.off0[2] + Rnd(-1.5f, 2.0f);
    s.variant = tele ? 1 : 0;
    s.follow = true;
    s.dur = Rnd(3.0f, 5.5f) / Pace();
    PickOperator(s, tele ? 0.7f : 0.6f);
    PickGesture(s, s.dur * 0.5f);
    return true;
}

bool BuildLow(Shot& s, uintptr_t car, const float P[3], const float F[3]) {
    game::CarSize z;
    game::GetCarSize(car, z);
    float hw = (z.frontTrack > z.rearTrack ? z.frontTrack : z.rearTrack) * 0.5f;  // half track
    float hl = z.wheelBase * 0.5f + 0.9f;                                          // half length incl. overhangs
    float ground = -z.cgHeight;
    float fl[3], rl[3];
    LevelAxes(F, fl, rl);
    // the side away from the road edge: a camera on the car's flank brushes through bushes and barriers there
    float side = RoomBeside(P, rl, 1) >= RoomBeside(P, rl, -1) ? 1.0f : -1.0f;
    int v = rand() % 3;
    s.variant = v;
    // wide-body cars (fenders far beyond the track): the eye stays 0.75 m outside the wheels
    auto set = [](float o[3], float x, float y, float zz) { o[0] = x, o[1] = y, o[2] = zz; };
    switch (v) {
        case 0:  // beside the front wheel, looking back along the flank
            set(s.off0, side * (hw + 0.75f), ground + 0.4f, z.wheelBase * 0.5f + 1.1f);
            set(s.look, side * hw * 0.6f, ground + 0.45f, -hl - 6.0f);
            s.fovBase = 70.0f;
            break;
        case 1:  // in front of the nose, looking back at the car
            set(s.off0, side * 0.3f, ground + 0.55f, hl + 3.5f);
            set(s.look, 0.0f, ground + 0.55f, 0.0f);
            s.fovBase = 58.0f;
            break;
        default:  // low at the rear quarter, looking forward past the flank
            set(s.off0, side * (hw + 0.8f), ground + 0.45f, -(hl + 0.8f));
            set(s.look, side * hw * 0.3f, ground + 0.5f, hl + 25.0f);
            s.fovBase = 64.0f;
            break;
    }
    s.rigid = true, s.zoom = ZOOM_FIXED;
    s.dur = Rnd(2.0f, 3.5f) / Pace();
    PickOperator(s, 0.2f);
    s.omega = 0.0f, s.shakeFreq = 0.7f;  // mounted on the car: no operator, only a slow sway of the mount
    return true;
}

bool BuildHeli(Shot& s, const float P[3], const float F[3]) {
    if (Covered() || Rocky()) return false;
    {  // open sky: nothing between the car and 25 m above it (bridge, overpass, tunnel, covered bridge)
        float a[3] = {P[0], P[1] + 25.0f, P[2]}, b[3] = {P[0], P[1] + 1.5f, P[2]};
        if (game::TraceSegment(a, b)) return false;
    }
    float heading = std::atan2(F[0], F[2]), side = Sign();
    s.orbitR = Rnd(35.0f, 55.0f), s.orbitH = Rnd(18.0f, 30.0f);
    s.orbit0 = heading + side * Rnd(0.6f, 2.2f);  // beside the car, a bit ahead or behind
    if (Checked()) {  // start where the game's collision sees the car (hill, bridge, trees in between: the other side)
        float from[3] = {P[0], P[1] + 1.0f, P[2]};
        bool ok = false;
        for (int k = 0; k < 2 && !ok; ++k) {
            if (k) s.orbit0 = heading - side * Rnd(0.6f, 2.2f);
            float e[3] = {P[0] + std::sin(s.orbit0) * s.orbitR, P[1] + s.orbitH, P[2] + std::cos(s.orbit0) * s.orbitR};
            ok = !game::TraceSegment(from, e);
        }
        if (!ok) return false;
    }
    s.orbitRate = Rnd(0.08f, 0.2f) * Sign();
    s.follow = true, s.posOmega = Rnd(0.9f, 1.4f);
    s.zoom = ZOOM_TV, s.frame = Rnd(28.0f, 45.0f), s.fovBase = 55.0f;  // the car in its surroundings
    s.dur = Rnd(4.0f, 7.0f) / Pace();
    PickOperator(s, 0.55f);
    s.shakeFreq = 0.6f;  // floating, not shaking
    PickGesture(s, s.dur * 0.5f);
    return true;
}

// Scenery cutaway: no car in the picture (or it only enters at the end) - a drone flight along the road ahead, a pan
// over the landscape or a crane down onto the road where the car will come. Followed by a hard cut back to the car.
bool BuildScenery(Shot& s) {
    float range = AheadRange();
    if (!Director() || range < 80.0f) return false;
    int v = rand() % 3;
    s.variant = v;
    float d1 = Clampf(range * Rnd(0.45f, 0.65f), 50.0f, 130.0f);
    float first = Sign();
    for (int k = 0; k < 2; ++k) {
        float side = k ? -first : first;
        RoadInfo a;
        float A[3];
        if (!RoadAhead(d1, 0.0f, A, &a)) return false;
        float w = side > 0 ? a.wp : a.wn;
        auto road = [&](float d, float lat, float up, float o[3]) {
            if (!RoadAhead(Clampf(d, 1.0f, range), lat, o)) return false;
            o[1] += up;
            return true;
        };
        bool ok = true;
        float e[4][3], v0[3], v1[3];
        if (v == 0) {  // drone flight forward along the road, descending, looking far down the road
            float h0 = Rnd(15.0f, 22.0f), h1 = Rnd(8.0f, 12.0f), lat = side * (w + Rnd(2.0f, 8.0f));
            ok = road(d1 - 30.0f, lat, h0, e[0]) && road(d1 - 15.0f, lat * 0.8f, h0 - 2.0f, e[1]) && road(d1, lat * 0.5f, h1 + 2.0f, e[2]) &&
                 road(d1 + 15.0f, lat * 0.3f, h1, e[3]) && road(d1 + 60.0f, 0.0f, 0.0f, v0) && road(d1 + 90.0f, 0.0f, 2.0f, v1);
        } else if (v == 1) {  // high beside the road, the view pans from far ahead back to where the car comes from
            float h = Rnd(10.0f, 18.0f), lat = side * (w + Rnd(6.0f, 14.0f));
            ok = road(d1, lat, h, e[0]) && road(d1 + 2.0f, lat, h + 0.5f, e[1]) && road(d1 + 4.0f, lat, h + 1.0f, e[2]) &&
                 road(d1 + 6.0f, lat, h + 1.5f, e[3]) && road(d1 + 70.0f, 0.0f, 3.0f, v0) && road(d1 - 35.0f, 0.0f, 0.5f, v1);
        } else {  // crane down from high above onto the road edge, looking at where the car will appear
            float lat = side * Maxf(w - 1.4f, 0.0f), latHi = side * (w + Rnd(3.0f, 8.0f));
            ok = road(d1, latHi, Rnd(22.0f, 30.0f), e[0]) && road(d1, latHi * 0.8f, 14.0f, e[1]) && road(d1, lat, 6.0f, e[2]) &&
                 road(d1, lat, Rnd(2.5f, 4.0f), e[3]) && road(d1 - 40.0f, 0.0f, 0.0f, v0) && road(d1 - 25.0f, 0.0f, 1.0f, v1);
        }
        if (!ok) continue;
        for (int i = 0; i < 4; ++i) {  // never below the ground
            float gy = GroundBelow(e[i], A[1]);
            if (e[i][1] < gy + 1.5f) e[i][1] = gy + 1.5f;
        }
        float from[3] = {A[0], A[1] + 1.0f, A[2]};
        for (int i = 0; i < 4 && ok; ++i) ok = !game::TraceSegment(from, e[i]);
        if (!ok) continue;
        memcpy(s.p, e, sizeof(e));
        for (int i = 0; i < 3; ++i) s.view[0][i] = v0[i], s.view[1][i] = v1[i], s.center[i] = A[i];
        s.road = true;
        s.zoom = ZOOM_FIXED, s.fovBase = v == 1 ? Rnd(38.0f, 50.0f) : Rnd(48.0f, 60.0f);
        s.dur = Rnd(2.4f, 3.6f) / Pace();
        PickOperator(s, 0.3f);
        s.shakeFreq = 0.6f;
        PickGesture(s, s.dur);
        return true;
    }
    return false;
}

// the nearest cop or opponent (cars with a race slot; traffic is left out), cops preferred
uintptr_t FindPartner(uintptr_t car, const float P[3], float maxD, bool& cop) {
    uintptr_t best = 0;
    float bestScore = 1e30f;
    int n = game::CarCount();
    for (int i = 0; i < n && i < 64; ++i) {
        uintptr_t c = game::CarAt(i);
        if (!c || c == car) continue;
        bool isCop = game::CarIsCop(i);
        if (!isCop && !game::Slot(i)) continue;
        float Q[3], R[3], U[3], F[3];
        if (!game::CarFrame(c, game::CAMFRAME_LEVEL, Q, R, U, F)) continue;
        float d[3] = {Q[0] - P[0], Q[1] - P[1], Q[2] - P[2]}, dl = Len3(d);
        if (dl < 4.0f || dl > maxD) continue;
        float sc = dl * (isCop ? 0.6f : 1.0f);
        if (sc < bestScore) bestScore = sc, best = c, cop = isCop;
    }
    return best;
}

// some shots show a nearby cop or opponent too: both in the picture, a pan from it over to the car, or the TV
// helicopter that starts wide on the scene, swings over and punches in on both
void PickFocus(Shot& s, uintptr_t car, const float P[3]) {
    if (!Director() || !cfg.focusOthers || s.rigid || s.type == SHOT_SCENERY || s.type == SHOT_TRACK ||
        (s.type == SHOT_CHASE && s.variant == 0))
        return;
    bool cop = false;
    uintptr_t q = FindPartner(car, P, s.type == SHOT_HELI ? 90.0f : 45.0f, cop);
    if (!q) return;
    float p = s.type == SHOT_HELI ? 0.75f : s.type == SHOT_CHASE ? 0.45f : 0.35f;
    if (Frand() >= p) return;
    s.partner = q, s.partnerCop = cop;
    if (s.type == SHOT_HELI) {
        s.focus = F_TV;
        s.wFrom = 1.0f, s.wTo = 0.45f, s.panAt = Rnd(0.5f, 1.0f), s.panDur = Rnd(0.8f, 1.3f);
        s.frame *= 1.5f;  // starts wide
        s.gesture = G_PUSH, s.gAt = s.panAt + s.panDur * 0.6f, s.gDur = Rnd(0.5f, 0.8f), s.gAmount = Rnd(0.38f, 0.5f);
    } else if (rand() & 1) {
        s.focus = F_TWO, s.wFrom = s.wTo = 0.4f;
    } else {
        s.focus = F_PAN, s.wFrom = 1.0f, s.wTo = 0.0f, s.panAt = Rnd(0.6f, 1.2f), s.panDur = Rnd(0.9f, 1.4f);
    }
}

int ChooseType(float speed) {
    static const float kW[SHOT_COUNT] = {3.0f, 1.6f, 1.6f, 2.2f, 0.8f, 1.2f, 0.9f};
    float w[SHOT_COUNT], sum = 0.0f;
    int n = 0;
    for (int i = 0; i < SHOT_COUNT; ++i) {
        w[i] = cfg.types[i] ? kW[i] : 0.0f;
        if (w[i] > 0.0f) ++n;
    }
    if (n == 0) return SHOT_ROADSIDE;
    // scenery: never first, never twice close together, always back to the car after it
    if (g_shots == 0 || g_shots - g_lastScenery < 4) w[SHOT_SCENERY] = 0.0f;
    if (n > 1 && g_prevType >= 0) w[g_prevType] *= g_prevType == SHOT_ROADSIDE ? 0.35f : 0.1f;
    if (speed < 4.0f) w[SHOT_ROADSIDE] *= 0.3f, w[SHOT_CRANE] *= 0.3f;  // a standing car never passes the camera
    if (Covered()) {  // tunnel: only close to the car or at the road edge inside the lane
        w[SHOT_CRANE] = w[SHOT_TRACK] = w[SHOT_HELI] = w[SHOT_SCENERY] = 0.0f;
        w[SHOT_CHASE] *= 1.5f, w[SHOT_LOW] *= 1.5f;
    } else if (Rocky()) {
        w[SHOT_HELI] = 0.0f, w[SHOT_SCENERY] = 0.0f, w[SHOT_CRANE] *= 0.3f, w[SHOT_TRACK] *= 0.5f;
    }
    for (float x : w) sum += x;
    if (sum <= 0.0f) return SHOT_CHASE;
    float r = Frand() * sum;
    for (int i = 0; i < SHOT_COUNT; ++i) {
        if (w[i] <= 0.0f) continue;
        if (r < w[i]) return i;
        r -= w[i];
    }
    return SHOT_ROADSIDE;
}

// keeps a following camera on the road (and over it a bit): low cameras beside the road look into barriers and trees
void KeepOnRoad(float des[3]) {
    RoadInfo ri;
    if (!RoadAt(des, ri) || des[1] - ri.y > 7.0f) return;
    float m = ri.w - std::fabs(ri.lat), want = 0.8f;
    if (m >= want) return;
    float shift = (want - m) * (ri.lat >= 0.0f ? -1.0f : 1.0f);
    des[0] += ri.ax[0] * shift, des[2] += ri.ax[2] * shift;
}

// never into the car: an ellipse around the body origin in the car's heading frame (x 3.2 m, z 6 m - the origin of
// mid-engine cars sits far back), unless the camera is well above it
bool OutOfCar(float e[3], const float P[3], const float fl[3], const float rl[3]) {
    const float ax = 3.2f, az = 6.0f;
    if (e[1] - P[1] > 3.5f) return false;
    float d0 = e[0] - P[0], d2 = e[2] - P[2];
    float x = d0 * rl[0] + d2 * rl[2], z = d0 * fl[0] + d2 * fl[2];
    float m = std::sqrt((x / ax) * (x / ax) + (z / az) * (z / az));
    if (m >= 1.0f) return false;
    if (m < 1e-3f) x = ax, z = 0.0f;
    else x /= m, z /= m;
    e[0] = P[0] + rl[0] * x + fl[0] * z, e[2] = P[2] + rl[2] * x + fl[2] * z;
    return true;
}

// the parallel camera car keeps its own lane: at least minX sideways from the body origin on its side (v0.22 shot
// #30 hovered over the bonnet at 3.8 m - KeepOnRoad had pushed it inwards and the ellipse let it through at the front)
void KeepSide(float e[3], const float P[3], const float rl[3], float side, float minX) {
    if (std::fabs(e[1] - P[1]) > 3.5f) return;
    float x = (e[0] - P[0]) * rl[0] + (e[2] - P[2]) * rl[2];
    float want = (side >= 0.0f ? 1.0f : -1.0f) * minX;
    if ((side >= 0.0f && x >= want) || (side < 0.0f && x <= want)) return;
    float shift = want - x;
    e[0] += rl[0] * shift, e[2] += rl[2] * shift;
}

// first eye of a shot (for the soft transition and the plain free camera behind the director)
void FirstEye(const Shot& s, const float P[3], const float R[3], const float U[3], const float F[3], float e[3]) {
    float fl[3], rl[3];
    LevelAxes(F, fl, rl);
    for (int i = 0; i < 3; ++i) {
        if (s.rigid) e[i] = P[i] + R[i] * s.off0[0] + U[i] * s.off0[1] + F[i] * s.off0[2];
        else if (s.type == SHOT_HELI) e[i] = P[i];
        else if (s.follow) e[i] = P[i] + rl[i] * s.off0[0] + fl[i] * s.off0[2];
        else e[i] = s.p[0][i];
    }
    if (s.type == SHOT_HELI) e[0] += std::sin(s.orbit0) * s.orbitR, e[1] += s.orbitH, e[2] += std::cos(s.orbit0) * s.orbitR;
    else if (s.follow && !s.rigid) e[1] += s.off0[1];
    if (s.follow && !s.rigid && s.type != SHOT_HELI) {
        if (Checked()) KeepOnRoad(e);
        OutOfCar(e, P, fl, rl);
    }
}

// ---- shot log ----
char g_logPath[MAX_PATH] = "";

const char* LogFile() {
    if (!g_logPath[0]) {
        char m[MAX_PATH] = "";
        GetModuleFileNameA((HMODULE)&__ImageBase, m, MAX_PATH);
        char* dot = strrchr(m, '.');
        if (dot) *dot = 0;
        snprintf(g_logPath, sizeof(g_logPath), "%s_cinema.csv", m[0] ? m : "HP2Menu");
    }
    return g_logPath;
}

const char* GestureCode(int g) { return g == G_CREEP ? "creep" : g == G_PUSH ? "push" : g == G_PULL ? "pull" : "-"; }
const char* FocusCode(const Shot& s) {
    if (s.focus == F_NONE) return "-";
    if (s.focus == F_TWO) return s.partnerCop ? "two_cop" : "two_rival";
    if (s.focus == F_PAN) return s.partnerCop ? "pan_cop" : "pan_rival";
    return s.partnerCop ? "tv_cop" : "tv_rival";
}
const char* const kHeader =
    "time;shot;type;variant;length_s;planned_s;cut;zoom;handheld;place_sight;dist_avg;dist_min;offcentre_avg;offcentre_max;"
    "out_of_frame_pct;cam_off_road_pct;sight_avg;sight_min;steepest_deg;fov_avg;lod_avg;lod_min;road_data;wall_pct;focus;zone_car;zone_ahead\n";

void LogLine(const char* text) {
    FILE* f = nullptr;
    if (fopen_s(&f, LogFile(), "a") != 0 || !f) return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0) fputs(kHeader, f);
    fputs(text, f);
    fclose(f);
}

void LogShot() {
    if (!cfg.log || !g_shot.valid || g_stat.frames < 2) return;
    const Shot& s = g_shot;
    const Stat& t = g_stat;
    SYSTEMTIME lt;
    GetLocalTime(&lt);
    char line[600];
    float n = (float)t.frames;
    snprintf(line, sizeof(line), "%02d:%02d:%02d;%d;%s;%d;%.1f;%.1f;%s;%s;%.2f;%.2f;%.1f;%.1f;%.2f;%.2f;%.0f;%.0f;%.2f;%.2f;%.0f;%.1f;%.0f;%.0f;%d;%.0f;%s;%d;%d/%d/%d\n",
             lt.wHour, lt.wMinute, lt.wSecond, g_shots, TypeName(s.type, false), s.variant, s.st, s.dur, g_cutWhy, GestureCode(s.gesture),
             s.shake, s.score, t.sumDist / n, t.minDist, t.sumOff / n, t.maxOff, 100.0f * t.outFrames / n, 100.0f * t.offRoadFrames / n,
             t.checks ? t.sumSight / t.checks : -1.0f, t.checks ? t.minSight : -1.0f, t.minPitch, t.sumFov / n,
             t.lodN ? t.sumLod / t.lodN : -1.0f, t.lodN ? t.minLod : -1.0f, s.road ? 1 : 0, t.checks ? 100.0f * t.walls / t.checks : -1.0f,
             FocusCode(s), g_zoneCar, g_zoneAhead[0], g_zoneAhead[1], g_zoneAhead[2]);
    LogLine(line);
}

// ---- the director: runs inside the camera hook, right before BuildView, with the car of that very frame ----
bool Direct(uintptr_t car, const float P[3], const float R[3], const float U[3], const float F[3], float eye[3],
            float target[3], float up[3], float* fov) {
    if (!g_on || !g_shot.valid) return false;
    Shot& s = g_shot;
    Live& L = g_live;
    float clock = *(const float*)game::kSimClock;  // game seconds: slow motion slows it, pause freezes it
    float dt = L.clock >= 0.0f ? clock - L.clock : 0.0f;
    L.clock = clock;
    if (!(dt >= 0.0f && dt < 0.25f)) dt = 0.0f;
    s.st += dt;
    if (!Director() && s.type == SHOT_ROADSIDE) s.zoom = cfg.zoom, s.fovBase = cfg.fov, s.frame = cfg.frame;  // live from the menu

    const float* bv = (const float*)(*(const uintptr_t*)(car + game::CAR_BODY) + game::BODY_VEL);
    float v[3] = {bv[0], bv[1], bv[2]};
    if (!Finite3(v) || Len3(v) > 200.0f) v[0] = v[1] = v[2] = 0.0f;
    float fl[3], rl[3];
    LevelAxes(F, fl, rl);
    float u = s.dur > 0.01f ? Clampf(s.st / s.dur, 0.0f, 1.0f) : 1.0f;
    int steps = (int)(dt / 0.008f) + 1;
    float h = dt / steps;
    bool scenery = s.type == SHOT_SCENERY;

    // the other car of a focus shot, and how much the aim is on it right now
    float Q[3] = {};
    bool haveQ = false;
    if (s.focus != F_NONE && s.partner) {
        float qr[3], qu[3], qf[3];
        haveQ = game::CarFrame(s.partner, game::CAMFRAME_LEVEL, Q, qr, qu, qf);
    }
    float w = haveQ ? s.wFrom + (s.wTo - s.wFrom) * Smoother((s.st - s.panAt) / Maxf(s.panDur, 0.1f)) : 0.0f;
    L.focusW = w;

    // eye and the point the operator wants to look at
    float e[3], aim[3];
    if (s.rigid) {
        for (int i = 0; i < 3; ++i) {
            e[i] = P[i] + R[i] * s.off0[0] + U[i] * s.off0[1] + F[i] * s.off0[2];
            aim[i] = P[i] + R[i] * s.look[0] + U[i] * s.look[1] + F[i] * s.look[2];
        }
    } else {
        if (s.type == SHOT_CRANE || scenery) Bezier(s.p, Smoother(u), e);
        else if (!s.follow) e[0] = s.p[0][0], e[1] = s.p[0][1], e[2] = s.p[0][2];
        else {
            float des[3];
            if (s.type == SHOT_HELI) {
                float th = s.orbit0 + s.orbitRate * s.st;
                des[0] = P[0] + std::sin(th) * s.orbitR, des[1] = P[1] + s.orbitH, des[2] = P[2] + std::cos(th) * s.orbitR;
            } else {
                float wt = Ease(u), o[3];
                for (int i = 0; i < 3; ++i) o[i] = s.off0[i] + (s.off1[i] - s.off0[i]) * wt;
                for (int i = 0; i < 3; ++i) des[i] = P[i] + rl[i] * o[0] + fl[i] * o[2];
                des[1] += o[1];
                if (Checked()) {
                    KeepOnRoad(des);
                    // like the game's chase camera (0x40B410): a wall between car and camera pulls the camera in front of it
                    float from[3] = {P[0], P[1] + 0.5f, P[2]}, hit[3];
                    if (game::TraceSegment(from, des, hit)) {
                        float d[3] = {from[0] - hit[0], from[1] - hit[1], from[2] - hit[2]}, dl = Len3(d);
                        if (dl > 0.01f)
                            for (int i = 0; i < 3; ++i) des[i] = hit[i] + d[i] / dl * Minf(0.6f, dl);
                    }
                }
                OutOfCar(des, P, fl, rl);
                if (s.type == SHOT_TRACK) KeepSide(des, P, rl, s.off0[0], 4.0f);
            }
            float dd[3] = {des[0] - L.eye[0], des[1] - L.eye[1], des[2] - L.eye[2]};
            if (L.reset || Len3(dd) > 45.0f) {
                for (int i = 0; i < 3; ++i) L.eye[i] = des[i], L.ev[i] = v[i];
            } else {  // a camera car / helicopter: follows on a spring, the car's velocity fed forward
                float wsp = s.posOmega, z = 0.9f;
                for (int k = 0; k < steps; ++k)
                    for (int i = 0; i < 3; ++i) {
                        L.ev[i] += (wsp * wsp * (des[i] - L.eye[i]) + 2.0f * z * wsp * (v[i] - L.ev[i])) * h;
                        L.eye[i] += L.ev[i] * h;
                    }
            }
            if (s.type != SHOT_HELI) OutOfCar(L.eye, P, fl, rl);  // the spring never swings through the car
            if (s.type == SHOT_TRACK) KeepSide(L.eye, P, rl, s.off0[0], 4.0f);
            for (int i = 0; i < 3; ++i) e[i] = L.eye[i];
        }
        if (scenery) {
            float wv = Smoother(u);
            for (int i = 0; i < 3; ++i) aim[i] = s.view[0][i] + (s.view[1][i] - s.view[0][i]) * wv;
        } else {
            float ld[3] = {v[0] * s.lead, v[1] * s.lead, v[2] * s.lead}, ll = Len3(ld);
            if (ll > 1.5f) for (int i = 0; i < 3; ++i) ld[i] *= 1.5f / ll;
            for (int i = 0; i < 3; ++i) aim[i] = P[i] + fl[i] * s.ahead + ld[i];
            aim[1] += s.lift;
            if (w > 0.0f)
                for (int i = 0; i < 3; ++i) aim[i] += (Q[i] + (i == 1 ? s.lift : 0.0f) - aim[i]) * w;
        }
        if (e[1] < L.floorY + 0.5f) e[1] = L.floorY + 0.5f;
    }

    // handheld: a slow sway whose strength swells and fades within a shot; a long lens shows it more
    float A = s.shake * Clampf(cfg.shake, 0.0f, 3.0f);
    float env = 0.5f + 0.5f * std::sin(s.st * kTwoPi * 0.045f + s.ph[9]);
    A *= 0.45f + 0.55f * env * env;
    float tn = s.st * s.shakeFreq;
    float ny = Sway(tn, s.ph + 0), np = Sway(tn * 1.17f, s.ph + 3), nr = Sway(tn * 0.83f, s.ph + 6);
    if (!s.rigid && A > 0.0f) {
        for (int i = 0; i < 3; ++i) e[i] += rl[i] * ny * 0.1f * A;
        e[1] += np * 0.07f * A;
    }

    // the operator: aim angles on a spring with the target's angular rate fed forward - no lag on a steady pan, but
    // when the car whips past close the camera trails a little and settles
    float d[3] = {aim[0] - e[0], aim[1] - e[1], aim[2] - e[2]};
    float hd = std::sqrt(d[0] * d[0] + d[2] * d[2]), dist = Len3(d);
    if (dist < 0.3f) dist = 0.3f;
    float dy = hd > 1e-3f ? std::atan2(d[0], d[2]) : L.yaw, dp = Clampf(std::atan2(d[1], Maxf(hd, 1e-3f)), -1.45f, 1.45f);
    float base = BaseFov(s, dist);
    if (L.reset) {
        L.yaw = dy, L.pitch = dp, L.vyaw = L.vpitch = L.ffy = L.ffp = 0.0f;
    } else if (s.omega <= 0.0f) {
        L.yaw = dy, L.pitch = dp;
    } else if (dt > 0.0f) {
        float ry = Clampf(Wrap(dy - L.dyPrev) / dt, -6.0f, 6.0f), rp = Clampf((dp - L.dpPrev) / dt, -6.0f, 6.0f);
        float k = 1.0f - std::exp(-dt / 0.07f);
        L.ffy += (ry - L.ffy) * k, L.ffp += (rp - L.ffp) * k;
        float wo = s.omega, z = s.zeta;
        for (int n = 0; n < steps; ++n) {
            L.vyaw += (wo * wo * Wrap(dy - L.yaw) + 2.0f * z * wo * (L.ffy - L.vyaw)) * h;
            L.yaw += L.vyaw * h;
            L.vpitch += (wo * wo * (dp - L.pitch) + 2.0f * z * wo * (L.ffp - L.vpitch)) * h;
            L.pitch += L.vpitch * h;
        }
        float half = base * L.g * 0.5f * kRad, my = 0.3f * half, mp = 0.24f * half;  // the target stays near the centre
        float ey = Wrap(dy - L.yaw), ep = dp - L.pitch;
        if (ey > my) L.yaw = dy - my, L.vyaw = L.ffy;
        else if (ey < -my) L.yaw = dy + my, L.vyaw = L.ffy;
        if (ep > mp) L.pitch = dp - mp, L.vpitch = L.ffp;
        else if (ep < -mp) L.pitch = dp + mp, L.vpitch = L.ffp;
        L.yaw = Wrap(L.yaw);
    }
    L.dyPrev = dy, L.dpPrev = dp;

    // zoom: the planned gesture (eased like a hand on the ring) times the operator opening up when the car runs out
    // of the picture; a firm spring on top keeps the start of a shot and the transitions continuous
    {
        float half = Maxf(base * L.g * 0.5f * kRad, 0.01f);
        float off = Maxf(std::fabs(Wrap(dy - L.yaw)), std::fabs(dp - L.pitch)) / half;
        float wantWide = s.omega > 0.0f && off > 0.55f ? Clampf(off / 0.55f, 1.0f, 1.7f) : 1.0f;
        float gT = Clampf(GestureFactor(s, u), 0.3f, 1.9f);
        if (L.reset) {
            L.wide = 1.0f, L.wv = 0.0f, L.g = gT, L.gv = 0.0f;
        } else if (dt > 0.0f) {
            const float wg = 11.0f;
            for (int n = 0; n < steps; ++n) {
                L.wv += (2.0f * 2.0f * (wantWide - L.wide) - 2.0f * 1.0f * 2.0f * L.wv) * h;
                L.wide += L.wv * h;
                float tgt = gT * L.wide;
                L.gv += (wg * wg * (tgt - L.g) - 2.0f * 1.0f * wg * L.gv) * h;
                L.g += L.gv * h;
            }
            L.wide = Clampf(L.wide, 0.8f, 2.0f), L.g = Clampf(L.g, 0.25f, 2.2f);
        }
    }

    // final view: operator angles + handheld sway, roll from the sway and a dutch angle
    float lens = Clampf(std::sqrt(Maxf(base, 1.0f) / 35.0f), 0.5f, 1.25f);
    const float sy = 1.5f * kRad * A * ny * lens, sp = 1.05f * kRad * A * np * lens, sr = 1.2f * kRad * A * nr;
    float yaw = L.yaw + sy, pitch = Clampf(L.pitch + sp, -1.48f, 1.48f), cp = std::cos(pitch);
    float dir[3] = {cp * std::sin(yaw), std::sin(pitch), cp * std::cos(yaw)};
    float td = dist > 2.0f ? dist : 2.0f;
    for (int i = 0; i < 3; ++i) eye[i] = e[i], target[i] = e[i] + dir[i] * td;
    float b0[3] = {0.0f, 1.0f, 0.0f};
    if (s.rigid) b0[0] = U[0], b0[1] = U[1], b0[2] = U[2];  // mounted on the car: rolls with it
    float rg[3] = {b0[1] * dir[2] - b0[2] * dir[1], b0[2] * dir[0] - b0[0] * dir[2], b0[0] * dir[1] - b0[1] * dir[0]};
    float rn = Len3(rg);
    if (rn < 1e-4f) rg[0] = rl[0], rg[1] = rl[1], rg[2] = rl[2], rn = 1.0f;
    for (int i = 0; i < 3; ++i) rg[i] /= rn;
    float u0[3] = {dir[1] * rg[2] - dir[2] * rg[1], dir[2] * rg[0] - dir[0] * rg[2], dir[0] * rg[1] - dir[1] * rg[0]};
    float roll = sr + s.dutch * kRad, cr = std::cos(roll), sn = std::sin(roll);
    for (int i = 0; i < 3; ++i) up[i] = u0[i] * cr + rg[i] * sn;
    float f = Clampf(base * L.g, 3.0f, 110.0f);
    // both cars in the picture while the aim is between them
    if (haveQ && w > 0.12f && w < 0.88f) {
        float a[3] = {P[0] - e[0], P[1] - e[1], P[2] - e[2]}, b[3] = {Q[0] - e[0], Q[1] - e[1], Q[2] - e[2]};
        float la = Len3(a), lb = Len3(b);
        if (la > 1.0f && lb > 1.0f) {
            float ang = std::acos(Clampf((a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / (la * lb), -1.0f, 1.0f));
            float need = (ang + 2.0f * std::atan(3.0f / Minf(la, lb))) * kDeg * 1.1f;
            f = Clampf(Maxf(f, need), 3.0f, 80.0f);
        }
    }

    // soft transition: a camera move from the last picture of the previous shot
    if (L.blending) {
        L.bt += dt;
        float wb = Smoother(L.bt / L.bdur);
        for (int i = 0; i < 3; ++i) {
            eye[i] = L.fromEye[i] + (eye[i] - L.fromEye[i]) * wb;
            target[i] = L.fromTgt[i] + (target[i] - L.fromTgt[i]) * wb;
        }
        f = L.fromFov + (f - L.fromFov) * wb;
        if (L.bt >= L.bdur) L.blending = false;
    }
    *fov = f;

    // live checks: where the car is in the picture, how steep and close the camera is, whether it can see the car
    {
        float c[3] = {P[0] - eye[0], P[1] + 0.3f - eye[1], P[2] - eye[2]}, cl = Len3(c);
        float vd[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]}, vl = Len3(vd);
        float ang = 0.0f;
        if (cl > 1e-3f && vl > 1e-3f) ang = std::acos(Clampf((c[0] * vd[0] + c[1] * vd[1] + c[2] * vd[2]) / (cl * vl), -1.0f, 1.0f));
        float half = Maxf(f * 0.5f * kRad, 0.01f);
        L.offNow = ang / half;
        L.distNow = cl;
        L.pitchNow = cl > 1e-3f ? std::asin(Clampf(c[1] / cl, -1.0f, 1.0f)) * kDeg : 0.0f;
        {  // how close to the body: ellipse around the car (x 2.8 m, z 4.5 m), 1 = on it
            float x = -(c[0] * rl[0] + c[2] * rl[2]), z = -(c[0] * fl[0] + c[2] * fl[2]);
            L.nearNow = std::fabs(eye[1] - P[1]) < 3.0f ? std::sqrt((x / 2.8f) * (x / 2.8f) + (z / 4.5f) * (z / 4.5f)) : 9.0f;
        }
        bool onCar = !scenery && w < 0.5f;  // the car is what the picture is about right now
        bool out = onCar && L.offNow > 1.0f && !L.blending;
        L.outFor = out ? L.outFor + dt : 0.0f;
        L.nearFor = !s.rigid && !scenery && L.nearNow < 1.0f ? L.nearFor + dt : 0.0f;
        if (!s.rigid && (L.sightAt < 0.0f || s.st - L.sightAt >= 0.2f)) {
            float tg[3] = {P[0], P[1] + 0.3f, P[2]};
            L.sight = SightScore(eye, tg, &L.wall);
            L.sightAt = s.st;
            g_stat.checks++, g_stat.walls += L.wall ? 1 : 0;
            g_stat.sumSight += L.sight, g_stat.minSight = Minf(g_stat.minSight, L.sight);
        }
        L.hiddenFor = !s.rigid && onCar && L.sight < 0.4f && !L.blending ? L.hiddenFor + dt : 0.0f;
        if (dt > 0.0f) {
            Stat& t = g_stat;
            t.frames++, t.time += dt;
            t.sumDist += cl, t.minDist = Minf(t.minDist, cl);
            t.sumOff += L.offNow, t.maxOff = Maxf(t.maxOff, L.offNow);
            t.outFrames += out ? 1 : 0;
            t.sumFov += f;
            t.minPitch = Minf(t.minPitch, L.pitchNow);
            RoadInfo ri;
            if (!s.rigid && RoadAt(eye, ri) && ri.w - std::fabs(ri.lat) < -1.0f && eye[1] - ri.y < 6.0f) t.offRoadFrames++;
            float lod = world::CarDetail(car);
            if (lod >= 0.0f) t.lodN++, t.sumLod += lod, t.minLod = Minf(t.minLod, lod);
        }
    }

    for (int i = 0; i < 3; ++i) L.outEye[i] = eye[i], L.outTgt[i] = target[i];
    L.outFov = f;
    L.haveOut = true;
    L.reset = false;
    return true;
}

bool BuildType(Shot& s, int type, uintptr_t car, const float P[3], const float F[3], float speed) {
    s = Shot();
    s.type = type;
    switch (type) {
        case SHOT_CRANE: return BuildCrane(s, P, F, speed);
        case SHOT_TRACK: return BuildTrack(s, P, F);
        case SHOT_CHASE: return BuildChase(s);
        case SHOT_LOW: return BuildLow(s, car, P, F);
        case SHOT_HELI: return BuildHeli(s, P, F);
        case SHOT_SCENERY: return BuildScenery(s);
        default: return BuildRoadside(s, P, F, speed);
    }
}

bool NewShot(uintptr_t car, bool hard, const char* why) {
    float P[3], R[3], U[3], F[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, P, R, U, F)) return false;
    g_cutWhy = why;
    LogShot();
    float speed = game::SpeedMps(car);
    if (!std::isfinite(speed)) speed = 0;
    RefreshRoad(car, P, F);
    {
        RoadInfo ri;
        if (RoadAt(P, ri)) g_carLat = ri.lat;
    }
    UpdateZones(P);
    int type = Director() ? ChooseType(speed) : SHOT_ROADSIDE;
    Shot s;
    bool ok = BuildType(s, type, car, P, F, speed);
    // nothing with a free view: the next best kinds (a car-relative shot always works)
    if (!ok && Director()) {
        static const int kFallback[3] = {SHOT_ROADSIDE, SHOT_CHASE, SHOT_TRACK};
        for (int k = 0; k < 3 && !ok; ++k) {
            if (kFallback[k] == type || !cfg.types[kFallback[k]]) continue;
            type = kFallback[k];
            ok = BuildType(s, type, car, P, F, speed);
        }
        if (!ok) type = SHOT_CHASE, ok = BuildType(s, type, car, P, F, speed);
    }
    if (!ok) return false;
    PickFocus(s, car, P);
    float e0[3];
    FirstEye(s, P, R, U, F, e0);
    // soft move instead of a hard cut now and then (not from or to a camera on the car or a cutaway, not over long distances)
    bool blend = false;
    if (!hard && Director() && g_live.haveOut && g_shot.valid && !s.rigid && !g_shot.rigid && type != SHOT_SCENERY &&
        g_shot.type != SHOT_SCENERY && Frand() < Clampf(cfg.blend, 0.0f, 1.0f)) {
        float dd[3] = {e0[0] - g_live.outEye[0], e0[1] - g_live.outEye[1], e0[2] - g_live.outEye[2]};
        blend = Len3(dd) < 70.0f;
    }
    if (Director()) {
        if (type == SHOT_ROADSIDE || type == SHOT_CRANE || type == SHOT_TRACK) g_size = Frand() < 0.6f ? (g_size + 1) % 3 : rand() % 3;
        else if (g_axis && Frand() < 0.35f) g_axis = -g_axis;  // after a neutral shot the road side may change
    }
    if (type == SHOT_SCENERY) g_lastScenery = g_shots;
    s.valid = true;
    g_shot = s;
    g_stat = Stat();
    g_prevType = type;
    ++g_shots;
    Live fresh;
    fresh.blending = blend;
    if (blend) {
        fresh.bt = 0.0f, fresh.bdur = Rnd(0.9f, 1.6f), fresh.fromFov = g_live.outFov;
        for (int i = 0; i < 3; ++i) fresh.fromEye[i] = g_live.outEye[i], fresh.fromTgt[i] = g_live.outTgt[i];
    }
    fresh.clock = g_live.clock;
    g_live = fresh;
    float t[3] = {P[0], P[1] + 0.6f, P[2]};
    game::SetFreeCamAnchor(0);
    game::SetFreeCamLookAt(0);
    game::SetFreeCamDirector(Direct, car);
    // cameras on the car: a near plane close to the lens, or wide fenders get cut open
    return game::SetFreeCam(true, e0, t, Clampf(s.fovBase, 5.0f, 120.0f), s.rigid ? 0.1f : 0.0f, nullptr);
}

}  // namespace

void SetSpots(const float (*pts)[3], int n) {
    n = n < 0 ? 0 : n > kMaxSpots ? kMaxSpots : n;
    for (int k = 0; k < n; ++k)
        for (int i = 0; i < 3; ++i) g_spots[k][i] = pts[k][i];
    g_spotN = n;
    g_lastSpot = -1;
}
int SpotsUsed() { return g_spotUses; }

bool Start(uintptr_t car) {
    if (!car) return false;
    g_on = true;
    g_car = car;
    g_shots = 0, g_axis = 0, g_size = 1, g_prevType = -1, g_lastScenery = -100;
    g_shot = Shot();
    g_live = Live();
    g_roadN = 0, g_roadCar = 0;
    if (cfg.log) {
        SYSTEMTIME lt;
        GetLocalTime(&lt);
        char line[300];
        snprintf(line, sizeof(line),
                 "# %02d.%02d. %02d:%02d:%02d start v0.33 style=%s handheld=%.1f operator=%.1f zoom=%.1f pace=%.1f soft=%.2f keep_on_road=%d focus=%d\n",
                 lt.wDay, lt.wMonth, lt.wHour, lt.wMinute, lt.wSecond, Director() ? "director" : "classic", cfg.shake, cfg.operatorLag,
                 cfg.gestures, cfg.pace, cfg.blend, cfg.keepOnRoad ? 1 : 0, cfg.focusOthers ? 1 : 0);
        LogLine(line);
        LogLine(kHeader);
    }
    if (!NewShot(car, true, "start")) {
        Stop();
        return false;
    }
    util::Log("Kino-Kamera an (%s)", Director() ? "Regie" : "klassisch");
    return true;
}

void Stop() {
    if (!g_on) return;
    g_cutWhy = "stop";
    LogShot();
    g_on = false;
    g_car = 0;
    g_shot = Shot();
    game::SetFreeCamDirector(nullptr, 0);
    game::SetFreeCamLookAt(0);
    game::SetFreeCam(false);
    util::Log("Kino-Kamera aus (%d Einstellungen)", g_shots);
}

bool Active() { return g_on; }
int ShotCount() { return g_shots; }
bool RoadPlaced() { return g_shot.road || (g_shot.type != SHOT_ROADSIDE && g_shot.type != SHOT_CRANE); }
int CurrentType() { return g_on && g_shot.valid ? g_shot.type : -1; }
const char* LogPath() { return LogFile(); }

const char* TypeName(int type, bool de) {
    static const char* const kDe[SHOT_COUNT] = {"Straßenrand", "Kran", "Parallelfahrt", "Verfolger", "Tief am Auto", "Helikopter", "Szenerie"};
    static const char* const kEn[SHOT_COUNT] = {"Roadside", "Crane", "Tracking", "Chase", "Low on the car", "Helicopter", "Scenery"};
    if (type < 0 || type >= SHOT_COUNT) return "";
    return de ? kDe[type] : kEn[type];
}

const char* ShotDetail(bool de) {
    static char buf[200];
    if (!g_on || !g_shot.valid) return "";
    const Shot& s = g_shot;
    const char* var = "";
    switch (s.type) {
        case SHOT_ROADSIDE: {
            static const char* const d[3] = {"weit", "mittel", "nah"}, *const e[3] = {"wide", "medium", "close"};
            if (s.variant == 3) var = de ? "eigener Kamerapunkt" : "picked spot";
            else if (Director()) var = de ? d[s.variant % 3] : e[s.variant % 3];
            break;
        }
        case SHOT_CRANE: {
            static const char* const d[4] = {"hoch", "runter", "Dolly", "über der Straße"}, *const e[4] = {"up", "down", "dolly", "over the road"};
            var = de ? d[s.variant % 4] : e[s.variant % 4];
            break;
        }
        case SHOT_TRACK: var = s.variant ? (de ? "holt auf" : "catching up") : (de ? "wird überholt" : "overtaken"); break;
        case SHOT_CHASE: var = s.variant ? "Tele" : (de ? "nah" : "close"); break;
        case SHOT_LOW: {
            static const char* const d[3] = {"Rad", "Front", "Heck"}, *const e[3] = {"wheel", "nose", "rear"};
            var = de ? d[s.variant % 3] : e[s.variant % 3];
            break;
        }
        case SHOT_SCENERY: {
            static const char* const d[3] = {"Drohnenflug", "Landschaftsschwenk", "Kran runter"},
                                     *const e[3] = {"drone flight", "landscape pan", "crane down"};
            var = de ? d[s.variant % 3] : e[s.variant % 3];
            break;
        }
        default: break;
    }
    const char* g = "";
    if (s.gesture == G_CREEP) g = de ? "Kriech-Zoom" : "creep zoom";
    else if (s.gesture == G_PUSH) g = s.gAmount > 1.0f ? (de ? "Hand-Zoom raus" : "hand zoom out") : (de ? "Hand-Zoom rein" : "hand zoom in");
    else if (s.gesture == G_PULL) g = de ? "Aufzieh-Zoom" : "pull-out zoom";
    const char* fo = "";
    if (s.focus == F_TWO) fo = s.partnerCop ? (de ? "mit Polizei im Bild" : "with the cop") : (de ? "mit Gegner im Bild" : "with a rival");
    else if (s.focus == F_PAN) fo = s.partnerCop ? (de ? "Schwenk von der Polizei" : "pan from the cop") : (de ? "Schwenk vom Gegner" : "pan from a rival");
    else if (s.focus == F_TV) fo = s.partnerCop ? (de ? "TV-Zoom auf die Verfolgung" : "TV zoom on the pursuit") : (de ? "TV-Zoom auf das Duell" : "TV zoom on the duel");
    int n = snprintf(buf, sizeof(buf), "%s", TypeName(s.type, de));
    if (*var && n > 0 && n < (int)sizeof(buf)) n += snprintf(buf + n, sizeof(buf) - n, " (%s)", var);
    if (*g && n > 0 && n < (int)sizeof(buf)) n += snprintf(buf + n, sizeof(buf) - n, " · %s", g);
    if (*fo && n > 0 && n < (int)sizeof(buf)) n += snprintf(buf + n, sizeof(buf) - n, " · %s", fo);
    if (!s.road && (s.type == SHOT_ROADSIDE || s.type == SHOT_CRANE) && n > 0 && n < (int)sizeof(buf)) {
        size_t m = strlen(buf);
        snprintf(buf + m, sizeof(buf) - m, "%s", de ? " · ohne Straßendaten" : " · no road data");
    }
    return buf;
}

const char* LiveInfo(bool de) {
    static char buf[96];
    if (!g_on || !g_shot.valid) return "";
    float lod = world::CarDetail(g_car);
    int n = snprintf(buf, sizeof(buf), de ? "Sicht %.0f%%%s · %.0f m" : "sight %.0f%%%s · %.0f m", g_live.sight * 100.0f,
                     g_live.wall ? (de ? " (Wand)" : " (wall)") : "", g_live.distNow);
    if (lod >= 0.0f && n > 0 && n < (int)sizeof(buf)) n += snprintf(buf + n, sizeof(buf) - n, " · LOD %.0f", lod);
    if (n > 0 && n < (int)sizeof(buf) && (Covered() || Rocky()))
        snprintf(buf + n, sizeof(buf) - n, "%s", Covered() ? (de ? " · Tunnel" : " · tunnel") : (de ? " · Fels" : " · rock"));
    return buf;
}

void Update(uintptr_t car) {
    if (!g_on) return;
    if (!car) {
        Stop();
        return;
    }
    if (car != g_car || !g_shot.valid) {  // a new target: cut at once
        g_car = car;
        g_roadN = 0, g_roadCar = 0;
        if (!NewShot(car, true, "target")) return;
    }
    float P[3], R[3], U[3], F[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, P, R, U, F)) return;
    float speed = game::SpeedMps(car);
    const Shot& s = g_shot;
    if (util::Seconds() - g_roadT > 0.2) {  // the corridor moves on with the car
        RefreshRoad(car, P, F);
        RoadInfo ri;
        if (RoadAt(P, ri)) g_carLat = ri.lat;
        UpdateZones(P);
    }
    // ground under a moving camera (one frame old is fine): rise at once, sink smoothly. A surface well above the car's
    // level is a bridge or an overpass the car drives under, not ground (the helicopter flies over everything).
    if (g_live.haveOut && s.follow) {
        float gy, q[3] = {g_live.outEye[0], g_live.outEye[1] + 2.5f, g_live.outEye[2]};
        float fy = game::GroundHeight(q, gy) && gy < q[1] + 1.0f ? gy : -1e30f;
        if (s.type != SHOT_HELI && fy > P[1] + 2.0f) fy = -1e30f;
        if (fy > g_live.floorY || fy < -1e29f) g_live.floorY = fy;
        else g_live.floorY += (fy - g_live.floorY) * 0.25f;
    }
    float dist = 0.0f;
    if (g_live.haveOut) {
        float d[3] = {P[0] - g_live.outEye[0], P[1] - g_live.outEye[1], P[2] - g_live.outEye[2]};
        dist = Len3(d);
    }
    if (dist > 220.0f) {  // teleport, reset, new race
        g_roadN = 0, g_roadCar = 0;
        NewShot(car, true, "lost");
        return;
    }
    const char* why = nullptr;
    if (s.type == SHOT_ROADSIDE || s.type == SHOT_CRANE) {
        float dx = P[0] - s.center[0], dz = P[2] - s.center[2];
        float pass = dx * s.tangent[0] + dz * s.tangent[2];  // passage along the road: < 0 coming, > 0 gone
        if (pass < -5.0f) g_shot.armed = true;
        bool passed = (s.armed || pass > 0.0f) && pass > Clampf(cfg.hold, 3.0f, 150.0f) && s.st >= 0.75f;
        float maxT = s.type == SHOT_CRANE ? s.dur + 1.0f
                     : Director()          ? Clampf(Maxf(7.0f / Pace(), s.dur + 1.5f), 2.5f, 20.0f)
                                           : 7.0f;
        bool expired = s.st >= maxT && (speed > 3.0f || (Director() && s.st >= maxT + 5.0f));
        if (passed) why = "passed";
        else if (expired) why = "time";
    } else if (s.st >= s.dur) {
        why = "time";
    }
    // a wide camera does not follow the car into a tunnel or a rock passage (it would end up inside the rock)
    if (!why && Director() && s.st > 0.3f) {
        bool wide = s.type == SHOT_HELI || s.type == SHOT_CRANE || s.type == SHOT_TRACK || s.type == SHOT_SCENERY;
        if (wide && Covered()) why = "tunnel";
        else if (s.type == SHOT_HELI && Rocky()) why = "rock";
    }
    if (!why && Director() && !s.rigid && s.type != SHOT_SCENERY && s.st > 0.6f && g_live.haveOut && !g_live.blending) {
        float steep = s.type == SHOT_HELI ? -68.0f : s.type == SHOT_CRANE ? -60.0f : -52.0f;  // v0.31: the crane a bit steeper
        bool onCar = g_live.focusW < 0.5f;
        if (g_live.pitchNow < steep && onCar) why = "steep";  // the car would pass beneath the camera
        else if (g_live.nearFor > 0.15f) why = "near";
        else if (cfg.keepOnRoad && g_live.hiddenFor > (s.type == SHOT_HELI ? 1.2f : 0.5f)) why = g_live.wall ? "wall" : "hidden";
        else if (g_live.outFor > 1.0f) why = "out_of_frame";
    }
    // after a cutaway always a hard cut back to the car (jump cut)
    if (why) NewShot(car, s.type == SHOT_SCENERY, why);
}

}  // namespace cinema
