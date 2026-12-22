#include "game.h"
#include "replay.h"
#include <cmath>
#include <cstring>

namespace game {

static bool g_ok = false;

bool CheckExe(void* image) {
    auto base = image ? (uint8_t*)image : (uint8_t*)GetModuleHandleA(nullptr);
    auto dos = (IMAGE_DOS_HEADER*)base;
    auto nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    g_ok = nt->FileHeader.TimeDateStamp == kExeTimeStamp && nt->OptionalHeader.SizeOfImage == kExeImageSize &&
           nt->OptionalHeader.ImageBase == 0x400000;
    util::Log("exe check: stamp=%08X size=%X -> %s", nt->FileHeader.TimeDateStamp,
              nt->OptionalHeader.SizeOfImage, g_ok ? "OK (bekannter Build)" : "UNBEKANNT - Spielfunktionen aus");
    return g_ok;
}

bool Ok() { return g_ok; }

uintptr_t GameObj() { return g_ok ? util::Ptr(kGame) : 0; }

uintptr_t Sub(int offset) {
    uintptr_t g = GameObj();
    return g ? util::Ptr(g + offset) : 0;
}

uintptr_t CarManager() { return Sub(GAME_CARMANAGER); }

int CarCount() {
    uintptr_t cm = CarManager();
    int n = cm ? util::ReadOr<int>(cm + CM_COUNT, 0) : 0;
    return (n < 0 || n > kMaxCars) ? 0 : n;
}

bool IsCar(uintptr_t car) {
    return car && util::ReadOr<uintptr_t>(car, 0) == kCarVtable;
}

uintptr_t CarAt(int i) {
    uintptr_t cm = CarManager();
    if (!cm || i < 0 || i >= kMaxCars) return 0;
    uintptr_t car = util::Ptr(cm + CM_CARS + i * 4);
    return IsCar(car) ? car : 0;
}

int PlayerIndex() {
    uintptr_t gr = Sub(GAME_GAMERULES);
    if (!gr) return -1;
    int n = util::ReadOr<int>(gr + GR_SLOTCOUNT, 0);
    if (n <= 0 || n > kMaxCars) return -1;
    for (int i = 0; i < n; ++i) {
        uintptr_t slot = gr + GR_SLOTS + i * GR_SLOTSTRIDE;
        if (util::ReadOr<int>(slot + 0x00, 0) != 0 && util::ReadOr<int>(slot + 0x04, 0) == 0) return i;
    }
    return -1;
}

uintptr_t PlayerCar() {
    int i = PlayerIndex();
    uintptr_t car = CarAt(i >= 0 ? i : 0);
    return (car && Body(car)) ? car : 0;
}

uintptr_t Body(uintptr_t car) { return car ? util::Ptr(car + CAR_BODY) : 0; }

float SpeedMps(uintptr_t car) {
    uintptr_t b = Body(car);
    float v[3];
    if (!b || !util::Read(b + BODY_VEL, v)) return 0.0f;
    float s = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return std::isfinite(s) ? s : 0.0f;
}

float ForwardMps(uintptr_t car) { return car ? util::ReadOr<float>(car + CAR_LOCALVEL + 8, 0.0f) : 0.0f; }

int Gear(uintptr_t car) { return car ? util::ReadOr<uint8_t>(car + CAR_GEAR, 1) : 1; }

float Rpm(uintptr_t car) {
    float w = car ? util::ReadOr<float>(car + CAR_ENGINE_W, 0.0f) : 0.0f;
    return std::isfinite(w) ? w * 9.549297f : 0.0f;  // rad/s -> U/min
}

Chase GetChase(int i) {
    Chase c = {};
    if (!g_ok || i < 0 || i > 1) return c;
    c.addr = kChase0 + i * kChaseStride;
    c.phase = util::ReadOr<int>(c.addr + CH_PHASE, 0);
    c.level = util::ReadOr<int>(c.addr + CH_LEVEL, 0);
    c.total = util::ReadOr<int>(c.addr + CH_TOTAL, 0);
    c.remain = util::ReadOr<int>(c.addr + CH_REMAIN, 0);
    c.hold = util::ReadOr<int>(c.addr + CH_HOLD, 0);
    c.result = util::ReadOr<int>(c.addr + CH_RESULT, 0);
    c.target = util::ReadOr<uintptr_t>(c.addr + CH_TARGET, 0);
    return c;
}

bool AnyChaseActive() {
    for (int i = 0; i < 2; ++i) {
        int p = GetChase(i).phase;
        if (p == 1 || p == 2) return true;
    }
    return false;
}

bool GetArg(int id) { return g_ok && util::ReadOr<int>(kArgBase + id * 4, 0) != 0; }
void SetArg(int id, bool on) { if (g_ok) util::Write<int>(kArgBase + id * 4, on ? 1 : 0); }

uintptr_t AISystem() { return Sub(GAME_AISYSTEM); }

bool WriteCode(uintptr_t addr, const void* data, size_t n) {
    DWORD old;
    if (!VirtualProtect((void*)addr, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy((void*)addr, data, n);
    VirtualProtect((void*)addr, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, n);
    return true;
}

void CarSetSpeed(uintptr_t car, float mps) {
    if (!IsCar(car) || !Body(car)) return;
    replay::Note(replay::CH_BOOST);
    // __thiscall emulated with __fastcall: ecx = this, edx = unused, float on the stack
    typedef void(__fastcall * SetSpeedFn)(uintptr_t self, int unused, float mps);
    __try {
        ((SetSpeedFn)kCarSetSpeed)(car, 0, mps);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Car::SetSpeed(%08X, %.1f) hat eine Ausnahme ausgeloest", (unsigned)car, mps);
    }
}

// ---- calls into the game. __thiscall is emulated with __fastcall (ecx = this, edx unused).
bool CarReset(uintptr_t car, float mps) {
    if (!IsCar(car) || !Body(car) || !util::Ptr(car + CAR_RACER)) return false;
    CarSetSpeed(car, 0.0f);  // the game refuses a reset above 60 mph during a pursuit
    replay::Note(replay::CH_RESET);
    typedef int(__fastcall * ResetFn)(uintptr_t self, int unused, float mps);
    int ok = 0;
    __try {
        ok = ((ResetFn)kCarReset)(car, 0, mps);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Car::Reset hat eine Ausnahme ausgeloest");
    }
    return ok != 0;
}

void CarResetDynamics(uintptr_t car) {
    if (!IsCar(car) || !Body(car)) return;
    replay::Note(replay::CH_STOP);
    typedef void(__cdecl * Fn)(uintptr_t);
    __try { ((Fn)kCarResetDynamics)(car); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("ResetDynamics: Ausnahme"); }
}

void BodySync(uintptr_t body, int flags) {
    if (!body) return;
    typedef void(__cdecl * Fn)(uintptr_t, int);
    __try { ((Fn)kBodySync)(body, flags); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("BodySync: Ausnahme"); }
}

static uintptr_t Model(uintptr_t car) {
    uintptr_t m = IsCar(car) ? util::Ptr(car + CAR_MODEL) : 0;
    if (!m || !util::ReadOr<uint8_t>(m + MODEL_DAMAGE_ON, 0)) return 0;
    return util::Ptr(m + MODEL_ZONES) ? m : 0;
}

float DamagePercent(uintptr_t car) {
    uintptr_t m = Model(car);
    if (!m) return -1.0f;
    uintptr_t z = util::Ptr(m + MODEL_ZONES);
    float cur = 0, mx = 0;
    for (int i = 0; i < kZones; ++i) {
        cur += util::ReadOr<float>(z + i * ZONE_STRIDE + ZONE_CUR, 0.0f);
        mx += util::ReadOr<float>(z + i * ZONE_STRIDE + ZONE_MAX, 0.0f);
    }
    return mx > 0 ? 100.0f * cur / mx : -1.0f;
}

float ZoneDamagePercent(uintptr_t car, int zone) {
    uintptr_t m = Model(car);
    if (!m || zone < 0 || zone >= kZones) return -1.0f;
    uintptr_t z = util::Ptr(m + MODEL_ZONES) + zone * ZONE_STRIDE;
    float cur = util::ReadOr<float>(z + ZONE_CUR, 0.0f), mx = util::ReadOr<float>(z + ZONE_MAX, 0.0f);
    if (!(mx > 0.0f) || !std::isfinite(cur)) return -1.0f;
    float p = 100.0f * cur / mx;
    return p < 0.0f ? 0.0f : p > 100.0f ? 100.0f : p;
}

bool SetDamage(uintptr_t car, float pct) { return SetZoneDamage(car, -1, pct); }

static void WriteHarm(uintptr_t car, float v) {
    for (int i = 0; i < 5; ++i) util::Write<float>(car + CAR_HARM + i * 4, v);
}

bool ClearHarm(uintptr_t car) {
    if (!g_ok || !IsCar(car) || !(util::ReadOr<float>(car + CAR_HARM, 0.0f) > 0.0f)) return false;
    WriteHarm(car, 0.0f);
    return true;
}

static bool ModelDamage(uintptr_t m, int zone, float pct) {
    typedef void(__fastcall * Fn)(uintptr_t self, int unused, int zone, float pct);
    __try {
        ((Fn)kModelSetDamage)(m, 0, zone, pct);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("SetDamage: Ausnahme");
        return false;
    }
}

void SetWreckLook(uintptr_t car, bool on) {
    if (!g_ok || !IsCar(car)) return;
    WriteHarm(car, on ? 1.0f : 0.0f);
    if (uintptr_t m = Model(car)) ModelDamage(m, -1, on ? 100.0f : 0.0f);
}

bool SetZoneDamage(uintptr_t car, int zone, float pct) {
    if (zone < 0 && g_ok && IsCar(car)) WriteHarm(car, pct <= 0.0f ? 0.0f : pct >= 100.0f ? 1.0f : pct * 0.01f);
    uintptr_t m = Model(car);
    if (!m) return false;
    replay::Note(replay::CH_DAMAGE);
    return ModelDamage(m, zone, pct);
}

bool GetPlacement(uintptr_t car, Placement& p) {
    uintptr_t b = Body(car);
    return b && util::Read(b + BODY_POS, p.pos) && util::Read(b + BODY_ROT, p.rot);
}

bool SetPlacement(uintptr_t car, const Placement& p, float lift) {
    uintptr_t b = Body(car);
    if (!b) return false;
    float t[9] = {p.rot[0], p.rot[3], p.rot[6], p.rot[1], p.rot[4], p.rot[7], p.rot[2], p.rot[5], p.rot[8]};
    float pos[3] = {p.pos[0], p.pos[1] + lift, p.pos[2]};
    if (!util::Write(b + BODY_POS, pos) || !util::Write(b + BODY_ROT, p.rot) || !util::Write(b + BODY_ROT_T, t)) return false;
    BodySync(b, 0x10);      // same as the start-grid placement: keep rotation, refresh derived state
    CarResetDynamics(car);  // no velocity / spin carried over
    replay::Note(replay::CH_TELEPORT);
    return true;
}

float GetGravity() { return g_ok ? util::ReadOr<float>(kGravity, 9.81f) : 9.81f; }

void SetGravity(float g) {
    if (!g_ok || g < 0.05f) return;
    replay::Note(replay::CH_GRAVITY);
    util::Write<float>(kGravity, g);
    util::Write<float>(kInvGravity, 1.0f / g);
}

// ---- other cars ----
uintptr_t Slot(int i) {
    uintptr_t gr = Sub(GAME_GAMERULES);
    if (!gr || i < 0 || i >= kMaxCars) return 0;
    return gr + GR_SLOTS + i * GR_SLOTSTRIDE;
}

int CarModel(int i) {
    uintptr_t s = Slot(i);
    int m = s ? util::ReadOr<int>(s + SLOT_MODEL, -1) : -1;
    return (m >= 0 && m < 64) ? m : -1;
}

bool CarIsCop(int i) {
    uintptr_t s = Slot(i);
    return s && util::ReadOr<int>(s + SLOT_COP, 0) != 0;
}

// ---- cut content ----
namespace {
struct CutCar { unsigned bit; int id; const char* folder; const char* orig; const char* name; };
const CutCar kCut[] = {
    {CUT_SCHOOLBUS, 30, "tschlbus", "tbus", "School bus (cut)"},
    {CUT_FIRETRUCK, 31, "tfiretrk", "tdevtrk", "Fire truck (cut)"},
    {CUT_AMBULANCE, 32, "tamblnce", "tminivan", "Ambulance (cut)"},
};
const char* g_cutFolder[64] = {};
const char* g_cutName[64] = {};
unsigned g_cutMask = 0;
constexpr uintptr_t kCatalogFolderAt = 0x42F320;  // VehicleInfoManager::LoadCatalog: mov ecx,[ebx]; imul ecx,ecx,4CCh
uintptr_t g_catalogRet = 0x42F328;                // [ebx] = model id, [ebp-0C0h] = folder from cars.ini (80 bytes)

void __cdecl CutFolderFix(int id, char* folder) {
    if (id >= 0 && id < 64 && g_cutFolder[id]) strcpy_s(folder, 0x50, g_cutFolder[id]);
}

__declspec(naked) void CatalogFolderHook() {
    __asm {
        pushad
        lea eax, [ebp - 0xC0]
        push eax
        push dword ptr [ebx]
        call CutFolderFix
        add esp, 8
        popad
        mov ecx, dword ptr [ebx]
        imul ecx, ecx, 0x4CC
        jmp dword ptr [g_catalogRet]
    }
}
}  // namespace

bool InstallCutContent(unsigned mask) {
    if (!mask) return true;
    static const uint8_t kOrig[8] = {0x8B, 0x0B, 0x69, 0xC9, 0xCC, 0x04, 0x00, 0x00};
    if (memcmp((const void*)kCatalogFolderAt, kOrig, sizeof(kOrig)) != 0) {
        util::Log("Cut-Content: Katalog-Code unbekannt, nichts verändert");
        return false;
    }
    for (const CutCar& c : kCut) {
        if (!(mask & c.bit)) continue;
        uintptr_t e = kCarIdTable + c.id * 12;
        const char* f = (const char*)util::Ptr(e + 8);
        if (util::ReadOr<int>(e, -1) != c.id || !f || strcmp(f, c.orig) != 0) {
            util::Log("Cut-Content: Tabelleneintrag %d passt nicht, %s übersprungen", c.id, c.folder);
            continue;
        }
        const char* repl = c.folder;
        if (!WriteCode(e + 8, &repl, 4)) continue;
        g_cutFolder[c.id] = c.folder;
        g_cutName[c.id] = c.name;
        g_cutMask |= c.bit;
        util::Log("Cut-Content: Modell %d %s -> %s", c.id, c.orig, c.folder);
    }
    if (!g_cutMask) return false;
    uint8_t jmp[8] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
    *(int32_t*)(jmp + 1) = (int32_t)((uintptr_t)&CatalogFolderHook - (kCatalogFolderAt + 5));
    return WriteCode(kCatalogFolderAt, jmp, sizeof(jmp));
}

unsigned CutContentMask() { return g_cutMask; }

bool CutContentLoaded(unsigned bit) {
    uintptr_t v = g_ok ? Sub(GAME_VEHICLEMANAGER) : 0;
    for (const CutCar& c : kCut) {
        if (c.bit != bit || !(g_cutMask & bit) || !v) continue;
        char name[12] = {};
        return util::Read(v + 8 + c.id * 0x4CC + 4, name) && strncmp(name, c.folder, 11) == 0;
    }
    return false;
}

const char* ModelName(int id) {
    static const char* const kNames[] = {
        "Porsche 911 Turbo", "Ferrari 550 Barchetta", "Porsche Carrera GT", "Mercedes CL55 AMG",
        "Mercedes CLK GTR", "Ford Mustang Cobra R", "Corvette Z06", "Ford Crown Victoria",
        "Lamborghini Diablo VT 6.0", "Lotus Elise", "McLaren F1", "McLaren F1 LM",
        "Ferrari F50", "HSV Coupé GTS", "BMW M5", "Ferrari 360 Spider",
        "Lamborghini Murciélago", "Opel Speedster", "Ford Falcon TS50", "Aston Martin Vanquish",
        "Dodge Viper GTS", "Vauxhall VX220", "Jaguar XKR", "BMW Z8",
        "Roadster", "Coupé", "Hatchback", "Hatchback 2", "Sedan", "Sedan 2", "Bus",
        "Delivery truck", "Minivan", "Panel van", "Pickup", "SUV", "Taxi", "Taxi 2",
    };
    if (id >= 0 && id < 64 && g_cutName[id]) return g_cutName[id];
    return (id >= 0 && id < (int)(sizeof(kNames) / sizeof(kNames[0]))) ? kNames[id] : nullptr;
}

const char* ModelFolder(int id) {
    if (!g_ok) return nullptr;
    for (int k = 0; k < 64; ++k) {
        uintptr_t e = kCarIdTable + k * 12;
        int eid = util::ReadOr<int>(e, -1);
        if (eid == -1) break;
        if (eid == id) return (const char*)util::Ptr(e + 8);  // points into .rdata
    }
    return nullptr;
}

int ModelCount() {
    int n = 0;
    while (g_ok && n < 64 && util::ReadOr<int>(kCarIdTable + n * 12, -1) != -1) ++n;
    return n;
}

bool CarPos(uintptr_t car, float out[3]) {
    uintptr_t b = Body(car);
    return b && util::Read(b + BODY_POS, *(float(*)[3])out);
}

bool AddVelocity(uintptr_t car, float dx, float dy, float dz) {
    uintptr_t b = Body(car);
    float v[3];
    if (!b || !util::Read(b + BODY_VEL, v)) return false;
    replay::Note(replay::CH_BOOST);
    v[0] += dx; v[1] += dy; v[2] += dz;
    return util::Write(b + BODY_VEL, v);
}

// Car::SetSpeed writes (0, 0, speed) into car+0xC58 and lets EAGL turn it into the world velocity,
// so local +Z is forward. Whether EAGL treats the 3x3 at body+0x2B4 as rows or columns is learned
// here: for every car moving faster than 5 m/s both variants are compared with the real velocity.
static int g_axisMode = -1, g_votes[2] = {0, 0};

static void Mul(const float r[9], const float l[3], int mode, float out[3]) {
    for (int k = 0; k < 3; ++k)
        out[k] = mode == 0 ? l[0] * r[k] + l[1] * r[3 + k] + l[2] * r[6 + k]   // rows are the axes
                           : r[3 * k] * l[0] + r[3 * k + 1] * l[1] + r[3 * k + 2] * l[2];
}

void CalibrateAxes() {
    if (g_axisMode >= 0) return;
    for (int i = 0; i < kMaxCars; ++i) {
        uintptr_t car = CarAt(i), b = Body(car);
        float l[3], w[3], r[9];
        if (!b || !util::Read(car + CAR_LOCALVEL, l) || !util::Read(b + BODY_VEL, w) || !util::Read(b + BODY_ROT, r)) continue;
        float ln = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        if (ln < 5.0f) continue;
        float err[2];
        for (int m = 0; m < 2; ++m) {
            float o[3];
            Mul(r, l, m, o);
            err[m] = std::sqrt((o[0] - w[0]) * (o[0] - w[0]) + (o[1] - w[1]) * (o[1] - w[1]) + (o[2] - w[2]) * (o[2] - w[2]));
        }
        int best = err[0] < err[1] ? 0 : 1;
        if (err[best] < 0.15f * ln && err[1 - best] > 0.4f * ln) ++g_votes[best];
    }
    for (int m = 0; m < 2; ++m)
        if (g_votes[m] >= 30 && g_votes[m] > 3 * g_votes[1 - m]) {
            g_axisMode = m;
            util::Log("Rotationsmatrix-Layout erkannt: %s (Stimmen %d:%d)", m == 0 ? "Zeilen" : "Spalten", g_votes[0], g_votes[1]);
        }
}

int AxisMode() { return g_axisMode; }

void AxesToRot(const float R[3], const float U[3], const float F[3], float r[9]) {
    const float* ax[3] = {R, U, F};
    for (int a = 0; a < 3; ++a)
        for (int k = 0; k < 3; ++k) {
            if (g_axisMode == 1) r[3 * k + a] = ax[a][k];  // columns are the axes
            else r[3 * a + k] = ax[a][k];                  // rows are the axes
        }
}

void YawToRot(float yaw, float r[9]) {
    const float F[3] = {sinf(yaw), 0.0f, cosf(yaw)}, U[3] = {0.0f, 1.0f, 0.0f}, R[3] = {cosf(yaw), 0.0f, -sinf(yaw)};
    AxesToRot(R, U, F, r);
}

bool SetCarPose(uintptr_t car, const float pos[3], const float R[3], const float U[3], const float F[3], bool stopMotion) {
    uintptr_t b = Body(car);
    if (!b) return false;
    replay::Note(replay::CH_STUNT);
    float r[9];
    AxesToRot(R, U, F, r);
    float t[9] = {r[0], r[3], r[6], r[1], r[4], r[7], r[2], r[5], r[8]};
    if (!util::Write(b + BODY_POS, *(const float(*)[3])pos) || !util::Write(b + BODY_ROT, r) || !util::Write(b + BODY_ROT_T, t)) return false;
    BodySync(b, 0x10);
    if (stopMotion) CarResetDynamics(car);
    return true;
}

bool GetAngularVelocity(uintptr_t car, float w[3]) {
    uintptr_t b = Body(car);
    float v[3];
    if (!b || !util::Read(b + BODY_ANGVEL, v)) return false;
    w[0] = v[0], w[1] = v[1], w[2] = v[2];
    return true;
}

bool SetAngularVelocity(uintptr_t car, const float w[3]) {
    uintptr_t b = Body(car);
    if (b) replay::Note(replay::CH_STUNT);
    float v[3] = {w[0], w[1], w[2]};
    return b && util::Write(b + BODY_ANGVEL, v);
}

unsigned FlatTyres(uintptr_t car) { return IsCar(car) ? util::ReadOr<uint8_t>(car + CAR_FLATTIRES, 0) & 0x0F : 0; }

int PunctureTyres(uintptr_t car, unsigned mask, bool note) {
    if (!g_ok || !IsCar(car)) return 0;
    if (note) replay::Note(replay::CH_TYRES);
    unsigned before = FlatTyres(car);
    typedef void(__fastcall * PunctureFn)(uintptr_t mask, int unused, int wheel);
    __try {
        for (int w = 0; w < 4; ++w)
            if (mask & (1u << w) && !(before & (1u << w))) ((PunctureFn)kTyrePuncture)(car + CAR_FLATTIRES, 0, w);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Reifen platzen: Ausnahme");
        return 0;
    }
    unsigned now = FlatTyres(car), fresh = now & ~before;
    int n = 0;
    for (int w = 0; w < 4; ++w) n += (fresh >> w) & 1;
    uintptr_t b = Body(car);
    float lv[3], p[3];
    if (n && b && util::Read(car + CAR_LOCALVEL, lv) && util::Read(b + BODY_POS, p)) {
        typedef void(__cdecl * SoundFn)(int, int, int, int, int, int, float, float, float, float, float, float);
        __try { ((SoundFn)kPlaySound3D)(0xA04, 0, 4, 0x19, 0x7F, 0x7F, lv[0], lv[1], lv[2], p[0], p[1], p[2]); }
        __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("Reifen-Sound: Ausnahme"); }
    }
    return n;
}

bool RepairTyres(uintptr_t car, bool note) {
    if (!g_ok || !IsCar(car)) return false;
    if (note) replay::Note(replay::CH_TYRES);
    typedef void(__fastcall * ClearFn)(uintptr_t mask);
    __try { ((ClearFn)kTyreRepair)(car + CAR_FLATTIRES); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}

bool Forward(uintptr_t car, float out[3]) {
    uintptr_t b = Body(car);
    float r[9];
    if (!b || !util::Read(b + BODY_ROT, r)) return false;
    const float z[3] = {0, 0, 1};
    Mul(r, z, g_axisMode == 1 ? 1 : 0, out);  // EAGL is row-vector based, so rows until learned otherwise
    float n = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (n < 0.5f) return false;
    out[0] /= n; out[1] /= n; out[2] /= n;
    return true;
}

int ViewCar() {
    uintptr_t gr = Sub(GAME_GAMERULES);
    return gr ? util::ReadOr<int>(gr + GR_VIEWCAR, -1) : -1;
}

bool SetViewCar(int index) {
    uintptr_t gr = Sub(GAME_GAMERULES);
    if (!gr || index < 0 || index >= kMaxCars || !CarAt(index)) return false;
    return util::Write<int>(gr + GR_VIEWCAR, index);
}

bool CameraFollow(uintptr_t car) {
    uintptr_t dir = g_ok ? util::Ptr(kCamDirectors) : 0;
    if (!dir || !IsCar(car) || !Body(car)) return false;
    typedef void(__fastcall * Fn)(uintptr_t self, int unused, uintptr_t car);
    __try {
        ((Fn)kCamSetTarget)(dir, 0, car);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("CameraFollow: Ausnahme");
        return false;
    }
}

// ---- free camera ----
namespace {
struct FreeCamState {
    bool on = false, hooked = false, saved = false;
    float eye[3] = {}, target[3] = {}, up[3] = {0.0f, 1.0f, 0.0f}, fov = 60.0f, nearClip = 0.0f;
    uintptr_t savedCam = 0;
    uint8_t backup[CAM_BLOCK] = {};
    // car anchor (eye/target/up are then car-local)
    uintptr_t car = 0;
    int frameMode = CAMFRAME_RIGID;
    float smooth = 0.0f;
    bool smValid = false;
    float smF[3] = {0, 0, 1}, smU[3] = {0, 1, 0};
    LARGE_INTEGER smLast = {};
    float lastEye[3] = {}, lastTarget[3] = {}, lastUp[3] = {0, 1, 0};  // world values of the previous frame
    float floorY = -1e30f;                                             // anchored: lowest eye height (ground + margin)
    uintptr_t lookCar = 0;                                             // world camera: target follows this car
    float lookLift = 0.6f, lookFrame = 10.0f;
    int lookZoom = 0;
    bool haveLast = false;
    FreeCamDirector director = nullptr;                                // world camera: computed per frame
    uintptr_t dirCar = 0;
} g_fc;

inline void Cross(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}
inline bool Normalize(float v[3]) {
    float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (n < 1e-5f) return false;
    v[0] /= n; v[1] /= n; v[2] /= n;
    return true;
}

// world axes of the body; SEH-free, the caller guards
bool RawCarFrame(uintptr_t car, int mode, float pos[3], float R[3], float U[3], float F[3]) {
    uintptr_t b = car ? *(uintptr_t*)(car + CAR_BODY) : 0;
    if (!b) return false;
    const float* p = (const float*)(b + BODY_POS);
    const float* r = (const float*)(b + BODY_ROT);
    for (int i = 0; i < 3; ++i) pos[i] = p[i];
    if (!(pos[0] == pos[0]) || std::fabs(pos[0]) > 1e6f || std::fabs(pos[2]) > 1e6f) return false;
    const float z[3] = {0, 0, 1}, y[3] = {0, 1, 0};
    int m = g_axisMode == 1 ? 1 : 0;
    Mul(r, z, m, F);
    Mul(r, y, m, U);
    if (mode == CAMFRAME_LEVEL) {
        F[1] = 0.0f;
        U[0] = 0.0f, U[1] = 1.0f, U[2] = 0.0f;
    }
    if (!Normalize(F) || !Normalize(U)) return false;
    Cross(U, F, R);
    if (!Normalize(R)) return false;
    Cross(F, R, U);  // re-orthogonalise
    return true;
}

// anchored camera -> world (with rotation smoothing); false if the car is gone
bool AnchorToWorld(float e[3], float t[3], float u[3]) {
    float pos[3], R[3], U[3], F[3];
    if (!RawCarFrame(g_fc.car, g_fc.frameMode, pos, R, U, F)) return false;
    LARGE_INTEGER now, fq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&fq);
    if (g_fc.smooth > 0.001f && g_fc.smValid) {
        float dt = (float)((double)(now.QuadPart - g_fc.smLast.QuadPart) / (double)fq.QuadPart);
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.25f) dt = 0.25f;
        float a = 1.0f - std::exp(-dt / g_fc.smooth);
        for (int i = 0; i < 3; ++i) {
            g_fc.smF[i] += (F[i] - g_fc.smF[i]) * a;
            g_fc.smU[i] += (U[i] - g_fc.smU[i]) * a;
        }
        if (Normalize(g_fc.smF) && Normalize(g_fc.smU)) {
            for (int i = 0; i < 3; ++i) F[i] = g_fc.smF[i], U[i] = g_fc.smU[i];
            Cross(U, F, R);
            Normalize(R);
            Cross(F, R, U);
        }
    } else {
        for (int i = 0; i < 3; ++i) g_fc.smF[i] = F[i], g_fc.smU[i] = U[i];
        g_fc.smValid = true;
    }
    g_fc.smLast = now;
    for (int i = 0; i < 3; ++i) {
        e[i] = pos[i] + R[i] * g_fc.eye[0] + U[i] * g_fc.eye[1] + F[i] * g_fc.eye[2];
        t[i] = pos[i] + R[i] * g_fc.target[0] + U[i] * g_fc.target[1] + F[i] * g_fc.target[2];
        u[i] = R[i] * g_fc.up[0] + U[i] * g_fc.up[1] + F[i] * g_fc.up[2];
    }
    return true;
}

// replicates 0x40C250 (find controller by id) for the top of the director's camera stack
uintptr_t ActiveController(uintptr_t dir) {
    int top = *(int*)(dir + DIR_CAMTOP);
    if (top <= 0 || top > 10) return 0;
    int id = *(int*)(dir + DIR_CAMSTACK + top * 4);
    uintptr_t arr = *(uintptr_t*)(dir + DIR_CTRLS);
    int n = *(int*)(dir + DIR_CTRLCOUNT);
    if (!arr || n <= 0 || n > 64) return 0;
    for (int i = 0; i < n; ++i) {
        uintptr_t c = *(uintptr_t*)(arr + i * 4);
        if (c && *(int*)(c + CTRL_ID) == id) return c;
    }
    return 0;
}

void RestoreCam() {
    if (!g_fc.saved) return;
    g_fc.saved = false;
    __try { memcpy((void*)(g_fc.savedCam + CAM_EYE), g_fc.backup, CAM_BLOCK); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

typedef void(__fastcall* BuildViewFn)(uintptr_t cam, int unused, float* out);

// view distance: CameraDirector::ApplyToViewport 0x40D620 builds the projection from the camera block's far (+0x38)
// right after BuildView, so the scaled value stays in the block; a value the game wrote itself becomes the new base.
struct FarSnap { uintptr_t cam; float orig, written; };
FarSnap g_far[2] = {};
volatile float g_farScale = 1.0f, g_farSeen = 0.0f;

void ApplyFar(uintptr_t cam) {
    FarSnap* s = g_far[0].cam == cam ? &g_far[0] : g_far[1].cam == cam ? &g_far[1] : nullptr;
    float sc = g_farScale;
    if (!s) {
        if (sc == 1.0f) return;  // nothing written to this camera yet
        s = g_far[0].cam ? &g_far[1] : &g_far[0];
        if (g_far[0].cam && g_far[1].cam) s = &g_far[1];
        s->cam = 0;
    }
    float* f = (float*)(cam + CAM_FAR);
    float cur = *f;
    if (s->cam != cam || cur != s->written) {
        if (!std::isfinite(cur) || cur <= 1.0f || cur > 1e6f) return;
        s->cam = cam, s->orig = cur;
    }
    g_farSeen = s->orig;
    float want = sc == 1.0f ? s->orig : s->orig * sc;
    *f = want;
    s->written = want;
    if (sc == 1.0f) s->cam = 0;  // handed back
}

struct ViewCap { float eye[3], target[3], up[3], fov; unsigned seq; } g_view = {};

void __fastcall HookBuildView(uintptr_t cam, int unused, float* out) {
    if (g_fc.on) {
        __try {
            uintptr_t dir = *(uintptr_t*)kCamDirectors;
            uintptr_t ctrl = dir ? ActiveController(dir) : 0;
            if (ctrl && cam == ctrl + 4) {
                if (g_fc.saved && g_fc.savedCam != cam) RestoreCam();  // the game switched cameras
                if (!g_fc.saved) {
                    memcpy(g_fc.backup, (void*)(cam + CAM_EYE), CAM_BLOCK);
                    g_fc.savedCam = cam;
                    g_fc.saved = true;
                }
                float* e = (float*)(cam + CAM_EYE);
                float* t = (float*)(cam + CAM_TARGET);
                float* u = (float*)(cam + CAM_UP);
                float we[3], wt[3], wu[3];
                bool ok = true;
                if (g_fc.car) {
                    ok = AnchorToWorld(we, wt, wu);
                    if (ok && we[1] < g_fc.floorY) we[1] = g_fc.floorY;  // lift over the road, keep looking at the same point
                    if (!ok && g_fc.haveLast)  // car vanished: hold the last picture until the menu notices
                        for (int i = 0; i < 3; ++i) we[i] = g_fc.lastEye[i], wt[i] = g_fc.lastTarget[i], wu[i] = g_fc.lastUp[i], ok = true;
                } else {
                    for (int i = 0; i < 3; ++i) we[i] = g_fc.eye[i], wt[i] = g_fc.target[i], wu[i] = g_fc.up[i];
                }
                float fov = g_fc.fov;
                if (!g_fc.car && g_fc.director && g_fc.dirCar) {
                    float P[3], R[3], U[3], F[3], de[3], dt[3], du[3], dfov = fov;
                    if (RawCarFrame(g_fc.dirCar, CAMFRAME_RIGID, P, R, U, F) && g_fc.director(g_fc.dirCar, P, R, U, F, de, dt, du, &dfov)) {
                        for (int i = 0; i < 3; ++i) we[i] = de[i], wt[i] = dt[i], wu[i] = du[i];
                        fov = dfov < 2.0f ? 2.0f : dfov > 150.0f ? 150.0f : dfov;
                    } else if (g_fc.haveLast) {  // car gone for a moment: hold the last picture
                        for (int i = 0; i < 3; ++i) we[i] = g_fc.lastEye[i], wt[i] = g_fc.lastTarget[i], wu[i] = g_fc.lastUp[i];
                    }
                } else if (!g_fc.car && g_fc.lookCar) {
                    float P[3], R[3], U[3], F[3];
                    if (RawCarFrame(g_fc.lookCar, CAMFRAME_RIGID, P, R, U, F)) {
                        wt[0] = P[0], wt[1] = P[1] + g_fc.lookLift, wt[2] = P[2];
                        float dx = wt[0] - we[0], dy = wt[1] - we[1], dz = wt[2] - we[2];
                        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                        if (g_fc.lookZoom == 1 && d > 1.0f) fov = g_fc.fov * (1.0f - 0.5f / d);
                        else if (g_fc.lookZoom == 2 && d > 0.5f) {
                            float z = 2.0f * std::atan(g_fc.lookFrame / (2.0f * d)) * 57.29578f;
                            fov = z < 3.0f ? 3.0f : z > g_fc.fov ? g_fc.fov : z;
                        }
                    } else if (g_fc.haveLast) {
                        for (int i = 0; i < 3; ++i) wt[i] = g_fc.lastTarget[i];
                    }
                }
                if (ok) {
                    for (int i = 0; i < 3; ++i) {
                        e[i] = we[i], t[i] = wt[i], u[i] = wu[i];
                        g_fc.lastEye[i] = we[i], g_fc.lastTarget[i] = wt[i], g_fc.lastUp[i] = wu[i];
                    }
                    g_fc.haveLast = true;
                }
                *(float*)(cam + CAM_FOV) = fov;
                if (g_fc.nearClip > 0.0f) *(float*)(cam + CAM_NEAR) = g_fc.nearClip;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (g_farScale != 1.0f || g_far[0].cam || g_far[1].cam) {
        __try { ApplyFar(cam); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    __try {  // the view that is really drawn (freecam, cinema camera or the game's own) for effects around the camera
        uintptr_t dir = *(uintptr_t*)kCamDirectors;
        uintptr_t ctrl = dir ? ActiveController(dir) : 0;
        if (ctrl && cam == ctrl + 4) {
            for (int i = 0; i < 3; ++i)
                g_view.eye[i] = ((float*)(cam + CAM_EYE))[i], g_view.target[i] = ((float*)(cam + CAM_TARGET))[i],
                g_view.up[i] = ((float*)(cam + CAM_UP))[i];
            g_view.fov = *(float*)(cam + CAM_FOV);
            ++g_view.seq;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    ((BuildViewFn)kCamBuildView)(cam, unused, out);
}

bool HookCamera() {
    if (g_fc.hooked) return true;
    BYTE expect[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(expect + 1) = (int32_t)(kCamBuildView - (kCamBuildCall + 5));
    if (memcmp((void*)kCamBuildCall, expect, 5) != 0) {
        util::Log("Freecam: Aufruf bei %08X hat unerwartete Bytes - Hook aus", (unsigned)kCamBuildCall);
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)HookBuildView - (kCamBuildCall + 5));
    if (!WriteCode(kCamBuildCall + 1, &rel, 4)) return false;
    g_fc.hooked = true;
    util::Log("Freecam: Kamera-Hook bei %08X aktiv", (unsigned)kCamBuildCall);
    return true;
}
}  // namespace

bool DirectorView(uintptr_t dir, float eye[3], float* fov) {
    if (!g_ok || !dir) return false;
    __try {
        uintptr_t ctrl = ActiveController(dir);
        if (!ctrl) return false;
        for (int i = 0; i < 3; ++i) eye[i] = ((float*)(ctrl + 4 + CAM_EYE))[i];
        if (fov) *fov = *(float*)(ctrl + 4 + CAM_FOV);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool MainCamera(float eye[3], float target[3], float* fov, float up[3], float* nearClip, float* farClip) {
    if (!g_ok) return false;
    __try {
        uintptr_t dir = *(uintptr_t*)kCamDirectors;
        uintptr_t ctrl = dir ? ActiveController(dir) : 0;
        if (!ctrl) return false;
        uintptr_t cam = ctrl + 4;
        for (int i = 0; i < 3; ++i) {
            eye[i] = ((float*)(cam + CAM_EYE))[i];
            target[i] = ((float*)(cam + CAM_TARGET))[i];
            if (up) up[i] = ((float*)(cam + CAM_UP))[i];
        }
        if (fov) *fov = *(float*)(cam + CAM_FOV);
        if (nearClip) *nearClip = *(float*)(cam + CAM_NEAR);
        if (farClip) *farClip = *(float*)(cam + CAM_FAR);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SetFreeCam(bool on, const float eye[3], const float target[3], float fov, float nearClip, const float up[3]) {
    if (!on) {
        g_fc.on = false;
        RestoreCam();
        return true;
    }
    if (!eye || !target || !HookCamera()) return false;
    for (int i = 0; i < 3; ++i) { g_fc.eye[i] = eye[i]; g_fc.target[i] = target[i]; }
    g_fc.up[0] = up ? up[0] : 0.0f; g_fc.up[1] = up ? up[1] : 1.0f; g_fc.up[2] = up ? up[2] : 0.0f;
    g_fc.fov = fov < 5.0f ? 5.0f : fov > 150.0f ? 150.0f : fov;
    g_fc.nearClip = nearClip > 0.0f ? (nearClip < 0.02f ? 0.02f : nearClip) : 0.0f;
    g_fc.on = true;
    return true;
}

void FreeCamRestore() { RestoreCam(); }

bool RenderedView(float eye[3], float target[3], float up[3], float* fov, unsigned* seq) {
    if (!g_ok || !HookCamera() || !g_view.seq) return false;
    for (int i = 0; i < 3; ++i) {
        eye[i] = g_view.eye[i], target[i] = g_view.target[i];
        if (up) up[i] = g_view.up[i];
    }
    if (fov) *fov = g_view.fov;
    if (seq) *seq = g_view.seq;
    return true;
}

void SetFarScale(float s) {
    if (!std::isfinite(s) || s < 0.25f) s = 0.25f;
    if (s > 8.0f) s = 8.0f;
    if (s != 1.0f && !HookCamera()) return;
    g_farScale = s;
}
float FarSeen() { return g_farSeen; }

void SetFreeCamAnchor(uintptr_t car, int frameMode, float smoothSec) {
    if (car != g_fc.car || frameMode != g_fc.frameMode) g_fc.smValid = false;  // start the smoothing fresh
    g_fc.car = car;
    g_fc.frameMode = frameMode;
    g_fc.smooth = smoothSec < 0.0f ? 0.0f : smoothSec > 5.0f ? 5.0f : smoothSec;
}

uintptr_t FreeCamAnchor() { return g_fc.car; }

void SetFreeCamLookAt(uintptr_t car, float lift, int zoom, float frameW) {
    g_fc.lookCar = car;
    g_fc.lookLift = lift;
    g_fc.lookZoom = zoom < 0 || zoom > 2 ? 0 : zoom;
    g_fc.lookFrame = frameW < 1.0f ? 1.0f : frameW;
}

void SetFreeCamFloor(float minEyeY) { g_fc.floorY = minEyeY; }

void SetFreeCamDirector(FreeCamDirector fn, uintptr_t car) {
    g_fc.director = fn;
    g_fc.dirCar = fn ? car : 0;
}

bool CarFrame(uintptr_t car, int frameMode, float pos[3], float right[3], float up[3], float fwd[3]) {
    if (!g_ok || !IsCar(car)) return false;
    __try {
        return RawCarFrame(car, frameMode, pos, right, up, fwd);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetCarSize(uintptr_t car, CarSize& s) {
    s = {2.6f, 1.55f, 1.55f, 1.3f, 0.45f};
    if (!IsCar(car)) return false;
    auto take = [car](int off, float mn, float mx, float& out) {
        float v = util::ReadOr<float>(car + off, 0.0f);
        if (v >= mn && v <= mx) out = v;
    };
    take(CAR_WHEELBASE, 1.5f, 8.0f, s.wheelBase);
    take(CAR_FRONTTRACK, 0.8f, 3.0f, s.frontTrack);
    take(CAR_REARTRACK, 0.8f, 3.0f, s.rearTrack);
    take(CAR_HEIGHT, 0.8f, 5.0f, s.height);
    take(CAR_CGHEIGHT, 0.1f, 2.0f, s.cgHeight);
    return true;
}

// ---- HUD ----
namespace {
uintptr_t FindChildWidget(uintptr_t parent, const char* name) {
    typedef uintptr_t(__fastcall * FindFn)(uintptr_t self, int unused, const char* name);
    __try { return ((FindFn)kWidgetFind)(parent, 0, name); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
}  // namespace

uintptr_t UiWidget(const char* name) {
    uintptr_t fe = g_ok ? Sub(GAME_FRONTEND) : 0;
    uintptr_t ui = fe ? util::Ptr(fe + FE_INTERFACE) : 0;
    return ui ? FindChildWidget(ui, name) : 0;
}

uintptr_t HudWidget() {
    const uintptr_t names[] = {kStrHud, kStrHud2PH, kStrHud2PV};
    for (uintptr_t n : names) {
        uintptr_t w = UiWidget((const char*)n);
        if (w) return w;
    }
    return 0;
}

int TrackIndex() {
    uintptr_t tm = g_ok ? Sub(GAME_TRACKMGR) : 0;
    return tm ? util::ReadOr<int>(tm + 0x08, -1) : -1;
}

// ---- driver profile ----
namespace {
uintptr_t Profile() {
    uintptr_t gr = Sub(GAME_GAMERULES);
    return gr ? gr + GR_PROFILE : 0;
}
int CarListCount(uintptr_t vm) {
    int n = vm ? util::ReadOr<int>(vm + VM_CARCOUNT, 0) : 0;
    return n < 0 ? 0 : n > PROF_CARMAX ? PROF_CARMAX : n;
}
int TrackCount(uintptr_t tm) {
    int n = tm ? util::ReadOr<int>(tm + TM_COUNT, 0) : 0;
    return n < 0 ? 0 : n > PROF_TRACKMAX ? PROF_TRACKMAX : n;
}
}  // namespace

ProfileInfo GetProfile() {
    ProfileInfo p;
    uintptr_t pr = g_ok ? Profile() : 0;
    if (!pr) return p;
    __try {
        for (int i = 0; i < 26; ++i) {
            char c = *(char*)(pr + i);
            if (!c) break;
            p.name[i] = (c >= 32 && c < 127) ? c : '?';
        }
        p.points = *(int*)(pr + PROF_POINTS);
        uintptr_t vm = Sub(GAME_VEHICLEMANAGER);
        int n = CarListCount(vm);
        for (int i = 0; i < n && i < PROF_SPORTS; ++i) {
            uintptr_t e = vm + VM_CARS + i * VM_CARSTRIDE;
            if (*(uint8_t*)(e + VMCAR_TRAFFIC)) continue;
            if (*(uint8_t*)(e + VMCAR_HASCOP)) {
                ++p.copCars;
                if (*(uint8_t*)(pr + PROF_CARS + PROF_COPBASE + i)) ++p.copUnlocked;
            }
            if (i == PROF_COPONLY) continue;
            ++p.cars;
            if (*(uint8_t*)(pr + PROF_CARS + i)) ++p.carsUnlocked;
            if (!*(uint8_t*)(e + VMCAR_HASNFS)) continue;
            ++p.nfsCars;
            if (*(uint8_t*)(pr + PROF_CARS + PROF_NFSBASE + i)) ++p.nfsUnlocked;
        }
        int t = TrackCount(Sub(GAME_TRACKMGR));
        p.trackSlots = t * 4;
        for (int i = 0; i < t * 4; ++i)
            if (*(uint8_t*)(pr + PROF_TRACKS + i)) ++p.tracksUnlocked;
        p.ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        p.ok = false;
    }
    return p;
}

bool SetProfilePoints(int points) {
    uintptr_t pr = g_ok ? Profile() : 0;
    if (!pr) return false;
    int old = util::ReadOr<int>(pr + PROF_POINTS, 0);
    if (!util::Write<int>(pr + PROF_POINTS, points)) return false;
    util::Log("Profil: NFS-Punkte %d -> %d", old, points);
    return true;
}

int UnlockAllCars() {
    uintptr_t pr = g_ok ? Profile() : 0;
    uintptr_t vm = Sub(GAME_VEHICLEMANAGER);
    if (!pr || !vm) return -1;
    int n = CarListCount(vm), changed = 0, nfs = 0, cops = 0;
    __try {
        for (int i = 0; i < n && i < PROF_NFSBASE; ++i) {
            uintptr_t e = vm + VM_CARS + i * VM_CARSTRIDE;
            if (*(uint8_t*)(e + VMCAR_TRAFFIC)) continue;  // same rule as the game's own defaults
            uint8_t* f = (uint8_t*)(pr + PROF_CARS + i);
            if (!*f) { *f = 1; ++changed; }
            // NFS edition: only models the car select offers one for (list entry +0x400)
            if (i < PROF_SPORTS && i != PROF_COPONLY && *(uint8_t*)(e + VMCAR_HASNFS)) {
                uint8_t* g = (uint8_t*)(pr + PROF_CARS + PROF_NFSBASE + i);
                if (!*g) { *g = 1; ++changed; ++nfs; }
            }
            // cop version: the byte the cop car select checks when you confirm a car
            if (i < PROF_SPORTS && *(uint8_t*)(e + VMCAR_HASCOP)) {
                uint8_t* c = (uint8_t*)(pr + PROF_CARS + PROF_COPBASE + i);
                if (!*c) { *c = 1; ++changed; ++cops; }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    util::Log("Profil: %d Autos freigeschaltet, davon %d NFS-Editionen und %d Cop-Wagen (%d in der Liste)", changed, nfs, cops, n);
    return changed;
}

int AllowAllCopCars() {
    uintptr_t vm = g_ok ? Sub(GAME_VEHICLEMANAGER) : 0;
    if (!vm) return -1;
    int n = CarListCount(vm), changed = 0;
    __try {
        for (int i = 0; i < n && i < PROF_SPORTS; ++i) {
            uintptr_t e = vm + VM_CARS + i * VM_CARSTRIDE;
            if (!*(uint8_t*)(e + VMCAR_HASCOP)) continue;
            uint8_t* f = (uint8_t*)(e + VMCAR_COPALLOWED);
            if (!*f) { *f = 1; ++changed; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return changed;
}

int UnlockAllTracks() {
    uintptr_t pr = g_ok ? Profile() : 0;
    if (!pr) return -1;
    int t = TrackCount(Sub(GAME_TRACKMGR)), changed = 0;
    __try {
        for (int i = 0; i < t * 4; ++i) {
            uint8_t* f = (uint8_t*)(pr + PROF_TRACKS + i);
            if (!*f) { *f = 1; ++changed; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    util::Log("Profil: %d Strecken-Varianten freigeschaltet (%d Strecken)", changed, t);
    return changed;
}

namespace {
const char* GameProfileDir() {
    typedef const char*(__cdecl * DirFn)();
    __try { return ((DirFn)kProfileDir)(); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool CallGameSave(void* buf, const char* file) {
    typedef void(__fastcall * CtorFn)(void* self, int unused);
    typedef void(__fastcall * IntFn)(void* self, int unused, int arg);
    typedef bool(__fastcall * WriteFn)(void* self, int unused, const char* file);
    __try {
        ((CtorFn)kSaveCtor)(buf, 0);
        ((IntFn)kSaveCopy)(buf, 0, 0);
        bool ok = ((WriteFn)kSaveWrite)(buf, 0, file);
        ((CtorFn)kSaveDtor)(buf, 0);
        return ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Profil speichern: Ausnahme");
        return false;
    }
}

// the game's own profile load (front end 0x447B69): build the save object from the file (0x5368B0 reads it, checks
// size 0xC460, version 0xDE-0xE0 and checksum -> valid byte +0xC45C), apply it to player 0 (0x536BA0), destroy it
bool CallGameLoad(void* buf, const char* file) {
    typedef void*(__fastcall * LoadFn)(void* self, int unused, const char* file);
    typedef bool(__fastcall * ApplyFn)(void* self, int unused, int player);
    typedef void(__fastcall * DtorFn)(void* self, int unused);
    __try {
        ((LoadFn)kLoadCtor)(buf, 0, file);
        bool valid = *((uint8_t*)buf + 0xC45C) != 0, ok = false;
        if (valid) {
            uintptr_t gs = util::ReadOr<uintptr_t>(util::ReadOr<uintptr_t>(0x83C024, 0) + 0x48, 0);
            if (gs) *(uint8_t*)(gs + 0x19108) = 0;  // the front end clears this right before applying
            ok = ((ApplyFn)kLoadApply)(buf, 0, 0);
        }
        ((DtorFn)kSaveDtor)(buf, 0);
        if (!valid) util::Log("Profil laden: %s ungültig (Größe, Version oder Prüfsumme)", file);
        return ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Profil laden: Ausnahme");
        return false;
    }
}
}  // namespace

bool LoadProfileFile(const char* file) {
    if (!g_ok || !Profile()) return false;
    const char* dir = GameProfileDir();
    if (!dir || !dir[0]) return false;
    char oldDir[MAX_PATH] = {};
    GetCurrentDirectoryA(MAX_PATH, oldDir);
    if (!SetCurrentDirectoryA(dir)) return false;  // like the save: the game opens the bare file name
    void* buf = VirtualAlloc(nullptr, SAVE_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = buf && CallGameLoad(buf, file);
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    SetCurrentDirectoryA(oldDir);
    util::Log("Profil laden: %s\\%s -> %s", dir, file, ok ? "ok" : "FEHLER");
    return ok;
}

bool SaveProfileNow(std::string* pathOut) {
    uintptr_t pr = g_ok ? Profile() : 0;
    if (!pr) return false;
    char name[27] = {};
    for (int i = 0; i < 26; ++i) {
        char c = util::ReadOr<char>(pr + i, 0);
        if (!c) break;
        if (c < 32 || c >= 127 || strchr("\\/:*?\"<>|", c)) return false;  // not a usable file name
        name[i] = c;
    }
    if (!name[0]) return false;
    const char* dir = GameProfileDir();
    if (!dir || !dir[0]) return false;
    char file[64];
    sprintf_s(file, "%s.sav", name);
    char oldDir[MAX_PATH] = {};
    GetCurrentDirectoryA(MAX_PATH, oldDir);
    if (!SetCurrentDirectoryA(dir)) {
        util::Log("Profil speichern: Verzeichnis '%s' nicht erreichbar", dir);
        return false;
    }
    void* buf = VirtualAlloc(nullptr, SAVE_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = buf && CallGameSave(buf, file);
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    SetCurrentDirectoryA(oldDir);
    util::Log("Profil speichern: %s\\%s -> %s", dir, file, ok ? "ok" : "FEHLER");
    if (pathOut) *pathOut = std::string(dir) + "\\" + file;
    return ok;
}

bool MirroredView() {
    uintptr_t gr = Sub(GAME_GAMERULES);
    uintptr_t opt = gr ? util::Ptr(gr + 0x1910C + 6 * 4) : 0;  // GameRules option table (0x536270)
    int v = opt ? util::ReadOr<int>(opt, 0) : 0;
    return v == 2 || v == 3;
}

bool CarActive(uintptr_t car) {
    uintptr_t b = Body(car);
    return b && util::ReadOr<uint8_t>(b + BODY_ACTIVE, 0) != 0;
}

bool HasGround(uintptr_t car) {
    uintptr_t b = Body(car);
    return b && util::Ptr(b + BODY_GROUND) != 0;
}

// ---- reversible code patches ----
namespace {
struct CodePatch {
    const char* name;
    uintptr_t addr;
    uint8_t orig[6], repl[6];
    int len;
    bool on;
};
CodePatch g_patches[PATCH_COUNT] = {
    {"Nagelbaender wirkungslos", 0x4C14D2, {0xE8, 0xE9, 0x1A, 0x00, 0x00}, {0x31, 0xC0, 0x90, 0x90, 0x90}, 5, false},  // AIPlayer -> CheckSpikestripContact
    {"Cop-Fahrer", 0x42B7D2, {0x6A, 0x00}, {0x6A, 0x01}, 2, false},  // CreateDriver: normal branch pushes driverKind 1
    {"Keine Rundenwertung", 0x4C2CDB, {0x0F, 0x84, 0xCD, 0x01, 0x00, 0x00}, {0xE9, 0xCE, 0x01, 0x00, 0x00, 0x90}, 6, false},  // je 4C2EAE -> jmp
    {"Keine Festnahme", 0x4AC2E4, {0x74, 0x12}, {0xEB, 0x12}, 2, false},  // bust timer expired -> skip SetResult(1)
};
}  // namespace

void SetPatch(PatchId id, bool on) {
    if (!g_ok || id < 0 || id >= PATCH_COUNT) return;
    CodePatch& p = g_patches[id];
    if (p.on == on) return;
    p.on = on;
    uint8_t cur[6] = {};
    if (!util::Read(p.addr, cur)) return;
    const uint8_t* want = on ? p.repl : p.orig;
    if (!memcmp(cur, want, p.len)) return;
    if (memcmp(cur, on ? p.orig : p.repl, p.len)) {
        util::Log("Patch '%s': unerwartete Bytes bei %08X - ausgelassen", p.name, (unsigned)p.addr);
        return;
    }
    if (WriteCode(p.addr, want, p.len)) util::Log("Patch '%s' %s", p.name, on ? "an" : "aus");
}

// ---- police ----
namespace {
typedef char(__fastcall* ThisCharFn)(uintptr_t self, int);
typedef char(__fastcall* ThisChar1Fn)(uintptr_t self, int, uintptr_t a);
typedef void(__fastcall* ThisVoidFn)(uintptr_t self, int);
typedef void(__fastcall* ThisVoid2Fn)(uintptr_t self, int, uintptr_t a, int b);

uintptr_t PlayerRacer() {
    uintptr_t car = PlayerCar();
    return car ? util::Ptr(car + CAR_RACER) : 0;
}
uintptr_t Cop(int i, bool roadblock) { return util::Ptr(kChaseMgr + (roadblock ? CM_RBCOPS : CM_COPS) + i * 4); }
int CopCount(bool roadblock) {
    int n = util::ReadOr<uint16_t>(kChaseMgr + (roadblock ? CM_RBCOPCOUNT : CM_COPCOUNT), 0);
    return n < 0 ? 0 : n > 8 ? 8 : n;
}
bool CopFree(uintptr_t cop) { return cop && util::ReadOr<int>(cop + COP_DUTY, -1) == 0; }
uintptr_t Heli(int i) { return util::Ptr(kHeliMgr + i * 4); }
int HeliCount() {
    int n = util::ReadOr<int>(kHeliMgr + 8, 0);
    return n < 0 ? 0 : n > 2 ? 2 : n;
}
// the active (phase 2) chase on the player, or an error
CopResult ActiveChase(uintptr_t& c) {
    if (!PlayerRacer()) return COP_NORACE;
    int i = PlayerChase();
    if (i < 0) return COP_NOCHASE;
    c = kChase0 + i * kChaseStride;
    return util::ReadOr<int>(c + CH_PHASE, 0) == 2 ? COP_OK : COP_STARTING;
}
}  // namespace

namespace {
uintptr_t SafeHeliBody(uintptr_t h) {
    __try {  // AIHelicopter's vehicle interface at +0x140 (virtual base, like a car's), vf1 = its Body (0x4B1E00)
        uintptr_t vb = util::Ptr(h + 0x140);
        int ofs = vb ? *(int*)(vb + 4) : 0;
        uintptr_t sub = h + 0x140 + ofs, vt = util::Ptr(sub);
        if (!vt) return 0;
        typedef uintptr_t(__fastcall * Fn)(uintptr_t, int);
        return ((Fn)util::Ptr(vt + 4))(sub, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
}  // namespace

bool HeliPos(float out[3]) {
    if (!g_ok || !PlayerCar()) return false;
    for (int i = 0; i < HeliCount(); ++i) {
        uintptr_t h = Heli(i);
        if (!h || util::ReadOr<uint8_t>(h + HELI_ACTIVE, 0) == 0) continue;
        uintptr_t b = SafeHeliBody(h);
        if (b && util::Read(b + BODY_POS, *(float(*)[3])out) && std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2])) return true;
    }
    return false;
}

CopPool GetCopPool() {
    CopPool p = {};
    if (!g_ok || !PlayerCar()) return p;
    p.cops = CopCount(false);
    for (int i = 0; i < p.cops; ++i) p.copsFree += CopFree(Cop(i, false));
    p.rbCops = CopCount(true);
    for (int i = 0; i < p.rbCops; ++i) p.rbCopsFree += CopFree(Cop(i, true));
    p.helis = HeliCount();
    for (int i = 0; i < p.helis; ++i) {
        uintptr_t h = Heli(i);
        if (h && !util::ReadOr<uint8_t>(h + HELI_RESERVED, 1)) ++p.helisFree;
    }
    return p;
}

int PlayerChase() {
    uintptr_t me = PlayerRacer();
    if (!g_ok || !me) return -1;
    for (int i = 0; i < 2; ++i) {
        Chase c = GetChase(i);
        if ((c.phase == 1 || c.phase == 2) && c.target && (c.target == me || util::Ptr(c.target + ENT_CAR) == PlayerCar())) return i;
    }
    return -1;
}

CopResult CallBackup() {
    uintptr_t c;
    CopResult r = ActiveChase(c);
    if (r != COP_OK) return r;
    int n = util::ReadOr<int>(c + CH_COPCOUNT, 3);
    if (n >= 3) return COP_FULL;
    bool free = false;
    for (int i = 0; i < CopCount(false); ++i) free |= CopFree(Cop(i, false));
    if (!free) return COP_NOCOP;
    // RequestBackup marks the chase's support as dispatched; keep the game's own pending support alive
    uint8_t supported = util::ReadOr<uint8_t>(c + CH_SUPPORTED, 1);
    char ok = 0;
    __try { ok = ((ThisCharFn)kReqBackup)(c, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("RequestBackup: Ausnahme"); }
    util::Write<uint8_t>(c + CH_SUPPORTED, supported);
    int n2 = util::ReadOr<int>(c + CH_COPCOUNT, n);
    util::Log("Verstaerkung: ok=%d, Cops in der Verfolgung %d -> %d", ok, n, n2);
    return ok && n2 == n + 1 ? COP_OK : COP_FAIL;
}

CopResult ClearRoadblock() {
    uintptr_t c;
    CopResult r = ActiveChase(c);
    if (r != COP_OK) return r;
    int loc = util::ReadOr<int>(c + CH_RBLOC, -1);
    int locs = util::ReadOr<int>(kChaseMgr + CM_LOCCOUNT, 0);
    uintptr_t base = util::Ptr(kChaseMgr + CM_LOCATIONS);
    if (loc < 0 || loc >= locs || !base) return COP_NOCHASE;
    __try { ((ThisVoidFn)kClearRoadblock)(base + loc * 0x40, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("Roadblock Clear: Ausnahme"); }
    util::Write<int>(c + CH_RBLOC, -1);
    util::Write<int>(c + CH_FORMATION, -1);
    if (util::Ptr(kChaseMgr + CM_RBOWNER) == c) util::Write<uintptr_t>(kChaseMgr + CM_RBOWNER, 0);
    util::Log("Strassensperre %d abgebaut", loc);
    return COP_OK;
}

CopResult DeployRoadblock(int formation) {
    uintptr_t c;
    CopResult r = ActiveChase(c);
    if (r != COP_OK) return r;
    if (formation < 0 || formation > 2) return COP_FAIL;
    int loc = util::ReadOr<int>(c + CH_RBLOC, -1);
    if (loc >= 0) {
        uintptr_t base = util::Ptr(kChaseMgr + CM_LOCATIONS);
        bool passed = base && util::ReadOr<uint8_t>(base + loc * 0x40 + 0x30, 0);
        if (!passed) return COP_EXISTS;
        ClearRoadblock();  // you are past the old one: recycle its cops and strip
    }
    uintptr_t owner = util::Ptr(kChaseMgr + CM_RBOWNER);
    if (owner && owner != c) return COP_RESERVED;
    if (!owner) {
        char can = 0;
        __try { can = ((ThisChar1Fn)kCanRoadblock)(kChaseMgr, 0, c); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (!can) return COP_NOCOP;  // needs two free roadblock cops and a free spike strip
    }
    util::Write<int>(c + CH_FORMATION, formation);
    util::Write<uintptr_t>(kChaseMgr + CM_RBOWNER, c);
    char ok = 0;
    __try { ok = ((ThisChar1Fn)kDoRoadblock)(kChaseMgr, 0, c); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("DeployRoadblock: Ausnahme"); }
    loc = util::ReadOr<int>(c + CH_RBLOC, -1);
    util::Log("Strassensperre: Formation %d, ok=%d, Standort %d", formation, ok, loc);
    if (!ok || loc < 0) {  // same cleanup as UpdateActiveChase after a failed deploy
        util::Write<uintptr_t>(kChaseMgr + CM_RBOWNER, 0);
        util::Write<int>(c + CH_FORMATION, -1);
        return COP_FAIL;
    }
    // placed: the reservation stays (as in the game), but the next support dispatch must not deploy again
    util::Write<int>(c + CH_FORMATION, -1);
    return COP_OK;
}

namespace { bool g_heliRush[2]; }

CopResult RequestHeli() {
    uintptr_t c;
    CopResult r = ActiveChase(c);
    if (r != COP_OK) return r;
    if (util::Ptr(c + CH_HELI)) return COP_HAVEHELI;
    if (!GetCopPool().helisFree) return COP_NOHELI;
    util::Write<uint8_t>(c + CH_HELIREQ, 1);  // UpdateActiveChase -> UpdateHelicopterRequest takes it from here
    g_heliRush[(c - kChase0) / kChaseStride] = true;
    util::Log("Hubschrauber angefordert (Verfolgung %d)", (int)((c - kChase0) / kChaseStride));
    return COP_OK;
}

void RushHeli() {
    if (!g_ok) return;
    for (int i = 0; i < 2; ++i) {
        if (!g_heliRush[i]) continue;
        uintptr_t c = kChase0 + i * kChaseStride, h = util::Ptr(c + CH_HELI);
        if (util::ReadOr<int>(c + CH_PHASE, 0) != 2) { g_heliRush[i] = false; continue; }
        if (!h) continue;  // not assigned yet
        if (!util::ReadOr<uint8_t>(h + HELI_ACTIVE, 1)) util::Write<int>(c + CH_HELITICK, util::ReadOr<int>(kSimTick, 0));
        else g_heliRush[i] = false;
    }
}

namespace {
constexpr uintptr_t kHeliActivate = 0x4B1860;      // void AIHelicopter::Activate(chase)          thiscall(heli) ret 4
constexpr uintptr_t kChaseReleaseHeli = 0x4A8D00;  // void AIChase::ReleaseHelicopter()           thiscall(chase)
constexpr int HELI_CHASE = 0x198, HELI_ENDTICK = 0x674;
alignas(16) uint8_t g_standIn[0x100];  // stand-in pursuit: only +0x2C (target) and +0x30 (helicopter) are ever read
typedef void(__fastcall* ThisVoid1Fn)(uintptr_t self, int, uintptr_t a);
}  // namespace

bool HeliSummoned() {
    if (!g_ok || !PlayerCar()) return false;
    for (int i = 0; i < HeliCount(); ++i) {
        uintptr_t h = Heli(i);
        if (h && util::ReadOr<uint8_t>(h + HELI_ACTIVE, 0) && util::Ptr(h + HELI_CHASE) == (uintptr_t)g_standIn) return true;
    }
    return false;
}

CopResult SummonHeli() {
    uintptr_t me = PlayerRacer();
    if (!g_ok || !me) return COP_NORACE;
    if (HeliSummoned()) return COP_HAVEHELI;
    uintptr_t h = 0;
    for (int i = 0; i < HeliCount() && !h; ++i)
        if (Heli(i) && !util::ReadOr<uint8_t>(Heli(i) + HELI_RESERVED, 1)) h = Heli(i);
    if (!h) return COP_NOHELI;
    memset(g_standIn, 0, sizeof(g_standIn));
    *(uintptr_t*)(g_standIn + CH_TARGET) = me;
    *(uintptr_t*)(g_standIn + CH_HELI) = h;
    util::Write<uint8_t>(h + HELI_RESERVED, 1);
    bool ok = true;
    __try { ((ThisVoid1Fn)kHeliActivate)(h, 0, (uintptr_t)g_standIn); } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    util::Write<int>(h + HELI_ENDTICK, 0);  // no flight time limit: it stays until it is sent home
    util::Log("Hubschrauber ohne Verfolgung: %08X -> %s", (unsigned)h, ok ? "fliegt" : "Ausnahme");
    return ok ? COP_OK : COP_FAIL;
}

void SendHeliHome() {
    if (!HeliSummoned()) return;
    __try { ((ThisVoidFn)kChaseReleaseHeli)((uintptr_t)g_standIn, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("Hubschrauber wegschicken: Ausnahme"); }
    util::Log("Hubschrauber fliegt weg");
}

namespace {
constexpr uintptr_t kCountParticipants = 0x4FBD90;
constexpr uintptr_t kCountSlotFreeRun = 0x66447C, kCountSlotSingle = 0x664AB4;  // slot 7 of the two race classes
constexpr int SET_MODE = 0x94, SET_ALL = 0xA8, SET_AICOPS = 0xAC, SET_HUMANS = 0xB0, SET_RACERS = 0xB4, SET_TRAFFIC = 0xB8, SET_COPS = 0xF4, SET_MAXBUSTS = 0x8D8;
int g_copsMode = 0, g_bustLimit = -1;

// The large police force. The game never makes more than 12 racers and police cars together (8 of them police), because its
// pool of car models has 16 places and traffic takes 4. The dispatcher (ChaseManager) has room for 8 patrol cars and 4 for
// roadblocks, the race for 24 cars. So: model pool for 24, 12 police cars, 4 of them for roadblocks.
constexpr int CARS_MAX = 24, FORCE_MAX = 12, FORCE_BLOCK = 4, MODEL_SIZE = 0xFE0;
constexpr uintptr_t kPoolSize[] = {0x431423, 0x43156D, 0x431733};    // push 0xFE04: bytes of the pool, in the three functions that make it
constexpr uintptr_t kPoolCtor[] = {0x431448, 0x431593, 0x431754};    // push 0x10: how many models are constructed
constexpr uintptr_t kPoolCount[] = {0x431454, 0x43159F, 0x431760};   // mov [eax], 0x10: how many are destroyed
constexpr uintptr_t kCarsBytes = 0x53BA59, kCarsClass = 0x83C1B0;    // CLASS_CARS: size in the code / handle, 0 until it exists
constexpr uintptr_t kShareA = 0x4FC44C, kShareB = 0x4FC450, kShareC = 0x4FD064;  // -2, 2, -2: the roadblock cars of a force
bool g_bigForce = false;
int g_bigPool = 0;  // 0 not tried, 1 ready, -1 unknown bytes

bool RoadblockShare(int n) {
    int8_t minus = (int8_t)-n;
    int32_t plus = n;
    if (util::ReadOr<int8_t>(kShareA, 0) == minus) return true;
    return WriteCode(kShareA, &minus, 1) && WriteCode(kShareB, &plus, 4) && WriteCode(kShareC, &minus, 1);
}

void GrowModelPool() {
    if (g_bigPool) return;
    g_bigPool = -1;
    bool known = util::ReadOr<int8_t>(kShareA, 0) == -2 && util::ReadOr<int32_t>(kShareB, 0) == 2 && util::ReadOr<int8_t>(kShareC, 0) == -2;
    for (int i = 0; i < 3; ++i)
        known = known && util::ReadOr<int32_t>(kPoolSize[i], 0) == 16 * MODEL_SIZE + 4 && util::ReadOr<int8_t>(kPoolCtor[i], 0) == 16 &&
                util::ReadOr<int32_t>(kPoolCount[i], 0) == 16;
    if (!known) {
        util::Log("Große Polizei: unbekannter Programmcode - nicht möglich");
        return;
    }
    int32_t bytes = CARS_MAX * MODEL_SIZE + 4, count = CARS_MAX;
    int8_t ctor = CARS_MAX;
    bool ok = true;
    for (int i = 0; i < 3; ++i) ok = WriteCode(kPoolSize[i], &bytes, 4) && WriteCode(kPoolCtor[i], &ctor, 1) && WriteCode(kPoolCount[i], &count, 4) && ok;
    int32_t mem = util::ReadOr<int32_t>(kCarsBytes, 0), want = 0xE00000;
    bool early = util::ReadOr<uint32_t>(kCarsClass, 1) == 0;
    if (mem == 0x700000 && early && WriteCode(kCarsBytes, &want, 4)) mem = want;  // HP2WSFix has raised it already
    g_bigPool = ok ? 1 : -1;
    util::Log("Automodelle: Speicher für %d statt 16 (%s), Auto-Speicher %.1f MB", CARS_MAX, ok ? "bereit" : "Fehler", mem / 1048576.0f);
}

void EnlargeForce(uintptr_t h, int mode) {
    int cops = util::ReadOr<int>(h + SET_AICOPS, 0), humans = util::ReadOr<int>(h + SET_HUMANS, 0), racers = util::ReadOr<int>(h + SET_RACERS, 0);
    int free = CARS_MAX - humans - racers - util::ReadOr<int>(h + SET_TRAFFIC, 0);
    // a pool that was made before the change still has 16 places: then the next race is the first large one
    uintptr_t models = util::Ptr(util::Ptr(util::Ptr(kGame) + 0x34) + 0x13D74);
    bool room = !models || util::ReadOr<int>(models - 4, 0) >= CARS_MAX;
    bool big = g_bigForce && g_bigPool == 1 && room && (mode == 0 || mode == 1) && humans == 1 && cops > 2 && free >= FORCE_MAX;
    if (g_bigPool == 1 && !RoadblockShare(big ? FORCE_BLOCK : 2)) big = false;
    if (!big) return;
    util::Write<int>(h + SET_AICOPS, FORCE_MAX);
    util::Write<int>(h + SET_ALL, humans + racers + FORCE_MAX);
    util::Log("Große Polizei: %d statt %d Wagen, davon %d für Sperren", FORCE_MAX, cops, FORCE_BLOCK);
}

uintptr_t RaceSetup() { return util::Ptr(util::Ptr(kGame) + 0x48); }

void CountWithCops(uintptr_t race, bool wanted, const char* what) {
    uintptr_t h = RaceSetup();
    int mode = util::ReadOr<int>(h + SET_MODE, -1), was = util::ReadOr<int>(h + SET_COPS, -1);
    bool add = wanted && was == 0 && (mode == 0 || mode == 1);  // quick race and single challenge, never career or network
    if (add) util::Write<int>(h + SET_COPS, 1);
    ((ThisVoidFn)kCountParticipants)(race, 0);
    EnlargeForce(h, mode);
    if (add) {
        util::Write<int>(h + SET_COPS, was);  // only this count needs it; the next race starts from the player's own choice
        util::Log("%s mit Polizei: %d Cops", what, util::ReadOr<int>(h + SET_AICOPS, 0));
    }
}
void __fastcall CountFreeRun(uintptr_t race, int) { CountWithCops(race, g_copsMode >= 1, "Probefahrt"); }
void __fastcall CountSingle(uintptr_t race, int) { CountWithCops(race, g_copsMode >= 2, "Einzelrennen"); }

bool HookCountSlot(uintptr_t slot, void* fn) {
    if (util::ReadOr<uintptr_t>(slot, 0) != kCountParticipants) return false;
    uint32_t v = (uint32_t)(uintptr_t)fn;
    return WriteCode(slot, &v, 4);
}
}  // namespace

void SetCopsEverywhere(int mode, bool big) {
    static bool tried = false;
    g_copsMode = mode, g_bigForce = big;
    if (g_ok && big) GrowModelPool();
    if (!g_ok || tried || (mode == 0 && !big)) return;
    tried = true;
    bool a = HookCountSlot(kCountSlotFreeRun, (void*)CountFreeRun), b = HookCountSlot(kCountSlotSingle, (void*)CountSingle);
    util::Log("Polizei beim Rennaufbau: Probefahrt %s, Einzelrennen %s", a ? "bereit" : "nicht möglich", b ? "bereit" : "nicht möglich");
}

void SetBustLimit(bool unlimited) {
    uintptr_t at = g_ok ? RaceSetup() : 0;
    if (!at) return;
    at += SET_MAXBUSTS;
    int now = util::ReadOr<int>(at, -1);
    if (unlimited && g_bustLimit < 0 && now >= 0 && now < 1000) {
        g_bustLimit = now;
        util::Write<int>(at, 9999);
    } else if (!unlimited && g_bustLimit >= 0) {
        if (now == 9999) util::Write<int>(at, g_bustLimit);
        g_bustLimit = -1;
    }
}

bool ReleaseAfterBust() {
    uintptr_t me = PlayerRacer(), car = PlayerCar();
    if (!g_ok || !me || util::Ptr(me + 0x170) != car || util::ReadOr<uint8_t>(kBustCinematic, 1)) return false;
    bool any = false;
    int mode = util::ReadOr<int>(me + DRIVER_MODE, 0);
    replay::Note(replay::CH_STOP);
    if (mode == 4 || mode == 5) {
        util::Write<int>(me + 0x174, -1), util::Write<int>(me + 0x178, -1);  // no timed stop either
        any |= util::Write<int>(me + DRIVER_MODE, 0);
    }
    uintptr_t dir = util::Ptr(kCamDirectors);
    int top = dir ? util::ReadOr<int>(dir + DIR_CAMTOP, 0) : 0;
    if (top > 1 && top <= 10 && util::ReadOr<int>(dir + DIR_CAMSTACK + top * 4, -1) == CAM_ACTOR) {
        __try {
            ((ThisVoidFn)kCamPop)(dir, 0);
            any = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            util::Log("Nach der Festnahme: Kamera ging nicht zurück (Ausnahme)");
        }
    }
    uintptr_t bars = UiWidget((const char*)kStrLetterbox);
    uint32_t f = bars ? util::ReadOr<uint32_t>(bars + GW_FLAGS, GW_HIDDEN) : (uint32_t)GW_HIDDEN;
    if (!(f & GW_HIDDEN)) any |= util::Write<uint32_t>(bars + GW_FLAGS, f | GW_HIDDEN);
    util::Log("Nach der Festnahme: Fahrer-Modus %d, Kamera %d Ebenen, Balken %s - weiterfahren", mode, top, (f & GW_HIDDEN) ? "aus" : "an");
    return any;
}

CopResult StartPursuit(uintptr_t& copCar) {
    copCar = 0;
    uintptr_t me = PlayerRacer();
    if (!g_ok || !me) return COP_NORACE;
    if (PlayerChase() >= 0) return COP_ALREADY;
    if (util::ReadOr<uint16_t>(kChaseMgr + CM_CHASES, 2) > 1) return COP_RESERVED;
    float myPos[3];
    if (!CarPos(PlayerCar(), myPos)) return COP_NORACE;
    uintptr_t best = 0;
    float bestD = 1e30f;
    for (int i = 0; i < CopCount(false); ++i) {
        uintptr_t cop = Cop(i, false), car;
        float p[3];
        if (!CopFree(cop) || !(car = util::Ptr(cop + ENT_CAR)) || !CarPos(car, p)) continue;
        float d = (p[0] - myPos[0]) * (p[0] - myPos[0]) + (p[2] - myPos[2]) * (p[2] - myPos[2]);
        if (d < bestD) best = cop, bestD = d;
    }
    if (!best) return CopCount(false) ? COP_NOCOP : COP_NOCHASE;
    __try { ((ThisVoid2Fn)kTryStartChase)(best, 0, me, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("TryStartPursuit: Ausnahme"); }
    int ci = PlayerChase();
    util::Log("Verfolgung starten: Cop %08X -> Verfolgung %d", (unsigned)best, ci);
    if (ci < 0) return COP_FAIL;
    copCar = util::Ptr(best + ENT_CAR);
    return COP_OK;
}

void SetRacerFreezeBypass(bool on) {
    static bool patched = false;
    if (!g_ok || on == patched) return;
    uint8_t cur = util::ReadOr<uint8_t>(kRacerFreezeJcc, 0);
    uint8_t want = on ? 0xEB : 0x74;  // jmp / je
    if (cur != 0x74 && cur != 0xEB) {
        util::Log("Racer-Freeze-Patch: unerwartetes Byte %02X bei %08X - ausgelassen", cur, (unsigned)kRacerFreezeJcc);
        patched = on;  // do not retry every tick
        return;
    }
    if (WriteCode(kRacerFreezeJcc, &want, 1)) util::Log("Racer-Freeze-Patch %s", on ? "an (nur Cops eingefroren)" : "aus");
    patched = on;
}

// ---- track streaming / warp ----
namespace {
typedef void(__fastcall* SetNodeFn)(uintptr_t self, int, int vp, int node);
typedef uintptr_t(__fastcall* MeshFn)(uintptr_t self, int, int slot, int vp);
typedef char(__cdecl* ContainsFn)(uintptr_t mesh, const float* pos);
typedef void(__cdecl* GClearFn)(void* cache);
typedef int(__cdecl* GProjectFn)(void* cache, float* pos);
typedef void(__fastcall* WarpFn)(uintptr_t racer, int, const float* pos, const float* rot, int keepPath);
typedef void(__fastcall* ThisFn)(uintptr_t self, int);

uintptr_t Track() { return Sub(GAME_TRACK); }

bool StreamingIdle(uintptr_t t) {
    uintptr_t gr = Sub(GAME_GAMERULES);
    return t && gr && util::ReadOr<uint8_t>(t + 0x08, 1) == 0 && util::ReadOr<int>(t + 0x44, 0) == 1 &&
           util::ReadOr<int>(gr + 0x8C, 1) == 0;
}

// Ground height under pos in the loaded window; false if there is no road polygon there.
bool GroundY(const float pos[3], float& y) {
    alignas(4) uint8_t cache[0x60];
    float q[3] = {pos[0], pos[1] + 1.0f, pos[2]};
    __try {
        ((GClearFn)kGroundClear)(cache);
        if (!((GProjectFn)kGroundProject)(cache, q) || !*(uintptr_t*)(cache + 0x18)) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    y = q[1];
    return true;
}

// the ground face under pos and its acoustic code: face byte +0x3B, high nibble (decoded the same way at 0x43AFD2;
// audio report E: 4 = tunnel/covered, 3 = rock/canyon, 6 = bridge, 0 = open)
int GroundZoneY(const float pos[3], float* y) {
    alignas(4) uint8_t cache[0x60];
    float q[3] = {pos[0], pos[1] + 1.0f, pos[2]};
    uintptr_t face = 0;
    __try {
        ((GClearFn)kGroundClear)(cache);
        if (!((GProjectFn)kGroundProject)(cache, q)) return -1;
        face = *(uintptr_t*)(cache + 0x18);
        if (!face) return -1;
        if (y) *y = q[1];
        return *(uint8_t*)(face + 0x3B) >> 4;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Which mesh of the loaded window holds pos with ground close to its height: 1 current, 0 next, 2 previous, -1 none.
// loose: x/z containment is enough (camera targets can be in the air or under a bridge).
int WindowSlot(uintptr_t t, const float pos[3], bool loose = false) {
    static const int order[3] = {1, 0, 2};
    for (int k = 0; k < 3; ++k) {
        uintptr_t mesh = 0;
        char in = 0;
        __try {
            mesh = ((MeshFn)kTrackMesh)(t, 0, order[k], 0);
            in = mesh ? ((ContainsFn)kMeshContainsXZ)(mesh, pos) : 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            in = 0;
        }
        if (in && loose) return order[k];
        float gy;
        if (in && GroundY(pos, gy) && std::fabs(gy - pos[1]) < 8.0f) return order[k];
    }
    return -1;
}

bool SetNode(uintptr_t t, int node) {
    __try {
        ((SetNodeFn)kTrackSetNode)(t, 0, 0, node);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("Track::SetViewportNode(%d): Ausnahme", node);
        return false;
    }
}

int Wrap(int n, int count) { return ((n % count) + count) % count; }

// Racer, AIRacer (two variants) and AIPlayer keep the race progress at +0x234 (remaining route distance).
bool IsRacerEntity(uintptr_t racer) {
    uintptr_t vt = util::Ptr(racer);
    // Racer base, AIRacer, 0x662C90, Perp (the opponents of Hot Pursuit races, derived from AIRacer), AIPlayer
    return vt == 0x662F00 || vt == 0x662DB8 || vt == 0x662C90 || vt == 0x663080 || vt == 0x663730;
}

// Moves the streaming window of viewport 0 so that pos is in its current compartment. Each SetViewportNode
// loads 3 compartments, so candidates are tried 3 nodes apart (nearest first) and the exact node is set last.
// allowLoose: if no compartment has ground at pos' height, settle for the first one that holds pos in x/z.
bool StreamTo(uintptr_t t, const float pos[3], int hint, bool allowLoose = false) {
    int count = util::ReadOr<int>(t + 0x04, 0), start = util::ReadOr<int>(t + 0x30, -1);
    if (count <= 0 || count > 63 || start < 0 || start >= count) return false;
    int looseNode = -1;
    auto exactOf = [&](int center, int slot) { return slot == 1 ? center : Wrap(center + (slot == 0 ? 1 : -1), count); };
    auto settle = [&](int center) -> bool {
        int slot = WindowSlot(t, pos);
        if (slot < 0) {
            if (allowLoose && looseNode < 0) {
                int ls = WindowSlot(t, pos, true);
                if (ls >= 0) looseNode = exactOf(center, ls);
            }
            return false;
        }
        int exact = exactOf(center, slot);
        if (exact != center && !SetNode(t, exact)) return false;
        if (exact != start) util::Log("Streaming: Knoten %d -> %d", start, exact);
        return true;
    };
    if (settle(start)) return true;
    bool tried[64] = {};
    auto mark = [&](int c) { for (int d = -1; d <= 1; ++d) tried[Wrap(c + d, count)] = true; };
    mark(start);
    if (hint >= 0 && hint < count && !tried[hint]) {
        if (!SetNode(t, hint)) return false;
        mark(hint);
        if (settle(hint)) return true;
    }
    for (int d = 3; d <= count + 3; d += 3)
        for (int sign = 1; sign >= -1; sign -= 2) {
            int c = Wrap(start + sign * d, count);
            if (tried[Wrap(c - 1, count)] && tried[c] && tried[Wrap(c + 1, count)]) continue;
            if (!SetNode(t, c)) return false;
            mark(c);
            if (settle(c)) return true;
        }
    if (looseNode >= 0 && SetNode(t, looseNode)) {
        util::Log("Streaming: Knoten %d -> %d (nur x/z)", start, looseNode);
        return true;
    }
    SetNode(t, start);  // not on the track anywhere: back to where we were
    return false;
}
}  // namespace

int TrackNode() {
    uintptr_t t = Track();
    return t ? util::ReadOr<int>(t + 0x30, -1) : -1;
}

bool InStreamWindow(const float pos[3]) {
    uintptr_t t = Track();
    return !t || WindowSlot(t, pos, true) >= 0;
}

StreamResult ResyncStreaming(const float pos[3]) {
    uintptr_t t = Track(), gr = Sub(GAME_GAMERULES);
    if (!t || !gr) return STREAM_FAIL;
    if (WindowSlot(t, pos, true) >= 0) return STREAM_OK;
    if (util::ReadOr<int>(gr + GR_VIEWCOUNT, 1) != 1 || !StreamingIdle(t)) return STREAM_BUSY;
    // strict first (ground at the right height, picks the right level at bridges), then x/z only
    if (StreamTo(t, pos, -1, true)) return STREAM_MOVED;
    return STREAM_FAIL;
}

int TrackNodeCount() {
    uintptr_t t = Track();
    return t ? util::ReadOr<int>(t + 0x04, 0) : 0;
}

bool IsRaceTrackLoop() {
    uintptr_t tm = Sub(GAME_TRACKMGR);
    if (!tm) return true;
    int idx = util::ReadOr<int>(tm + 0x08, -1);
    uintptr_t info = idx >= 0 && idx < 64 ? util::Ptr(tm + 0x0C + idx * 4) : 0;
    return info ? util::ReadOr<uint8_t>(info + 0x18, 1) != 0 : true;
}

int RaceLaps() {
    uintptr_t gr = Sub(GAME_GAMERULES);
    int laps = gr ? util::ReadOr<int>(gr + 0xE4, 1) : 1;
    if (!IsRaceTrackLoop()) laps = 1;
    return laps < 1 ? 1 : laps;
}

WarpResult WarpCar(uintptr_t car, const Placement& p, bool isPlayer, int hintNode, float lift, bool anyHeight) {
    uintptr_t b = Body(car);
    if (!b) return WARP_NOCAR;
    uintptr_t t = Track();
    float pos[3] = {p.pos[0], p.pos[1], p.pos[2]};
    if (t && isPlayer) {
        uintptr_t gr = Sub(GAME_GAMERULES);
        bool inWindow = WindowSlot(t, pos, anyHeight) == 1;
        if (!inWindow) {
            if (gr && util::ReadOr<int>(gr + GR_VIEWCOUNT, 1) != 1) return WARP_SPLIT;
            if (!StreamingIdle(t)) return WARP_BUSY;
            if (!StreamTo(t, pos, hintNode, anyHeight)) return WARP_NOROAD;
        }
    }
    float gy;
    if (t && GroundY(pos, gy)) pos[1] = gy + lift;
    else if (t && anyHeight && (pos[1] = 1000.0f, GroundY(pos, gy))) pos[1] = gy + lift;
    else if (anyHeight) return WARP_NOROAD;
    else pos[1] += 0.5f;

    uintptr_t racer = util::Ptr(car + CAR_RACER);
    bool warped = false;
    if (racer && util::Ptr(racer + 0x170) == car) {
        __try {
            ((WarpFn)kWarpVehicle)(racer, 0, pos, p.rot, 0);
            warped = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            util::Log("WarpVehicle: Ausnahme");
        }
    }
    if (warped) {
        BodySync(b, 0x10);  // WarpVehicle's last body reset cleared the ground cache again
        CarResetDynamics(car);
        __try {
            ((ThisFn)kRacerRefreshSmp)(racer, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        // -1 = "unknown": the next Racer::UpdateRaceProgress (0x4C2C20) only re-measures and counts no
        // finish-line crossing, so a jump over the line does not add or remove a lap
        if (IsRacerEntity(racer)) util::Write<float>(racer + 0x234, -1.0f);
    } else {
        Placement q = p;
        q.pos[0] = pos[0], q.pos[1] = pos[1], q.pos[2] = pos[2];
        if (!SetPlacement(car, q, 0.0f)) return WARP_NOCAR;
    }
    replay::Note(replay::CH_TELEPORT);
    if (isPlayer) {
        uintptr_t dir = util::Ptr(kCamDirectors);
        if (dir) {
            __try {
                ((ThisFn)kDirRefreshPos)(dir, 0);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }
    return WARP_OK;
}

bool HoodTrunk(uintptr_t car, bool& hood, bool& trunk) {
    uintptr_t m = Model(car);
    hood = trunk = false;
    if (!m || !util::ReadOr<uint8_t>(m + 0x14, 0)) return false;  // damage model off
    hood = util::ReadOr<float>(m + 0xFCC, 0.0f) != 0.0f;
    trunk = util::ReadOr<float>(m + 0xFC8, 0.0f) != 0.0f;
    return true;
}

bool PathSpot(uintptr_t refCar, bool behind, float dist, Placement& out, uintptr_t* edgeOut, int* sampleOut) {
    uintptr_t e = refCar ? util::Ptr(refCar + CAR_RACER) : 0;
    if (!g_ok || !e || util::Ptr(e + 0x170) != refCar) return false;
    typedef char(__fastcall * FindFn)(uintptr_t self, int, int behind, float dist, float minPlayerDist, int* edge, int* idx);
    typedef void(__fastcall * XformFn)(uintptr_t edge, int, int idx, float* pos, float* rot, int flag);
    int edge = 0, idx = 0;
    char ok = 0;
    float pos[3] = {}, rot[9] = {};
    __try {
        ok = ((FindFn)0x4CD1B0)(e, 0, behind ? 1 : 0, dist, 0.0f, &edge, &idx);
        if (ok && edge) ((XformFn)0x4BF9E0)((uintptr_t)edge, 0, idx, pos, rot, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("PathSpot: Ausnahme");
        return false;
    }
    if (!ok || !edge) return false;
    memcpy(out.pos, pos, sizeof pos);
    memcpy(out.rot, rot, sizeof rot);
    if (edgeOut) *edgeOut = (uintptr_t)edge;
    if (sampleOut) *sampleOut = idx;
    return true;
}

bool StartPlacement(int slot, Placement& p) {
    uintptr_t cm = Sub(GAME_CARMANAGER), s = Slot(slot);
    if (!cm || !s) return false;
    int idx = util::ReadOr<int>(s + 0x14, -1);
    if (idx < 0 || idx >= kMaxCars) return false;
    return util::Read(cm + 700 + idx * 0xC, p.pos) && util::Read(cm + 0x3DC + idx * 0x24, p.rot);
}

bool RaceProgress(uintptr_t car, int& lap, float& remaining) {
    uintptr_t racer = car ? util::Ptr(car + CAR_RACER) : 0;
    if (!racer || !IsRacerEntity(racer)) return false;
    lap = util::ReadOr<int>(racer + 0x238, 0);
    remaining = util::ReadOr<float>(racer + 0x234, -1.0f);
    return true;
}

int RankedCount() {
    uintptr_t ai = Sub(GAME_AISYSTEM);
    int n = ai ? util::ReadOr<int>(ai + AI_RACERCOUNT, 0) : 0;
    return n >= 0 && n <= 16 ? n : 0;
}

int RacePlace(int carIndex) {
    uintptr_t ai = Sub(GAME_AISYSTEM), car = CarAt(carIndex);
    uintptr_t ent = car ? util::Ptr(car + CAR_RACER) : 0;
    int n = RankedCount();
    if (!ent || !n) return -1;
    for (int i = 0; i < n; ++i)
        if (util::Ptr(ai + AI_RACERS + i * 4) == ent) {
            int p = util::ReadOr<int>(ent + ENT_PLACE, -1);
            return p >= 0 && p < n ? p : -1;
        }
    return -1;
}

// ---- race result ----
int PlayerFinishPlace() {
    uintptr_t rm = Sub(GAME_RACEMGR), car = PlayerCar();
    uintptr_t race = rm ? util::Ptr(rm + 4) : 0;
    if (!race || !car) return -1;
    int slot = util::ReadOr<int>(car + 0x6EC, -1);
    int laps = RaceLaps();
    if (slot < 0 || slot >= kMaxCars || laps < 1 || laps > 99) return -1;
    uintptr_t part = race + 0x248 + slot * 0x3DC;
    if (util::ReadOr<int>(part + 0x3B0, 0) != 1) return -1;  // only a human racer
    return util::ReadOr<int>(part + 0x1C8 + (laps - 1) * 4, -1);
}

FinishResult FinishRaceFirst() {
    uintptr_t rm = Sub(GAME_RACEMGR), car = PlayerCar();
    uintptr_t race = rm ? util::Ptr(rm + 4) : 0;
    if (!race || !car) return FIN_NORACE;
    typedef int(__cdecl * IntFn)();
    typedef void(__fastcall * LapFn)(uintptr_t self, int, int slot, int lap, int time);
    typedef char(__fastcall * BoolFn)(uintptr_t self, int);
    typedef void(__fastcall * EndFn)(uintptr_t self, int, int seconds);
    uintptr_t vt = util::Ptr(race);
    if (!vt || ((IntFn)kIsNetworkGame)() != 0 || util::Ptr(vt + 0x78) != kRaceRegisterLap) return FIN_MODE;
    if (util::ReadOr<uint8_t>(race + 0x2C, 1) != 0) return FIN_DONE;  // results already built

    int slot = util::ReadOr<int>(car + 0x6EC, -1);
    if (slot < 0 || slot >= kMaxCars) return FIN_NORACE;
    uintptr_t part = race + 0x248 + slot * 0x3DC;
    if (util::ReadOr<int>(part + 0x3B0, 0) != 1) return FIN_MODE;  // 1 = human racer (2 human cop, 3 AI cop)
    if (util::ReadOr<uint8_t>(part + 0x3AC, 0) || util::ReadOr<uint8_t>(part + 0x3AD, 0) || util::ReadOr<uint8_t>(part + 0x3AE, 0))
        return FIN_DONE;  // busted / out

    int laps = RaceLaps();
    if (laps > 99) return FIN_MODE;
    int finalLap = laps - 1;
    if (util::ReadOr<int>(part + 0x1C8 + finalLap * 4, 0) != -1) return FIN_DONE;  // already through the finish
    int now = util::ReadOr<int>(kRaceClockTicks, 0);
    if (now < 60) return FIN_TOOEARLY;
    bool late = util::ReadOr<int>(race + 0x8468 + finalLap * 4, -1) != -1;  // someone got a place on the final lap already

    // register every missing lap, the intermediate ones with interpolated cumulative times
    int last = util::ReadOr<int>(part + 0x0C, -1);
    if (last >= finalLap) return FIN_DONE;
    int lastT = last >= 0 ? util::ReadOr<int>(part + 0x38 + last * 4, 0) : 0;
    if (lastT >= now) lastT = now - (finalLap - last);
    int prevT = lastT;
    __try {
        for (int k = last + 1; k <= finalLap; ++k) {
            int t = lastT + (int)((long long)(now - lastT) * (k - last) / (finalLap - last));
            if (t <= prevT) t = prevT + 1;
            prevT = t;
            ((LapFn)kRaceRegisterLap)(race, 0, slot, k + 1, t);
        }
        // RegisterLap scheduled the end 4 s ahead (or not, if other humans still race) - make it now
        if (util::ReadOr<int>(race + 0x8724, -1) >= 0)
            util::Write<int>(race + 0x8724, util::ReadOr<int>(kSimTick, 0) + 20);
        else if (((BoolFn)util::Ptr(vt + 0x10))(race, 0))
            ((EndFn)util::Ptr(vt + 0x0C))(race, 0, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("FinishRaceFirst: Ausnahme");
        return FIN_NORACE;
    }
    util::Log("Rennen beendet: Slot %d, %d Runde(n), Zeit %d, %s", slot, laps, now, late ? "nicht als Erster" : "als Erster");
    return late ? FIN_LATE : FIN_OK;
}

// ---- race flow (RE-5) ----
namespace {
uintptr_t ActiveRace() {
    uintptr_t rm = g_ok ? Sub(GAME_RACEMGR) : 0;
    return rm ? util::Ptr(rm + 4) : 0;
}
bool OfflineGame() {
    typedef int(__cdecl * IntFn)();
    __try { return ((IntFn)kIsNetworkGame)() == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}  // namespace

RaceState GetRaceState() {
    RaceState st;
    uintptr_t race = ActiveRace(), gr = g_ok ? Sub(GAME_GAMERULES) : 0;
    if (!race || !gr || !OfflineGame()) return st;
    st.ok = true;
    st.race = race;
    st.vt = util::Ptr(race);
    st.mode = util::ReadOr<int>(race + RACE_MODE, -1);
    st.type = util::ReadOr<int>(race + RACE_TYPE, -1);
    st.started = util::ReadOr<uint8_t>(kRaceStarted, 0) != 0;
    st.clockRunning = util::ReadOr<uint8_t>(kRaceClockRunning, 0) != 0;
    st.finalized = util::ReadOr<uint8_t>(race + RACE_FINALIZED, 0) != 0;
    st.simTick = util::ReadOr<int>(kSimTick, 0);
    st.clock = util::ReadOr<int>(kRaceClockTicks, 0);
    st.startTick = util::ReadOr<int>(kRaceStartTick, 0);
    st.endTick = util::ReadOr<int>(race + RACE_ENDTICK, -1);
    st.laps = util::ReadOr<int>(gr + GR_LAPS, 0);
    st.difficulty = util::ReadOr<int>(gr + GR_DIFFICULTY, 0);
    uintptr_t fe = Sub(GAME_FRONTEND), ui = fe ? util::Ptr(fe + FE_INTERFACE) : 0;
    st.driving = ui && util::Ptr(ui) == kSimGuiVtable;
    return st;
}

int RequestRaceCommand(int cmd) {
    RaceState st = GetRaceState();
    if (!st.ok) return 2;
    uintptr_t fe = Sub(GAME_FRONTEND), ui = fe ? util::Ptr(fe + FE_INTERFACE) : 0;
    if (!st.driving || !ui || util::ReadOr<int>(ui + UI_DIALOG, 1) != 0 || util::ReadOr<uint8_t>(fe + FE_BLOCKED, 1) != 0 ||
        util::ReadOr<int>(fe + FE_PENDING, 1) != 0 || util::ReadOr<uint8_t>(kBustCinematic, 1) != 0)
        return 1;
    util::Write<int>(fe + FE_PENDING, cmd);
    util::Log("Rennbefehl %02X angefordert (Typ %d, Modus %d)", cmd, st.type, st.mode);
    return 0;
}

int SkipCountdown() {
    RaceState st = GetRaceState();
    if (!st.ok) return 2;
    if (st.started) return 1;
    if (st.startTick == 0 || st.simTick < 2) return 2;  // 0 would make the game set a new deadline
    util::Write<int>(kRaceStartTick, st.simTick - 1);
    util::Log("Countdown übersprungen (Tick %d, Start war %d)", st.simTick, st.startTick);
    return 0;
}

int LatestLapTicks() {
    uintptr_t race = ActiveRace();
    if (!race) return 0;
    int latest = 0;
    for (int i = 0; i < kMaxCars; ++i) {
        uintptr_t p = race + RACE_PARTS + i * RACE_PARTSTRIDE;
        int done = util::ReadOr<int>(p + 0x10, 0);
        if (done < 1 || done > 100) continue;
        int t = util::ReadOr<int>(p + 0x38 + (done - 1) * 4, 0);
        if (t > latest) latest = t;
    }
    return latest;
}

int SetRaceClock(int ticks) {
    RaceState st = GetRaceState();
    if (!st.ok || !st.started || st.finalized || st.endTick >= 0) return 2;
    if (ticks <= LatestLapTicks()) return 1;
    util::Write<int>(kRaceClockTicks, ticks);
    return 0;
}

int SetRaceLaps(int laps) {
    RaceState st = GetRaceState();
    if (!st.ok || st.finalized || st.endTick >= 0) return 3;
    if (st.vt != kRaceVtSingle && st.vt != kRaceVtGeneric && st.vt != kRaceVtFreeRun) return 1;
    if (!IsRaceTrackLoop()) return 1;
    int highest = 0;
    for (int i = 0; i < kMaxCars; ++i) {
        int done = util::ReadOr<int>(st.race + RACE_PARTS + i * RACE_PARTSTRIDE + 0x10, 0);
        if (done > highest && done <= 100) highest = done;
    }
    if (laps <= highest || laps < 1 || laps > 98) return 2;
    util::Write<int>(Sub(GAME_GAMERULES) + GR_LAPS, laps);
    util::Log("Runden live: %d -> %d", st.laps, laps);
    return 0;
}

bool SetDifficulty(int d) {
    uintptr_t gr = g_ok ? Sub(GAME_GAMERULES) : 0;
    if (!gr || d < 0 || d > 2) return false;
    util::Write<int>(gr + GR_DIFFICULTY, d);
    return true;
}

int LoseRace() {
    RaceState st = GetRaceState();
    uintptr_t car = PlayerCar();
    if (!st.ok || !car || !st.started || st.finalized || st.endTick >= 0) return 2;
    if (st.vt != kRaceVtSingle) return 1;
    int slot = util::ReadOr<int>(car + 0x6EC, -1);
    if (slot < 0 || slot >= kMaxCars) return 2;
    uintptr_t part = st.race + RACE_PARTS + slot * RACE_PARTSTRIDE;
    if (util::ReadOr<int>(part + 0x3B0, 0) != 1 || util::ReadOr<uint8_t>(part + 0x3AC, 1)) return 2;
    typedef void(__fastcall * BustFn)(uintptr_t self, int, int cop, int perp, int elapsed);
    __try {
        ((BustFn)kRaceLoseSingle)(st.race, 0, -1, slot, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        util::Log("LoseRace: Ausnahme");
        return 2;
    }
    util::Log("Rennen aufgegeben: Slot %d", slot);
    return 0;
}

// outside the anonymous namespace that holds GroundY
bool GroundHeight(const float pos[3], float& y) { return g_ok && GroundY(pos, y); }
int GroundZone(const float pos[3], float* groundY) { return g_ok ? GroundZoneY(pos, groundY) : -1; }

namespace {
constexpr uintptr_t kTraceSegment = 0x43F000;
typedef char(__cdecl* TraceFn)(const float* from, const float* to, float* normal, float* hit, void* obj, int view, unsigned flags);
}  // namespace

bool TraceSegment(const float from[3], const float to[3], float hit[3], float normal[3]) {
    if (!g_ok || !from || !to) return false;
    float a[3] = {from[0], from[1], from[2]}, b[3] = {to[0], to[1], to[2]}, n[3] = {}, h[3] = {};
    alignas(4) uint8_t obj[64] = {};
    char r = 0;
    __try {
        r = ((TraceFn)kTraceSegment)(a, b, n, h, obj, -1, 0);  // view -1: the meshes of every viewport, like split screen
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!r) return false;
    if (hit) hit[0] = h[0], hit[1] = h[1], hit[2] = h[2];
    if (normal) normal[0] = n[0], normal[1] = n[1], normal[2] = n[2];
    return true;
}

}  // namespace game
