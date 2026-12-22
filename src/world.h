#pragma once
#include <cstdint>

// World look (RE-4, _RE\codex\world_render_report.md): fog, light and sun, visibility, vehicle glows.
// Everything here drives the game's own systems - nothing is drawn by the menu itself.
namespace world {

struct FogCfg {
    bool on = false;       // override the track's fog
    bool enabled = true;   // fog drawn at all (also forces it on at low graphics quality)
    int r = 128, g = 128, b = 128;
    float density = 0.3f;  // FogSystem+0x5C; the GPU gets density * 0.01 (world) / * sky * 0.04 (sky)
    float sky = 0.1f;      // FogSystem+0x60
};

enum Tint { TINT_NEUTRAL, TINT_WARM, TINT_SUNSET, TINT_COOL, TINT_MOON, TINT_COUNT };

struct LightCfg {
    bool on = false;
    float ambient = 1.0f;  // scales the level's ambient sky/ground colour
    int ambientTint = TINT_NEUTRAL;
    float sun = 1.0f;      // scales the level's sun colour
    int sunTint = TINT_NEUTRAL;
    float azimuth = 0.0f, elevation = 45.0f;  // degrees, sun direction (seeded from the level)
    float track = 1.0f;    // brightness of the track itself (its baked light, bakedlight.cpp)
    int trackTint = TINT_NEUTRAL;
};

struct VisCfg {
    bool hidePlayer = false, hideOthers = false;
    bool carParticles = true, worldParticles = true, skidGenerate = true, skidDraw = true;
    int shadows = 0;     // 0 game, 1 off, 2 ground splat only
    int sunSprite = 0;   // 0 game, 1 on, 2 off  (LOD sun.doRender)
    int headlights = 0;  // 0 game (off), 1 your car, 2 all cars
    bool tailLights = true;       // red tail lights together with the headlights, and brake lights on the traffic (it has none in the game)
    float headSize = 2.5f;        // headlight size, 1 = the 0.2 m of the game's light data
    bool headFull = true;         // full opacity for headlight glows
    bool hornFlash = true;        // PS2-style: the horn flashes your headlights
    int coplights = 0;   // 0 game (siren), 1 all cop cars, 2 your car
    bool trackGlows = true;  // street lamps and other lightglow.dat glows (call 0x4D788D)
    bool sky = true;         // sky mesh (sky+0xC8, tested by 0x54E390)
    int background = 0;      // 0 game (olive 0xFF3A4D3A, hard-coded at 0x4D6BE0), 1 fog colour, 2 black
    // car detail (VehicleRenderer::UpdateLOD 0x432500): detail = 100 - metres to the camera (50 m range at the lowest
    // car quality); the model parts switch on detail thresholds (driver first, then the lighter bodies)
    int carLod = 2;          // 0 game, 1 double range, 2 four times, 3 always full detail
    bool carLodZoom = true;  // a zoomed-in camera counts as closer (tele shots keep the detailed model)
    // v0.23 (RE-4 leftovers), 1 = the game's value
    float viewDist = 1.0f;   // far plane of every camera (camera block +0x38 before the projection, 0x40D620)
    float glowSize = 1.0f;   // street lamp glows: size = distance / GlowScale (0x6A6648) + GlowDistScale (0x83EF98), both scaled
    float wpDensity = 1.0f;  // world particles (waterfall spray, fires, lava...): emission rate, LOD +0x18 period = game / x
    float wpSize = 1.0f;     // LOD +0x20 scale factor (new particles)
    float wpLife = 1.0f;     // LOD +0x1C lifetime factor (new particles)
    float wpRange = 1.0f;    // LOD +0x24/+0x28 fade distances (+ derived +0x2C..+0x34 like 0x4A3920)
    // v0.33
    bool freezeReflections = false;  // skip the dynamic environment update 0x53E7E0 (call 0x4D7985): the cars keep the last picture
    bool sunGlow = false;            // experiment: draw the sun with the game's own, never called SunGlow::Draw 0x437010
};
void DeviceReset();                  // the game fills its vertex buffers anew
bool SunInfo(uintptr_t* sun);        // the level has a sun object (Track+0xA4)

// traffic (RE-7 report F.2-F.4)
struct TrafficCfg {
    int density = 0;    // 0 game, 1 sparse (25 s), 2 busy (5 s), 3 dense (2 s), 4 extreme (0.7 s): spawn interval, controller +0x2C
    int direction = 0;  // 0 game (random, mostly oncoming), 1 all with you, 2 all oncoming: branch 0x4CC11E in 0x4CBED0
};
extern TrafficCfg traffic;
void ClearSkids();      // next tick: delete every skid mark (the game's own 0x4CED50 per node), irreversible for this race
void RespawnTraffic();  // next tick: park the active traffic so it respawns with the current settings
int TrafficCount(int* active);  // traffic pool size (-1 = no race / no pool)
float GameFar();        // the game's far plane last seen (0 = unknown)

// native car particle effects (RE-4 C.1/C.2): the game's own emitters through its allocator 0x41C6A0
enum FxTarget { FX_MINE, FX_OTHERS, FX_ALL, FX_TARGET_COUNT };
enum FxSpot { FX_HOOD, FX_REAR, FX_ROOF, FX_CENTER, FX_SPOT_COUNT };
struct FxCfg {
    int emitter = 5;        // emitter id 1..19 (5 smoke)
    int target = FX_MINE;
    int spot = FX_HOOD;
    bool stream = false;    // emit continuously
    int interval = 4;       // simulation ticks between emissions while streaming
    int burst = 20;         // particles per manual trigger
    float size = 0.8f;
};
constexpr int FX_EMITTERS = 19;

extern FogCfg fog;
extern LightCfg light;
extern VisCfg vis;
extern FxCfg fx;

bool Install();        // fog detour 0x436640, glow calls 0x42C08A / 0x42C0D1, visibility call 0x42B988
unsigned Installed();  // bit 0 fog, 1 headlights, 2 cop lights, 3 visibility, 4 light render hook, 5 track glows, 6 car LOD, 7 sun
float CarDetail(uintptr_t car);  // the detail (1..100) the game last chose for this car, -1 unknown
void OnFrame();        // Present hook: light and LOD values for the next frame
void PreTick();        // simulation thread: particle effects
void OnRecordCommand();  // simulation thread, right before a command is recorded: the rain's wet grip goes in

const char* EmitterName(int id, bool de);
bool EmitterLoaded(int id);  // the running session has a definition with art for it
void FxTrigger();            // one burst on the next tick
// one shot of an emitter at a point relative to your car (m along its forward / up / right axes), next tick
void FxShot(int emitter, float fwd, float up, float right, int count, float size);

// the track's own values right now (false outside a race)
bool TrackFog(int rgb[3], float& density, float& sky, bool& quality);
bool LevelSun(float& azimuth, float& elevation);
void SeedFog();        // copy the track's current fog into the settings
void SeedLight();      // copy the level's sun direction into the settings

// v0.33: time of day and thunderstorm. Both only steer the fog and light overrides above (no own graphics): the
// clock blends between night, dawn, sunrise, the track's own daylight, sunset and dusk and lets the sun (at night the
// moon) wander across the sky; a storm darkens and greys everything and lightning is a short burst of light and fog.
struct DayCfg {
    bool on = false;         // the clock owns fog and light
    bool run = true;         // false: the clock stands still
    float hour = 12.0f;      // 0..24
    float minutes = 10.0f;   // length of a whole day in game minutes (pause and slow motion stop / slow it)
    bool autoLights = true;  // headlights on from dusk to dawn (and in a storm)
};
struct StormCfg {
    bool on = false;
    float every = 10.0f;     // mean seconds between lightning
    float dark = 1.0f;       // how far the storm darkens (0..1)
    bool rain = true;        // the storm brings the rain below along
};
// Rain (v0.33) from the game's own car particle system: one more particle definition (id 0x40, in our memory) with the
// water emitter's material, drawn as streaks (the game's `streaky` path, like the sparks) with one of the game's
// particle textures. The drops live in a box around the camera that is really drawn (also freecam / cinema camera),
// stop on the ground below them and stay away where the ground says "covered" (tunnels). Drops on the lens are the
// game's own screen splatters (0x41D470): a particle just behind the camera leaves one there.
struct RainCfg {  // defaults = the look tuned in the test of 21.12. (v0.34.1)
    bool on = false;
    float amount = 1.0f;     // share of maxDrops (0.05..1)
    int maxDrops = 300;      // own share of the particle pool (40..1500; the menu enlarges the game's 450 to 4096)
    float radius = 20.0f;    // half width of the box around the camera, m (5..20); the box sits mostly in front
    float speed = 11.0f;     // fall speed m/s
    float streak = 0.8f;     // streak length m standing still: we set where each streak starts (0 = the game's own: one frame)
    float motion = 1.0f;     // how much the camera's own movement draws the streaks out (1 = real: they rush at you when driving)
    float size = 0.020f;     // drop width m
    float opacity = 0.6f;    // 0.1..1
    float wind = 0.0f;       // m/s (a storm adds 3)
    float windDir = 90.0f;   // deg, where the wind blows to (0 = the track's +z)
    bool lens = true;        // drops on the camera
    float lensRate = 1.0f;   // extra drops per second (driving through the rain adds its own)
    float lensSize = 0.14f;  // screen units (2 = screen height)
    bool grey = true;        // greyer, darker light and thicker fog with the rain
    int art = 3;             // particle.fsh texture "00nn" of the falling drops, -1 = the water emitter's own
    int lensArt = 3;         // texture of the drops on the lens, -1 = the water emitter's own splatter (else "0003")
    // wet road: the hard surfaces borrow from the game's own wet-road surface (kSurface_WetPaved) while it rains
    bool spray = true;       // water spray behind every wheel (the game's puddle spray)
    float sprayAmt = 0.6f;   // 1 = as strong as the game's own wet road; a storm adds 60 %
    float wetGrip = 0.15f;   // cornering grip lost on wet roads (0..0.6; half of it off the road and for AI cars); storm x1.4
    bool noise = true;       // rain noise: the track's own water loop (river / dam / waterfall / waves) at the camera
    int noiseSfx = -1;       // -1 = chosen per track, else a sample number of the track's sound points
    float noiseVol = 0.45f;  // 0..1
    bool noiseWind = false;  // also the game's wind loop (tunnels / bridges)
    int noisePitch = 44;     // 16..100 (the game: 64 in tunnels, 44..84 gusting on bridges)
};
// Snow (v0.35). The flakes fall through the rain's engine as the game's round particles (streaks only when you drive fast).
// What the developers left behind is used where it exists: the particle record emitter_snow, which is in particle.mpb but
// missing in the loader's list. The white ground is snowcover.cpp, the light on it bakedlight.cpp.
struct SnowCfg {
    bool on = false;
    float amount = 0.7f;     // share of maxFlakes
    int maxFlakes = 2000;    // 40..3000
    float radius = 15.0f;    // half width of the box around the camera, m
    float speed = 1.6f;      // fall speed m/s
    float sway = 0.6f;       // how far the flakes drift about while falling, m/s
    float size = 0.022f;     // half width of a flake, m (each one is a little different)
    float opacity = 0.9f;
    float wind = 1.0f;       // m/s (a storm adds 9: blizzard)
    float windDir = 90.0f;
    int art = 19;            // particle.fsh texture "00nn": 0019 is a white, frayed star
    bool grey = true;        // bright grey sky, dimmer sun, thicker fog
    bool ground = true;      // snow settles on the track
    float cover = 1.0f;      // how white it gets
    float road = 0.45f;      // share of that on the road
    float trees = 0.8f;      // on trees and rock
    float settle = 40.0f;    // seconds until everything is white (0 = at once); a race that starts in snow is white already
    float slip = 0.20f;      // grip lost on snow (0..0.6; AI cars half of it)
    bool spray = true;       // snow behind the wheels
    float sprayAmt = 0.8f;
    bool noise = true;       // the game's wind loop, quietly
};
// The track's own light follows the time of day and the weather (v0.36): bakedlight.cpp, painted shadows: snowcover.cpp
struct TrackLightCfg {
    bool on = true;
    float amount = 1.0f;  // 0..1.5
};
extern TrackLightCfg trackLight;
struct LampCfg {           // v0.37: headlights and police lights light up the track (roadlight.cpp), the darker the more
    bool on = true;
    float power = 1.0f;    // 0..2
    float reach = 60.0f;   // metres
    bool cops = true;      // the light bars throw red and blue
};
extern LampCfg lamps;
bool TrackIsDark();        // dark enough for the lamps to show
extern DayCfg day;
extern StormCfg storm;
extern RainCfg rain;
extern SnowCfg snow;
struct SnowState { float cover; int textures, white, pending; const char* area; bool emitter, groundFailed; };
SnowState SnowInfo();
struct RainState { bool snow; int live, want, streaks, surfOk, loopSfx, pool, poolFree; float intensity, wet, noise, grip; bool covered, defOk, lodOk, lensOk, failed, noiseHooked; const char* loopTrack; };  // streaks: 0 checking, 1 ok, -1 off
RainState RainInfo();
extern float shadowMinSun;  // lowest sun elevation (deg) the projected car shadows are cast from (INI [World] ShadowMinSun)
void Lightning();                   // one flash now (also without a storm)
const char* DayPhase(bool de);      // name of the current part of the day

enum Preset { PRESET_ORIGINAL, PRESET_HAZE, PRESET_SUNSET, PRESET_OVERCAST, PRESET_FOG, PRESET_NIGHT, PRESET_COUNT };
void ApplyPreset(int p);
const char* PresetName(int p, bool de);
const char* TintName(int t, bool de);

}  // namespace world
