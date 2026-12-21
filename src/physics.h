#pragma once
#include <cstdint>

// Physics editor (RE-8, _RE\codex\physics_report.md). The game keeps the whole physics spec inside every car (Car+0x1F4,
// per car, not shared). The menu edits the player car's copy live and rebuilds the derived values with the game's own
// functions (Car::InitializeDerivedState 0x415A30, shift points 0x415780, drivetrain constants 0x415D30) - nothing
// is simulated by the menu itself. Every change is computed from a snapshot of the loaded values and fully undone.
namespace phys {

enum Drive { DRIVE_GAME, DRIVE_RWD, DRIVE_FWD, DRIVE_AWD, DRIVE_COUNT };
enum Abs { ABS_GAME, ABS_ON, ABS_OFF, ABS_COUNT };
enum Preset { PRESET_STANDARD, PRESET_BALANCED, PRESET_EXTREME, PRESET_CHAOS, PRESET_DRIFT, PRESET_TIGHT, PRESET_COUNT };
constexpr int TYRE_TYPES = 13;  // native tyre templates 0x691890, stride 0xE8 (4 dry, 4 rain, 5 special)

struct Cfg {
    // engine
    float torque = 1.0f;       // every torque-curve sample (C+29C, 25 floats, 0..12000 rpm in 500 rpm steps)
    float driveForce = 1.0f;   // gearbox output multiplier C+37C (loaded as 1, read by 0x4294A0)
    float flywheel = 1.0f;     // FlyWheelInertiaFactor C+300: lower = the engine revs up and down faster (0x415D30)
    int redlineAdd = 0;        // rpm on top of RedLine C+294 and the limiter cache C+1C, capped at 11500 (table end)
    // gearbox and drive
    bool instantShift = false; // GearShiftDelay C+310 = 0 and the running interruption C+64 = 0
    int drive = DRIVE_GAME;    // spec flags C+238.., wheel flags W+DD, FrontDriveRatio C+230, final drives C+374/378
    float awdFront = 0.4f;     // front share for all-wheel drive
    float finalDrive = 1.0f;   // both final drives C+374/+378: higher = shorter gearing (pull), lower = longer (top speed)
    // tyres, [0] front (C+390), [1] rear (C+4A4)
    int tyre[2] = {-1, -1};    // -1 = from car.ini, else native template 0..12 (force + aligning curves, class)
    float grip[2] = {1, 1};    // PeakFriction T+18 (and the wheel caches W+110)
    float force[2] = {1, 1};   // ForceScale T+24 (lateral force)
    float slip[2] = {1, 1};    // SlipAngleScale T+28
    float align[2] = {1, 1};   // AligningMomentScale T+2C
    float traction[2] = {1, 1};// TractionCoefft T+10C
    // steering and chassis
    float steerSpeed = 1.0f;   // TurninRamp C+250 and TurnoutRamp C+254
    float steerHigh = 1.0f;    // DampingLimit C+260: steering that is left at high speed
    float yaw = 1.0f;          // YawInertiaFactor C+264 (clamped 0.3..2 like the loader), inertia via 0x415570
    // suspension (RE-8 D.1/D.2)
    float roll = 1.0f;         // Front/RearRollStiffness C+268/+26C, derived pitch/roll springs via 0x415A30
    float damper = 1.0f;       // dampers C+280/+284, read live by 0x42A850
    float cog = 1.0f;          // HeightOfGravity C+220: lower = less weight transfer and lean
    bool antiRollOn = false;   // write the anti-roll fields C+278/+27C live (the PC loader leaves them 0, see the fix)
    float antiRoll[2] = {0.8f, 0.7f};  // 0..0.95: share of the tyre forces' roll moment that is taken away (0x4280D0)
    // brakes
    float brake = 1.0f;        // brake torque: both disc diameters x sqrt(factor) (torque grows with diameter^2)
    int abs = ABS_GAME;        // C+5C4 / C+5D4
    float handbrake = 1.0f;    // C+244
    // aero and collision
    bool noDrag = false;       // AeroDragCoefficient C+1F4 = 0 and the body copy B+1D0 = 0
    bool ghost = false;        // no collision with other cars: B+2DC held around Physics::StepBodies (0x4D0206)
};
extern Cfg cfg;

bool Install();               // ghost wrapper at 0x4D0206; applies the chassis fix if switched on
void Tick(uintptr_t car);     // simulation thread, before each tick: the player car (0 = none)
bool Active();                // something is applied to the car right now

void ApplyPreset(int p);      // writes cfg (the governor is the live tuning's)
const char* PresetName(int p, bool de);
const char* TyreName(int t);  // the template's name from the exe

// AntiDive/AntiSquat bug (D.2): the loader 0x420020 writes FrontAntiRoll/RearAntiRoll over AntiDive/AntiSquat
// (+270/+274). The fix points the two later stores at the intended +278/+27C (0x421017 70->78, 0x421032 74->7C).
// Works for cars loaded afterwards (next race / restart).
bool SetChassisFix(bool on);
bool ChassisFix();

struct Info {
    bool valid = false;
    int redline = 0, minRpm = 0, forwardGears = 0, shiftDelay = 0, driven = 0;  // driven: bit per wheel
    float peakTorque = 0, frontDrive = 0, finalRear = 0, finalFront = 0, brakeF = 0, brakeR = 0;
    int peakRpm = 0, absF = 0, absR = 0;
    float antiDive = 0, antiSquat = 0, antiRollF = 0, antiRollR = 0;  // live values (+270..+27C)
    int rpm = 0, gear = 0;
};
Info CarInfo(uintptr_t car);  // originals (snapshot when one exists) plus a few live values

}  // namespace phys
