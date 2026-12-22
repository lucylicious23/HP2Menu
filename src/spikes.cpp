#include "spikes.h"
#include "game.h"
#include "replay.h"
#include "util.h"
#include <windows.h>
#include <cmath>
#include <cstring>

namespace spikes {

int heliDrops = HELI_BARRELS;
bool noHarm = false;

namespace {
constexpr uintptr_t kStrips = game::kChaseMgr + 0x88;  // SpikestripManager: Spikestrip*[2]
constexpr uintptr_t kAcquire = 0x4C7A80;      // Spikestrip* AcquireStrip()          thiscall(manager)
constexpr uintptr_t kPlace = 0x4C7390;        // void Place(pos, rot[9])             thiscall(strip) ret 8
constexpr uintptr_t kDeactivate = 0x4C7330;   // void Deactivate()                   thiscall(strip)
constexpr uintptr_t kContacts = 0x4C7430;     // uint TestWheelContacts(entity)      thiscall(strip) ret 4, bit = wheel
constexpr uintptr_t kDropCall = 0x4B1AE2, kDrop = 0x4B3AC0;  // AIHelicopter::UpdateEntity -> TryDropProjectile
constexpr int STRIP_USED = 0xE8;    // byte
constexpr int STRIP_ALIGN = 0xE9;   // byte: still looking for the ground, tried again every step
constexpr int STRIP_OWNER = 0x11C;  // RoadblockLocation*: the strip works only with one, and reads just two values from it
constexpr int LOC_EDGE = 0x34, LOC_SAMPLE = 0x38;  // where on the driving path it lies (the AI looks there for obstacles)
constexpr int HELI_CHASE = 0x198;
constexpr int STRIP_PICTURE = 0xE4;  // what is drawn: gets its place from the body (0x433870) and a new place in the scene (0x444F20)
constexpr uintptr_t kPictureFromBody = 0x433870, kPictureToScene = 0x444F20;

typedef uintptr_t(__fastcall* AcquireFn)(uintptr_t mgr, int);
typedef void(__fastcall* PlaceFn)(uintptr_t strip, int, const float* pos, const float* rot);
typedef void(__fastcall* StripFn)(uintptr_t strip, int);
typedef unsigned(__fastcall* ContactFn)(uintptr_t strip, int, uintptr_t entity);
typedef unsigned(__fastcall* DropFn)(uintptr_t heli, int);
typedef uintptr_t(__fastcall* GetFn)(uintptr_t self, int);

struct Mine {
    uintptr_t strip = 0;
    int tick = 0;
    float pos[3] = {};
    bool heli = false;
    int fall = 0;         // steps in the air, 0 = lies there
    uintptr_t body = 0;
    float from[3] = {}, to[3] = {};
    alignas(16) uint8_t spot[0x40] = {};  // stands in for the roadblock location
};
Mine g_mine[2];
bool g_installed = false, g_tried = false;
int g_use = HELI_BARRELS;  // the setting of the recorded race while a replay runs
int g_nextDrop = 0;
uintptr_t g_chaseSeen = 0;
bool g_news = false;

int Tick() { return util::ReadOr<int>(game::kSimTick, 0); }
uintptr_t Strip(int i) { return util::Ptr(kStrips + i * 4); }
// While it falls the strip has no owner: then the game's tyre test leaves it alone (it does not look at the height).
bool Valid(const Mine& m) { return m.strip && util::Ptr(m.strip + STRIP_OWNER) == (m.fall ? 0 : (uintptr_t)m.spot) && util::ReadOr<uint8_t>(m.strip + STRIP_USED, 0); }

void Remove(Mine& m) {
    if (Valid(m)) {
        __try {
            ((StripFn)kDeactivate)(m.strip, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            util::Log("Nagelband: Ausnahme beim Wegräumen");
        }
    }
    m.strip = 0, m.fall = 0;
}

// p: a car-like pose on the road (rot rows = right, up, forward)
Result Lay(const game::Placement& p, uintptr_t edge, int sample) {
    if (!Strip(0) && !Strip(1)) return NOFREE;
    bool free = false;
    for (int i = 0; i < 2; ++i) free |= Strip(i) && !util::ReadOr<uint8_t>(Strip(i) + STRIP_USED, 1);
    Mine* m = nullptr;
    for (Mine& k : g_mine)
        if (!Valid(k)) k.strip = 0, k.fall = 0, m = m ? m : &k;
    if (!free || !m) {  // take back our older one; a roadblock keeps its strip
        Mine* old = nullptr;
        for (Mine& k : g_mine)
            if (k.strip && (!old || k.tick < old->tick)) old = &k;
        if (!old) return NOFREE;
        Remove(*old);
        m = old;
    }
    // The strip's long side is its local x (RoadblockLocation::PlaceSpikestrip 0x4AF090 lines it up nose to tail with police
    // cars that stand across the road), so the pose of a car driving down the road puts it across.
    __try {
        uintptr_t s = ((AcquireFn)kAcquire)(kStrips, 0);
        if (!s) return NOFREE;
        memset(m->spot, 0, sizeof(m->spot));
        *(uintptr_t*)(m->spot + LOC_EDGE) = edge;
        *(int*)(m->spot + LOC_SAMPLE) = sample;
        m->strip = s, m->tick = Tick(), m->heli = false, m->fall = 0;
        memcpy(m->pos, p.pos, sizeof(m->pos));
        util::Write<uintptr_t>(s + STRIP_OWNER, (uintptr_t)m->spot);
        ((PlaceFn)kPlace)(s, 0, p.pos, p.rot);
        return OK;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Nagelband: Ausnahme beim Auslegen");
        return FAILED;
    }
}

uintptr_t BodyOf(uintptr_t strip) {  // virtual base like a car's, as in Spikestrip::Place
    uintptr_t vb = util::Ptr(strip + 4), sub = vb ? strip + 4 + util::ReadOr<int>(vb + 0xC, 0) : 0, vt = sub ? util::Ptr(sub) : 0;
    return vt ? ((GetFn)util::Ptr(vt + 4))(sub, 0) : 0;
}

void PutInAir(const Mine& m, const float p[3]) {
    memcpy((void*)(m.body + game::BODY_POS), p, 12);
    uintptr_t pic = util::Ptr(m.strip + STRIP_PICTURE);
    if (!pic) return;
    ((StripFn)kPictureFromBody)(pic, 0);
    ((StripFn)kPictureToScene)(pic, 0);
}

// Thrown out of the helicopter: the strip already has its place on the road, only its body and picture come down to it in a
// curve like the barrels do.
void StartFall(Mine& m) {
    __try {
        m.body = BodyOf(m.strip);
        float h[3];
        if (!m.body || util::ReadOr<uint8_t>(m.strip + STRIP_ALIGN, 1) || !util::Read(m.body + game::BODY_POS, m.to)) return;
        float dx = 0.0f, dz = 0.0f;
        bool seen = game::HeliPos(h);
        if (seen) dx = h[0] - m.to[0], dz = h[2] - m.to[2];
        if (seen && dx * dx + dz * dz < 190.0f * 190.0f && h[1] > m.to[1] + 4.0f) memcpy(m.from, h, sizeof(h)), m.from[1] -= 1.5f;
        else memcpy(m.from, m.to, sizeof(m.from)), m.from[1] += 16.0f;
        float s = sqrtf(2.0f * (m.from[1] - m.to[1]) / 9.81f);
        m.fall = (int)(60.0f * (s < 1.2f ? 1.2f : s > 2.3f ? 2.3f : s));
        PutInAir(m, m.from);
        util::Write<uintptr_t>(m.strip + STRIP_OWNER, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Nagelband: Ausnahme beim Abwurf");
        m.fall = 0;
    }
}

void Fall(Mine& m) {
    int now = Tick() - m.tick;
    float s = now >= m.fall || now < 0 ? 1.0f : (float)now / m.fall, T = m.fall / 60.0f, t = s * T, p[3];
    for (int i = 0; i < 3; ++i) p[i] = m.from[i] + (m.to[i] - m.from[i]) * s;
    p[1] += 0.5f * 9.81f * t * (T - t);  // the straight line plus gravity = the curve of a throw
    if (s >= 1.0f) {
        memcpy(p, m.to, sizeof(p)), m.fall = 0;
        util::Write<uintptr_t>(m.strip + STRIP_OWNER, (uintptr_t)m.spot);
    }
    __try {
        PutInAir(m, p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Nagelband: Ausnahme beim Fallen");
        util::Write<uintptr_t>(m.strip + STRIP_OWNER, (uintptr_t)m.spot), m.fall = 0;
    }
}

Result LayAhead(uintptr_t car, float dist) {
    float me[3], f[3];
    if (!game::CarPos(car, me) || !game::Forward(car, f)) return NORACE;
    for (int back = 0; back < 2; ++back) {  // the driving path has its own direction: take the side the car is heading for
        game::Placement p;
        uintptr_t edge = 0;
        int sample = -1;
        if (!game::PathSpot(car, back != 0, dist, p, &edge, &sample)) continue;
        if ((p.pos[0] - me[0]) * f[0] + (p.pos[2] - me[2]) * f[2] <= 0.0f) continue;
        return Lay(p, edge, sample);
    }
    return NOROAD;
}

// Fair to the driver: thrown so far ahead that there are about six seconds to see it and steer around it, one at a time, with a
// break in between, never at the start of a pursuit and never at low speed.
constexpr float kLead = 6.0f, kLeast = 4.5f;   // seconds at your speed
constexpr float kNear = 110.0f, kFar = 330.0f;  // metres
constexpr int kFirst = 10 * 60, kBreakStrips = 16 * 60, kBreakBoth = 25 * 60;

bool StripWaits(uintptr_t car) {  // one from the helicopter is still in front of you
    float p[3], f[3];
    if (!game::CarPos(car, p) || !game::Forward(car, f)) return false;
    for (const Mine& m : g_mine)
        if (m.heli && Valid(m) && (m.pos[0] - p[0]) * f[0] + (m.pos[2] - p[2]) * f[2] > -10.0f) return true;
    return false;
}

bool HeliStrip(uintptr_t heli) {
    int now = Tick();
    uintptr_t chase = util::Ptr(heli + HELI_CHASE), target = util::Ptr(chase + game::CH_TARGET), car = util::Ptr(target + game::ENT_CAR);
    if (!chase || !target || !game::IsCar(car)) return false;
    if (g_chaseSeen != chase) g_chaseSeen = chase, g_nextDrop = now + kFirst;
    if (now < g_nextDrop) return false;
    float v = fabsf(game::SpeedMps(car)), far_ = v * kLead;
    if (v < 20.0f || StripWaits(car)) return false;
    far_ = far_ < kNear ? kNear : far_ > kFar ? kFar : far_;
    if (far_ < v * kLeast) return false;  // faster than 260 km/h: no fair distance left
    Result r = LayAhead(car, far_);
    g_nextDrop = now + (r != OK ? 60 : g_use == HELI_STRIPS ? kBreakStrips : kBreakBoth);
    if (r == OK) {
        Mine* m = nullptr;
        for (Mine& k : g_mine)
            if (Valid(k) && k.tick == now && !k.heli) m = &k;
        if (m) m->heli = true, StartFall(*m);
        if (car == game::PlayerCar()) g_news = true;
        util::Log("Hubschrauber: Nagelband %.0f m voraus bei %.0f km/h, fällt %.1f s", far_, v * 3.6f, m ? m->fall / 60.0f : 0.0f);
    }
    return r == OK;
}

unsigned __fastcall DropHook(uintptr_t heli, int) {
    if (g_use == HELI_NOTHING) return 0;
    if (g_use != HELI_BARRELS && HeliStrip(heli)) return 0;
    return g_use == HELI_STRIPS ? 0 : ((DropFn)kDrop)(heli, 0);
}
}  // namespace

bool Install() {
    if (g_tried || !game::Ok()) return g_installed;
    g_tried = true;
    uint8_t cur[5] = {};
    if (util::Read(kDropCall, cur) && cur[0] == 0xE8 && *(int32_t*)(cur + 1) == (int32_t)(kDrop - (kDropCall + 5))) {
        int32_t rel = (int32_t)((uintptr_t)&DropHook - (kDropCall + 5));
        g_installed = game::WriteCode(kDropCall + 1, &rel, 4);
    }
    util::Log("Nagelbänder: Abwurf des Hubschraubers %s", g_installed ? "aktiv" : "NICHT umgeleitet (unerwartete Bytes)");
    return g_installed;
}

Result Ahead(uintptr_t car) {
    if (!car) return NORACE;
    float d = fabsf(game::SpeedMps(car)) * 3.0f;
    Result r = LayAhead(car, d < 50.0f ? 50.0f : d > 180.0f ? 180.0f : d);
    if (r == OK) replay::Note(replay::CH_TYRES);
    return r;
}

Result Behind(uintptr_t car) {
    game::Placement p;
    float f[3];
    uintptr_t e = car ? util::Ptr(car + game::CAR_RACER) : 0;
    if (!e || !game::GetPlacement(car, p) || !game::Forward(car, f)) return NORACE;
    for (int i = 0; i < 3; ++i) p.pos[i] -= f[i] * 7.0f;
    uintptr_t edge = 0;
    int sample = -1;
    __try {
        uintptr_t vt = util::Ptr(e);
        edge = ((GetFn)util::Ptr(vt + 4))(e, 0), sample = (int)((GetFn)util::Ptr(vt + 8))(e, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FAILED;
    }
    if (!edge || sample < 0) return NOROAD;
    Result r = Lay(p, edge, sample);
    if (r == OK) replay::Note(replay::CH_TYRES);
    return r;
}

bool TakeNews() {
    bool n = g_news;
    g_news = false;
    return n;
}

int Laid() { return (int)Valid(g_mine[0]) + (int)Valid(g_mine[1]); }

int Free() {
    if (!game::PlayerCar() || (!Strip(0) && !Strip(1))) return -1;
    int n = 0;
    for (int i = 0; i < 2; ++i) n += Strip(i) && !util::ReadOr<uint8_t>(Strip(i) + STRIP_USED, 1);
    return n;
}

void Clear() {
    for (Mine& m : g_mine) Remove(m);
}

void OnPostTick() {
    uintptr_t me = game::PlayerCar();
    if (!me) {
        g_mine[0].strip = g_mine[1].strip = 0, g_nextDrop = 0, g_chaseSeen = 0, g_news = false;
        return;
    }
    if (!replay::Playing()) g_use = heliDrops;
    static int last = 0;
    int now = Tick();
    if (now < last) g_nextDrop = 0, g_chaseSeen = 0;
    last = now;
    if (g_chaseSeen && util::ReadOr<int>(g_chaseSeen + game::CH_PHASE, 0) == 0) g_chaseSeen = 0;  // the next pursuit begins with a break again
    float mp[3], f[3];
    if (!game::CarPos(me, mp) || !game::Forward(me, f)) return;
    for (Mine& m : g_mine) {
        if (!m.strip) continue;
        if (!Valid(m)) {  // the race was restarted
            m.strip = 0, m.fall = 0;
            continue;
        }
        float dx = m.pos[0] - mp[0], dz = m.pos[2] - mp[2], d2 = dx * dx + dz * dz;
        if (now - m.tick > 90 * 60 || d2 > 400.0f * 400.0f) {  // make room for roadblocks and the next drop
            Remove(m);
            continue;
        }
        if (m.fall) {
            Fall(m);
            continue;
        }
        // The game tests opponents on every strip and you during a pursuit. Cops never, so that is done here.
        for (int i = 0; i < game::kMaxCars; ++i) {
            uintptr_t car = game::CarAt(i), e = car ? util::Ptr(car + game::CAR_RACER) : 0;
            float p[3];
            bool player = car == me;
            if (!e || (!player && !game::CarIsCop(i)) || (player && (noHarm || game::PlayerChase() >= 0)) || !game::CarPos(car, p)) continue;
            if ((p[0] - m.pos[0]) * (p[0] - m.pos[0]) + (p[2] - m.pos[2]) * (p[2] - m.pos[2]) > 225.0f) continue;
            unsigned hit = 0;
            __try {
                hit = ((ContactFn)kContacts)(m.strip, 0, e);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                hit = 0;
            }
            if (hit) game::PunctureTyres(car, hit & 15, false);
        }
    }
}

}  // namespace spikes
