// HP2Menu - access to Need for Speed: Hot Pursuit 2 (PC, build 2002-11-21) structures.
// All addresses come from the reverse engineering in _RE (see _RE/ARCHITEKTUR.md).
// Every access goes through util::Read/Write, so a wrong pointer never crashes the game.
#pragma once
#include <string>
#include "util.h"

namespace game {

// ---- image check -------------------------------------------------------------------------
constexpr DWORD kExeTimeStamp = 0x3DDD5A2C;  // NFSHP2.exe PE header TimeDateStamp
constexpr DWORD kExeImageSize = 0x460000;
bool CheckExe(void* image = nullptr);  // true if the running exe (or the given image) is the analysed build
bool Ok();         // result of CheckExe()

// ---- globals -------------------------------------------------------------------------------
constexpr uintptr_t kGame             = 0x83C024;  // Game* g_Game
constexpr uintptr_t kSimTick          = 0x7221DC;  // int, 60 Hz
constexpr uintptr_t kSimPaused        = 0x7221EC;  // bool
constexpr uintptr_t kSimClock         = 0x7221F0;  // float seconds, target of the tick loop
constexpr uintptr_t kTimeScale        = 0x7221F4;  // float, clock += scale/60 per 120 Hz timer pair
constexpr uintptr_t kRaceClockTicks   = 0x7221E0;  // int
constexpr uintptr_t kRaceStarted      = 0x7221ED;  // bool
constexpr uintptr_t kRaceClockRunning = 0x7221EE;  // bool
constexpr uintptr_t kArgBase          = 0x83A5C0;  // int g_arg[0x4D] (command line switches)
constexpr uintptr_t kFreezeCops       = 0x70319C;  // int  [roadblock] freezeCops
constexpr uintptr_t kForceCopsWin     = 0x70305C;  // bool escape -> bust (from -aicopswin)
constexpr uintptr_t kChase0           = 0x7030B0;  // AIChase[2], stride 0x74
constexpr uintptr_t kChaseStride      = 0x74;
constexpr uintptr_t kRadarMinRadius   = 0x699904;  // float 40 m
constexpr uintptr_t kRadarFwdMph      = 0x69990C;  // float 60 mph
constexpr uintptr_t kRadarRevMph      = 0x699910;  // float -15 mph
constexpr uintptr_t kKeyboardDevice   = 0x8543E8;  // IDirectInputDeviceA* (keyboard)
constexpr uintptr_t kJoyTable         = 0x851CE0;  // joystick records, stride 0x10C, device* at +0
constexpr uintptr_t kJoyCount         = 0x853E60;  // int
constexpr uintptr_t kJoyStride        = 0x10C;
constexpr int       kJoyMax           = 32;

constexpr uintptr_t kGravity         = 0x694C1C;  // float 9.81, used by car/body physics every tick
constexpr uintptr_t kInvGravity       = 0x6E9AA0;  // float 1/g, cached once by 0x442930

// code
constexpr uintptr_t kSimStep          = 0x4D00A0;  // void __cdecl Sim::Step(int tick)
constexpr uintptr_t kSimStepCallSite  = 0x4D0370;  // E8 call Sim::Step inside Sim::FrameUpdate
constexpr uintptr_t kCarSetSpeed      = 0x4164D0;  // void __thiscall Car::SetSpeed(float mps)          ret 4
constexpr uintptr_t kCarReset         = 0x4163A0;  // int  __thiscall Car::Reset(float mps) = R key   ret 4
constexpr uintptr_t kCarResetDynamics = 0x425A80;  // void __cdecl Car::ResetDynamics(Car*): zero all motion
constexpr uintptr_t kBodySync         = 0x442DD0;  // void __cdecl Body::Sync(body, flags) after placement
constexpr uintptr_t kTyrePuncture     = 0x429070;  // void __thiscall TyreMask::Puncture(int wheel) on car+0x1F10, ret 4 (spike strip 0x4C3116)
constexpr uintptr_t kTyreRepair       = 0x4290A0;  // void __fastcall TyreMask::Clear(mask): mask 0, tick -1
constexpr uintptr_t kPlaySound3D      = 0x519020;  // void __cdecl, 12 dwords; spike strip: (0xA04,0,4,0x19,0x7F,0x7F, localvel[3], pos[3])
constexpr uintptr_t kAISystemVtable   = 0x663688;  // AISystem vtable, slot 3 = InitializeRace
constexpr uintptr_t kAIInitializeRace = 0x4C8BD0;  // void __thiscall AISystem::InitializeRace(): creates all cars from the slots
constexpr uintptr_t kCamDirectors     = 0x6D1E2C;  // CameraDirector*[2], one per viewport
constexpr uintptr_t kCamSetTarget     = 0x40D1B0;  // void __thiscall CameraDirector::SetTarget(Car*) ret 4 (0 = viewport car)
constexpr uintptr_t kCarIdTable       = 0x662338;
// track streaming, warp and race result (from the Codex track report, re-checked against the binary)
constexpr uintptr_t kIsNetworkGame    = 0x4E49A0;  // int __cdecl()
constexpr uintptr_t kTrackSetNode     = 0x4396A0;  // void __thiscall Track::SetViewportNode(vp, node) ret 8 - loads prev/cur/next synchronously
constexpr uintptr_t kTrackMesh        = 0x4397A0;  // Mesh* __thiscall Track::GetViewportMesh(slot 0 next/1 cur/2 prev, vp) ret 8
constexpr uintptr_t kMeshContainsXZ   = 0x43B4F0;  // bool __cdecl(Mesh*, const Vec3*)
constexpr uintptr_t kGroundClear      = 0x43ABD0;  // void __cdecl GroundCache::Clear(cache) (0x54 bytes)
constexpr uintptr_t kGroundProject    = 0x43AC70;  // int  __cdecl GroundCache::ProjectToGround(cache, Vec3* inout)
constexpr uintptr_t kWarpVehicle      = 0x4A6380;  // void __thiscall AIEntity::WarpVehicle(Vec3*, Mat3*, char keepPath) ret 0xC
constexpr uintptr_t kDirRefreshPos    = 0x40CD00;  // void __thiscall CameraDirector::RefreshTrackedPosition()
constexpr uintptr_t kRacerRefreshSmp  = 0x4CCBC0;  // void __thiscall AIEntity::RefreshCurrentSample()
constexpr uintptr_t kRaceRegisterLap  = 0x4FEBC0;  // Race vtable +0x78 in all normal race classes: (slot, lap 1-based, time) ret 0xC  // {int id; int unlockMask; char* folder;} ..., id -1 ends
constexpr uintptr_t kRacerFreezeJcc   = 0x4C39B6;  // AIRacer::vf40 (only in vtable 0x662DB8): "je" (74 17) past the freezeCops branch
constexpr uintptr_t kModelSetDamage   = 0x42DA40;  // void __thiscall VehicleModel::SetDamage(zone|-1, pct) ret 8

// command line switch ids (g_arg index)
enum Arg { ARG_GHOST = 0x0A, ARG_DAMAGEFX = 0x23, ARG_AICOPSWIN = 0x2F, ARG_DAMAGE = 0x39,
           ARG_TRAFFIC = 0x3A, ARG_MAXDAMAGE = 0x44, ARG_HELIONLY = 0x47, ARG_OPENTREE = 0x37 };

// ---- g_Game layout ------------------------------------------------------------------------
constexpr int GAME_TRACK      = 0x24;  // Track* (compartment streaming window per viewport)
constexpr int GAME_VEHICLEMANAGER = 0x34;  // VehicleManager*: +4 car list count, cars at +8 stride 0x4CC
constexpr int GAME_TRACKMGR   = 0x28;  // TrackManager*: +8 track index, +0xC TrackInfo*[] (+0x18 byte loop)
constexpr int GAME_RACEMGR    = 0x5C;  // RaceManager*: +4 active Race*
constexpr int GAME_CARMANAGER = 0x44;
constexpr int GAME_GAMERULES  = 0x48;
constexpr int GAME_AISYSTEM   = 0x4C;

constexpr int CM_COUNT = 0x04;  // CarManager: int car count
constexpr int CM_CARS  = 0x14;  // Car* cars[24]
constexpr int kMaxCars = 24;

constexpr int GR_SLOTCOUNT  = 0xA8;   // GameRules
constexpr int GR_DIFFICULTY = 0xC0;
constexpr int GR_SLOTS      = 0xF8;   // racer slots, stride 0x54; slot i belongs to cars[i] (CarManager::LoadCar)
constexpr int GR_SLOTSTRIDE = 0x54;
constexpr int GR_VIEWCOUNT  = 0xB0;   // number of local viewports (1, 2 in split screen)
constexpr int GR_VIEWCAR    = 0xCC;   // int[2]: car index camera/HUD/sound follow per viewport (0x41C510)
constexpr int SLOT_HUMAN    = 0x00;
constexpr int SLOT_NET      = 0x04;
constexpr int SLOT_COP      = 0x08;
constexpr int SLOT_MODEL    = 0x3C;   // index into Cars\cars.ini
constexpr int SLOT_SKIN     = 0x40;   // [skinNN] of vehicle.ini (0..14); 15 = [skincop], 16 = [skinhp] + car_hp.ini physics
constexpr int kSkinCop      = 15;     // police livery texture "skincop" (FUN_00433010); PlayerCop always gets 15
constexpr int kSkinHP       = 16;     // Hot Pursuit racer paint "skinhp"; CarManager::LoadCar then opens car_hp.ini
constexpr int kSportsModels = 24;     // 0..23 sports cars (cop/AI data), 24..37 traffic (car.ini only)

// AI::System racetune values (re-read from racetune.ini at every race)
constexpr int AI_GLUE_SLOWDOWN   = 0x149CC;
constexpr int AI_GLUE_SPEEDUP    = 0x149D8;
constexpr int AI_OVERALL_SPEED   = 0x14A0C;
constexpr int AI_THREAT_RADIUS   = 0x14A40;
constexpr int AI_BUST_RADIUS     = 0x14A48;
constexpr int AI_BUST_SPEED      = 0x14A4C;
constexpr int AI_BUST_TIME       = 0x14A50;
constexpr int AI_RADAR_TIME      = 0x14A54;

// ---- Car (0x1F44 bytes, vtable 0x65D844) ---------------------------------------------------
constexpr uintptr_t kCarVtable = 0x65D844;
constexpr int CAR_ENGINE_W     = 0x004;  // float engine speed rad/s
constexpr int CAR_AERODRAG     = 0x1F4;
constexpr int CAR_FRONT_DF     = 0x1F8;
constexpr int CAR_REAR_DF      = 0x1FC;
constexpr int CAR_MASS         = 0x208;
constexpr int CAR_WHEELBASE    = 0x210;  // car.ini WheelBase (m), loader 0x420020
constexpr int CAR_FRONTTRACK   = 0x214;  // FrontTrackWidth (m)
constexpr int CAR_REARTRACK    = 0x218;  // RearTrackWidth (m)
constexpr int CAR_HEIGHT       = 0x21C;  // VehicleHeight (m)
constexpr int CAR_CGHEIGHT     = 0x220;  // HeightOfGravity (m): the body origin sits about this high above the road
constexpr int CAR_GRIPBIAS     = 0x224;
constexpr int CAR_FRONTDRIVE   = 0x230;
constexpr int CAR_REARSLIDE    = 0x234;
constexpr int CAR_GOVERNOR     = 0x23C;  // m/s, 0 = off
constexpr int CAR_REDLINE      = 0x294;  // int rpm
constexpr int CAR_NUMGEARS     = 0x30C;
constexpr int CAR_GEAR         = 0x630;  // byte: 0 = R, 1 = N, 2.. = 1st..
constexpr int CAR_BODY         = 0x6E8;  // rigid body*
constexpr int CAR_SIGNEDSPEED  = 0xC3C;  // float m/s
constexpr int CAR_LOCALVEL     = 0xC58;  // float[3] m/s, z = forward
constexpr int CAR_STATE        = 0x1F04; // short
// The engine smoke does not follow the bodywork: every hard hit also adds to a counter of its own (CarDamage+8, 0..1, and
// four corners behind it), and from 0.25 on Car::UpdateExhaust (0x4181E0) smokes. The game clears it only with a new race.
constexpr int CAR_HARM         = 0x1F18;
constexpr int CAR_FLATTIRES    = 0x1F10; // byte mask, bit = wheel (0/1 and 2/3 are the axles, 0/1 most likely front); +4 = tick of the first puncture
constexpr int CAR_MODEL        = 0xD2C;  // VehicleModel* (0xFE0 bytes, damage zones)
constexpr int CAR_RESETTIMER   = 0x708;  // != 0 while a reset is running
constexpr int CAR_RACER        = 0x1F34; // AI/racer entity

constexpr int BODY_VEL         = 0x008;  // float[3] world linear velocity
constexpr int BODY_ANGVEL      = 0x014;  // float[3] angular velocity in TURNS/s (angle helpers 0x5FF3D0 use turns); integrator 0x444440/0x444680: rot = rot * R(w*dt) -> world axes with the row layout
constexpr int BODY_GROUND      = 0x214;  // ground polygon under the car (its ground cache +0x18); 0 = none loaded -> endless auto reset (0x416900)
constexpr int BODY_ACTIVE      = 0x2D8;  // byte: 0 = parked / despawned (traffic vf06(0)), no physics (0x41C430)
constexpr int BODY_ROT_T       = 0x048;  // float[9] transposed rotation (written from BODY_ROT)
constexpr int BODY_POS         = 0x2A8;  // float[3] world position, y = up
constexpr int BODY_ROT         = 0x2B4;  // float[9] rotation

constexpr int MODEL_DAMAGE_ON  = 0x14;   // bool
constexpr int MODEL_ZONES      = 0x4C;   // zone array, 10 x 0x48
constexpr int ZONE_STRIDE      = 0x48;
constexpr int ZONE_CUR         = 0x3C;
constexpr int ZONE_MAX         = 0x40;
constexpr int kZones           = 10;

// ---- AIChase (0x74 bytes) ----------------------------------------------------------------
constexpr int CH_TARGET    = 0x2C;  // Racer*
constexpr int CH_LEVEL     = 0x34;  // 1..5
constexpr int CH_MAXLEVEL  = 0x38;
constexpr int CH_RESULTREQ = 0x3C;  // 1 = bust, 2 = escape (processed by UpdateEscapeTimer)
constexpr int CH_TOTAL     = 0x44;  // ticks
constexpr int CH_REMAIN    = 0x48;  // ticks
constexpr int CH_LASTTHREAT= 0x50;
constexpr int CH_HOLD      = 0x54;  // countdown holds below this (20 % of total)
constexpr int CH_PHASE     = 0x58;  // 0 inactive, 1 starting, 2 active, 3 busted, 4 bust sequence
constexpr int CH_RESULT    = 0x5C;
constexpr int CH_PENDING   = 0x0C;  // u16 backups planned for the next support dispatch
constexpr int CH_FORMATION = 0x10;  // roadblock formation, -1 none (0: 1 car + strip, 1: 2 cars, 2: 2 cars + strip)
constexpr int CH_HELIREQ   = 0x14;  // byte: UpdateActiveChase calls UpdateHelicopterRequest while set
constexpr int CH_COPS      = 0x1C;  // AICop*[3]
constexpr int CH_COPCOUNT  = 0x28;
constexpr int CH_HELI      = 0x30;  // AIHelicopter*
constexpr int CH_RBLOC     = 0x60;  // RoadblockLocation index, -1 none
constexpr int CH_SUPPORTED = 0x6C;  // byte: support of this chase already dispatched
constexpr int CH_HELITICK  = 0x70;  // helicopter starts when g_simTick reaches this

// ---- police resources (RE-1, verified against the EXE) ------------------------------------
constexpr uintptr_t kChaseMgr        = 0x703348;  // static ChaseManager
constexpr int CM_COPS        = 0x00;  // AICop*[8] regular
constexpr int CM_RBCOPS      = 0x20;  // AICop*[] roadblock
constexpr int CM_COPCOUNT    = 0x50;  // u16
constexpr int CM_RBCOPCOUNT  = 0x52;  // u16
constexpr int CM_CHASES      = 0x58;  // u16 running chases
constexpr int CM_LOCCOUNT    = 0x80;
constexpr int CM_LOCATIONS   = 0x84;  // RoadblockLocation[], stride 0x40
constexpr int CM_RBOWNER     = 0x94;  // AIChase* holding the roadblock reservation
constexpr int COP_DUTY       = 0x23C; // 0 = free, 5 = in a chase
constexpr int ENT_CAR        = 0x170;
constexpr uintptr_t kHeliMgr         = 0x7031AC;  // AIHelicopter*[2], count +8
constexpr int HELI_RESERVED  = 0x15C;  // byte
constexpr int HELI_ACTIVE    = 0x15D;  // byte
constexpr uintptr_t kForceRoadblock  = 0x703199;  // byte g_chase_forceRoadblockStrategy (levels 3-5)
constexpr uintptr_t kStartChaseLevel = 0x699AC0;  // int [roadblock] startPursuitLevel, -1 = normal
constexpr uintptr_t kReqBackup       = 0x4A8BB0;  // char AIChase::RequestBackup()               thiscall(C) ret 0
constexpr uintptr_t kCanRoadblock    = 0x4AB090;  // char ChaseManager::CanDeployRoadblock(C)    thiscall(P) ret 4
constexpr uintptr_t kDoRoadblock     = 0x4ABED0;  // char ChaseManager::DeployRoadblock(C)       thiscall(P) ret 4
constexpr uintptr_t kClearRoadblock  = 0x4AEC10;  // void RoadblockLocation::Clear()             thiscall(loc) ret 0
constexpr uintptr_t kTryStartChase   = 0x4A9CD0;  // void AICop::TryStartPursuit(target, 0)      thiscall(cop) ret 8

// ---- helpers -------------------------------------------------------------------------------
uintptr_t GameObj();
uintptr_t Sub(int offset);                // *(g_Game + offset)
uintptr_t CarManager();
int CarCount();
uintptr_t CarAt(int i);                   // validated Car* or 0
bool IsCar(uintptr_t car);
int PlayerIndex();                        // -1 if unknown
uintptr_t PlayerCar();                    // validated or 0
uintptr_t Body(uintptr_t car);
float SpeedMps(uintptr_t car);            // |world velocity|
float ForwardMps(uintptr_t car);          // local forward velocity
int Gear(uintptr_t car);                  // raw gear index
float Rpm(uintptr_t car);

struct Chase {
    uintptr_t addr;
    int phase, level, total, remain, hold, result;
    uintptr_t target;
};
Chase GetChase(int i);
bool AnyChaseActive();

// police actions: they use the game's own dispatcher functions on instances created at race start
enum CopResult { COP_OK, COP_NORACE, COP_NOCHASE, COP_STARTING, COP_FULL, COP_NOCOP, COP_EXISTS, COP_RESERVED,
                 COP_NOHELI, COP_HAVEHELI, COP_ALREADY, COP_FAIL };
struct CopPool { int cops, copsFree, rbCops, rbCopsFree, helis, helisFree; };
CopPool GetCopPool();
int PlayerChase();                         // chase slot hunting the player (phase 1/2), else -1
CopResult CallBackup();                    // one more cop, placed ~200 m behind like the game's own backup
CopResult DeployRoadblock(int formation);  // ahead of you, at a location the game picks
CopResult ClearRoadblock();
CopResult RequestHeli();
// The helicopter belongs to the track, not to the police pool, and only needs a pursuit object that names its target.
// Without a real pursuit it gets a stand-in of ours, so it also flies in races without police (Free Run).
CopResult SummonHeli();
bool HeliSummoned();                       // our stand-in keeps one in the air
void SendHeliHome();
// Police in modes that have none: the race setup (Race::CountParticipants 0x4FBD90) reads the option "cops" (H+0xF4),
// and the Free Run screen always sets it to 0. 0 = as in the game, 1 = Free Run, 2 = also single races without police.
void SetCopsEverywhere(int mode, bool big);  // big: 12 police cars instead of 8, 4 of them for roadblocks
void SetBustLimit(bool unlimited);         // too many busts normally end the race
// For a human the game only knows "arrested = race over", so nothing puts the driver back to work after the scene: he
// stays in stop mode 4 (entity+0x194), the scene's camera (controller 6) stays on top of the stack and hides the
// dashboard, and the cinema bars stay. When the race goes on (free roam) this undoes all three. True = something was stuck.
bool ReleaseAfterBust();
bool HeliPos(float out[3]);                // world position of a flying police helicopter (its body, like a car's)
void RushHeli();                           // per tick: start an assigned helicopter without the delay
CopResult StartPursuit(uintptr_t& copCar); // a free cop starts a chase on you; copCar = its car

enum PatchId { PATCH_SPIKES_PLAYER, PATCH_COPDRIVER, PATCH_NOLAPS, PATCH_NOBUST, PATCH_COUNT };
// PATCH_NOLAPS: 0x4C2CDB je -> jmp in Racer::UpdateRaceProgress 0x4C2C20: the remaining distance is still measured
//   (written through a pointer by 0x4BBD50 before the branch), but no line crossing, no lap, no finish (RE-5 C1).
// PATCH_NOBUST: 0x4AC2E4 je -> jmp in ChaseManager 0x4AC0D0: the expired bust timer no longer arrests (RE-5 C2).
void SetPatch(PatchId id, bool on);         // reversible code patches, verified bytes only

bool GetArg(int id);
void SetArg(int id, bool on);

uintptr_t AISystem();
bool WriteCode(uintptr_t addr, const void* data, size_t n);  // VirtualProtect + write + flush

void CarSetSpeed(uintptr_t car, float mps);  // calls the game's own Car::SetSpeed (sim thread only)
bool CarReset(uintptr_t car, float mps);     // the game's reset onto the road (false if it refused)
void CarResetDynamics(uintptr_t car);
void BodySync(uintptr_t body, int flags);
float DamagePercent(uintptr_t car);          // -1 if unknown
// zones from geomdata.ini damagezoneid: 0 front bumper, 1 hood, 2/3 front quarter driver/passenger,
// 4/5 driver/passenger door, 6 rear bumper, 7 trunk, 8/9 rear quarter driver/passenger
float ZoneDamagePercent(uintptr_t car, int zone);  // -1 if unknown
bool SetDamage(uintptr_t car, float pct);    // 0 = repaired, 100 = wrecked
void SetWreckLook(uintptr_t car, bool on);   // the same for the simulation's own use (a replay computes it again): 100 or 0
bool ClearHarm(uintptr_t car);               // only the hidden counter behind the engine smoke; true = there was some
bool SetZoneDamage(uintptr_t car, int zone, float pct);  // zone 0 = hood (opens > 70 %), 7 = trunk (opens > 90 %)
// vehicle.ini [damage] bouncehood / bouncetrunk (VehicleModel+0xFCC / +0xFC8): 0 = this car has no opening part
bool HoodTrunk(uintptr_t car, bool& hood, bool& trunk);

struct Placement { float pos[3]; float rot[9]; };
bool GetPlacement(uintptr_t car, Placement& p);
bool SetPlacement(uintptr_t car, const Placement& p, float lift = 0.5f);  // teleport
// pose from world axes (right = up x fwd, the car's local +X); stopMotion zeroes all motion like a reset
void AxesToRot(const float R[3], const float U[3], const float F[3], float r[9]);  // body rotation from world axes
void YawToRot(float yaw, float r[9]);  // level car facing yaw (rad, atan2(fwd.x, fwd.z))
bool SetCarPose(uintptr_t car, const float pos[3], const float right[3], const float up[3], const float fwd[3], bool stopMotion);
bool GetAngularVelocity(uintptr_t car, float w[3]);
bool SetAngularVelocity(uintptr_t car, const float w[3]);
int PunctureTyres(uintptr_t car, unsigned mask, bool note = true);  // game's own puncture per wheel + tyre sound; returns newly flat wheels
bool RepairTyres(uintptr_t car, bool note = true);  // note = false: the simulation decided it, not the user
unsigned FlatTyres(uintptr_t car);

// other cars
uintptr_t Slot(int i);                 // GameRules slot of cars[i], or 0
int CarModel(int i);                   // cars.ini index or -1
bool CarIsCop(int i);
const char* ModelName(int id);         // "Lamborghini Murciélago", or nullptr
const char* ModelFolder(int id);       // "murcie" from the game's id table, or nullptr
// cut content (vehicle_lifecycle_report G): the traffic models 30-32 take the unused folders of the
// ambulance, fire truck and school bus. Both catalogs must agree, so this only works at game start.
enum { CUT_AMBULANCE = 1, CUT_FIRETRUCK = 2, CUT_SCHOOLBUS = 4 };
bool InstallCutContent(unsigned mask);  // from DllMain, before the game builds its car catalog (0x53A300)
unsigned CutContentMask();              // what was installed at start
bool CutContentLoaded(unsigned bit);    // the game's catalog really read the replacement folder
int ModelCount();                      // entries in the id table
bool CarPos(uintptr_t car, float out[3]);
bool AddVelocity(uintptr_t car, float dx, float dy, float dz);
bool Forward(uintptr_t car, float out[3]);  // unit forward vector in world space (y = up)
void CalibrateAxes();                  // learns the rotation layout from moving cars (call per tick)
int AxisMode();                        // -1 not learned yet, 0 rows, 1 columns
int ViewCar();                         // car index the camera follows, -1 if unknown
bool SetViewCar(int index);
bool CameraFollow(uintptr_t car);      // re-targets all camera modes of viewport 0 (FUN_0040d1b0)

// ---- free camera (RE-2) ----
// Each frame the race render (0x4D7710) calls CameraDirector::ApplyToViewport 0x40D620: it takes the active
// controller (director+0x138[director+0x164], looked up by id at controller+0x68 via 0x40C250), builds the view
// matrix from the controller's camera block at controller+4 (Camera::BuildView 0x40C750, called at 0x40D644)
// and the projection from fov/aspect/near/far (0x54FD80). Camera block (game coords, y up, z flipped for render):
//   +0x04 eye[3]  +0x10 target[3]  +0x1C fov (deg)  +0x30 aspect  +0x34 near  +0x38 far  +0x3C up[3]
// The hook writes the free camera into that block right before BuildView, so everything the render does after
// it (culling, LOD) sees it too, and puts the controller's own values back after the frame.
constexpr uintptr_t kCamBuildView = 0x40C750;  // void __thiscall Camera::BuildView(float out[16]) ret 4
constexpr uintptr_t kCamBuildCall = 0x40D644;  // E8 call kCamBuildView inside 0x40D620
constexpr int DIR_CTRLS = 0x04, DIR_CTRLCOUNT = 0x08, DIR_CAMSTACK = 0x138, DIR_CAMTOP = 0x164, CTRL_ID = 0x68;
constexpr int CAM_ACTOR = 6;                 // the camera of the arrest scene (0x411600 pushes it, nothing pops it)
constexpr uintptr_t kCamPop = 0x40D530;      // int __thiscall CameraDirector::PopController()
constexpr int DRIVER_MODE = 0x194;           // driver entity: 0 drives, 4 held at a stop, 5 pulls over
constexpr int CAM_EYE = 0x04, CAM_TARGET = 0x10, CAM_FOV = 0x1C, CAM_NEAR = 0x34, CAM_FAR = 0x38, CAM_UP = 0x3C, CAM_BLOCK = 0x44;
bool MainCamera(float eye[3], float target[3], float* fov, float up[3] = nullptr, float* nearClip = nullptr, float* farClip = nullptr);
// eye and fov of a camera director's active controller (what 0x40D5E0 hands the car LOD, 0x432500)
bool DirectorView(uintptr_t dir, float eye[3], float* fov);
// nearClip > 0 replaces the near plane (geometry closer than that is cut away), 0 keeps the game's
void SetFarScale(float s);  // view distance: multiplies every camera's far plane (1 = the game), installs the camera hook
float FarSeen();            // the game's own far plane last seen (0 = unknown)
bool SetFreeCam(bool on, const float eye[3] = nullptr, const float target[3] = nullptr, float fov = 0, float nearClip = 0,
                const float up[3] = nullptr);  // up: (0,1,0) if null; BuildView reads it from +0x3C
void FreeCamRestore();                 // controller gets its own values back; call after the frame and before sim
// the main view as last drawn (after freecam / cinema camera), game coords; installs the camera hook on first use
bool RenderedView(float eye[3], float target[3], float up[3] = nullptr, float* fov = nullptr, unsigned* seq = nullptr);
bool MirroredView();                   // game option 6 is 2/3: BuildView negates the view x axis (mirrored track)

// Car-relative free camera: with an anchor set, the eye/target/up given to SetFreeCam are in the car's frame
// (x right, y up, z forward, origin = body position) and the hook turns them into world coordinates right before
// BuildView - from the body as it is in that very frame, so the camera never lags behind the car.
enum CamFrame { CAMFRAME_RIGID = 0, CAMFRAME_LEVEL = 1 };  // LEVEL: heading only, the horizon stays level
void SetFreeCamAnchor(uintptr_t car, int frameMode = CAMFRAME_RIGID, float smoothSec = 0.0f);  // car 0 = world space
uintptr_t FreeCamAnchor();
// Look-at for the world-space free camera (anchor 0): right before BuildView the target becomes the car's body
// position + lift, so a fixed eye follows the car without a frame of lag. zoom 0 keeps the fov, 1 = the jump
// camera's law fov*(1-0.5/d) (0x40DEB0), 2 = constant framing: the car keeps its size (frameW metres wide, max fov).
void SetFreeCamLookAt(uintptr_t car, float lift = 0.6f, int zoom = 0, float frameW = 10.0f);
// Director for the world-space free camera (anchor 0): called inside the hook right before BuildView with the
// car's body frame of that very frame (P = body position, R/U/F = axes, world coords). It writes the final eye,
// target, up and fov (fov arrives as the free camera's value). false = keep the plain free camera this frame.
// Runs inside the hook's SEH guard: no C++ objects with destructors in there.
typedef bool (*FreeCamDirector)(uintptr_t car, const float P[3], const float R[3], const float U[3], const float F[3],
                                float eye[3], float target[3], float up[3], float* fov);
void SetFreeCamDirector(FreeCamDirector fn, uintptr_t car);  // fn null = off
void SetFreeCamFloor(float minEyeY);    // anchored camera: the eye never goes below this world height (-1e30 = off)
// world frame of a car in camera handedness (right = up x forward, like the freecam's strafe vector)
bool CarFrame(uintptr_t car, int frameMode, float pos[3], float right[3], float up[3], float fwd[3]);
struct CarSize { float wheelBase, frontTrack, rearTrack, height, cgHeight; };
bool GetCarSize(uintptr_t car, CarSize& s);  // car.ini dimensions (sane defaults if a value looks wrong)

// ---- HUD (RE-2) ----
// The GUI is a widget tree. The current interface (SimGUIInterface in a race) is FrontEnd(g_Game+0x60)+0x28.
// The race HUD is its child "<HUD>" (split screen "<HUD2PH>"/"<HUD2PV>", loaded by 0x45C080), found with
// GWidget::FindChild 0x58F4E0 (children +0xC handles -> +4 widget, count +0x10, name +0x4C). The draw walk 0x591350
// skips a widget (and its children) while flag 0x2 of widget+0x3C is set (GWidget::SetVisible 0x592FE0 clears/sets it).
// The interface also holds "<LETTERBOX>" (HP2LetterBox, created hidden next to the HUD; shown by 0x45CD10 for cutscenes)
// and "<CHYRON>".
constexpr int GAME_FRONTEND = 0x60, FE_INTERFACE = 0x28, GW_FLAGS = 0x3C, GW_HIDDEN = 0x2;
constexpr uintptr_t kWidgetFind = 0x58F4E0;  // GWidget* __thiscall FindChild(const char* name) ret 4
constexpr uintptr_t kStrHud = 0x695BA4, kStrHud2PH = 0x695BAC, kStrHud2PV = 0x695BB8, kStrLetterbox = 0x695BE8;
uintptr_t HudWidget();                       // 0 outside a race
uintptr_t UiWidget(const char* name);        // child of the current interface, 0 if missing
int TrackIndex();                            // TrackManager+8, -1 if unknown

// ---- driver profile (RE-11) ----
// The active profile lives in GameRules: GR+0x9B8 + player*0xC3A8 (player 0 = the loaded profile).
// The .sav (0xC460 bytes, Documents\EA Games\Need For Speed Hot Pursuit 2\<name>.sav) is that block (copied by
// 0x537180) + the options GR+0x908 (0xAC bytes) + a checksum at +0xC458; 0x536AD0 writes it, the game computes the
// checksum itself. Auto-save after a race: 0x447E00 (from the points screens 0x488B66 / 0x48B6B1).
//   +0x00 name[0x1A]  +0x1C48 NFS points (int; the hidden "-money" start argument sets it, 0x533F20)
//   +0x1CA0 car unlocked[0x56] by car id: 0..0x25 = model (VehicleManager list index), 0x26 + model = NFS edition
//           (only models with list entry +0x400 set; costs max(price, nfsprice)), 0x3E + model = cop version
//           (models with list entry +0x434). Display order table 0x65E0D8; the car select (0x44A9xx) hides ids
//           0x18..0x25 (traffic) and 7 / 0x2D (Crown Victoria, cop only). Buying: 0x44C960; confirming a car
//           (0x449370) needs this byte unless GameRules+0x94 is 2..4.
//   Cop car select: a car is offered as available by list entry +0x18 (0x42FFD0). Every event start (0x497FC0)
//           clears it for all cars and sets it for the event's allowed cars (event+0x170 count, +0x174 ids).
//   +0x1D26 track unlocked[12][4] (4 variants per track, bounded by +0x1D56)
// Defaults (0x533F20 / 0x42F240 / TrackManager::vf01): cars with price 0 that are not traffic, variants with
// m_price 0. VehicleManager (g_Game+0x34): +4 car count, cars at +8 stride 0x4CC: +0x20 traffic (byte),
// +0x24 price, +0x28 nfsprice. TrackManager (g_Game+0x28): +4 count, +0xC TrackInfo*[], TrackInfo+0x20 m_price[4].
constexpr int GR_PROFILE = 0x9B8, PROF_POINTS = 0x1C48, PROF_CARS = 0x1CA0, PROF_CARMAX = 0x56;
constexpr int PROF_TRACKS = 0x1D26, PROF_TRACKMAX = 12;
constexpr int VM_CARCOUNT = 0x04, VM_CARS = 0x08, VM_CARSTRIDE = 0x4CC, VMCAR_TRAFFIC = 0x20, VMCAR_PRICE = 0x24;
constexpr int VMCAR_HASNFS = 0x400, VMCAR_HASCOP = 0x434, VMCAR_COPALLOWED = 0x18;
constexpr int PROF_NFSBASE = 0x26, PROF_COPBASE = 0x3E, PROF_SPORTS = 0x18, PROF_COPONLY = 7;
constexpr int TM_COUNT = 0x04, TM_INFOS = 0x0C;
struct ProfileInfo {
    bool ok = false;
    char name[27] = {};
    int points = 0;
    int cars = 0, carsUnlocked = 0;          // sports cars the car select shows (no traffic, no Crown Victoria)
    int nfsCars = 0, nfsUnlocked = 0;        // their NFS editions
    int copCars = 0, copUnlocked = 0;        // cop versions (incl. Crown Victoria)
    int trackSlots = 0, tracksUnlocked = 0;  // track x variant
};
ProfileInfo GetProfile();
bool SetProfilePoints(int points);
int UnlockAllCars();    // cars + NFS editions + cop versions; newly unlocked count, -1 if the profile is not reachable
int AllowAllCopCars();  // list entry +0x18 for every car with a cop version; the next event start resets it
int UnlockAllTracks();
// Writes <name>.sav exactly like the game's auto-save 0x447E00: chdir to the profile dir (0x53A5F0), build a save
// object (0xC460: ctor 0x536750, copy player 0 0x536B40), write it with checksum (0x536AD0), destroy (0x536710).
constexpr uintptr_t kProfileDir = 0x53A5F0, kSaveCtor = 0x536750, kSaveCopy = 0x536B40, kSaveWrite = 0x536AD0,
                    kSaveDtor = 0x536710;
constexpr int SAVE_SIZE = 0xC460;
bool SaveProfileNow(std::string* pathOut = nullptr);
// Loads a .sav into the running game like its own "load profile" (0x447B69): read + check 0x5368B0, apply to player
// 0 0x536BA0. Only in the front end.
constexpr uintptr_t kLoadCtor = 0x5368B0, kLoadApply = 0x536BA0;
bool LoadProfileFile(const char* file);  // file name inside the game's profile folder
bool CarActive(uintptr_t car);         // body+0x2D8: false for despawned traffic and parked cops
bool HasGround(uintptr_t car);         // body+0x214: a road polygon of the loaded window is under the car
// freezeCops (0x70319C) also stops AI racers (AIRacer::vf40). With the bypass on, racers ignore it.
void SetRacerFreezeBypass(bool on);

// track streaming: the world is loaded as a window of 3 compartments (prev/cur/next) around the camera target
int TrackNode();                       // current streaming node of viewport 0, -1 if unknown
int TrackNodeCount();
bool IsRaceTrackLoop();
int RaceLaps();                        // laps of this race (1 on point-to-point)
bool StartPlacement(int slot, Placement& p);  // grid spot of a slot: CarManager+700 / +0x3DC [GameRules slot+0x14]
// a spot on the AI path behind (or ahead of) an AI-driven car, the way the game places backup cops
// (AIEntity::FindSpawnPointAlongPath 0x4CD1B0 + GetSpawnTransform 0x4BF9E0). Works for far-away cars too.
bool PathSpot(uintptr_t refCar, bool behind, float dist, Placement& out, uintptr_t* edgeOut = nullptr, int* sampleOut = nullptr);
// Live ranking (verified): AISystem keeps the ranked racer entities (count +0x148CC, array +0x148D0); every AI
// update (0x4CA810) sorts them by progress (0x4C7EF0 / 0x4C2B10) and writes the zero-based place to entity+0x240.
constexpr int AI_RACERCOUNT = 0x148CC, AI_RACERS = 0x148D0, ENT_PLACE = 0x240;
int RacePlace(int carIndex);            // 0 = first, -1 = not in the ranking
int RankedCount();
// world ground height below pos (road polygons of the loaded window), false if none
bool GroundHeight(const float pos[3], float& y);
// acoustic code of the ground face under pos (4 tunnel/covered, 3 rock/canyon, 6 bridge, 0 open), -1 = no ground
int GroundZone(const float pos[3], float* groundY = nullptr);
// CollisionWorld::TraceSegment 0x43F000 (cdecl, 7 args): segment against the track's object grid and the loaded track
// meshes. The game's own camera collision (0x40B410) traces from the car body to the eye with it and pushes the eye out
// of what it hits. Start the segment where the track is loaded (at the car). hit/normal are optional.
bool TraceSegment(const float from[3], const float to[3], float hit[3] = nullptr, float normal[3] = nullptr);
bool RaceProgress(uintptr_t car, int& lap, float& remaining);  // racer+0x238 / +0x234, racer entities only
bool InStreamWindow(const float pos[3]);  // pos (x/z) lies in one of the 3 loaded compartments of viewport 0
// The game only moves the window one compartment at a time (0x439F40). After a camera jump it stays behind.
enum StreamResult { STREAM_OK, STREAM_MOVED, STREAM_BUSY, STREAM_FAIL };
StreamResult ResyncStreaming(const float pos[3]);

// Safe teleport: for the player the streaming window is moved to the target first (Track::SetViewportNode),
// then the game's own warp (AIEntity::WarpVehicle) places the car on real ground and re-anchors the AI path.
enum WarpResult { WARP_OK, WARP_NOCAR, WARP_BUSY, WARP_NOROAD, WARP_SPLIT };
// anyHeight: the target height is unknown (coordinate input) - match the section by x/z, take the ground from above.
WarpResult WarpCar(uintptr_t car, const Placement& p, bool isPlayer, int hintNode = -1, float lift = 1.5f, bool anyHeight = false);

// Race result
enum FinishResult { FIN_OK, FIN_LATE, FIN_NORACE, FIN_MODE, FIN_DONE, FIN_TOOEARLY };
// your place on the final lap (Race+0x248 + slot*0x3DC, +0x1C8 + lap*4; 0 = winner), -1 = not through the finish yet
int PlayerFinishPlace();
FinishResult FinishRaceFirst();        // registers all missing laps for the player now and ends the race

// ---- race flow (RE-5, _RE\codex\race_flow_report.md, checked against the binary) ----
// Countdown: the first Sim::Step sets the start tick 0x7221E8 = simTick + 0x722038 (300); the race starts once
// simTick > start tick. The driving interface (SimGUIInterface, vtable 0x660F48) runs 0x48ED10 every frame: if no
// dialog (+0xDC) and FrontEnd+0x68 is clear, a pending result in FrontEnd+0x24 ends the modal loop (0x5922E0) -
// 0x11 = restart (pause menu 0x486240), 0x13 = quit, 0x18 = full reload. Race object (RaceManager+4): +0x2C results
// built, +0x8724 end tick (-1 none), +0x8738 game mode, +0x873C race type. Type 5 = Free Run (vtable 0x664460):
// the game's own mode without opponents (100 laps, no points) - with PATCH_NOLAPS it is an endless free roam.
constexpr uintptr_t kCountdownLen = 0x722038, kRaceStartTick = 0x7221E8, kBustCinematic = 0x7033E4;
constexpr uintptr_t kSimGuiVtable = 0x660F48, kRaceVtFreeRun = 0x664460, kRaceVtSingle = 0x664A98, kRaceVtGeneric = 0x6642E0;
constexpr uintptr_t kRaceLoseSingle = 0x503EE0;  // single race RegisterBust(R, cop -1, perp slot, 0), thiscall ret 0xC
constexpr int FE_PENDING = 0x24, FE_BLOCKED = 0x68, UI_DIALOG = 0xDC;
constexpr int RACE_FINALIZED = 0x2C, RACE_ENDTICK = 0x8724, RACE_MODE = 0x8738, RACE_TYPE = 0x873C, RACE_PARTS = 0x248, RACE_PARTSTRIDE = 0x3DC;
constexpr int GR_LAPS = 0xE4;
enum RaceCmd { RACECMD_RESTART = 0x11, RACECMD_QUIT = 0x13 };
struct RaceState {
    bool ok = false;            // offline race object present
    uintptr_t race = 0, vt = 0;
    int mode = -1, type = -1;
    bool started = false, clockRunning = false, finalized = false, driving = false;
    int simTick = 0, clock = 0, startTick = 0, endTick = -1, laps = 0, difficulty = 0;
};
RaceState GetRaceState();
int RequestRaceCommand(int cmd);       // 0 queued, 1 not in the driving interface / busy, 2 no offline race
int SkipCountdown();                   // 0 ok, 1 already running, 2 not yet armed / no race
int LatestLapTicks();                  // latest cumulative lap time of anyone, 0 if none
int SetRaceClock(int ticks);           // 0 ok, 1 below a recorded lap time, 2 no running race
int SetRaceLaps(int laps);             // 0 ok, 1 mode, 2 someone is already past it, 3 no race
bool SetDifficulty(int d);             // GameRules+0xC0, read live by AI and new chases
int LoseRace();                        // 0 ok, 1 only in a single race, 2 no race / already out

float GetGravity();
void SetGravity(float g);

}  // namespace game
