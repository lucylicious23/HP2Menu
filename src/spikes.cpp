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
constexpr int STRIP_OWNER = 0x11C;  // RoadblockLocation*: the strip works only with one, and reads just two values from it
constexpr int LOC_EDGE = 0x34, LOC_SAMPLE = 0x38;  // where on the driving path it lies (the AI looks there for obstacles)
constexpr int HELI_CHASE = 0x198;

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
    alignas(16) uint8_t spot[0x40] = {};  // stands in for the roadblock location
};
Mine g_mine[2];
bool g_installed = false, g_tried = false;
int g_use = HELI_BARRELS;  // the setting of the recorded race while a replay runs
int g_nextDrop = 0;

int Tick() { return util::ReadOr<int>(game::kSimTick, 0); }
uintptr_t Strip(int i) { return util::Ptr(kStrips + i * 4); }
bool Valid(const Mine& m) { return m.strip && util::Ptr(m.strip + STRIP_OWNER) == (uintptr_t)m.spot && util::ReadOr<uint8_t>(m.strip + STRIP_USED, 0); }

void Remove(Mine& m) {
    if (Valid(m)) {
        __try {
            ((StripFn)kDeactivate)(m.strip, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            util::Log("Nagelband: Ausnahme beim Wegräumen");
        }
    }
    m.strip = 0;
}

// p: a car-like pose on the road (rot rows = right, up, forward)
Result Lay(const game::Placement& p, uintptr_t edge, int sample) {
    if (!Strip(0) && !Strip(1)) return NOFREE;
    bool free = false;
    for (int i = 0; i < 2; ++i) free |= Strip(i) && !util::ReadOr<uint8_t>(Strip(i) + STRIP_USED, 1);
    Mine* m = nullptr;
    for (Mine& k : g_mine)
        if (!Valid(k)) k.strip = 0, m = m ? m : &k;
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
        m->strip = s, m->tick = Tick();
        memcpy(m->pos, p.pos, sizeof(m->pos));
        util::Write<uintptr_t>(s + STRIP_OWNER, (uintptr_t)m->spot);
        ((PlaceFn)kPlace)(s, 0, p.pos, p.rot);
        return OK;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Nagelband: Ausnahme beim Auslegen");
        return FAILED;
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

bool HeliStrip(uintptr_t heli) {
    int now = Tick();
    if (now < g_nextDrop) return false;
    uintptr_t chase = util::Ptr(heli + HELI_CHASE), target = util::Ptr(chase + game::CH_TARGET), car = util::Ptr(target + game::ENT_CAR);
    if (!chase || !target || !game::IsCar(car)) return false;
    float v = fabsf(game::SpeedMps(car));
    if (v < 14.0f) return false;
    float d = v * 2.5f;
    Result r = LayAhead(car, d < 45.0f ? 45.0f : d > 140.0f ? 140.0f : d);
    g_nextDrop = now + (r != OK ? 45 : g_use == HELI_STRIPS ? 9 * 60 : 14 * 60);
    util::Log("Hubschrauber: Nagelband %.0f m voraus -> %d", d, (int)r);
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
        g_mine[0].strip = g_mine[1].strip = 0, g_nextDrop = 0;
        return;
    }
    if (!replay::Playing()) g_use = heliDrops;
    static int last = 0;
    int now = Tick();
    if (now < last) g_nextDrop = 0;
    last = now;
    float mp[3], f[3];
    if (!game::CarPos(me, mp) || !game::Forward(me, f)) return;
    for (Mine& m : g_mine) {
        if (!m.strip) continue;
        if (!Valid(m)) {  // the race was restarted
            m.strip = 0;
            continue;
        }
        float dx = m.pos[0] - mp[0], dz = m.pos[2] - mp[2], d2 = dx * dx + dz * dz;
        if (now - m.tick > 90 * 60 || d2 > 400.0f * 400.0f) {  // make room for roadblocks and the next drop
            Remove(m);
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
